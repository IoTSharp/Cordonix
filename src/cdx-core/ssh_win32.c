#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include "ssh_win32_internal.h"
#include "ssh_client.h"
#include "ssh_terminal.h"
#include "file_ops_internal.h"
#include <wincred.h>
#include <bcrypt.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define SSH_LOGIN_BYTES 32768u

static int validate(const cdx_ssh_request *request, int allow_dual_auth);
static int safe_user(const char *value);
static LIBSSH2_ALLOC_FUNC(session_allocate);
static LIBSSH2_FREE_FUNC(session_release);
static LIBSSH2_REALLOC_FUNC(session_resize);
static int connect_socket(ssh_context *context, const cdx_ssh_endpoint *endpoint);
static int handshake(ssh_context *context, LIBSSH2_SESSION **session, const cdx_ssh_endpoint *endpoint, char fingerprint[65], int tunneled);
static int authenticate(ssh_context *context, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint, ssh_secret *secret);
static int run_command(ssh_context *context);
static int run_interaction(ssh_context *context);
static int run_sftp(ssh_context *context);
static void clear_secret(ssh_secret *secret);
static int wait_for_io(ssh_context *context, LIBSSH2_SESSION *session);
static int prepare_connection(ssh_context **current);
static int retain_connection(ssh_context *context);

static int gate(const cdx_ssh_request *q) { return !strcmp(q->route, "gateshell"); }
static int menu(const cdx_ssh_request *q) { return gate(q) || !strcmp(q->route, "interactive"); }

static int use_known_hosts(const cdx_ssh_request *q, const cdx_ssh_endpoint *endpoint) {
    return !*endpoint->host_key_sha256 && (q->known_hosts_path || gate(q) || endpoint->agent ||
        (*endpoint->private_key_path && q->backend && !strcmp(q->backend, "native")));
}

static void native_execute_once(const cdx_ssh_request *request, cdx_ssh_result *result,
                                const char *script_override, int force_password, int force_key) {
    ssh_context local, *context = &local;
    WSADATA winsock;
    uint64_t started = GetTickCount64();
    int initialized = 0, socket_initialized = 0, rc;
    if (!result) return;
    memset(result, 0, sizeof(*result));
    result->status = "validation_error"; result->stage = "validation";
    result->message = "Invalid SSH request"; result->cleanup_complete = 1;
    result->proxy.socket = UINTPTR_MAX;
    if (!validate(request, force_key)) return;
    /* The libssh2 allocator stores the context address for the session lifetime. */
    if (request->forward || request->reuse_ms) {
        context = calloc(1, sizeof(*context));
        if (!context) { result->status = "execution_error"; return; }
    } else memset(context, 0, sizeof(*context));
    context->request = request; context->result = result; context->script_override = script_override;
    context->force_password = force_password;
    context->force_key = force_key;
    context->socket = INVALID_SOCKET; context->deadline = started + request->timeout_ms;
    result->status = "connection_error"; result->message = "SSH connection did not complete";
    if (stopped(context, 0)) goto done;
    if (gate(request)) {
        if (!cdx_gate_secrets(context)) goto done;
        if (!safe_user(context->target_secret.user)) {
            result->status = "credential_error"; result->error_kind = "asset_user_invalid";
            result->message = "The GateShell asset requires a valid user"; goto done;
        }
    }
    if (request->reuse_ms) {
        if (!prepare_connection(&context)) goto done;
        if (result->connection_reused) {
            initialized = socket_initialized = 1;
            goto dispatch;
        }
    }
    if (WSAStartup(MAKEWORD(2, 2), &winsock)) goto done;
    socket_initialized = 1;
    if (libssh2_init(0)) goto done;
    initialized = 1;
    if (!strcmp(request->route, "direct")) {
        if (!connect_socket(context, &request->target) ||
            !handshake(context, &context->target, &request->target, result->host_key_sha256, 0)) goto done;
    } else {
        result->stage = "bastion";
        if (!connect_socket(context, &request->bastion) ||
            !handshake(context, &context->bastion, &request->bastion, result->bastion_host_key_sha256, 0)) goto done;
        if (!strcmp(request->action, "probe") && !strcmp(request->route, "interactive")) goto probed;
        if (!authenticate(context, context->bastion, &request->bastion, &context->bastion_secret)) goto done;
        if (!strcmp(request->route, "jump")) {
            result->stage = "forward";
            do {
                if (stopped(context, 0)) goto done;
                context->forward = libssh2_channel_direct_tcpip_ex(context->bastion, request->target.host,
                    (int)request->target.port, "127.0.0.1", 0);
                rc = context->forward ? 0 : libssh2_session_last_errno(context->bastion);
            } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
            if (!context->forward || !handshake(context, &context->target, &request->target, result->host_key_sha256, 1)) goto done;
        }
    }
    if (!strcmp(request->action, "probe")) goto probed;
    if (request->forward) {
        if (!authenticate(context, context->target, &request->target, &context->target_secret)) goto done;
        clear_secret(&context->target_secret);
        clear_secret(&context->bastion_secret);
        if (!stopped(context, 0) && cdx_tunnel_start(context)) {
            result->elapsed_ms = GetTickCount64() - started;
            return;
        }
        goto done;
    }
dispatch:
    result->stdout_data = (unsigned char *)calloc(request->output_limit_bytes + 1u, 1);
    result->stderr_data = (unsigned char *)calloc(request->output_limit_bytes + 1u, 1);
    if (!result->stdout_data || !result->stderr_data) { result->status = "execution_error"; result->message = "Cannot allocate bounded SSH output"; goto done; }
    if (menu(request)) (void)run_interaction(context);
    else if (result->connection_reused || authenticate(context, context->target, &request->target, &context->target_secret)) {
        int ok = request->sftp ? run_sftp(context) : run_command(context);
        if (ok && request->reuse_ms && retain_connection(context)) {
            result->elapsed_ms = GetTickCount64() - started;
            return;
        }
    }
    goto done;
probed:
    result->status = "completed"; result->stage = "host_key"; result->message = "Observed host key; probe does not authenticate the target";
done:
    cdx_ssh_cleanup(context);
    if (context != &local) free(context);
    if (initialized) libssh2_exit();
    if (socket_initialized) WSACleanup();
    result->elapsed_ms = GetTickCount64() - started;
}

static char *build_bootstrap_script(const char *path) {
    wchar_t *wide = NULL;
    HANDLE file = INVALID_HANDLE_VALUE;
    LARGE_INTEGER size = {0};
    unsigned char *bytes = NULL;
    DWORD got = 0;
    size_t length, offset = 0;
    char *script = NULL;
    size_t capacity;
    if (!path || !*path || !cdx_openssh_file(path)) return NULL;
    wide = cdx_ssh_path(path);
    if (!wide) goto done;
    file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 16384) goto done;
    length = (size_t)size.QuadPart;
    bytes = (unsigned char *)calloc(length + 1u, 1);
    if (!bytes || !ReadFile(file, bytes, (DWORD)length, &got, NULL) || got != length) goto done;
    if (length >= 3u && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf) offset = 3u;
    while (length > offset && (bytes[length - 1u] == '\r' || bytes[length - 1u] == '\n')) --length;
    if (length <= offset || length - offset >= 8192u || memchr(bytes + offset, 0, length - offset) ||
        memchr(bytes + offset, '\r', length - offset) || memchr(bytes + offset, '\n', length - offset) ||
        (strncmp((const char *)bytes + offset, "ssh-", 4u) && strncmp((const char *)bytes + offset, "ecdsa-", 6u) &&
         strncmp((const char *)bytes + offset, "sk-", 3u))) goto done;
    for (size_t i = offset; i < length; ++i)
        if (bytes[i] < 0x20u || bytes[i] > 0x7eu || strchr("'\\$`;&|<>*?()!", bytes[i])) goto done;
    capacity = length - offset + 512u;
    script = (char *)calloc(capacity, 1);
    if (script && snprintf(script, capacity,
        "# cdx bootstrap key\n"
        "set -eu\n"
        "umask 077\n"
        "mkdir -p \"$HOME/.ssh\"\n"
        "touch \"$HOME/.ssh/authorized_keys\"\n"
        "key='%.*s'\n"
        "grep -qxF -- \"$key\" \"$HOME/.ssh/authorized_keys\" || printf '%%s\\\\n' \"$key\" >> \"$HOME/.ssh/authorized_keys\"\n"
        "chmod 700 \"$HOME/.ssh\"\n"
        "chmod 600 \"$HOME/.ssh/authorized_keys\"\n"
        "printf 'CDX_KEY_INSTALLED\\n'\n", (int)(length - offset), (const char *)bytes + offset) < 0) {
        SecureZeroMemory(script, capacity); free(script); script = NULL;
    }
done:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    free(wide);
    if (bytes) { SecureZeroMemory(bytes, size.QuadPart > 0 && size.QuadPart <= 16384 ? (size_t)size.QuadPart + 1u : 1u); free(bytes); }
    return script;
}

