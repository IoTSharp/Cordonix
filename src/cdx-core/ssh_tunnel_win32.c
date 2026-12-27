#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "ssh_win32_internal.h"
#include "ssh_client.h"
#include <stdio.h>
#include <bcrypt.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PEERS 8u
typedef struct tunnel_peer {
    SOCKET socket;
    LIBSSH2_CHANNEL *channel;
    char up[16384], down[16384];
    int u, v, uoff, voff, eof, sent_eof;
    unsigned int origin_port;
    uint64_t open_deadline, close_deadline;
} tunnel_peer;

typedef struct system_forward {
    const char *args[48];
    size_t count;
    uint32_t timeout_ms;
    cdx_process_watch watch;
    cdx_exec_result client;
} system_forward;

struct cdx_ssh_tunnel {
    ssh_context *ssh;
    cdx_ssh_request lifetime;
    cdx_ssh_result cleanup;
    cdx_ssh_tunnel_info info;
    system_forward *system;
    tunnel_peer *peers;
    HANDLE stop, worker;
    SOCKET listener;
    uint64_t expires;
    volatile LONG forwarding, connections, failures, stopped;
};

static int running(cdx_ssh_tunnel *t) {
    return GetTickCount64() < t->expires && WaitForSingleObject(t->stop, 0) == WAIT_TIMEOUT;
}


enum step { IDLE, PROGRESS, CLOSED, BROKEN };

/* Each channel owns its pending slices. An EAGAIN write must retain both
   its original address and its length. All libssh2 calls run on one worker. */
static enum step relay_step(tunnel_peer *p) {
    enum step state = IDLE;
    if (!p->u && !p->eof) {
        int got = recv(p->socket, p->up, sizeof(p->up), 0);
        if (got > 0) { p->u = got; p->uoff = 0; state = PROGRESS; }
        else if (!got) p->eof = 1;
        else if (WSAGetLastError() != WSAEWOULDBLOCK) return BROKEN;
    }
    if (p->u) {
        ssize_t wrote = libssh2_channel_write(p->channel, p->up + p->uoff, (size_t)p->u);
        if (wrote > 0) { p->uoff += (int)wrote; p->u -= (int)wrote; state = PROGRESS; }
        else if (wrote < 0 && wrote != LIBSSH2_ERROR_EAGAIN) return BROKEN;
    } else if (p->eof && !p->sent_eof) {
        int rc = libssh2_channel_send_eof(p->channel);
        if (!rc) p->sent_eof = 1;
        else if (rc != LIBSSH2_ERROR_EAGAIN) return BROKEN;
    }
    if (!p->v) {
        ssize_t got = libssh2_channel_read(p->channel, p->down, sizeof(p->down));
        if (got > 0) { p->v = (int)got; p->voff = 0; state = PROGRESS; }
        else if (libssh2_channel_eof(p->channel)) return CLOSED;
        else if (got < 0 && got != LIBSSH2_ERROR_EAGAIN) return BROKEN;
    }
    if (p->v) {
        int wrote = send(p->socket, p->down + p->voff, p->v, 0);
        if (wrote > 0) { p->voff += wrote; p->v -= wrote; state = PROGRESS; }
        else if (!wrote || WSAGetLastError() != WSAEWOULDBLOCK) return BROKEN;
    }
    return state;
}

/* libssh2 has one outstanding direct-tcpip open per session. Keep its
   arguments stable while other established channels continue to move data. */
