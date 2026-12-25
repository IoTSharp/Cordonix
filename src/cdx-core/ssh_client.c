#include "ssh_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int valid_name(const char *name, size_t maximum, int host) {
    static const char allowed[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";
    if (!name || !*name || *name == '-' || strlen(name) > maximum) return 0;
    if (host && strchr(name, ':')) return cdx_ssh_literal_ip(name);
    return name[strspn(name, allowed)] == '\0';
}

static int literal_file(const char *path) {
    return strlen(path) <= 4096u && !strpbrk(path, "\r\n\t\"'|<>$%*?()`") && cdx_openssh_file(path);
}

static const char *openssh_error(const cdx_ssh_request *request) {
    const cdx_ssh_endpoint *target = &request->target;
    if (!request->action || strcmp(request->action, "execute") || request->sftp ||
        !request->route || strcmp(request->route, "direct"))
        return "OpenSSH supports action=execute and route=direct only. Use native for host-key probes.";
    if (request->proxy && *request->proxy && strcmp(request->proxy, "auto") && strcmp(request->proxy, "direct"))
        return "OpenSSH uses trusted SSH configuration or proxy=direct, without native HTTP/SOCKS fallback";
    if (!valid_name(target->host, 253u, 1) || target->port > 65535u ||
        (target->user && *target->user && !valid_name(target->user, 255u, 0)))
        return "Supply a host name, alias or IP and a separate optional SSH user and port";
    if ((target->host_key_sha256 && *target->host_key_sha256) || (target->credential && *target->credential))
        return "OpenSSH requires strict known_hosts trust and uses OpenSSH identities, not native pins or credential aliases";
    if (!request->script || !*request->script || strlen(request->script) > CDX_SSH_MAX_SCRIPT ||
        strchr(request->script, '\r') || !request->timeout_ms || request->timeout_ms > 300000u ||
        !request->output_limit_bytes || request->output_limit_bytes > CDX_SSH_MAX_OUTPUT)
        return "OpenSSH requires a nonempty LF script up to 64 KiB and bounded timeout and output";
    if (target->private_key_path && *target->private_key_path && !literal_file(target->private_key_path))
        return "private_key_path must name an existing absolute identity file";
    if (request->known_hosts_path && !literal_file(request->known_hosts_path))
        return "known_hosts_path must name an existing absolute OpenSSH host key file";
    return NULL;
}

static void openssh_result(cdx_ssh_result *result, cdx_exec_result *client) {
    result->elapsed_ms = client->elapsed_ms;
    result->cleanup_complete = client->cleanup_complete;
    result->stdout_data = client->stdout_bytes.data;
    result->stdout_size = client->stdout_bytes.size;
    result->stderr_data = client->stderr_bytes.data;
    result->stderr_size = client->stderr_bytes.size;
    client->stdout_bytes.data = client->stderr_bytes.data = NULL;
    result->status = cdx_status_name(client->status);
    result->stage = "openssh";
    result->message = "OpenSSH did not return a confirmed remote exit status";
    if (client->status == CDX_SPAWN_ERROR || client->status == CDX_VALIDATION_ERROR) {
        result->stage = "client_start";
        result->message = "Cannot launch the system OpenSSH client";
        return;
    }
    result->dispatch_uncertain = client->pid != 0;
    if ((client->status != CDX_COMPLETED && client->status != CDX_FAILED) || !client->exit_code_known) return;
    result->client_exit_known = 1;
    result->client_exit_code = client->exit_code;
    /* ssh uses 255 for both a client error and a remote exit of 255. */
    if (client->exit_code >= 255u) {
        result->status = "openssh_error";
        result->message = "OpenSSH failed or the remote command exited 255. Check stderr and reconcile before retrying.";
        return;
    }
    result->dispatch_uncertain = 0;
    result->stage = "execute";
    result->target_host_key_verified = 1;
    result->target_authenticated = 1;
    result->remote_command_started = 1;
    result->exit_code_known = 1;
    result->exit_code = (int)client->exit_code;
    result->message = "OpenSSH returned the remote command exit status";
}