void cdx_ssh_native_execute(const cdx_ssh_request *request, cdx_ssh_result *result) {
    static const char key_check_script[] = "printf 'CDX_KEY_AUTH_OK\\n'\n";
    cdx_ssh_request check;
    cdx_ssh_result first = {0}, second = {0};
    char *bootstrap = NULL;
    if (!request || (strcmp(request->action, "bootstrap_key") && strcmp(request->action, "diagnose"))) {
        native_execute_once(request, result, NULL, 0, 0);
        return;
    }
    if (!strcmp(request->action, "diagnose")) {
        check = *request;
        check.action = "execute";
        check.script = key_check_script;
        check.require_root = 0;
        native_execute_once(&check, result, NULL, 0, 0);
        if (result->status && !strcmp(result->status, "completed"))
            result->message = "SSH diagnostic completed through TCP, handshake, host-key verification, authentication and a read-only command";
        return;
    }
    bootstrap = build_bootstrap_script(request->public_key_path);
    if (!bootstrap) {
        memset(result, 0, sizeof(*result));
        result->status = "validation_error";
        result->stage = "validation";
        result->error_kind = "public_key_invalid";
        result->message = "public_key_path must contain one safe OpenSSH public-key line";
        result->cleanup_complete = 1;
        result->proxy.socket = UINTPTR_MAX;
        return;
    }
    native_execute_once(request, &first, bootstrap, 1, 0);
    SecureZeroMemory(bootstrap, strlen(bootstrap));
    free(bootstrap);
    if (strcmp(first.status, "completed") || !first.exit_code_known || first.exit_code != 0) {
        first.key_installed = 0;
        first.key_auth_verified = 0;
        *result = first;
        memset(&first, 0, sizeof(first));
        return;
    }
    check = *request;
    check.action = "execute";
    check.script = key_check_script;
    check.require_root = 0;
    native_execute_once(&check, &second, NULL, 0, 1);
    second.key_installed = 1;
    second.key_auth_verified = second.target_authenticated && second.exit_code_known && second.exit_code == 0 &&
                               !strcmp(second.status, "completed");
    second.message = second.key_auth_verified ?
        "Public key installed and independent key authentication verified" :
        "Public key was installed, but independent key authentication was not verified";
    cdx_ssh_result_free(&first);
    *result = second;
    memset(&second, 0, sizeof(second));
}

void cdx_ssh_result_free(cdx_ssh_result *result) {
    if (!result) return;
    if (result->stdout_data) { SecureZeroMemory(result->stdout_data, result->stdout_size); free(result->stdout_data); }
    if (result->stderr_data) { SecureZeroMemory(result->stderr_data, result->stderr_size); free(result->stderr_data); }
    memset(result, 0, sizeof(*result));
}

static int safe_user(const char *value) {
    size_t i, length = strlen(value);
    if (!length || length > 255u || value[0] == '-') return 0;
    for (i = 0; i < length; ++i)
        if (!(value[i] >= 'a' && value[i] <= 'z') && !(value[i] >= 'A' && value[i] <= 'Z') &&
            !(value[i] >= '0' && value[i] <= '9') && !strchr("._-", value[i])) return 0;
    return 1;
}

int cdx_ssh_literal_ip(const char *host) {
    struct in6_addr address;
    return InetPtonA(AF_INET, host, &address) == 1 || InetPtonA(AF_INET6, host, &address) == 1;
}

static int valid_endpoint(const cdx_ssh_endpoint *endpoint, int allow_dual_auth) {
    size_t i, length;
    if (!endpoint->host || !endpoint->user || !endpoint->credential || !endpoint->private_key_path || !endpoint->host_key_sha256) return 0;
    length = strlen(endpoint->host_key_sha256);
    if (endpoint->agent && (!*endpoint->user || *endpoint->credential || *endpoint->private_key_path)) return 0;
    if (endpoint->agent_key_sha256 && *endpoint->agent_key_sha256 &&
        (!endpoint->agent || strlen(endpoint->agent_key_sha256) != 64u ||
         strspn(endpoint->agent_key_sha256, "0123456789abcdefABCDEF") != 64u)) return 0;
    if (!cdx_ssh_literal_ip(endpoint->host) || !endpoint->port || endpoint->port > 65535u ||
        (*endpoint->user && !safe_user(endpoint->user)) || strlen(endpoint->credential) > 256u ||
        (!allow_dual_auth && *endpoint->credential && *endpoint->private_key_path)) return 0;
    if (length && length != 64u) return 0;
    for (i = 0; i < length; ++i) if (!strchr("0123456789abcdefABCDEF", endpoint->host_key_sha256[i])) return 0;
    if (*endpoint->private_key_path) {
        const char *path = endpoint->private_key_path;
        if (strlen(path) > 32760u || strpbrk(path, "\r\n|<>\"$`*?()") ||
            !((strlen(path) >= 3u && path[1] == ':' && (path[2] == '\\' || path[2] == '/')) ||
              (path[0] == '\\' && path[1] == '\\'))) return 0;
    }
    return 1;
}

static int valid_gate(const cdx_ssh_request *q) {
    const char *index = q->interaction.asset_index;
    char asset[80], root[80];
    if (strcmp(q->action, "execute") || !q->proxy || strcmp(q->proxy, "direct") || !q->require_root ||
        q->reuse_ms || q->forward || q->sftp || !index || !*index || strlen(index) > 6u ||
        index[strspn(index, "0123456789")] || !index[strspn(index, "0")] ||
        !*q->bastion.credential || q->target.agent || *q->target.host_key_sha256 ||
        !q->interaction.su_credential || q->target.port != 22u || strchr(q->target.host, ':')) return 0;
    (void)snprintf(asset, sizeof(asset), "asset-%s", q->target.host);
    (void)snprintf(root, sizeof(root), "root-%s", q->target.host);
    return !strcmp(asset, q->target.credential) && !strcmp(root, q->interaction.su_credential);
}

static int validate(const cdx_ssh_request *request, int allow_dual_auth) {
    const cdx_ssh_interaction *interaction;
    size_t i, line = 0;
    if (!request || !request->action || !request->route || !request->script ||
        (strcmp(request->action, "execute") && strcmp(request->action, "probe") && strcmp(request->action, "sftp") &&
         strcmp(request->action, "tunnel_create") && strcmp(request->action, "bootstrap_key")) ||
        (strcmp(request->route, "direct") && strcmp(request->route, "jump") && !menu(request)) ||
        !request->timeout_ms || request->timeout_ms > 300000u || !request->output_limit_bytes ||
        request->output_limit_bytes > CDX_SSH_MAX_OUTPUT || strlen(request->script) > CDX_SSH_MAX_SCRIPT ||
        !valid_endpoint(&request->target, allow_dual_auth || !strcmp(request->action, "bootstrap_key"))) return 0;
    if (strcmp(request->route, "direct") && !valid_endpoint(&request->bastion, 0)) return 0;
    if (!strcmp(request->action, "bootstrap_key") && (strcmp(request->route, "direct") || request->reuse_ms || request->forward ||
        request->sftp || request->require_root || !*request->target.credential || !*request->target.private_key_path ||
        !request->public_key_path || !*request->public_key_path)) return 0;
    if (request->known_hosts_path && (*request->target.host_key_sha256 ||
        (strcmp(request->route, "direct") && *request->bastion.host_key_sha256))) return 0;
    if (request->reuse_ms && (request->known_hosts_path || request->target.agent || request->bastion.agent ||
        use_known_hosts(request, &request->target) ||
        (!strcmp(request->route, "jump") && use_known_hosts(request, &request->bastion)))) return 0;
    if (gate(request) && !valid_gate(request)) return 0;
    if (menu(request) && request->target.agent) return 0;
    if (request->reuse_ms && (!request->session || request->reuse_ms < 1000u || request->reuse_ms > 300000u ||
        (!request->sftp && strcmp(request->action, "execute")) || !strcmp(request->route, "interactive"))) return 0;
    if (request->forward || !strcmp(request->action, "tunnel_create")) {
        const cdx_ssh_forward *f = request->forward;
        return f && !strcmp(request->action, "tunnel_create") && !request->sftp && !*request->script &&
            !request->require_root && strcmp(request->route, "interactive") && *request->target.host_key_sha256 &&
            (*request->target.credential || *request->target.private_key_path) && f->ttl_ms >= 1000u &&
            f->ttl_ms <= 1800000u && f->local_port <= 65535u && f->remote_port && f->remote_port <= 65535u &&
            f->remote_host && (cdx_ssh_literal_ip(f->remote_host) || (safe_user(f->remote_host) && strlen(f->remote_host) <= 253u));
    }
    if (request->sftp && strcmp(request->action, "sftp")) return 0;
    if (!strcmp(request->action, "sftp")) {
        const cdx_sftp_options *options = request->sftp;
        if (!options || !strcmp(request->route, "interactive") || !options->operation || !options->path ||
            !*options->path || strlen(options->path) > 4096u || strpbrk(options->path, "\r\n")) return 0;
        if (!strcmp(options->operation, "upload") || !strcmp(options->operation, "download") ||
            !strcmp(options->operation, "compare")) return cdx_sftp_validate_paths(options);
        if (options->local_path || options->recursive ||
            (strcmp(options->operation, "stat") && strcmp(options->operation, "read") && strcmp(options->operation, "write")) ||
            !options->read_bytes || options->read_bytes > request->output_limit_bytes || options->data_size > CDX_SSH_MAX_SCRIPT ||
            (options->data_size && !options->data) || (!strcmp(options->operation, "write") && !options->allow_write)) return 0;
        return 1;
    }
    if (!strcmp(request->action, "execute") && !*request->script) return 0;
    if (!menu(request)) return 1;
    interaction = &request->interaction;
    if (!interaction->ready_prompt || !interaction->selection || !interaction->selection_prefix ||
        !interaction->password_prompt || !interaction->shell_prompt || !interaction->su_credential ||
        !interaction->su_password_prompt || !interaction->root_prompt) return 0;
    if (!strcmp(request->action, "probe")) return 1;
    if (*request->target.private_key_path || *request->target.host_key_sha256) return 0;
    if (!gate(request) && (!*interaction->ready_prompt || !*interaction->shell_prompt || !*interaction->selection ||
        strlen(interaction->ready_prompt) > 256u || strlen(interaction->shell_prompt) > 256u ||
        strlen(interaction->password_prompt) > 256u || strlen(interaction->su_password_prompt) > 256u ||
        strlen(interaction->root_prompt) > 256u || strlen(interaction->selection) > 2048u ||
        strlen(interaction->selection_prefix) > 16u || strlen(interaction->su_credential) > 256u ||
        strpbrk(interaction->selection, "\r\n") || strpbrk(interaction->selection_prefix, "\r\n") ||
        !strstr(interaction->selection, "{host}") || (*interaction->su_credential && !*interaction->root_prompt))) return 0;
    for (i = 0; request->script[i]; ++i) {
        line = request->script[i] == '\n' ? 0 : line + 1u;
        if (line > 2048u) return 0;
    }
    return 1;
}