static int advance_open(cdx_ssh_tunnel *t, tunnel_peer **opening, tunnel_peer *available) {
    tunnel_peer *p = *opening;
    if (!p) {
        struct sockaddr_in origin;
        int size = sizeof(origin);
        u_long nonblocking = 1;
        SOCKET peer;
        if (!available) return 1;
        peer = accept(t->listener, (struct sockaddr *)&origin, &size);
        if (peer == INVALID_SOCKET) return WSAGetLastError() == WSAEWOULDBLOCK;
        if (ioctlsocket(peer, FIONBIO, &nonblocking)) {
            if (closesocket(peer)) t->cleanup.cleanup_complete = 0;
            InterlockedIncrement(&t->failures);
            return 1;
        }
        p = *opening = available;
        p->socket = peer;
        p->origin_port = ntohs(origin.sin_port);
        p->open_deadline = GetTickCount64() + 10000u;
    }
    if (GetTickCount64() >= p->open_deadline) return 0;
    p->channel = libssh2_channel_direct_tcpip_ex(t->ssh->target, t->info.remote_host,
        (int)t->info.remote_port, "127.0.0.1", (int)p->origin_port);
    if (!p->channel) {
        int rc = libssh2_session_last_errno(t->ssh->target);
        if (rc == LIBSSH2_ERROR_EAGAIN) return 1;
        if (closesocket(p->socket)) t->cleanup.cleanup_complete = 0;
        *opening = NULL;
        InterlockedIncrement(&t->failures);
        return rc == LIBSSH2_ERROR_CHANNEL_FAILURE;
    }
    *opening = NULL;
    InterlockedIncrement(&t->connections);
    InterlockedIncrement(&t->forwarding);
    return 1;
}

static DWORD WINAPI tunnel_worker(void *raw) {
    cdx_ssh_tunnel *t = raw;
    tunnel_peer *opening = NULL;
    for (unsigned int pass = 0; pass < 2000000u && running(t); ++pass) {
        int progress = 0;
        tunnel_peer *available = NULL;
        for (unsigned int i = 0; i < MAX_PEERS && running(t); ++i) {
            tunnel_peer *p = &t->peers[i];
            if (!p->channel) { available = p; continue; }
            if (!p->close_deadline) {
                enum step state = relay_step(p);
                if (state == IDLE) continue;
                progress = 1;
                if (state == PROGRESS) continue;
                if (state == BROKEN) InterlockedIncrement(&t->failures);
                if (closesocket(p->socket)) t->cleanup.cleanup_complete = 0;
                InterlockedDecrement(&t->forwarding);
                p->close_deadline = GetTickCount64() + 2000u;
            }
            int rc = libssh2_channel_free(p->channel);
            if (!rc) { memset(p, 0, sizeof(*p)); available = p; }
            else if (rc != LIBSSH2_ERROR_EAGAIN || GetTickCount64() >= p->close_deadline) goto done;
        }
        if (!advance_open(t, &opening, available)) break;
        if (!progress) {
            char byte;
            int got = recv(t->ssh->socket, &byte, 1, MSG_PEEK);
            if (!got || (got < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) break;
            if (WaitForSingleObject(t->stop, opening || t->forwarding ? 5 : 25) != WAIT_TIMEOUT) break;
        }
    }
done:
    InterlockedExchange(&t->stopped, 1);
    if (opening && closesocket(opening->socket)) t->cleanup.cleanup_complete = 0;
    if (closesocket(t->listener)) t->cleanup.cleanup_complete = 0;
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        tunnel_peer *p = &t->peers[i];
        if (p->channel && !p->close_deadline && closesocket(p->socket)) t->cleanup.cleanup_complete = 0;
    }
    cdx_ssh_cleanup(t->ssh);
    return 0;
}

static cdx_ssh_tunnel *reserve_port(const cdx_ssh_forward *f, cdx_ssh_result *result) {
    static const char hex[] = "0123456789abcdef";
    cdx_ssh_tunnel *t = calloc(1, sizeof(*t));
    struct sockaddr_in address = {0};
    int size = sizeof(address);
    unsigned char token[16];
    BOOL exclusive = TRUE;
    u_long nonblocking = 1;
    result->stage = "listen";
    result->status = "listen_error";
    result->message = "Could not reserve the loopback port";
    if (!t) return NULL;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons((unsigned short)f->local_port);
    t->listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    t->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (t->listener == INVALID_SOCKET || !t->stop ||
        BCryptGenRandom(NULL, token, sizeof(token), BCRYPT_USE_SYSTEM_PREFERRED_RNG) ||
        setsockopt(t->listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&exclusive, sizeof(exclusive)) ||
        ioctlsocket(t->listener, FIONBIO, &nonblocking) ||
        bind(t->listener, (const struct sockaddr *)&address, sizeof(address)) ||
        getsockname(t->listener, (struct sockaddr *)&address, &size)) {
        if (t->listener != INVALID_SOCKET) closesocket(t->listener);
        if (t->stop) CloseHandle(t->stop);
        free(t);
        return NULL;
    }
    for (size_t i = 0; i < sizeof(token); ++i) {
        t->info.id[i * 2] = hex[token[i] >> 4];
        t->info.id[i * 2 + 1] = hex[token[i] & 15u];
    }
    strcpy_s(t->info.remote_host, sizeof(t->info.remote_host), f->remote_host);
    t->info.remote_port = f->remote_port;
    t->info.local_port = ntohs(address.sin_port);
    t->cleanup.cleanup_complete = 1;
    return t;
}