static void openssh_execute(const cdx_ssh_request *request, cdx_ssh_result *result) {
    static const char guard[] = "test \"$(id -u)\" -eq 0 || exit 77\n";
    const cdx_ssh_endpoint *target = &request->target;
    char port[sizeof("4294967295")], known_hosts[4140];
    static const char *const defaults[] = {
        "-T", "-a", "-x", "-oBatchMode=yes", "-oStrictHostKeyChecking=yes", "-oUpdateHostKeys=no",
        "-oClearAllForwardings=yes", "-oPermitLocalCommand=no", "-oControlMaster=no", "-oControlPath=none",
        "-oConnectionAttempts=1", "-oStdinNull=no", "-oForkAfterAuthentication=no", "-oSessionType=default"
    };
    const char *args[sizeof(defaults) / sizeof(defaults[0]) + 14u];
    size_t n = sizeof(defaults) / sizeof(defaults[0]), prefix = request->require_root ? sizeof(guard) - 1u : 0;
    size_t length = strlen(request->script);
    cdx_exec_request process = {0};
    cdx_exec_result client;
    unsigned char *input = malloc(prefix + length);
    if (!input) {
        result->status = "execution_error";
        result->message = "Cannot allocate bounded OpenSSH input";
        return;
    }
    memcpy(input, guard, prefix);
    memcpy(input + prefix, request->script, length);
    for (size_t i = 0; i < n; ++i) args[i] = defaults[i];
    if (request->proxy && !strcmp(request->proxy, "direct")) args[n++] = "-oProxyCommand=none";
    if (target->port) {
        (void)snprintf(port, sizeof(port), "%u", target->port);
        args[n++] = "-p"; args[n++] = port;
    }
    if (target->user && *target->user) { args[n++] = "-l"; args[n++] = target->user; }
    if (target->private_key_path && *target->private_key_path) {
        args[n++] = "-oIdentitiesOnly=yes";
        args[n++] = "-i"; args[n++] = target->private_key_path;
    }
    if (request->known_hosts_path) {
        (void)snprintf(known_hosts, sizeof(known_hosts), "-oUserKnownHostsFile=\"%s\"", request->known_hosts_path);
#ifdef _WIN32
        for (size_t i = 0; i < sizeof(known_hosts) && known_hosts[i]; ++i)
            if (known_hosts[i] == '\\') known_hosts[i] = '/';
#endif
        args[n++] = known_hosts;
        args[n++] = "-oGlobalKnownHostsFile=none";
        args[n++] = "-oKnownHostsCommand=none";
    }
    args[n++] = "--"; args[n++] = target->host; args[n++] = "bash -s";
    process.stdin_utf8 = input;
    process.stdin_size = prefix + length;
    process.timeout_ms = request->timeout_ms;
    process.output_limit_bytes = request->output_limit_bytes;
    process.cancel_event = request->cancellation;
    cdx_result_init(&client);
    cdx_openssh_run(args, n, &process, &client);
    free(input);
    openssh_result(result, &client);
    cdx_result_free(&client);
}

void cdx_ssh_execute(const cdx_ssh_request *request, cdx_ssh_result *result) {
    if (!result) return;
    memset(result, 0, sizeof(*result));
    result->status = "validation_error";
    result->stage = "validation";
    result->message = "Select backend=native or openssh";
    result->cleanup_complete = 1;
    if (!request) return;
    if (!request->backend || !strcmp(request->backend, "native")) {
        if (request->known_hosts_path) {
            result->message = "known_hosts_path is only available with backend=openssh";
            return;
        }
        cdx_ssh_native_execute(request, result);
    } else if (!strcmp(request->backend, "openssh")) {
        const char *error = openssh_error(request);
        if (error) { result->message = error; return; }
        openssh_execute(request, result);
    }
}
