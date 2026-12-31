#include "cdx/xshell.h"
#include "cdx/ssh.h"
#include <math.h>
#include <string.h>

static const char *text_field(const cdx_json *json, int arguments, const char *key,
                              const char *fallback, int *valid) {
    int node = cdx_json_get(json, arguments, key);
    if (node < 0) return fallback;
    if (json->nodes[node].type != CDX_JSON_STRING) { *valid = 0; return fallback; }
    return json->nodes[node].string;
}

static unsigned int integer_field(const cdx_json *json, int arguments, const char *key,
                                  unsigned int fallback, unsigned int minimum, unsigned int maximum,
                                  int *valid) {
    int node = cdx_json_get(json, arguments, key);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || value < minimum || value > maximum || floor(value) != value) {
        *valid = 0;
        return fallback;
    }
    return (unsigned int)value;
}

static void session_json(cdx_json_output *output, const cdx_xshell_session *session) {
    cdx_json_raw(output, "{\"session_path\":"); cdx_json_quote(output, session->session_path, strlen(session->session_path));
    cdx_json_raw(output, ",\"session_name\":"); cdx_json_quote(output, session->session_name, strlen(session->session_name));
    cdx_json_raw(output, ",\"version\":"); cdx_json_quote(output, session->version, strlen(session->version));
    cdx_json_raw(output, ",\"protocol\":"); cdx_json_quote(output, session->protocol, strlen(session->protocol));
    cdx_json_raw(output, ",\"host\":"); cdx_json_quote(output, session->host, strlen(session->host));
    cdx_json_raw(output, ",\"port\":"); cdx_json_uint(output, session->port);
    cdx_json_raw(output, ",\"user\":"); cdx_json_quote(output, session->user, strlen(session->user));
    cdx_json_raw(output, ",\"auth_method\":"); cdx_json_quote(output, session->auth_method, strlen(session->auth_method));
    cdx_json_raw(output, ",\"password_status\":"); cdx_json_quote(output, session->password_status, strlen(session->password_status));
    cdx_json_raw(output, ",\"private_key_path\":"); cdx_json_quote(output, session->private_key_path, strlen(session->private_key_path));
    cdx_json_raw(output, "}");
}

static int valid_pin(const char *value) {
    return !value || !*value || (strlen(value) == 64u && strspn(value, "0123456789abcdefABCDEF") == 64u);
}

static const char *remote_outcome(const cdx_ssh_result *result) {
    if (result->exit_code_known || result->remote_result_known) return "known";
    if (result->remote_command_started || result->dispatch_uncertain) return "unknown";
    return "not_run";
}