static int connect_socket(ssh_context *context, const cdx_ssh_endpoint *endpoint) {
    cdx_proxy_request request;
    cdx_proxy_ssh_budget budget;
    cdx_proxy_result *proxy = &context->result->proxy;
    memset(&request, 0, sizeof(request));
    context->result->stage = !strcmp(context->request->route, "direct") ? "connect" : "bastion_connect";
    request.host = endpoint->host; request.port = endpoint->port;
    request.proxy = context->request->proxy ? context->request->proxy : "auto";
    request.deadline_ms = context->deadline; request.cancellation = context->request->cancellation;
    cdx_proxy_connect_ssh(&request, proxy, &budget);
    context->result->direct_budget_ms = budget.direct_ms;
    context->result->proxy_budget_ms = budget.fallback_ms;
    context->result->private_first_hop = budget.private_hop;
    if (proxy->socket == UINTPTR_MAX) {
        context->result->status = proxy->status;
        context->result->message = "Direct/proxy TCP connection did not complete";
        return 0;
    }
    context->socket = (SOCKET)proxy->socket; proxy->socket = UINTPTR_MAX;
    return 1;
}

static LIBSSH2_SEND_FUNC(tunnel_send) {
    ssh_context *context = (ssh_context *)*abstract;
    ssize_t rc;
    (void)socket; (void)flags;
    rc = libssh2_channel_write(context->forward, (const char *)buffer, length);
    /* Transport callbacks use negative errno, not the channel API's -37. */
    return rc == LIBSSH2_ERROR_EAGAIN ? -EAGAIN : rc < 0 ? -EIO : rc;
}

static LIBSSH2_RECV_FUNC(tunnel_receive) {
    ssh_context *context = (ssh_context *)*abstract;
    ssize_t rc;
    (void)socket; (void)flags;
    rc = libssh2_channel_read(context->forward, (char *)buffer, length);
    if (!rc && !libssh2_channel_eof(context->forward)) return -EAGAIN;
    return rc == LIBSSH2_ERROR_EAGAIN ? -EAGAIN : rc < 0 ? -EIO : rc;
}

static const char *host_key_type(LIBSSH2_SESSION *session) {
    int type = LIBSSH2_HOSTKEY_TYPE_UNKNOWN;
    size_t length = 0;
    if (!libssh2_session_hostkey(session, &length, &type)) return NULL;
    switch (type) {
    case LIBSSH2_HOSTKEY_TYPE_RSA: return "ssh-rsa";
    case LIBSSH2_HOSTKEY_TYPE_DSS: return "ssh-dss";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256: return "ecdsa-sha2-nistp256";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384: return "ecdsa-sha2-nistp384";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521: return "ecdsa-sha2-nistp521";
    case LIBSSH2_HOSTKEY_TYPE_ED25519: return "ssh-ed25519";
    default: return NULL;
    }
}

static void session_failure(cdx_ssh_result *result, int rc, int authentication) {
    if (!strcmp(result->status, "cancelled") || !strcmp(result->status, "timed_out")) return;
    result->libssh2_error = rc;
    result->status = authentication ? "authentication_failed" : "handshake_failed";
    result->message = authentication ? "SSH authentication failed" : "SSH handshake failed before host verification";
    switch (rc) {
    case LIBSSH2_ERROR_BANNER_RECV:
    case LIBSSH2_ERROR_BANNER_SEND: result->error_kind = "banner_exchange"; break;
    case LIBSSH2_ERROR_KEY_EXCHANGE_FAILURE:
    case LIBSSH2_ERROR_KEX_FAILURE: result->error_kind = "key_exchange"; break;
    case LIBSSH2_ERROR_HOSTKEY_INIT:
    case LIBSSH2_ERROR_HOSTKEY_SIGN: result->error_kind = "host_key_algorithm"; break;
    case LIBSSH2_ERROR_ALGO_UNSUPPORTED:
    case LIBSSH2_ERROR_METHOD_NOT_SUPPORTED: result->error_kind = "algorithm_unsupported"; break;
    case LIBSSH2_ERROR_SOCKET_SEND:
    case LIBSSH2_ERROR_SOCKET_RECV:
    case LIBSSH2_ERROR_SOCKET_DISCONNECT: result->error_kind = "transport_closed"; break;
    case LIBSSH2_ERROR_PASSWORD_EXPIRED: result->error_kind = "password_expired"; break;
    case LIBSSH2_ERROR_KEYFILE_AUTH_FAILED:
    case LIBSSH2_ERROR_FILE: result->error_kind = "identity_load"; break;
    case LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED: result->error_kind = "public_key_unverified"; break;
    case LIBSSH2_ERROR_AUTHENTICATION_FAILED: result->error_kind = "authentication_rejected"; break;
    default: result->error_kind = authentication ? "authentication" : "handshake"; break;
    }
}