int cdx_tunnel_start(ssh_context *context) {
    const cdx_ssh_request *request = context->request;
    cdx_ssh_result *result = context->result;
    cdx_ssh_tunnel *t = reserve_port(request->forward, result);
    if (!t) return 0;
    t->peers = calloc(MAX_PEERS, sizeof(*t->peers));
    t->expires = GetTickCount64() + request->forward->ttl_ms;
    if (!t->peers || listen(t->listener, MAX_PEERS) || stopped(context, 0)) goto failed;
    /* No request JSON, authentication material or caller cancel handle survives the handoff. */
    t->ssh = context;
    context->request = &t->lifetime;
    context->result = &t->cleanup;
    t->worker = CreateThread(NULL, 0, tunnel_worker, t, 0, NULL);
    if (!t->worker) {
        context->request = request;
        context->result = result;
        goto failed;
    }
    result->tunnel = t;
    result->status = "completed";
    result->message = "Authenticated SSH session listening on IPv4 loopback";
    return 1;
failed:
    closesocket(t->listener);
    CloseHandle(t->stop);
    free(t->peers);
    free(t);
    return 0;
}

/* Check the owning PID as well as the exact address. A connect test could
   hit a different process or dispatch a connection to the remote service. */
static int system_listener(cdx_ssh_tunnel *t, unsigned int *connections) {
    DWORD pid = (DWORD)InterlockedCompareExchange(&t->system->watch.pid, 0, 0);
    DWORD size = sizeof(MIB_TCPTABLE_OWNER_PID);
    MIB_TCPTABLE_OWNER_PID *rows;
    int found = 0;
    *connections = 0;
    if (!pid) return 0;
    if (GetExtendedTcpTable(NULL, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != ERROR_INSUFFICIENT_BUFFER ||
        size < sizeof(*rows) || size > 4u * 1024u * 1024u) return -1;
    rows = malloc(size);
    if (!rows) return -1;
    if (GetExtendedTcpTable(rows, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR ||
        rows->dwNumEntries > 65536u) found = -1;
    else for (DWORD i = 0; i < rows->dwNumEntries; ++i) {
        MIB_TCPROW_OWNER_PID *row = &rows->table[i];
        if (row->dwOwningPid != pid || row->dwLocalAddr != htonl(INADDR_LOOPBACK) ||
            ntohs((unsigned short)row->dwLocalPort) != t->info.local_port) continue;
        if (row->dwState == MIB_TCP_STATE_LISTEN) found = 1;
        if (row->dwState == MIB_TCP_STATE_ESTAB) ++*connections;
    }
    free(rows);
    return found;
}

static DWORD WINAPI system_worker(void *raw) {
    cdx_ssh_tunnel *t = raw;
    system_forward *f = t->system;
    cdx_exec_request process = {0};
    process.cancel_event = t->stop;
    process.timeout_ms = f->timeout_ms;
    process.output_limit_bytes = 65536u;
    cdx_openssh_watch(f->args, f->count, &process, &f->client, &f->watch);
    t->cleanup.cleanup_complete = f->client.cleanup_complete;
    return 0;
}

static void free_system(system_forward *f) {
    if (!f) return;
    for (size_t i = 0; i < f->count; ++i) free((void *)f->args[i]);
    cdx_result_free(&f->client);
    free(f);
}

/* -L requires ClearAllForwardings=no. Reject extra config-provided listeners
   before login. Configuration must be trusted and stable for the entire call. */
static int forward_config(const cdx_ssh_request *request, const char **args, size_t n, cdx_ssh_result *result) {
    cdx_exec_request process = {0};
    cdx_exec_result client;
    int ok;
    process.timeout_ms = request->timeout_ms;
    process.output_limit_bytes = 65536u;
    process.cancel_event = request->cancellation;
    args[n++] = "-G";
    args[n++] = "--";
    args[n++] = request->target.host;
    cdx_result_init(&client);
    cdx_openssh_run(args, n, &process, &client, NULL);
    result->stage = "openssh_config";
    result->cleanup_complete = client.cleanup_complete;
    ok = client.status == CDX_COMPLETED && client.cleanup_complete && client.stdout_bytes.size;
    if (ok) {
        const char *line = (const char *)client.stdout_bytes.data;
        for (size_t i = 0; i < 65536u && *line; ++i) {
            if (!strncmp(line, "localforward ", 13u) || !strncmp(line, "remoteforward ", 14u) ||
                !strncmp(line, "dynamicforward ", 15u)) { ok = 0; break; }
            line = strchr(line, '\n');
            if (!line) break;
            ++line;
        }
        if (!ok) {
            result->status = "validation_error";
            result->message = "Use a trusted OpenSSH profile without other configured forwards";
        }
    } else {
        result->status = client.status == CDX_FAILED ? "openssh_error" :
            client.status == CDX_COMPLETED ? "execution_error" : cdx_status_name(client.status);
        result->message = "Could not check the effective OpenSSH configuration";
    }
    cdx_result_free(&client);
    return ok;
}

void cdx_openssh_tunnel(const cdx_ssh_request *request, const char **args, size_t n, cdx_ssh_result *result) {
    const cdx_ssh_forward *f = request->forward;
    uint64_t started = GetTickCount64(), deadline = started + request->timeout_ms, now;
    char mapping[320];
    WSADATA wsa;
    cdx_ssh_tunnel *t = NULL;
    system_forward *owner;
    args[n++] = "-N";
    args[n++] = "-oExitOnForwardFailure=yes";
    args[n++] = "-oGatewayPorts=no";
    args[n++] = "-oClearAllForwardings=no";
    if (!forward_config(request, args, n, result)) goto done;
    result->status = "execution_error";
    result->message = "Cannot initialize the OpenSSH listener";
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) goto done;
    t = reserve_port(f, result);
    if (!t) goto failed;
    owner = calloc(1, sizeof(*owner));
    t->system = owner;
    t->info.openssh = 1;
    if (!owner) goto failed;
    cdx_result_init(&owner->client);
    if (snprintf(mapping, sizeof(mapping), strchr(f->remote_host, ':') ?
        "127.0.0.1:%u:[%s]:%u" : "127.0.0.1:%u:%s:%u", t->info.local_port, f->remote_host, f->remote_port) < 0) goto failed;
    args[n++] = "-L";
    args[n++] = mapping;
    args[n++] = "--";
    args[n++] = request->target.host;
    if (n > sizeof(owner->args) / sizeof(owner->args[0])) goto failed;
    for (size_t i = 0; i < n; ++i) {
        owner->args[i] = _strdup(args[i]);
        if (!owner->args[i]) goto failed;
        ++owner->count;
    }
    if (closesocket(t->listener)) goto failed;
    t->listener = INVALID_SOCKET;
    now = GetTickCount64();
    if (now >= deadline) { result->status = "timed_out"; goto failed; }
    owner->timeout_ms = (unsigned int)(deadline - now);
    owner->watch.lease_ms = f->ttl_ms;
    t->worker = CreateThread(NULL, 0, system_worker, t, 0, NULL);
    if (!t->worker) goto failed;
    result->stage = "openssh_forward";
    result->status = "timed_out";
    result->message = "OpenSSH did not establish its loopback listener in time";
    for (unsigned int i = 0; i < request->timeout_ms / 20u + 2u && GetTickCount64() < deadline; ++i) {
        unsigned int connections;
        if (request->cancellation && WaitForSingleObject(request->cancellation, 0) == WAIT_OBJECT_0) {
            result->status = "cancelled"; result->message = "OpenSSH tunnel setup cancelled"; break;
        }
        if (WaitForSingleObject(t->worker, 20) == WAIT_OBJECT_0) {
            result->status = owner->client.status == CDX_TIMED_OUT ? "timed_out" : "openssh_error";
            result->error_kind = cdx_openssh_diagnostic(owner->client.stderr_bytes.data);
            result->client_exit_known = owner->client.exit_code_known;
            result->client_exit_code = owner->client.exit_code;
            result->message = "OpenSSH exited before its loopback listener was ready";
            break;
        }
        if (system_listener(t, &connections) != 1 || WaitForSingleObject(t->worker, 0) != WAIT_TIMEOUT) continue;
        now = GetTickCount64();
        if (now >= deadline) break;
        t->expires = now + f->ttl_ms;
        InterlockedExchange64(&owner->watch.expires, (LONG64)t->expires);
        result->target_host_key_verified = result->target_authenticated = 1;
        result->status = "completed";
        result->message = "Verified the loopback listener belongs to the owned OpenSSH client";
        result->tunnel = t;
        goto done;
    }
    result->cleanup_complete = cdx_ssh_tunnel_close(&t);
    if (t) result->tunnel = t;
    goto done;
failed:
    if (t) {
        if (t->listener != INVALID_SOCKET) closesocket(t->listener);
        CloseHandle(t->stop);
        free_system(t->system);
        free(t);
    }
    WSACleanup();
done:
    result->elapsed_ms = GetTickCount64() - started;
}

void cdx_ssh_tunnel_inspect(cdx_ssh_tunnel *t, cdx_ssh_tunnel_info *info) {
    uint64_t now = GetTickCount64();
    int finished = WaitForSingleObject(t->worker, 0) == WAIT_OBJECT_0;
    *info = t->info;
    info->active = !finished && running(t) && !InterlockedCompareExchange(&t->stopped, 0, 0);
    info->count_known = 1;
    if (t->system && info->active) {
        int listener = system_listener(t, &info->active_connections);
        info->count_known = listener >= 0;
        if (listener == 0) info->active = 0;
    } else if (!t->system && info->active)
        info->active_connections = (unsigned int)InterlockedCompareExchange(&t->forwarding, 0, 0);
    info->forwarding = info->active && info->active_connections != 0;
    info->connections = (unsigned int)InterlockedCompareExchange(&t->connections, 0, 0);
    info->failures = (unsigned int)InterlockedCompareExchange(&t->failures, 0, 0);
    info->remaining_ms = info->active && t->expires > now ? t->expires - now : 0;
    info->cleanup_complete = finished && t->cleanup.cleanup_complete;
}

int cdx_ssh_tunnel_close(cdx_ssh_tunnel **slot) {
    cdx_ssh_tunnel *t = *slot;
    int clean;
    if (!t) return 1;
    SetEvent(t->stop);
    if (WaitForSingleObject(t->worker, 3500) != WAIT_OBJECT_0) return 0;
    clean = t->cleanup.cleanup_complete;
    /* Only the serialized session owner changes libssh2's global init count. */
    if (t->system) free_system(t->system);
    else libssh2_exit();
    if (WSACleanup()) clean = 0;
    CloseHandle(t->worker);
    CloseHandle(t->stop);
    free(t->peers);
    free(t->ssh);
    free(t);
    *slot = NULL;
    return clean;
}

int cdx_ssh_session_clear(cdx_ssh_session *session) {
    int clean;
    for (size_t i = 0; i < CDX_SSH_MAX_TUNNELS; ++i)
        if (session->slots[i]) SetEvent(session->slots[i]->stop);
    clean = cdx_ssh_session_expire(session, 1);
    for (size_t i = 0; i < CDX_SSH_MAX_TUNNELS; ++i)
        if (!cdx_ssh_tunnel_close(&session->slots[i])) clean = 0;
    return clean;
}