void cdx_xshell_call(const cdx_json *json, int arguments,
                     cdx_cancel_handle cancellation, cdx_json_output *output) {
    const char *action;
    const char *root_path;
    const char *session_path;
    const char *host_key;
    const char *known_hosts;
    const char *error_message = NULL;
    cdx_xshell_scan_result scan;
    cdx_xshell_credentials credentials;
    cdx_ssh_request request;
    cdx_ssh_result ssh;
    unsigned int max_entries, timeout_ms;
    int valid = 1;
    memset(&scan, 0, sizeof(scan));
    memset(&credentials, 0, sizeof(credentials));
    memset(&request, 0, sizeof(request));
    memset(&ssh, 0, sizeof(ssh));
    action = text_field(json, arguments, "action", "xshell_scan", &valid);
    root_path = text_field(json, arguments, "xshell_root_path", "", &valid);
    session_path = text_field(json, arguments, "xshell_session_path", "", &valid);
    host_key = text_field(json, arguments, "xshell_host_key_sha256", "", &valid);
    known_hosts = text_field(json, arguments, "xshell_known_hosts_path", "", &valid);
    max_entries = integer_field(json, arguments, "xshell_max_entries", 10000u, 1u, 10000u, &valid);
    timeout_ms = integer_field(json, arguments, "xshell_wait_ms", 30000u, 1u, 300000u, &valid);
    if (strcmp(action, "xshell_scan") && strcmp(action, "xshell_connect")) valid = 0;
    if (!strcmp(action, "xshell_scan") && *session_path) valid = 0;
    if (!strcmp(action, "xshell_connect") && (!*session_path || (!*host_key && !*known_hosts))) valid = 0;
    if (*host_key && *known_hosts) valid = 0;
    if (!valid || !valid_pin(host_key) ||
        (root_path && strlen(root_path) > CDX_XSHELL_MAX_PATH) ||
        (session_path && strlen(session_path) > CDX_XSHELL_MAX_PATH) ||
        (known_hosts && strlen(known_hosts) > CDX_XSHELL_MAX_PATH)) {
        cdx_json_raw(output, "{\"status\":\"validation_error\",\"action\":");
        cdx_json_quote(output, action, strlen(action));
        cdx_json_raw(output, ",\"message\":\"Use xshell_scan for metadata or xshell_connect with a session path and an independently verified host key\",\"remote_outcome\":\"not_run\",\"cleanup_complete\":true}");
        return;
    }
    if (!strcmp(action, "xshell_scan")) {
        cdx_xshell_scan(root_path, max_entries, cancellation, &scan);
        cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, scan.status, strlen(scan.status));
        cdx_json_raw(output, ",\"action\":\"xshell_scan\",\"message\":"); cdx_json_quote(output, scan.message, strlen(scan.message));
        cdx_json_raw(output, ",\"sessions\":[");
        for (size_t i = 0; i < scan.count; ++i) {
            if (i) cdx_json_raw(output, ",");
            session_json(output, &scan.sessions[i]);
        }
        cdx_json_raw(output, "],\"count\":"); cdx_json_uint(output, scan.count);
        cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, scan.truncated ? "true" : "false");
        cdx_json_raw(output, ",\"credential_source\":\"xshell_session\",\"password_material\":\"not_returned\",\"remote_outcome\":\"not_run\",\"cleanup_complete\":");
        cdx_json_raw(output, scan.cleanup_complete ? "true}" : "false}");
        cdx_xshell_scan_result_free(&scan);
        return;
    }
    if (!cdx_xshell_load_credentials(session_path, cancellation, &credentials, &error_message)) {
        const char *status = error_message && strstr(error_message, "not found") ? "not_found" : "credential_error";
        const char *message = error_message ? error_message : "Xshell session credentials are unavailable";
        cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
        cdx_json_raw(output, ",\"action\":\"xshell_connect\",\"message\":"); cdx_json_quote(output, message, strlen(message));
        cdx_json_raw(output, ",\"credential_source\":\"xshell_session\",\"password_material\":\"not_returned\",\"remote_outcome\":\"not_run\",\"cleanup_complete\":true}");
        return;
    }
    request.action = "execute";
    request.route = "direct";
    request.backend = "native";
    request.proxy = "auto";
    request.target.host = credentials.session.host;
    request.target.port = credentials.session.port;
    request.target.user = credentials.session.user;
    request.target.credential = "";
    request.target.private_key_path = credentials.session.private_key_path;
    request.target.host_key_sha256 = host_key;
    request.target.agent = 0;
    request.target.agent_key_sha256 = "";
    request.target.password = credentials.password;
    request.script = "printf 'CDX_XSHELL_LOGIN_OK\\n'\\n";
    request.timeout_ms = timeout_ms;
    request.output_limit_bytes = 65536u;
    request.cancellation = cancellation;
    request.known_hosts_path = *known_hosts ? known_hosts : NULL;
    cdx_ssh_execute(&request, &ssh);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, ssh.status ? ssh.status : "unknown", strlen(ssh.status ? ssh.status : "unknown"));
    cdx_json_raw(output, ",\"action\":\"xshell_connect\",\"message\":");
    cdx_json_quote(output, ssh.message ? ssh.message : "Xshell session login finished without a message", strlen(ssh.message ? ssh.message : "Xshell session login finished without a message"));
    cdx_json_raw(output, ",\"session_path\":"); cdx_json_quote(output, session_path, strlen(session_path));
    cdx_json_raw(output, ",\"credential_source\":\"xshell_session\",\"password_material\":");
    cdx_json_quote(output, credentials.password_available ? "used_in_process" : "not_used", credentials.password_available ? strlen("used_in_process") : strlen("not_used"));
    cdx_json_raw(output, ",\"target_authenticated\":"); cdx_json_raw(output, ssh.target_authenticated ? "true" : "false");
    cdx_json_raw(output, ",\"target_ssh_verified\":"); cdx_json_raw(output, ssh.target_host_key_verified ? "true" : "false");
    cdx_json_raw(output, ",\"exit_code\":");
    if (ssh.exit_code_known) cdx_json_uint(output, (unsigned int)ssh.exit_code); else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"remote_outcome\":"); cdx_json_quote(output, remote_outcome(&ssh), strlen(remote_outcome(&ssh)));
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, ssh.cleanup_complete ? "true}" : "false}");
    cdx_xshell_credentials_free(&credentials);
    cdx_ssh_result_free(&ssh);
}