static int handshake(ssh_context *context, LIBSSH2_SESSION **session, const cdx_ssh_endpoint *endpoint, char fingerprint[65], int tunneled) {
    const unsigned char *hash;
    int rc;
    const char *digits = "0123456789abcdef";
    int probe = !strcmp(context->request->action, "probe") &&
        (session == &context->target || !strcmp(context->request->route, "interactive"));
    uint64_t started = GetTickCount64();
    cdx_ssh_result *result = context->result;
    result->stage = session == &context->bastion ? "bastion_handshake" : "target_handshake";
    result->handshake_calls = 0;
    result->handshake_ms = 0;
    result->kex_method[0] = result->host_key_method[0] = 0;
    cdx_wincng_set_context(context);
    *session = libssh2_session_init_ex(session_allocate, session_release, session_resize, context);
    if (!*session) return 0;
    libssh2_session_set_blocking(*session, 0);
    if (use_known_hosts(context->request, endpoint) && !cdx_known_hosts(context, *session, endpoint, 1)) return 0;
    if (tunneled) {
        (void)libssh2_session_callback_set2(*session, LIBSSH2_CALLBACK_SEND, (libssh2_cb_generic *)tunnel_send);
        (void)libssh2_session_callback_set2(*session, LIBSSH2_CALLBACK_RECV, (libssh2_cb_generic *)tunnel_receive);
    }
    rc = LIBSSH2_ERROR_EAGAIN;
    for (unsigned int i = 0; i < SSH_POLLS && !stopped(context, 0); ++i) {
        ++result->handshake_calls;
        rc = libssh2_session_handshake(*session, context->socket);
        cdx_libssh2_session_snapshot(*session);
        if (rc != LIBSSH2_ERROR_EAGAIN) break;
        /* A nested session can already have data in the outer channel. */
        if (tunneled) {
            if (stopped(context, 1)) break;
        } else if (!wait_for_io(context, *session)) {
            result->error_kind = "socket_wait";
            result->message = "Socket readiness check failed during SSH handshake";
            return 0;
        }
    }
    result->handshake_ms = GetTickCount64() - started;
    {
        const char *kex = libssh2_session_methods(*session, LIBSSH2_METHOD_KEX);
        const char *host_key = libssh2_session_methods(*session, LIBSSH2_METHOD_HOSTKEY);
        if (kex) (void)snprintf(result->kex_method, sizeof(result->kex_method), "%s", kex);
        if (host_key) (void)snprintf(result->host_key_method, sizeof(result->host_key_method), "%s", host_key);
    }
    if (rc == LIBSSH2_ERROR_EAGAIN) {
        if (strcmp(result->status, "cancelled")) result->status = "timed_out";
        result->error_kind = *result->kex_method ? "handshake_after_negotiation" : "handshake_before_negotiation";
        return 0;
    }
    if (rc) {
        char *detail = NULL;
        int detail_length = 0;
        if (libssh2_session_last_error(*session, &detail, &detail_length, 0) &&
            detail && detail_length > 0) {
            size_t copy = (size_t)detail_length;
            if (copy >= sizeof(result->libssh2_message))
                copy = sizeof(result->libssh2_message) - 1u;
            memcpy(result->libssh2_message, detail, copy);
            result->libssh2_message[copy] = 0;
        }
        if (context->cng_api[0]) {
            memcpy(result->cng_api, context->cng_api, sizeof(result->cng_api));
            result->cng_api[sizeof(result->cng_api) - 1u] = 0;
            result->cng_status = context->cng_status;
        }
        cdx_libssh2_session_hash(*session, result->libssh2_exchange_hash,
                                 sizeof(result->libssh2_exchange_hash));
        cdx_libssh2_session_diagnostic(*session, result->libssh2_negotiation,
                                       sizeof(result->libssh2_negotiation));
        session_failure(result, rc, 0);
        if (rc == LIBSSH2_ERROR_KEY_EXCHANGE_FAILURE && *result->kex_method)
            result->message = "SSH method negotiation completed but key exchange failed before pin verification";
        return 0;
    }
    cdx_libssh2_session_hash(*session, result->libssh2_exchange_hash,
                             sizeof(result->libssh2_exchange_hash));
    hash = (const unsigned char *)libssh2_hostkey_hash(*session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (!hash) {
        context->result->status = "handshake_failed";
        context->result->error_kind = "host_key_digest";
        context->result->message = "SSH server key digest unavailable";
        return 0;
    }
    for (size_t i = 0; i < 32u; ++i) { fingerprint[2u*i] = digits[hash[i] >> 4]; fingerprint[2u*i + 1u] = digits[hash[i] & 15u]; }
    fingerprint[64] = 0;
    if (session == &context->target) context->result->host_key_type = host_key_type(*session);
    else context->result->bastion_host_key_type = host_key_type(*session);
    if (use_known_hosts(context->request, endpoint)) {
        if (!cdx_known_hosts(context, *session, endpoint, 0)) return 0;
    } else if (!*endpoint->host_key_sha256 && probe) return 1;
    else if (!*endpoint->host_key_sha256 || _stricmp(endpoint->host_key_sha256, fingerprint)) {
        context->result->status = *endpoint->host_key_sha256 ? "host_key_mismatch" : "host_key_required";
        context->result->error_kind = context->result->status;
        context->result->message = "Pin the independently verified SHA-256 host key before authentication"; return 0;
    }
    if (session == &context->target) context->result->target_host_key_verified = 1;
    else context->result->bastion_host_key_verified = 1;
    return 1;
}

wchar_t *cdx_ssh_path(const char *text) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    wchar_t *value = count ? (wchar_t *)calloc((size_t)count, sizeof(*value)) : NULL;
    if (value) (void)MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, value, count);
    return value;
}

wchar_t *cdx_ssh_profiles_path(void) {
    wchar_t *path = calloc(32768u, sizeof(*path));
    DWORD count = path ? GetEnvironmentVariableW(L"USERPROFILE", path, 32768u) : 0;
    if (!count || count >= 32768u - 32u || path[1] != L':' || path[2] != L'\\') { free(path); return NULL; }
    wcscat_s(path, 32768u, L"\\.cordonix\\ssh-profiles.json");
    return path;
}

int cdx_openssh_file(const char *path) {
    if (!((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) ||
        path[1] != ':' || (path[2] != '\\' && path[2] != '/')) return 0;
    wchar_t *name = cdx_ssh_path(path);
    DWORD attributes = name ? GetFileAttributesW(name) : INVALID_FILE_ATTRIBUTES;
    free(name);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE));
}

static void run_client(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result, cdx_exchange *exchange, cdx_process_watch *watch) {
    wchar_t directory[MAX_PATH], program[MAX_PATH], *argv[CDX_MAX_ARGS];
    UINT length = GetSystemDirectoryW(directory, MAX_PATH);
    size_t converted = 0;
    if (!length || length >= MAX_PATH || count > CDX_MAX_ARGS ||
        swprintf_s(program, MAX_PATH, L"%ls\\OpenSSH\\ssh.exe", directory) < 0) return;
    for (; converted < count; ++converted) {
        argv[converted] = cdx_ssh_path(args[converted]);
        if (!argv[converted]) break;
    }
    if (converted == count) {
        process->program = program;
        process->cwd = directory;
        process->args = (const wchar_t *const *)argv;
        process->arg_count = count;
        if (cdx_can_execute(process)) (void)cdx_execute_watched(process, result, exchange, watch);
        else result->status = CDX_SPAWN_ERROR;
    }
    for (size_t i = 0; i < converted; ++i) free(argv[i]);
}

void cdx_openssh_run(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result, cdx_exchange *exchange) {
    run_client(args, count, process, result, exchange, NULL);
}

void cdx_openssh_watch(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result, cdx_process_watch *watch) {
    run_client(args, count, process, result, NULL, watch);
}

static char *utf8(const wchar_t *text, int count) {
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, count, NULL, 0, NULL, NULL);
    char *value = bytes > 0 ? (char *)calloc((size_t)bytes + 1u, 1) : NULL;
    if (value) (void)WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, count, value, bytes, NULL, NULL);
    return value;
}

static int load_secret(ssh_context *context, const cdx_ssh_endpoint *endpoint, ssh_secret *secret) {
    if (endpoint->password && *endpoint->password) {
        size_t length = strlen(endpoint->password);
        if (length > 8192u) {
            context->result->status = "credential_error";
            context->result->message = "The internal session password exceeds the bounded credential limit";
            return 0;
        }
        secret->password = (char *)calloc(length + 1u, 1);
        if (!secret->password) {
            context->result->status = "execution_error";
            context->result->message = "Cannot allocate bounded session credential memory";
            return 0;
        }
        memcpy(secret->password, endpoint->password, length);
    }
    if (!secret->password && *endpoint->credential) {
        wchar_t *alias = cdx_ssh_path(endpoint->credential);
        PCREDENTIALW credential = NULL;
        char *user = NULL;
        int count;
        if (alias && CredReadW(alias, CRED_TYPE_GENERIC, 0, &credential)) {
            secret->last_written = credential->LastWritten;
            if (credential->UserName) user = utf8(credential->UserName, -1);
            if (credential->CredentialBlobSize && credential->CredentialBlobSize <= 8192u && !(credential->CredentialBlobSize % sizeof(wchar_t))) {
                count = (int)(credential->CredentialBlobSize / sizeof(wchar_t));
                if (((wchar_t *)credential->CredentialBlob)[count - 1] == 0) --count;
                if (count > 0 && !wmemchr((wchar_t *)credential->CredentialBlob, 0, (size_t)count))
                    secret->password = utf8((wchar_t *)credential->CredentialBlob, count);
            }
            CredFree(credential);
        }
        free(alias);
        if (user && strlen(user) < sizeof(secret->user)) (void)strcpy_s(secret->user, sizeof(secret->user), user);
        free(user);
        if (!secret->password) {
            context->result->error_kind = "credential_unavailable";
            context->result->status = "credential_error"; context->result->message = "Credential alias is missing or is not a UTF-16 Windows Generic credential"; return 0;
        }
    }
    if (*endpoint->user) (void)strcpy_s(secret->user, sizeof(secret->user), endpoint->user);
    if (!safe_user(secret->user)) {
        context->result->status = "credential_error"; context->result->message = "Supply an SSH user or a credential with a valid user name"; return 0;
    }
    if (*endpoint->private_key_path) {
        wchar_t *path = cdx_ssh_path(endpoint->private_key_path);
        HANDLE file = path ? CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
        LARGE_INTEGER size;
        DWORD got;
        free(path);
        if (file != INVALID_HANDLE_VALUE) {
            if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 65536) {
                secret->key_size = (size_t)size.QuadPart;
                secret->key = (char *)calloc(secret->key_size + 1u, 1);
                if (secret->key && (!ReadFile(file, secret->key, (DWORD)secret->key_size, &got, NULL) || got != secret->key_size)) {
                    SecureZeroMemory(secret->key, secret->key_size); free(secret->key); secret->key = NULL;
                }
            }
            CloseHandle(file);
        }
        if (!secret->key) { context->result->error_kind = "identity_load"; context->result->status = "credential_error"; context->result->message = "Private key could not be read within the 64 KiB limit"; return 0; }
    }
    return 1;
}

