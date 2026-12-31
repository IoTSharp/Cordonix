#include "cdx/operations.h"
#include "cdx/ssh.h"
#include "cdx/xshell.h"
#include "cdx/document.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

int cdx_decode_to_utf8(const unsigned char *, size_t, cdx_encoding, char **, size_t *);

static const char *text_field(const cdx_json *json, int object, const char *key, const char *fallback, int *valid) {
    int node = cdx_json_get(json, object, key);
    if (node < 0) return fallback;
    if (json->nodes[node].type != CDX_JSON_STRING) { *valid = 0; return fallback; }
    return json->nodes[node].string;
}

static int boolean_field(const cdx_json *json, int object, const char *key, int *valid) {
    int node = cdx_json_get(json, object, key);
    if (node < 0) return 0;
    if (json->nodes[node].type != CDX_JSON_BOOL) { *valid = 0; return 0; }
    return json->nodes[node].boolean;
}

static unsigned int number_field(const cdx_json *json, int object, const char *key, unsigned int fallback, unsigned int maximum, int *valid) {
    int node = cdx_json_get(json, object, key);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || value < 1 || value > maximum || floor(value) != value) { *valid = 0; return fallback; }
    return (unsigned int)value;
}

static void endpoint(const cdx_json *json, int arguments, const char *key, cdx_ssh_endpoint *value, int required, int *valid) {
    int object = cdx_json_get(json, arguments, key);
    if ((object < 0 && required) || (object >= 0 && json->nodes[object].type != CDX_JSON_OBJECT)) *valid = 0;
    value->host = text_field(json, object, "host", "", valid);
    value->port = number_field(json, object, "port", 22u, 65535u, valid);
    value->user = text_field(json, object, "user", "", valid);
    value->credential = text_field(json, object, "credential", "", valid);
    value->private_key_path = text_field(json, object, "private_key_path", "", valid);
    value->host_key_sha256 = text_field(json, object, "host_key_sha256", "", valid);
    value->agent = boolean_field(json, object, "agent", valid);
    value->agent_key_sha256 = text_field(json, object, "agent_key_sha256", "", valid);
    if (*value->agent_key_sha256 && !value->agent) *valid = 0;
    if (cdx_json_get(json, object, "password") >= 0) *valid = 0;
}

static void encoded_output(cdx_json_output *output, const unsigned char *bytes, size_t size, cdx_encoding encoding, int *valid) {
    char *text = NULL;
    size_t length = 0;
    if (!size) { cdx_json_raw(output, "\"\""); return; }
    if (cdx_decode_to_utf8(bytes, size, encoding, &text, &length)) cdx_json_quote(output, text, length);
    else { cdx_json_raw(output, "null"); *valid = 0; }
    free(text);
}

static void raw_base64(cdx_json_output *output, const unsigned char *bytes, size_t size) {
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    cdx_json_raw(output, "\"");
    for (size_t i = 0; i < size; i += 3u) {
        unsigned int value = (unsigned int)bytes[i] << 16;
        char block[4];
        if (i + 1u < size) value |= (unsigned int)bytes[i+1u] << 8;
        if (i + 2u < size) value |= bytes[i+2u];
        block[0] = digits[value >> 18]; block[1] = digits[(value >> 12) & 63u];
        block[2] = i + 1u < size ? digits[(value >> 6) & 63u] : '=';
        block[3] = i + 2u < size ? digits[value & 63u] : '=';
        cdx_json_rawn(output, block, 4u);
    }
    cdx_json_raw(output, "\"");
}

static void comparison_fields(cdx_json_output *output, const cdx_ssh_result *result) {
    cdx_json_raw(output, ",\"matches\":");
    cdx_json_raw(output, result->comparison_complete ? (result->matches ? "true" : "false") : "null");
    cdx_json_raw(output, ",\"files_verified\":"); cdx_json_uint(output, result->files_verified);
    cdx_json_raw(output, ",\"directories_verified\":"); cdx_json_uint(output, result->directories_verified);
    cdx_json_raw(output, ",\"verified_bytes\":"); cdx_json_uint(output, result->verified_bytes);
    cdx_json_raw(output, ",\"difference\":");
    if (result->difference) cdx_json_quote(output, result->difference, strlen(result->difference));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"difference_path\":");
    if (*result->difference_path) cdx_json_quote(output, result->difference_path, strlen(result->difference_path));
    else cdx_json_raw(output, "null");
}

static void key_type(cdx_json_output *output, const char *type) {
    if (type) cdx_json_quote(output, type, strlen(type));
    else cdx_json_raw(output, "null");
}

static const char *const connection_keys[] = {
    "target", "bastion", "backend", "route", "proxy", "known_hosts_path", "interaction", NULL
};

static int permitted_fields(const cdx_json *json, int object, const char *const *fields) {
    if (object < 0) return 1;
    if (json->nodes[object].type != CDX_JSON_OBJECT) return 0;
    for (int i = json->nodes[object].first; i >= 0; i = json->nodes[i].next) {
        size_t k = 0;
        for (; fields[k]; ++k) if (!strcmp(fields[k], json->nodes[i].key)) break;
        if (!fields[k]) return 0;
    }
    return 1;
}