static int authenticate(ssh_context *context, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint, ssh_secret *secret) {
    int rc;
    context->result->stage = session == context->bastion ? "bastion_authentication" : "target_authentication";
    if (endpoint->agent) {
        if (!cdx_agent_auth(context, session, endpoint)) return 0;
        goto authenticated;
    }
    if ((!secret->password && !secret->key) || context->force_password || context->force_key) {
        if (!load_secret(context, endpoint, secret)) return 0;
    }
    if ((!context->force_password && !secret->key && !secret->password) ||
        (context->force_password && !secret->password)) {
        context->result->status = "credential_error"; context->result->message = "Supply a credential alias or private key path"; return 0;
    }
    do {
        if (stopped(context, 0)) return 0;
        rc = !context->force_password && secret->key ?
            libssh2_userauth_publickey_frommemory(session, secret->user, strlen(secret->user), NULL, 0,
                secret->key, secret->key_size, NULL) :
            libssh2_userauth_password_ex(session, secret->user, (unsigned int)strlen(secret->user), secret->password,
                (unsigned int)strlen(secret->password), NULL);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc) { session_failure(context->result, rc, 1); return 0; }
authenticated:
    if (session == context->bastion) context->result->bastion_authenticated = 1;
    else context->result->target_authenticated = 1;
    return 1;
}