/* Profiles supply a complete connection. Keep operation, script and write consent in the request. */
static int load_profile(const char *name, const char *path, cdx_json *profiles) {
    static const char *const peer[] = {"host","port","user","credential","private_key_path","host_key_sha256","agent","agent_key_sha256",NULL};
    static const char *const prompts[] = {"ready_prompt","selection","selection_prefix","password_prompt",
        "shell_prompt","su_credential","su_password_prompt","root_prompt","asset_index",NULL};
    cdx_document doc = {0};
    cdx_path_char *file;
    int entry = -1;
    if (!*name || strlen(name) > 80u || name[strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")] ||
        (path && (strlen(path) > 4096u || strpbrk(path, "\r\n|<>$*?()~") || strchr(path, 96) || !cdx_openssh_file(path)))) return -1;
    file = path ? cdx_ssh_path(path) : cdx_ssh_profiles_path();
    if (file && cdx_document_open(&doc, file, CDX_ENCODING_AUTO) == CDX_STATUS_OK &&
        (doc.encoding == CDX_ENCODING_UTF8 || doc.encoding == CDX_ENCODING_UTF8_BOM) && doc.text_length <= 262144u &&
        cdx_json_parse(profiles, doc.text_utf8, doc.text_length)) {
        int node = cdx_json_get(profiles, 0, name);
        if (node >= 0 && permitted_fields(profiles, node, connection_keys) &&
            permitted_fields(profiles, cdx_json_get(profiles, node, "target"), peer) &&
            permitted_fields(profiles, cdx_json_get(profiles, node, "bastion"), peer) &&
            permitted_fields(profiles, cdx_json_get(profiles, node, "interaction"), prompts)) entry = node;
    }
    free(file);
    cdx_document_free(&doc);
    return entry;
}

static void tunnel_error(cdx_json_output *out, const char *status, const char *message) {
    cdx_json_raw(out, "{\"status\":"); key_type(out, status);
    cdx_json_raw(out, ",\"message\":"); key_type(out, message);
    cdx_json_raw(out, ",\"remote_outcome\":\"not_run\",\"cleanup_complete\":true}");
}

#ifdef _WIN32
static void tunnel_fields(cdx_json_output *out, const cdx_ssh_tunnel_info *info) {
    cdx_json_raw(out, "\"tunnel_id\":"); key_type(out, info->id);
    cdx_json_raw(out, ",\"local_host\":\"127.0.0.1\",\"local_port\":"); cdx_json_uint(out, info->local_port);
    cdx_json_raw(out, ",\"remote_host\":"); key_type(out, info->remote_host);
    cdx_json_raw(out, ",\"remote_port\":"); cdx_json_uint(out, info->remote_port);
    cdx_json_raw(out, ",\"active\":"); cdx_json_raw(out, info->active ? "true" : "false");
    cdx_json_raw(out, ",\"forwarding\":"); cdx_json_raw(out, info->forwarding ? "true" : "false");
    cdx_json_raw(out, ",\"active_connections\":");
    if (info->count_known) cdx_json_uint(out, info->active_connections); else cdx_json_raw(out, "null");
    cdx_json_raw(out, ",\"connections\":");
    if (info->openssh) cdx_json_raw(out, "null"); else cdx_json_uint(out, info->connections);
    cdx_json_raw(out, ",\"failures\":");
    if (info->openssh) cdx_json_raw(out, "null"); else cdx_json_uint(out, info->failures);
    cdx_json_raw(out, ",\"remaining_ms\":"); cdx_json_uint(out, info->remaining_ms);
}

static void manage_tunnel(cdx_ssh_session *session, const cdx_json *json, int args, const char *action, cdx_json_output *out) {
    static const char *const fields[] = {"action", "tunnel_id", NULL};
    int list = !strcmp(action, "tunnel_list"), close = !strcmp(action, "tunnel_close");
    int check = !strcmp(action, "tunnel_check"), valid = 1;
    const char *id = text_field(json, args, "tunnel_id", NULL, &valid);
    size_t count = 0;
    if (!valid || !permitted_fields(json, args, fields) || (!list && !close && !check && strcmp(action, "tunnel_get")) ||
        (list ? id != NULL : (!id || strlen(id) != 32u || strspn(id, "0123456789abcdef") != 32u))) {
        tunnel_error(out, "validation_error", "List takes no ID. Get, check and close require a session tunnel_id");
        return;
    }
    if (list) cdx_json_raw(out, "{\"status\":\"completed\",\"tunnels\":[");
    for (size_t i = 0; i < CDX_SSH_MAX_TUNNELS; ++i) {
        cdx_ssh_tunnel_info info;
        if (!session->slots[i]) continue;
        cdx_ssh_tunnel_inspect(session->slots[i], &info);
        if (list) {
            if (count++) cdx_json_raw(out, ",");
            cdx_json_raw(out, "{\"backend\":"); key_type(out, info.openssh ? "openssh" : "native");
            cdx_json_raw(out, ","); tunnel_fields(out, &info); cdx_json_raw(out, "}");
        } else if (!strcmp(info.id, id)) {
            int clean = 1;
            if (close) {
                clean = cdx_ssh_tunnel_close(&session->slots[i]);
                info.active = info.forwarding = 0;
                info.active_connections = 0;
                info.remaining_ms = 0;
            }
            cdx_json_raw(out, "{\"status\":");
            key_type(out, !clean ? "cleanup_error" : check && !info.active ? "inactive" : "completed");
            cdx_json_raw(out, ",\"backend\":"); key_type(out, info.openssh ? "openssh" : "native");
            if (close) cdx_json_raw(out, clean ? ",\"cleanup_complete\":true" : ",\"cleanup_complete\":false");
            cdx_json_raw(out, ","); tunnel_fields(out, &info); cdx_json_raw(out, "}");
            return;
        }
    }
    if (list) cdx_json_raw(out, "]}");
    else tunnel_error(out, "not_found", "No such tunnel in this MCP session");
}

static cdx_ssh_tunnel **available_slot(cdx_ssh_session *session) {
    for (size_t i = 0; i < CDX_SSH_MAX_TUNNELS; ++i) {
        cdx_ssh_tunnel_info info;
        if (session->slots[i]) {
            cdx_ssh_tunnel_inspect(session->slots[i], &info);
            if (info.active || !cdx_ssh_tunnel_close(&session->slots[i])) continue;
        }
        return &session->slots[i];
    }
    return NULL;
}
#endif

static void ssh_call(const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output,
                     int sftp, cdx_ssh_session *session) {
#ifdef _WIN32
    cdx_ssh_tunnel **slot = NULL;
    cdx_ssh_forward forward = {0};
#else
    (void)session;
#endif
    cdx_ssh_request request;
    cdx_ssh_result result;
    cdx_sftp_options transfer;
    unsigned char *payload = NULL;
    cdx_json_output streams;
    const char *encoding, *selected, *reason, *profile, *profiles_path;
    cdx_json profiles = {0};
    const cdx_json *source = json;
    int connection = arguments;
    cdx_encoding decoder = CDX_ENCODING_UTF8;
    int valid = 1, decoded = 1, object, node, openssh;
    memset(&request, 0, sizeof(request)); memset(&result, 0, sizeof(result));
    memset(&transfer, 0, sizeof(transfer));
    request.action = sftp ? "sftp" : text_field(json, arguments, "action", "probe", &valid);
    if (!sftp && (!strcmp(request.action, "xshell_scan") || !strcmp(request.action, "xshell_connect"))) {
        cdx_xshell_call(json, arguments, cancellation, output);
        return;
    }
    if (!strncmp(request.action, "tunnel_", 7)) {
#ifdef _WIN32
        static const char *const create_fields[] = {"action", "target", "bastion", "backend", "proxy", "route", "known_hosts_path",
            "profile", "profiles_path", "remote_host", "remote_port", "local_port", "ttl_ms", "timeout_ms", NULL};
        if (!session) { tunnel_error(output, "not_supported", "Tunnels require a persistent MCP connection"); return; }
        if (strcmp(request.action, "tunnel_create")) {
            manage_tunnel(session, json, arguments, request.action, output);
            return;
        }
        forward.local_port = number_field(json, arguments, "local_port", 0, 65535u, &valid);
        forward.remote_host = text_field(json, arguments, "remote_host", "", &valid);
        forward.remote_port = number_field(json, arguments, "remote_port", 0, 65535u, &valid);
        forward.ttl_ms = number_field(json, arguments, "ttl_ms", 300000u, 1800000u, &valid);
        if (!valid || !permitted_fields(json, arguments, create_fields) || !*forward.remote_host ||
            !forward.remote_port || forward.ttl_ms < 1000u) {
            tunnel_error(output, "validation_error", "Use remote_host, remote_port and optional local_port and ttl_ms");
            return;
        }
        slot = available_slot(session);
        if (!slot) { tunnel_error(output, "resource_limit", "Close a tunnel before creating another"); return; }
        request.forward = &forward;
#else
        tunnel_error(output, "not_supported", "SSH tunnels currently require Windows and MCP");
        return;
#endif
    } else if (cdx_json_get(json, arguments, "tunnel_id") >= 0 || cdx_json_get(json, arguments, "remote_host") >= 0 ||
               cdx_json_get(json, arguments, "remote_port") >= 0 || cdx_json_get(json, arguments, "local_port") >= 0 ||
               cdx_json_get(json, arguments, "ttl_ms") >= 0) valid = 0;
    profile = text_field(json, arguments, "profile", NULL, &valid);
    profiles_path = text_field(json, arguments, "profiles_path", NULL, &valid);
    if (profile) {
        for (size_t i = 0; connection_keys[i]; ++i)
            if (cdx_json_get(json, arguments, connection_keys[i]) >= 0) valid = 0;
        source = &profiles;
        connection = valid ? load_profile(profile, profiles_path, &profiles) : -1;
        if (connection < 0) valid = 0;
    } else if (profiles_path) valid = 0;
    request.backend = text_field(source, connection, "backend", "auto", &valid);
    request.known_hosts_path = text_field(source, connection, "known_hosts_path", NULL, &valid);
    request.route = text_field(source, connection, "route", "direct", &valid);
    request.script = text_field(json, arguments, "script", "", &valid);
    request.public_key_path = text_field(json, arguments, "public_key_path", "", &valid);
    if (*request.public_key_path && (strlen(request.public_key_path) > 32760u ||
        strpbrk(request.public_key_path, "\r\n|<>$%*?()~") || !cdx_openssh_file(request.public_key_path) ||
        strcmp(request.action, "bootstrap_key"))) valid = 0;
    if ((!strcmp(request.action, "diagnose") || !strcmp(request.action, "bootstrap_key")) &&
        cdx_json_get(json, arguments, "script") >= 0) valid = 0;
    request.timeout_ms = number_field(json, arguments, "timeout_ms", 30000u, 300000u, &valid);
    request.output_limit_bytes = number_field(json, arguments, "output_limit_bytes", 65536u,
        sftp ? CDX_SSH_INLINE_MAX_OUTPUT : CDX_SSH_MAX_OUTPUT, &valid);
    request.cancellation = cancellation;
    request.proxy = text_field(source, connection, "proxy", "auto", &valid);
    endpoint(source, connection, "target", &request.target, 1, &valid);
    endpoint(source, connection, "bastion", &request.bastion, strcmp(request.route, "direct") != 0, &valid);
    selected = cdx_ssh_select_backend(&request, &reason);
    openssh = !strcmp(selected, "openssh");
    if (cdx_json_get(json, arguments, "reuse_ms") >= 0) {
        request.reuse_ms = number_field(json, arguments, "reuse_ms", 0, 300000u, &valid);
        request.session = session;
        if (!session || request.reuse_ms < 1000u || strcmp(selected, "native") ||
            (!sftp && strcmp(request.action, "execute")) || !strcmp(request.route, "interactive")) valid = 0;
    }
    if (openssh) {
        object = cdx_json_get(source, connection, "target");
        /* Leave omitted fields to OpenSSH, including a Host alias's nonstandard port. */
        if (cdx_json_get(source, object, "port") < 0) request.target.port = 0;
        if (cdx_json_get(source, connection, "bastion") >= 0 || cdx_json_get(source, connection, "interaction") >= 0 ||
            cdx_json_get(source, object, "credential") >= 0 || cdx_json_get(source, object, "host_key_sha256") >= 0 ||
            (cdx_json_get(source, object, "user") >= 0 && !*request.target.user) ||
            (cdx_json_get(source, object, "private_key_path") >= 0 && !*request.target.private_key_path)) valid = 0;
    }
    request.require_root = boolean_field(json, arguments, "require_root", &valid);
    object = cdx_json_get(source, connection, "interaction");
    if (object >= 0 && source->nodes[object].type != CDX_JSON_OBJECT) valid = 0;
    request.interaction.ready_prompt = text_field(source, object, "ready_prompt", "", &valid);
    request.interaction.selection = text_field(source, object, "selection", "", &valid);
    request.interaction.selection_prefix = text_field(source, object, "selection_prefix", "", &valid);
    request.interaction.password_prompt = text_field(source, object, "password_prompt", "Password:", &valid);
    request.interaction.shell_prompt = text_field(source, object, "shell_prompt", "", &valid);
    request.interaction.su_credential = text_field(source, object, "su_credential", "", &valid);
    request.interaction.su_password_prompt = text_field(source, object, "su_password_prompt", "Password:", &valid);
    request.interaction.root_prompt = text_field(source, object, "root_prompt", "", &valid);
    request.interaction.asset_index = text_field(source, object, "asset_index", "", &valid);
    if (!strcmp(request.route, "gateshell")) {
        /* The default user-owned profile binds the vault to a single audited route. */
        static const char *const gate_fields[] = {"asset_index","su_credential",NULL};
        if (!profile || profiles_path || openssh || sftp || strcmp(request.action, "execute") ||
            !permitted_fields(source, object, gate_fields) || !request.require_root ||
            strcmp(request.proxy, "direct")) valid = 0;
    } else if (*request.interaction.asset_index) valid = 0;
    encoding = text_field(json, arguments, "output_encoding", "utf-8", &valid);
    if (!strcmp(encoding, "cp936") || !strcmp(encoding, "gbk")) decoder = CDX_ENCODING_CP936;
    else if (strcmp(encoding, "utf-8")) valid = 0;
    if (cdx_json_get(json, arguments, "password") >= 0) valid = 0;
    if (sftp) {
        request.sftp = &transfer;
        transfer.operation = text_field(json, arguments, "action", "stat", &valid);
        transfer.path = text_field(json, arguments, "path", "", &valid);
        transfer.allow_write = boolean_field(json, arguments, "allow_write", &valid);
        if (request.require_root || !*transfer.path) valid = 0;
        if (!strcmp(transfer.operation, "upload") || !strcmp(transfer.operation, "download") ||
            !strcmp(transfer.operation, "compare")) {
            transfer.local_path = text_field(json, arguments, "local_path", "", &valid);
            transfer.recursive = boolean_field(json, arguments, "recursive", &valid);
            if (!*transfer.local_path || (!transfer.allow_write && strcmp(transfer.operation, "compare")) ||
                cdx_json_get(json, arguments, "data_hex") >= 0 || cdx_json_get(json, arguments, "offset") >= 0 ||
                cdx_json_get(json, arguments, "read_bytes") >= 0) valid = 0;
        } else if (cdx_json_get(json, arguments, "local_path") >= 0 || cdx_json_get(json, arguments, "recursive") >= 0) valid = 0;
    }
    if (sftp && !transfer.local_path) {
        const char *hex = text_field(json, arguments, "data_hex", "", &valid);
        size_t length = strlen(hex);
        {
            unsigned int inline_limit = request.output_limit_bytes > CDX_SSH_INLINE_MAX_OUTPUT ?
                CDX_SSH_INLINE_MAX_OUTPUT : (unsigned int)request.output_limit_bytes;
            transfer.read_bytes = number_field(json, arguments, "read_bytes", inline_limit, inline_limit, &valid);
        }
        node = cdx_json_get(json, arguments, "offset");
        if (node >= 0) {
            double value = json->nodes[node].number;
            if (json->nodes[node].type != CDX_JSON_NUMBER || value < 0 || value > 9007199254740991.0 || floor(value) != value) valid = 0;
            else transfer.offset = (uint64_t)value;
        }
        if (length > 2u * CDX_SSH_MAX_SCRIPT || length % 2u) valid = 0;
        if (valid && length) {
            payload = (unsigned char *)malloc(length / 2u);
            if (!payload) valid = 0;
            for (size_t i = 0; valid && i < length; i += 2u) {
                unsigned int value = 0;
                for (size_t digit = 0; digit < 2u; ++digit) {
                    char ch = hex[i + digit];
                    if (ch >= '0' && ch <= '9') value = value * 16u + (unsigned int)(ch - '0');
                    else if (ch >= 'a' && ch <= 'f') value = value * 16u + (unsigned int)(ch - 'a' + 10);
                    else if (ch >= 'A' && ch <= 'F') value = value * 16u + (unsigned int)(ch - 'A' + 10);
                    else valid = 0;
                }
                payload[i / 2u] = (unsigned char)value;
            }
        }
        transfer.data = payload; transfer.data_size = length / 2u;
    }
    if (valid) cdx_ssh_execute(&request, &result);
    else {
        result.status = "validation_error"; result.stage = "validation";
        result.message = profile && connection < 0 ?
            "Use one valid named profile from a trusted UTF-8 profile file, without connection overrides" :
            !strcmp(request.route, "gateshell") ?
            "GateShell requires a default named profile, direct proxy policy, execute and require_root=true" :
            cdx_json_get(json, arguments, "reuse_ms") >= 0 ?
            "Check SSH fields. reuse_ms requires Windows MCP native execute or SFTP, direct or jump, 1000 to 300000 ms" :
            transfer.local_path ?
            "Use path and local_path without data_hex, offset or read_bytes. Upload and download require allow_write=true." :
            sftp ? "Invalid SFTP fields. Only upload, download and compare accept local_path and recursive." :
            openssh ? "Use an OpenSSH host, optional user, port and identity file. Omit native pins, credentials, passwords and bastion fields." :
            !strcmp(request.action, "bootstrap_key") ? "bootstrap_key requires a native direct target, a credential alias, a private key path and public_key_path" :
            !strcmp(request.action, "diagnose") ? "diagnose performs one bounded native connection check and does not accept a user script" :
            "Use typed SSH fields and credential aliases; plaintext passwords are not accepted";
        result.cleanup_complete = 1;
    }
    cdx_json_output_init(&streams);
    cdx_json_raw(&streams, ",\"stdout\":"); encoded_output(&streams, result.stdout_data, sftp ? 0 : result.stdout_size, decoder, &decoded);
    cdx_json_raw(&streams, ",\"stderr\":"); encoded_output(&streams, result.stderr_data, result.stderr_size, decoder, &decoded);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, decoded ? result.status : "encoding_error", strlen(decoded ? result.status : "encoding_error"));
#ifdef _WIN32
    if (slot && result.tunnel) {
        cdx_ssh_tunnel_info info;
        *slot = result.tunnel;
        cdx_ssh_tunnel_inspect(*slot, &info);
        cdx_json_raw(output, ","); tunnel_fields(output, &info);
    }
#endif
    cdx_json_raw(output, ",\"transport_status\":"); cdx_json_quote(output, result.status, strlen(result.status));
    cdx_json_raw(output, ",\"stage\":"); cdx_json_quote(output, result.stage, strlen(result.stage));
    if (!strcmp(request.route, "gateshell")) {
        cdx_json_raw(output, ",\"asset_selected\":"); cdx_json_raw(output, result.asset_selected ? "true" : "false");
        cdx_json_raw(output, ",\"root_verified\":"); cdx_json_raw(output, result.root_verified ? "true" : "false");
    }
    cdx_json_raw(output, ",\"message\":"); cdx_json_quote(output, result.message, strlen(result.message));
    cdx_json_raw(output, ",\"route\":"); cdx_json_quote(output, request.route, strlen(request.route));
    cdx_json_raw(output, ",\"backend\":"); key_type(output, selected);
    cdx_json_raw(output, ",\"backend_requested\":"); key_type(output, request.backend);
    cdx_json_raw(output, ",\"backend_reason\":"); key_type(output, reason);
    cdx_json_raw(output, ",\"error_kind\":"); key_type(output, result.error_kind);
    cdx_json_raw(output, ",\"handshake_ms\":"); cdx_json_uint(output, result.handshake_ms);
    cdx_json_raw(output, ",\"handshake_calls\":"); cdx_json_uint(output, result.handshake_calls);
    cdx_json_raw(output, ",\"connection_reused\":"); cdx_json_raw(output, result.connection_reused ? "true" : "false");
    cdx_json_raw(output, ",\"connection_retained\":"); cdx_json_raw(output, result.connection_retained ? "true" : "false");
    if (!strcmp(request.action, "bootstrap_key")) {
        cdx_json_raw(output, ",\"key_installed\":"); cdx_json_raw(output, result.key_installed ? "true" : "false");
        cdx_json_raw(output, ",\"key_auth_verified\":"); cdx_json_raw(output, result.key_auth_verified ? "true" : "false");
    }
    cdx_json_raw(output, ",\"kex_method\":"); key_type(output, *result.kex_method ? result.kex_method : NULL);
    cdx_json_raw(output, ",\"host_key_method\":"); key_type(output, *result.host_key_method ? result.host_key_method : NULL);
    cdx_json_raw(output, ",\"libssh2_error\":");
    if (result.libssh2_error) {
        cdx_json_raw(output, "-"); cdx_json_uint(output, (unsigned int)-result.libssh2_error);
    } else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"libssh2_message\":");
    if (*result.libssh2_message) cdx_json_quote(output, result.libssh2_message, strlen(result.libssh2_message));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"libssh2_negotiation\":");
    if (*result.libssh2_negotiation) cdx_json_quote(output, result.libssh2_negotiation, strlen(result.libssh2_negotiation));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"libssh2_exchange_hash\":");
    if (*result.libssh2_exchange_hash) cdx_json_quote(output, result.libssh2_exchange_hash, strlen(result.libssh2_exchange_hash));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"cng_api\":");
    if (*result.cng_api) cdx_json_quote(output, result.cng_api, strlen(result.cng_api));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"cng_status\":");
    if (*result.cng_api) {
        if (result.cng_status < 0) cdx_json_raw(output, "-");
        cdx_json_uint(output, (uint32_t)(result.cng_status < 0 ? -(int64_t)result.cng_status : result.cng_status));
    } else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"host_key_type\":"); key_type(output, result.host_key_type);
    cdx_json_raw(output, ",\"bastion_host_key_type\":"); key_type(output, result.bastion_host_key_type);
    cdx_json_raw(output, ",\"target_authenticated\":");
    cdx_json_raw(output, result.dispatch_uncertain ? "null" : result.target_authenticated ? "true" : "false");
    cdx_json_raw(output, ",\"bastion_authenticated\":"); cdx_json_raw(output, result.bastion_authenticated ? "true" : "false");
    if (openssh) {
        cdx_json_raw(output, ",\"client_exit_code\":");
        if (result.client_exit_known) cdx_json_uint(output, result.client_exit_code);
        else cdx_json_raw(output, "null");
    }
    cdx_json_raw(output, ",\"host_key_sha256\":"); cdx_json_quote(output, result.host_key_sha256, strlen(result.host_key_sha256));
    cdx_json_raw(output, ",\"bastion_host_key_sha256\":"); cdx_json_quote(output, result.bastion_host_key_sha256, strlen(result.bastion_host_key_sha256));
    cdx_json_raw(output, ",\"target_ssh_verified\":");
    cdx_json_raw(output, result.dispatch_uncertain ? "null" : result.target_host_key_verified ? "true" : "false");
    cdx_json_raw(output, ",\"bastion_ssh_verified\":"); cdx_json_raw(output, result.bastion_host_key_verified ? "true" : "false");
    cdx_json_raw(output, ",\"exit_code\":");
    if (result.exit_code_known) cdx_json_uint(output, (unsigned int)result.exit_code); else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"remote_command_started\":");
    cdx_json_raw(output, result.dispatch_uncertain ? "null" : result.remote_command_started ? "true" : "false");
    cdx_json_raw(output, ",\"remote_outcome\":");
    cdx_json_raw(output, result.exit_code_known || result.remote_result_known ? "\"known\"" :
        result.remote_command_started || result.dispatch_uncertain ? "\"unknown\"" : "\"not_run\"");
    cdx_json_raw(output, ",\"combined_output\":");
    cdx_json_raw(output, !strcmp(request.route, "interactive") || !strcmp(request.route, "gateshell") ? "true" : "false");
    cdx_json_raw(output, ",\"elapsed_ms\":"); cdx_json_uint(output, result.elapsed_ms);
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, result.cleanup_complete ? "true" : "false");
    cdx_json_raw(output, ",\"session_allocations_remaining\":"); cdx_json_uint(output, result.session_allocations_remaining);
    cdx_json_raw(output, ",\"proxy\":{\"status\":");
    cdx_json_quote(output, result.proxy.status ? result.proxy.status : "not_run", strlen(result.proxy.status ? result.proxy.status : "not_run"));
    cdx_json_raw(output, ",\"selected_proxy\":"); cdx_json_quote(output, result.proxy.selected_proxy, strlen(result.proxy.selected_proxy));
    cdx_json_raw(output, ",\"direct_attempted\":"); cdx_json_raw(output, result.proxy.direct_attempted ? "true" : "false");
    cdx_json_raw(output, ",\"private_first_hop\":"); cdx_json_raw(output, result.private_first_hop ? "true" : "false");
    cdx_json_raw(output, ",\"direct_budget_ms\":"); cdx_json_uint(output, result.direct_budget_ms);
    cdx_json_raw(output, ",\"fallback_budget_ms\":"); cdx_json_uint(output, result.proxy_budget_ms);
    cdx_json_raw(output, ",\"direct_error\":"); cdx_json_uint(output, result.proxy.direct_error);
    cdx_json_raw(output, ",\"native_error\":"); cdx_json_uint(output, result.proxy.native_error);
    cdx_json_raw(output, ",\"probed_ports\":[");
    for (size_t i = 0; i < result.proxy.probe_count && i < 2u; ++i) {
        if (i) cdx_json_raw(output, ",");
        cdx_json_raw(output, "{\"port\":"); cdx_json_uint(output, result.proxy.probed_ports[i]);
        cdx_json_raw(output, ",\"open\":"); cdx_json_raw(output, result.proxy.probe_open[i] ? "true}" : "false}");
    }
    cdx_json_raw(output, "],\"tunnel_attempts\":"); cdx_json_uint(output, result.proxy.tunnel_attempts);
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, !result.proxy.status || result.proxy.cleanup_complete ? "true}" : "false}");
    if (streams.data) cdx_json_rawn(output, streams.data, streams.size);
    if (sftp) {
        static const char digits[] = "0123456789abcdef";
        cdx_json_raw(output, ",\"data_hex\":\"");
        for (size_t i = 0; i < result.stdout_size; ++i) {
            char pair[2] = {digits[result.stdout_data[i] >> 4], digits[result.stdout_data[i] & 15u]};
            cdx_json_rawn(output, pair, 2u);
        }
        cdx_json_raw(output, "\",\"file_size\":");
        if (result.file_attribute_flags & 1u) cdx_json_uint(output, result.file_size); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"file_permissions\":");
        if (result.file_attribute_flags & 4u) cdx_json_uint(output, result.file_permissions); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"sftp_error\":"); cdx_json_uint(output, result.sftp_error);
        cdx_json_raw(output, ",\"transferred_bytes\":"); cdx_json_uint(output, result.transferred_bytes);
        if (transfer.local_path) comparison_fields(output, &result);
    }
    if (!decoded) {
        cdx_json_raw(output, ",\"stdout_base64\":"); raw_base64(output, result.stdout_data, result.stdout_size);
        cdx_json_raw(output, ",\"stderr_base64\":"); raw_base64(output, result.stderr_data, result.stderr_size);
    }
    cdx_json_raw(output, "}"); cdx_json_output_free(&streams); cdx_ssh_result_free(&result);
    cdx_json_free(&profiles);
    if (payload) { memset(payload, 0, transfer.data_size); free(payload); }
}