static int open_channel(ssh_context *context, LIBSSH2_SESSION *session) {
    int rc;
    do {
        if (stopped(context, 0)) return 0;
        context->channel = libssh2_channel_open_session(session);
        rc = context->channel ? 0 : libssh2_session_last_errno(session);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    return context->channel != NULL;
}

static int write_channel(ssh_context *context, const char *data, size_t length) {
    size_t offset = 0;
    for (unsigned int poll = 0; poll < SSH_POLLS && offset < length && !stopped(context, 0); ++poll) {
        ssize_t rc = libssh2_channel_write(context->channel, data + offset, length - offset);
        if (rc == LIBSSH2_ERROR_EAGAIN || !rc) { if (stopped(context, 1)) return 0; }
        else if (rc < 0) return 0;
        else offset += (size_t)rc;
    }
    return offset == length;
}

static int wait_for_io(ssh_context *context, LIBSSH2_SESSION *session) {
    int directions = libssh2_session_block_directions(session);
    fd_set readfds, writefds;
    struct timeval timeout;
    uint64_t remaining;
    int selected;
    FD_ZERO(&readfds); FD_ZERO(&writefds);
    if (context->socket == INVALID_SOCKET) return 0;
    if (directions & LIBSSH2_SESSION_BLOCK_INBOUND) FD_SET(context->socket, &readfds);
    if (directions & LIBSSH2_SESSION_BLOCK_OUTBOUND) FD_SET(context->socket, &writefds);
    remaining = GetTickCount64();
    remaining = context->deadline > remaining ? context->deadline - remaining : 0;
    if (remaining > 100u) remaining = 100u;
    timeout.tv_sec = (long)(remaining / 1000u);
    timeout.tv_usec = (long)((remaining % 1000u) * 1000u);
    if (!directions) { Sleep(10); return 1; }
    selected = select(0, &readfds, &writefds, NULL, &timeout);
    return selected != SOCKET_ERROR;
}

static int append_output(ssh_context *context, int stream, const char *data, size_t length) {
    cdx_ssh_result *result = context->result;
    size_t remaining = context->request->output_limit_bytes - result->stdout_size - result->stderr_size;
    size_t keep = length < remaining ? length : remaining;
    size_t *size = stream ? &result->stderr_size : &result->stdout_size;
    unsigned char *target = stream ? result->stderr_data : result->stdout_data;
    memcpy(target + *size, data, keep); *size += keep; target[*size] = 0;
    if (keep != length) { result->status = "output_limit"; result->message = "Remote output exceeded the requested limit"; return 0; }
    return 1;
}

static int run_command(ssh_context *context) {
    int rc;
    char chunk[4096];
    const char *guard = "test \"$(id -u)\" -eq 0 || exit 77\n";
    const char *script = context->script_override ? context->script_override : context->request->script;
    cdx_ssh_result *result = context->result;
    result->stage = "execute";
    if (!open_channel(context, context->target)) return 0;
    result->remote_command_started = 1;
    do {
        if (stopped(context, 0)) return 0;
        rc = libssh2_channel_exec(context->channel, "bash -s");
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc) return 0;
    if (context->request->require_root && !write_channel(context, guard, strlen(guard))) return 0;
    if (!write_channel(context, script, strlen(script))) return 0;
    do {
        if (stopped(context, 0)) return 0;
        rc = libssh2_channel_send_eof(context->channel);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc) return 0;
    for (unsigned int poll = 0; poll < SSH_POLLS && !stopped(context, 0); ++poll) {
        int progress = 0;
        for (int stream = 0; stream < 2; ++stream) {
            ssize_t got = libssh2_channel_read_ex(context->channel, stream, chunk, sizeof(chunk));
            if (got > 0) { if (!append_output(context, stream, chunk, (size_t)got)) return 0; progress = 1; }
            else if (got < 0 && got != LIBSSH2_ERROR_EAGAIN) return 0;
        }
        if (!progress && libssh2_channel_eof(context->channel)) break;
        if (!progress) {
            if (stopped(context, 0) || !wait_for_io(context, context->target)) return 0;
        }
    }
    do {
        if (stopped(context, 0)) return 0;
        rc = libssh2_channel_wait_closed(context->channel);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc) return 0;
    result->exit_code = libssh2_channel_get_exit_status(context->channel); result->exit_code_known = 1;
    result->status = result->exit_code ? "failed" : "completed"; result->message = "Remote command exited";
    return 1;
}

static int read_terminal(ssh_context *context, char *text, size_t capacity, size_t *size) {
    int progress = 0;
    for (int stream = 0; stream < 2; ++stream) {
        char chunk[2048];
        ssize_t got = libssh2_channel_read_ex(context->channel, stream, chunk, sizeof(chunk));
        if (got > 0) {
            if ((size_t)got >= capacity - *size) { context->result->status = "output_limit"; context->result->message = "Interactive SSH transcript exceeded its bound"; return -1; }
            memcpy(text + *size, chunk, (size_t)got); *size += (size_t)got; text[*size] = 0; progress = 1;
        } else if (got < 0 && got != LIBSSH2_ERROR_EAGAIN) return -1;
    }
    if (!progress && libssh2_channel_eof(context->channel)) return -1;
    return progress;
}

static int wait_prompt(ssh_context *context, const char *prompt, const char *password_prompt, const char *password) {
    char *text = (char *)calloc(SSH_LOGIN_BYTES, 1), *plain = (char *)calloc(SSH_LOGIN_BYTES, 1);
    cdx_ssh_result *result = context->result;
    size_t size = 0;
    int sent_password = 0, success = 0;
    if (!text || !plain) {
        result->status = "execution_error"; result->message = "Cannot allocate bounded prompt buffers";
        goto done;
    }
    for (unsigned int poll = 0; poll < SSH_POLLS && !stopped(context, 0); ++poll) {
        cdx_prompt_action action;
        int progress = read_terminal(context, text, SSH_LOGIN_BYTES, &size);
        if (progress < 0) {
            if (!strcmp(result->status, "connection_error")) result->error_kind = "prompt_channel_closed";
            break;
        }
        if (!progress) {
            if (stopped(context, 1)) break;
            continue;
        }
        memcpy(plain, text, size + 1u);
        action = cdx_terminal_prompt(plain, prompt, password_prompt, sent_password);
        if (action == CDX_PROMPT_WAIT) continue;
        if (action == CDX_PROMPT_READY) { success = 1; break; }
        if (action == CDX_PROMPT_DENIED) {
            result->status = "access_denied"; result->error_kind = "bastion_access_denied";
            result->message = "Bastion denied access to the selected asset"; break;
        }
        if (action == CDX_PROMPT_HOST_KEY) {
            result->status = result->error_kind = "host_key_required";
            result->message = "The bastion must verify the selected target's host key; confirmation is not automated"; break;
        }
        if (action == CDX_PROMPT_REPEATED || !password || strpbrk(password, "\r\n")) {
            result->status = "authentication_failed";
            result->error_kind = sent_password ? "prompt_repeated" : "credential_unavailable";
            result->message = "Interactive challenge could not be satisfied"; break;
        }
        if (!write_channel(context, password, strlen(password)) || !write_channel(context, "\n", 1)) break;
        sent_password = 1; size = 0; text[0] = 0;
    }
done:
    if (!success && !strcmp(result->status, "timed_out"))
        result->error_kind = sent_password ? "prompt_timeout_after_response" : "prompt_timeout";
    if (text) { SecureZeroMemory(text, SSH_LOGIN_BYTES); free(text); }
    if (plain) { SecureZeroMemory(plain, SSH_LOGIN_BYTES); free(plain); }
    return success;
}

static char *selection_text(ssh_context *context) {
    const char *source = context->request->interaction.selection;
    char *text = (char *)calloc(4096u, 1), port[8];
    size_t used = 0;
    if (!text) return NULL;
    (void)snprintf(port, sizeof(port), "%u", context->request->target.port);
    for (size_t i = 0; source[i] && i < 2048u; ) {
        const char *replacement;
        size_t skip, length;
        if (!strncmp(source + i, "{host}", 6u)) { replacement = context->request->target.host; skip = 6u; }
        else if (!strncmp(source + i, "{port}", 6u)) { replacement = port; skip = 6u; }
        else if (!strncmp(source + i, "{user}", 6u)) { replacement = context->target_secret.user; skip = 6u; }
        else { if (used + 1u >= 4096u) { free(text); return NULL; } text[used++] = source[i++]; continue; }
        length = strlen(replacement);
        if (used + length >= 4096u) { free(text); return NULL; }
        memcpy(text + used, replacement, length); used += length; i += skip;
    }
    text[used] = 0;
    return text;
}

typedef enum { GATE_MENU, GATE_SELECT, GATE_ASSET, GATE_ROOT, GATE_UID } gate_stage;

static int gate_failure(ssh_context *c, const char *kind) {
    c->result->status = !strcmp(kind, "bastion_access_denied") ? "access_denied" :
                        !strcmp(kind, "host_key_required") ? "host_key_required" : "authentication_failed";
    c->result->error_kind = kind;
    c->result->message = "GateShell did not confirm the requested identity; no script dispatched";
    return 0;
}

static int gate_row(const char *text, const char *index, const cdx_ssh_endpoint *target, const char *user) {
    char label[16], address[96], position[16];
    const char *row, *at, *protocol;
    (void)snprintf(label, sizeof(label), "%03u:", (unsigned)strtoul(index, NULL, 10));
    (void)snprintf(position, sizeof(position), "%s/", index);
    (void)snprintf(address, sizeof(address), "%s:%u", target->host, target->port);
    row = strstr(text, label);
    if (!row) return 0;
    const char *cursor = strstr(row, position);
    if (!cursor || (cursor != row && cursor[-1] >= '0' && cursor[-1] <= '9')) return 0;
    if (row != text && row[-1] >= '0' && row[-1] <= '9') return -1;
    at = strstr(row, address);
    if (!at || at - row > 192 || at[-1] != ' ') return -1;
    /* The terminal uses cursor moves, not LF, between adjacent menu rows. */
    if (row[strlen(label)] != ' ' || at[strlen(address)] != ' ' || at >= cursor) return -1;
    const char *separator = strstr(row + strlen(label), ": ");
    if (separator && separator < at) return -1;
    protocol = at + strlen(address);
    protocol += strspn(protocol, " ");
    if (strncmp(protocol, "ssh ", 4u)) return -1;
    protocol += 4u;
    protocol += strspn(protocol, " ");
    return !strncmp(protocol, user, strlen(user)) && strchr(" \t\r\n", protocol[strlen(user)]) ? 1 : -1;
}

static int gate_wait(ssh_context *c, gate_stage step, const char *value) {
    char *raw = calloc(SSH_LOGIN_BYTES, 1), *plain = calloc(SSH_LOGIN_BYTES, 1);
    size_t size = 0;
    int responded = 0, ok = 0;
    const cdx_ssh_endpoint *target = &c->request->target;
    const ssh_secret *secret = step == GATE_ROOT ? &c->su_secret : &c->target_secret;
    if (!raw || !plain) goto done;
    for (unsigned int i = 0; i < SSH_POLLS && !stopped(c, 0); ++i) {
        int progress = read_terminal(c, raw, SSH_LOGIN_BYTES, &size);
        if (progress < 0) { c->result->error_kind = "prompt_channel_closed"; break; }
        if (!progress) { if (stopped(c, 1)) break; continue; }
        memcpy(plain, raw, size + 1u);
        cdx_terminal_text(plain);
        if (strstr(plain, "SSO_PERMISSION_DENIED")) { gate_failure(c, "bastion_access_denied"); break; }
        if (strstr(plain, "yes/no") || strstr(plain, "continue connecting")) { gate_failure(c, "host_key_required"); break; }
        if (step == GATE_MENU) {
            if (strstr(plain, ":{number}") && strstr(plain, "0/")) { ok = 1; break; }
            continue;
        }
        if (step == GATE_SELECT) {
            int match = gate_row(plain, value, target, c->target_secret.user);
            if (match < 0) { gate_failure(c, "asset_mismatch"); break; }
            if (match) { ok = 1; break; }
            continue;
        }
        if (step == GATE_UID) {
            char passed[80], denied[80];
            (void)snprintf(passed, sizeof(passed), "\nCDX_UID_%s:0\n", value);
            (void)snprintf(denied, sizeof(denied), "\nCDX_UID_%s:1\n", value);
            if (strstr(plain, passed)) { ok = 1; break; }
            if (strstr(plain, denied)) { gate_failure(c, "uid_not_root"); break; }
            continue;
        }
        const char *line = strrchr(plain, '\n');
        line = line ? line + 1u : plain;
        size_t n = strlen(line);
        if (strstr(line, "Verification code") || strstr(line, "验证码") || strstr(line, "one-time")) {
            gate_failure(c, "verification_required"); break;
        }
        if (strstr(line, "Permission denied") || strstr(line, "Authentication failure") || strstr(line, "认证失败")) {
            gate_failure(c, "authentication_rejected"); break;
        }
        if (cdx_prompt_suffix(line, n, "Password:") || cdx_prompt_suffix(line, n, "密码：") ||
            cdx_prompt_suffix(line, n, "密码:") || cdx_prompt_suffix(line, n, "口令：")) {
            if (responded) { gate_failure(c, "prompt_repeated"); break; }
            if (step == GATE_ASSET) {
                char expected[352];
                (void)snprintf(expected, sizeof(expected), "[%s@%s:%u] ", secret->user, target->host, target->port);
                if (!strstr(line, expected)) { gate_failure(c, "asset_mismatch"); break; }
            }
            if (!write_channel(c, secret->password, strlen(secret->password)) || !write_channel(c, "\r", 1)) break;
            responded = 1;
            size = 0;
            continue;
        }
        if (strchr(line, '@') && !strstr(line, "GateShell") &&
            (cdx_prompt_suffix(line, n, "#") || (step == GATE_ASSET && cdx_prompt_suffix(line, n, "$")))) {
            ok = 1; break;
        }
    }
done:
    if (!ok && !strcmp(c->result->status, "timed_out"))
        c->result->error_kind = responded ? "prompt_timeout_after_response" : "prompt_timeout";
    if (raw) { SecureZeroMemory(raw, SSH_LOGIN_BYTES); free(raw); }
    if (plain) { SecureZeroMemory(plain, SSH_LOGIN_BYTES); free(plain); }
    return ok;
}

static int gate_login(ssh_context *c, const char *token) {
    const char *index = c->request->interaction.asset_index;
    char line[256];
    index += strspn(index, "0");
    if (!gate_wait(c, GATE_MENU, NULL) || !write_channel(c, ":", 1)) return 0;
    for (unsigned int i = 0; i < 25u; ++i) if (stopped(c, 1)) return 0;
    c->result->stage = "asset_selection";
    if (!write_channel(c, index, strlen(index)) || !write_channel(c, "\r", 1) ||
        !gate_wait(c, GATE_SELECT, index)) return 0;
    c->result->asset_selected = 1;
    c->result->stage = "interactive_login";
    if (!write_channel(c, "\r", 1) || !gate_wait(c, GATE_ASSET, NULL)) return 0;
    c->result->target_authenticated = 1;
    c->result->stage = "elevation";
    if (strcmp(c->target_secret.user, "root") &&
        (!write_channel(c, "su - root\r", 10u) || !gate_wait(c, GATE_ROOT, NULL))) return 0;
    c->result->stage = "uid_check";
    (void)snprintf(line, sizeof(line),
        "test \"$(id -u)\" = 0; printf '\\n%%s%%s:%%d\\n' 'CDX_UID_' '%s' \"$?\"\r", token);
    if (!write_channel(c, line, strlen(line)) || !gate_wait(c, GATE_UID, token)) return 0;
    c->result->root_verified = 1;
    return 1;
}

static int run_interaction(ssh_context *context) {
    const cdx_ssh_request *request = context->request;
    const cdx_ssh_interaction *interaction = &request->interaction;
    cdx_ssh_result *result = context->result;
    char *selection = NULL, *command = NULL, *transcript = NULL;
    char token[33], ready[64], begin[64], end[64], line[256];
    unsigned char random[16];
    size_t size = 0, capacity = request->output_limit_bytes + 4096u;
    int rc, success = 0;
    cdx_ssh_endpoint su = {"127.0.0.1", 22u, "root", interaction->su_credential, "", "", 0, NULL};
    result->stage = "interactive_menu";
    if ((!gate(request) && !load_secret(context, &request->target, &context->target_secret)) ||
        !open_channel(context, context->bastion)) goto done;
    do {
        if (stopped(context, 0)) goto done;
        rc = libssh2_channel_request_pty_ex(context->channel, "xterm", 5u, NULL, 0, 160, 50, 1200, 1000);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc) goto done;
    do {
        if (stopped(context, 0)) goto done;
        rc = libssh2_channel_shell(context->channel);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (rc || BCryptGenRandom(NULL, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) goto done;
    for (size_t i = 0; i < sizeof(random); ++i) (void)snprintf(token + 2u*i, 3u, "%02x", (unsigned int)random[i]);
    if (gate(request)) {
        if (!gate_login(context, token)) goto done;
    } else {
        if (!wait_prompt(context, interaction->ready_prompt, "", NULL)) goto done;
        result->stage = "interactive_login";
        selection = selection_text(context);
        if (!selection || !write_channel(context, interaction->selection_prefix, strlen(interaction->selection_prefix))) goto done;
        if (*interaction->selection_prefix && stopped(context, 1)) goto done;
        if (!write_channel(context, selection, strlen(selection)) || !write_channel(context, "\r", 1) ||
            !wait_prompt(context, interaction->shell_prompt, interaction->password_prompt, context->target_secret.password)) goto done;
        if (*interaction->su_credential) {
            result->stage = "elevation";
            if (!load_secret(context, &su, &context->su_secret) || !write_channel(context, "su - root\n", 10u) ||
                !wait_prompt(context, interaction->root_prompt, interaction->su_password_prompt, context->su_secret.password)) goto done;
        }
    }
    result->stage = "interactive_ready";
    (void)snprintf(ready, sizeof(ready), "CDX_READY_%s", token);
    (void)snprintf(begin, sizeof(begin), "CDX_BEGIN_%s", token);
    (void)snprintf(end, sizeof(end), "CDX_DONE_%s:", token);
    /* Split tokens so an echoed command cannot impersonate its reply. */
    (void)snprintf(line, sizeof(line), "stty -echo && printf '\\n%%s%%s\\n' 'CDX_READY_' '%s'\n", token);
    if (!write_channel(context, line, strlen(line)) || !wait_prompt(context, ready, NULL, NULL)) goto done;
    command = (char *)calloc(CDX_SSH_MAX_SCRIPT + 1024u, 1);
    transcript = (char *)calloc(capacity, 1);
    if (!command || !transcript) goto done;
    (void)snprintf(command, CDX_SSH_MAX_SCRIPT + 1024u,
        "{ bash -s <<'CDX_EOF_%s'\nprintf '\\n%%s%%s\\n' 'CDX_BEGIN_' '%s'\n%s%s\nCDX_EOF_%s\ncdx_result=$?; printf '\\n%%s%%s:%%d\\n' 'CDX_DONE_' '%s' \"$cdx_result\"; }\n",
        token, token, request->require_root ? "test \"$(id -u)\" -eq 0 || exit 77\n" : "", request->script, token, token);
    result->stage = "execute"; result->remote_command_started = 1;
    if (!write_channel(context, command, strlen(command))) goto done;
    for (unsigned int poll = 0; poll < SSH_POLLS && !stopped(context, 0); ++poll) {
        const char *body;
        size_t length;
        int exit_code;
        int progress = read_terminal(context, transcript, capacity, &size);
        if (progress < 0) break;
        if (progress && cdx_terminal_result(transcript, begin, end, &body, &length, &exit_code)) {
            if (!append_output(context, 0, body, length)) break;
            result->exit_code = exit_code; result->exit_code_known = 1;
            result->status = exit_code ? "failed" : "completed"; result->message = "Interactive remote command exited; PTY output combines stdout and stderr";
            success = 1; break;
        }
        if (!progress && stopped(context, 1)) break;
    }
    if (!result->exit_code_known && !result->error_kind &&
        (!strcmp(result->status, "connection_error") || !strcmp(result->status, "timed_out")))
        result->error_kind = "completion_missing";
done:
    free(selection);
    if (command) { SecureZeroMemory(command, CDX_SSH_MAX_SCRIPT + 1024u); free(command); }
    if (transcript) { SecureZeroMemory(transcript, capacity); free(transcript); }
    return success;
}

static void clear_secret(ssh_secret *secret) {
    if (secret->password) { SecureZeroMemory(secret->password, strlen(secret->password)); free(secret->password); }
    if (secret->key) { SecureZeroMemory(secret->key, secret->key_size); free(secret->key); }
    SecureZeroMemory(secret, sizeof(*secret));
}

static void redact_output(cdx_ssh_result *result, const ssh_secret *secret) {
    size_t length = secret->password ? strlen(secret->password) : 0;
    unsigned char *buffers[2] = {result->stdout_data, result->stderr_data};
    size_t sizes[2] = {result->stdout_size, result->stderr_size};
    if (!length) return;
    for (size_t stream = 0; stream < 2u; ++stream)
        for (size_t i = 0; i + length <= sizes[stream]; ++i)
            if (!memcmp(buffers[stream] + i, secret->password, length)) memset(buffers[stream] + i, '*', length);
}

static void clear_request_secrets(ssh_context *context) {
    if (!context->request->sftp) {
        redact_output(context->result, &context->target_secret);
        redact_output(context->result, &context->bastion_secret);
        redact_output(context->result, &context->su_secret);
    }
    clear_secret(&context->target_secret); clear_secret(&context->bastion_secret); clear_secret(&context->su_secret);
}

/* Hash resolved endpoint fields, including the current key bytes or the vault's
   revision. No password, password digest or profile-owned pointer stays idle. */
static int endpoint_identity(ssh_context *context, const cdx_ssh_endpoint *endpoint,
                             ssh_secret *secret, cdx_file_sha256 *hash) {
    const char *fields[] = {endpoint->host, endpoint->host_key_sha256, endpoint->user, endpoint->credential,
                            endpoint->private_key_path, secret->user};
    if (!load_secret(context, endpoint, secret)) return 0;
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
        cdx_file_sha256_update(hash, (const unsigned char *)fields[i], strlen(fields[i]) + 1u);
    cdx_file_sha256_update(hash, (const unsigned char *)&endpoint->port, sizeof(endpoint->port));
    cdx_file_sha256_update(hash, (const unsigned char *)&secret->last_written, sizeof(secret->last_written));
    cdx_file_sha256_update(hash, (const unsigned char *)&secret->key_size, sizeof(secret->key_size));
    if (secret->key) cdx_file_sha256_update(hash, (const unsigned char *)secret->key, secret->key_size);
    return 1;
}

static int drop_idle(cdx_ssh_session *session, cdx_ssh_result *owner) {
    ssh_context *idle = session->idle;
    cdx_ssh_request request = {0};
    cdx_ssh_result result = {0};
    session->idle = NULL;
    idle->request = &request;
    idle->result = &result;
    result.cleanup_complete = 1;
    cdx_ssh_cleanup(idle);
    free(idle);
    libssh2_exit();
    if (!WSACleanup() && result.cleanup_complete) return 1;
    if (owner) {
        owner->cleanup_complete = 0;
        owner->stage = "connection_cleanup";
        owner->status = "cleanup_error";
        owner->message = "Could not completely release the previous SSH connection";
        owner->session_allocations_remaining = result.session_allocations_remaining;
    }
    return 0;
}

int cdx_ssh_session_expire(cdx_ssh_session *session, int force) {
    ssh_context *idle = session->idle;
    if (!idle) return 1;
    if (!force && GetTickCount64() < idle->expires) {
        char byte;
        int got = recv(idle->socket, &byte, 1, MSG_PEEK);
        if (got > 0 || (got < 0 && WSAGetLastError() == WSAEWOULDBLOCK)) return 1;
    }
    return drop_idle(session, NULL);
}

static int prepare_connection(ssh_context **current) {
    ssh_context *fresh = *current;
    const cdx_ssh_request *q = fresh->request;
    cdx_ssh_result *r = fresh->result;
    ssh_context *idle = q->session->idle;
    const char *proxy = q->proxy ? q->proxy : "auto";
    cdx_file_sha256 hash;
    int valid = 1;
    cdx_file_sha256_init(&hash);
    cdx_file_sha256_update(&hash, (const unsigned char *)q->route, strlen(q->route) + 1u);
    cdx_file_sha256_update(&hash, (const unsigned char *)proxy, strlen(proxy) + 1u);
    if (!strcmp(q->route, "jump")) {
        r->stage = "bastion_authentication";
        valid = endpoint_identity(fresh, &q->bastion, &fresh->bastion_secret, &hash);
    }
    if (valid) {
        r->stage = "target_authentication";
        valid = endpoint_identity(fresh, &q->target, &fresh->target_secret, &hash);
    }
    if (valid) cdx_file_sha256_finish(&hash, fresh->identity);
    SecureZeroMemory(&hash, sizeof(hash));
    if (!idle) return valid;
    if (!valid || GetTickCount64() >= idle->expires || strcmp(idle->identity, fresh->identity)) {
        return drop_idle(q->session, r) && valid;
    }
    /* The nonblocking callbacks refer to the original heap context. Transfer
       only this call's borrowed pointers and freshly loaded secrets to it. */
    q->session->idle = NULL;
    idle->request = q;
    idle->result = r;
    idle->deadline = fresh->deadline;
    idle->polls = 0;
    idle->target_secret = fresh->target_secret;
    idle->bastion_secret = fresh->bastion_secret;
    free(fresh);
    *current = idle;
    r->connection_reused = r->target_authenticated = r->target_host_key_verified = 1;
    r->host_key_type = host_key_type(idle->target);
    memcpy(r->host_key_sha256, q->target.host_key_sha256, sizeof(r->host_key_sha256));
    if (idle->bastion) {
        r->bastion_authenticated = r->bastion_host_key_verified = 1;
        r->bastion_host_key_type = host_key_type(idle->bastion);
        memcpy(r->bastion_host_key_sha256, q->bastion.host_key_sha256, sizeof(r->bastion_host_key_sha256));
    }
    r->proxy.status = "reused";
    r->proxy.cleanup_complete = 1;
    memcpy(r->proxy.selected_proxy, "direct", sizeof("direct"));
    return 1;
}

static int retain_connection(ssh_context *context) {
    const cdx_ssh_request *q = context->request;
    cdx_ssh_result *r = context->result;
    if (!r->cleanup_complete || !r->target_host_key_verified || !r->target_authenticated ||
        !r->proxy.cleanup_complete || strcmp(r->proxy.selected_proxy, "direct") || context->sftp_handle) return 0;
    for (unsigned int i = 0; i < 200u && !stopped(context, 0); ++i) {
        int rc = context->sftp ? libssh2_sftp_shutdown(context->sftp) : libssh2_channel_free(context->channel);
        if (rc == LIBSSH2_ERROR_EAGAIN) { Sleep(5); continue; }
        context->sftp = NULL;
        context->channel = NULL;
        if (rc || stopped(context, 0)) return 0;
        clear_request_secrets(context);
        context->expires = GetTickCount64() + q->reuse_ms;
        context->request = NULL;
        context->result = NULL;
        q->session->idle = context;
        r->connection_retained = 1;
        return 1;
    }
    return 0;
}

void cdx_ssh_cleanup(ssh_context *context) {
    uint64_t deadline = GetTickCount64() + 2000u;
    LIBSSH2_SESSION *sessions[2] = {context->target, context->bastion};
    if (context->socket != INVALID_SOCKET) (void)shutdown(context->socket, SD_BOTH);
    if (context->sftp_handle) {
        int rc = LIBSSH2_ERROR_EAGAIN;
        for (unsigned int poll = 0; poll < 200u && GetTickCount64() < deadline; ++poll) {
            rc = libssh2_sftp_close(context->sftp_handle);
            if (rc != LIBSSH2_ERROR_EAGAIN) { context->sftp_handle = NULL; break; }
            Sleep(5);
        }
        if (context->sftp_handle) context->result->cleanup_complete = 0;
    }
    if (context->sftp) {
        int rc = LIBSSH2_ERROR_EAGAIN;
        for (unsigned int poll = 0; poll < 200u && GetTickCount64() < deadline; ++poll) {
            rc = libssh2_sftp_shutdown(context->sftp);
            if (rc != LIBSSH2_ERROR_EAGAIN) break;
            Sleep(5);
        }
        if (rc) context->result->cleanup_complete = 0;
    }
    for (size_t i = 0; i < 2u; ++i) {
        int rc = 0;
        if (!sessions[i]) continue;
        for (unsigned int poll = 0; poll < 200u && GetTickCount64() < deadline; ++poll) {
            rc = libssh2_session_free(sessions[i]);
            if (rc != LIBSSH2_ERROR_EAGAIN) break;
            Sleep(5);
        }
        if (rc) context->result->cleanup_complete = 0;
    }
    if (context->socket != INVALID_SOCKET && closesocket(context->socket)) context->result->cleanup_complete = 0;
    clear_request_secrets(context);
    context->result->session_allocations_remaining += context->allocations;
    if (context->allocations) context->result->cleanup_complete = 0;
    if (context->result->proxy.status && !context->result->proxy.cleanup_complete) context->result->cleanup_complete = 0;
    cdx_wincng_clear_context();
}

static LIBSSH2_ALLOC_FUNC(session_allocate) {
    ssh_context *context = (ssh_context *)*abstract;
    void *allocation = malloc(count);
    if (allocation) ++context->allocations;
    return allocation;
}
static LIBSSH2_FREE_FUNC(session_release) {
    ssh_context *context = (ssh_context *)*abstract;
    if (ptr) { free(ptr); --context->allocations; }
}
static LIBSSH2_REALLOC_FUNC(session_resize) {
    ssh_context *context = (ssh_context *)*abstract;
    void *allocation;
    if (!count) { if (ptr) { free(ptr); --context->allocations; } return NULL; }
    allocation = realloc(ptr, count);
    if (allocation && !ptr) ++context->allocations;
    return allocation;
}

static int run_sftp(ssh_context *context) {
    const cdx_sftp_options *options = context->request->sftp;
    cdx_ssh_result *result = context->result;
    LIBSSH2_SFTP_HANDLE *handle = NULL;
    LIBSSH2_SFTP_ATTRIBUTES attributes;
    int rc, success = 0;
    result->stage = "sftp"; result->message = "SFTP operation did not complete";
    do {
        if (stopped(context, 0)) return 0;
        context->sftp = libssh2_sftp_init(context->target);
        rc = context->sftp ? 0 : libssh2_session_last_errno(context->target);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
    if (!context->sftp) return 0;
    if (options->local_path) return cdx_sftp_transfer(context);
    memset(&attributes, 0, sizeof(attributes));
    result->remote_command_started = 1;
    if (!strcmp(options->operation, "stat")) {
        do {
            if (stopped(context, 0)) return 0;
            rc = libssh2_sftp_stat(context->sftp, options->path, &attributes);
        } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
        if (rc == LIBSSH2_ERROR_EAGAIN) return 0;
        if (rc) goto remote_error;
        result->file_size = attributes.filesize; result->file_permissions = attributes.permissions;
        result->file_attribute_flags = attributes.flags;
        success = 1;
    } else {
        unsigned long flags = !strcmp(options->operation, "write") ?
            LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL : LIBSSH2_FXF_READ;
        do {
            if (stopped(context, 0)) return 0;
            handle = libssh2_sftp_open(context->sftp, options->path, flags, 0600);
            rc = handle ? 0 : libssh2_session_last_errno(context->target);
        } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
        if (!handle) {
            if (rc != LIBSSH2_ERROR_EAGAIN) goto remote_error;
            return 0;
        }
        context->sftp_handle = handle;
        if (!strcmp(options->operation, "read")) {
            libssh2_sftp_seek64(handle, options->offset);
            for (unsigned int poll = 0; poll < SSH_POLLS && result->stdout_size < options->read_bytes && !stopped(context, 0); ++poll) {
                ssize_t got = libssh2_sftp_read(handle, (char *)result->stdout_data + result->stdout_size,
                    options->read_bytes - result->stdout_size);
                if (got == LIBSSH2_ERROR_EAGAIN) { if (stopped(context, 1)) goto close_handle; }
                else if (got < 0) goto close_handle;
                else if (!got) { success = 1; break; }
                else { result->stdout_size += (size_t)got; result->transferred_bytes += (size_t)got; }
            }
            if (result->stdout_size == options->read_bytes) success = 1;
        } else {
            for (unsigned int poll = 0; poll < SSH_POLLS && result->transferred_bytes < options->data_size && !stopped(context, 0); ++poll) {
                ssize_t written = libssh2_sftp_write(handle, (const char *)options->data + result->transferred_bytes,
                    options->data_size - result->transferred_bytes);
                if (written == LIBSSH2_ERROR_EAGAIN || !written) { if (stopped(context, 1)) goto close_handle; }
                else if (written < 0) goto close_handle;
                else result->transferred_bytes += (size_t)written;
            }
            success = result->transferred_bytes == options->data_size;
        }
close_handle:
        do {
            if (stopped(context, 0)) { success = 0; break; }
            rc = libssh2_sftp_close(handle);
            if (rc != LIBSSH2_ERROR_EAGAIN) context->sftp_handle = NULL;
        } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(context, 1));
        if (rc) success = 0;
    }
    if (!success) return 0;
    result->remote_result_known = 1; result->status = "completed";
    result->message = "SFTP operation completed; reads are bounded ranges, writes create exclusively";
    return 1;
remote_error:
    result->sftp_error = libssh2_sftp_last_error(context->sftp);
    if (rc == LIBSSH2_ERROR_SFTP_PROTOCOL && result->sftp_error != LIBSSH2_FX_OK) {
        result->remote_result_known = 1;
        result->status = "sftp_error"; result->message = "SFTP server rejected the operation";
    }
    return 0;
}