void cdx_ssh_session_call(cdx_ssh_session *session, const cdx_json *json, int arguments,
                          cdx_cancel_handle cancellation, cdx_json_output *output) {
    ssh_call(json, arguments, cancellation, output, 0, session);
}

void cdx_ssh_call(const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    ssh_call(json, arguments, cancellation, output, 0, NULL);
}
void cdx_sftp_session_call(cdx_ssh_session *session, const cdx_json *json, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output) {
    ssh_call(json, arguments, cancellation, output, 1, session);
}
void cdx_sftp_call(const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    ssh_call(json, arguments, cancellation, output, 1, NULL);
}

void cdx_emit_sftp_tool_schema(cdx_json_output *output) {
    cdx_json_raw(output,
        "{\"name\":\"sftp\",\"title\":\"SFTP 文件通信\""
        ",\"description\":\"SFTP inline bytes, streamed files and recursive trees. Windows native and OpenSSH stream up to 1 GiB per file or tree. Writes require allow_write and new destinations. Check matches and remote_outcome before retrying.\""
        ",\"inputSchema\":{\"type\":\"object\",\"required\":[\"path\"],\"properties\":{\"proxy\":{\"type\":\"string\",\"default\":\"auto\""
        ",\"description\":\"Native auto tries local proxies after TCP failure. OpenSSH auto trusts client config. direct disables proxying.\"}"
        ",\"reuse_ms\":{\"type\":\"integer\",\"minimum\":1000,\"maximum\":300000,\"description\":\"Opt in per call to reuse a verified Windows native direct or jump connection in this MCP session. Idle timeout in ms.\"}"
        ",\"action\":{\"type\":\"string\",\"enum\":[\"stat\",\"read\",\"write\",\"upload\",\"download\",\"compare\"],\"default\":\"stat\""
        ",\"description\":\"stat reads attributes, read returns data_hex, write creates from hex. Other actions use whole paths.\"}"
        ",\"route\":{\"type\":\"string\",\"enum\":[\"direct\",\"jump\"],\"default\":\"direct\""
        ",\"description\":\"direct target or jump through authenticated bastion.\"},\"target\":{\"$ref\":\"#/$defs/endpoint\""
        ",\"description\":\"Supply a target or named profile. Native requires a pin or known_hosts.\"},\"bastion\":{\"$ref\":\"#/$defs/endpoint\""
        ",\"description\":\"Required for jump; independently pinned and authenticated.\"},\"path\":{\"type\":\"string\",\"minLength\":1"
        ",\"maxLength\":4096,\"description\":\"Exact remote file or directory path. Relative paths use server context.\"}"
        ",\"local_path\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Absolute local path for upload, download or compare only.\""
        ",\"maxLength\":32760},\"recursive\":{\"type\":\"boolean\",\"default\":false"
        ",\"description\":\"Required true for directories on upload, download or compare.\"},\"data_hex\":{\"type\":\"string\",\"maxLength\":131072"
        ",\"description\":\"Write bytes as even-length hex; empty creates an empty file.\"},\"allow_write\":{\"type\":\"boolean\",\"default\":false"
        ",\"description\":\"Required true for write, upload or download. No overwrite or merge.\"},\"offset\":{\"type\":\"integer\",\"minimum\":0"
        ",\"maximum\":9007199254740991,\"description\":\"Zero-based remote byte offset; default 0.\",\"default\":0},\"read_bytes\":{\"type\":\"integer\""
        ",\"minimum\":1,\"maximum\":262144,\"description\":\"Inline read byte cap; default is the smaller of output_limit_bytes and 262144.\"}"
        ",\"timeout_ms\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":300000,\"description\":\"Whole SFTP deadline in milliseconds; default 30000.\""
        ",\"default\":30000},\"output_limit_bytes\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":262144"
        ",\"description\":\"Inline reads only. Separate limits for file transfers.\",\"default\":65536},\"profile\":{\"type\":\"string\",\"maxLength\":80"
        ",\"pattern\":\"^[A-Za-z0-9_.-]+$\""
        ",\"description\":\"Named connection from the user's .cordonix/ssh-profiles.json. Omit all connection overrides.\"}"
        ",\"profiles_path\":{\"type\":\"string\",\"description\":\"Optional trusted absolute UTF-8 profile file. Requires profile.\"}"
        ",\"backend\":{\"type\":\"string\",\"enum\":[\"auto\",\"native\",\"openssh\"],\"default\":\"auto\""
        ",\"description\":\"Auto selects once using trust and route. OpenSSH uses strict known_hosts and trusted config.\"}"
        ",\"known_hosts_path\":{\"type\":\"string\",\"description\":\"Absolute known_hosts file. Native uses exact host and port. Do not combine with a pin.\"}}");
    cdx_json_raw(output,
        ",\"$defs\":{\"endpoint\":{\"type\":\"object\",\"required\":[\"host\"],\"properties\":{\"host\":{\"type\":\"string\""
        ",\"description\":\"IP, or trusted alias/DNS for OpenSSH.\"},\"port\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":65535"
        ",\"description\":\"Native default 22. OpenSSH inherits config.\"},\"user\":{\"type\":\"string\""
        ",\"description\":\"Required with a native key. OpenSSH inherits config.\"},\"credential\":{\"type\":\"string\""
        ",\"description\":\"Native Windows Generic alias, or GateShell DPAPI alias on its trusted profile.\"},\"private_key_path\":{\"type\":\"string\""
        ",\"description\":\"Absolute key file. Native supports unencrypted keys. Omit for OpenSSH defaults.\"}"
        ",\"agent\":{\"type\":\"boolean\",\"description\":\"Native local agent. One identity, or select exactly by agent_key_sha256.\"}"
        ",\"agent_key_sha256\":{\"type\":\"string\",\"pattern\":\"^[0-9a-fA-F]{64}$\",\"description\":\"SHA-256 of the selected agent public key blob in hex.\"}"
        ",\"host_key_sha256\":{\"type\":\"string\",\"pattern\":\"^[0-9a-fA-F]{64}$\""
        ",\"description\":\"Verified native 64-hex pin. Omit for initial probe, interactive target or OpenSSH.\"}}}}"
        ",\"allOf\":[{\"if\":{\"required\":[\"action\"],\"properties\":{\"action\":{\"enum\":[\"upload\",\"download\",\"compare\"]}}}"
        ",\"then\":{\"required\":[\"local_path\"]"
        ",\"not\":{\"anyOf\":[{\"required\":[\"data_hex\"]},{\"required\":[\"offset\"]},{\"required\":[\"read_bytes\"]}]}}"
        ",\"else\":{\"not\":{\"anyOf\":[{\"required\":[\"local_path\"]},{\"required\":[\"recursive\"]}]}}},{\"if\":{\"required\":[\"action\"]"
        ",\"properties\":{\"action\":{\"enum\":[\"upload\",\"download\",\"write\"]}}},\"then\":{\"required\":[\"allow_write\"]"
        ",\"properties\":{\"allow_write\":{\"const\":true}}}}]},\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":true"
        ",\"idempotentHint\":false}}");
}
