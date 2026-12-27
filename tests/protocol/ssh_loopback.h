/* test_ssh.py supplies a temporary server and public host trust rows. */
#include "gateshell_loopback.h"
static int openssh_call(wire_client *client, const char *target, const char *hosts, const char *fields,
                        const char *status, const char *outcome, cdx_json *data) {
    cdx_json_output args;
    int valid;
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"backend\":\"openssh\",\"action\":\"execute\",\"target\":");
    cdx_json_raw(&args, target);
    cdx_json_raw(&args, ",\"known_hosts_path\":");
    cdx_json_raw(&args, hosts);
    cdx_json_raw(&args, ","); cdx_json_raw(&args, fields); cdx_json_raw(&args, "}");
    if (!strcmp(status, "cancelled")) {
        static const char cancel[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":880}}\n";
        cdx_json response = {0};
        valid = !args.failed && wire_tool_send(client, "ssh", args.data, 880);
        Sleep(250);
        valid = valid && wire_send(client, cancel, sizeof(cancel) - 1u) && wire_read(client, &response) &&
            number_is(&response, "id", 880) && wire_tool_data(&response, data);
        cdx_json_free(&response);
    } else valid = !args.failed && tool_call(client, "ssh", args.data, total + 2u, data);
    valid = valid &&
        string_is(data, 0, "backend", "openssh") && string_is(data, 0, "status", status) &&
        string_is(data, 0, "remote_outcome", outcome) && bool_is(data, "cleanup_complete", 1);
    if (!valid) {
        int message = cdx_json_get(data, 0, "message"), err = cdx_json_get(data, 0, "stderr");
        if (message >= 0 && data->nodes[message].type == CDX_JSON_STRING)
            fprintf(stderr, "SSH fixture: %.180s\n", data->nodes[message].string);
        if (err >= 0 && data->nodes[err].type == CDX_JSON_STRING)
            fprintf(stderr, "OpenSSH fixture: %.180s\n", data->nodes[err].string);
    }
    cdx_json_output_free(&args);
    return valid;
}

static int profile_call(wire_client *client, const char *profiles, const char *name, const char *fields, cdx_json *data) {
    cdx_json_output args;
    int ok;
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"profiles_path\":"); cdx_json_raw(&args, profiles);
    cdx_json_raw(&args, ",\"profile\":"); cdx_json_quote(&args, name, strlen(name));
    cdx_json_raw(&args, ","); cdx_json_raw(&args, fields); cdx_json_raw(&args, "}");
    ok = !args.failed && tool_call(client, "ssh", args.data, total + 2u, data);
    cdx_json_output_free(&args);
    return ok;
}

static int by_id(wire_client *client, const char *action, const char *id, cdx_json *data) {
    char fields[180];
    int n = snprintf(fields, sizeof(fields), "{\"action\":\"tunnel_%s\",\"tunnel_id\":\"%s\"}", action, id);
    return n > 0 && (size_t)n < sizeof(fields) && tool_call(client, "ssh", fields, total + 2u, data);
}

static int round_trip(SOCKET from, SOCKET to, unsigned char tag) {
    char bytes[4] = {(char)tag, 0, '\n', '\xff'}, copy[4];
    int received = 0;
    if (send(from, bytes, sizeof(bytes), 0) != (int)sizeof(bytes)) return 0;
    for (int i = 0; i < 4 && received < 4 && GetTickCount64() < deadline; ++i) {
        fd_set readers;
        struct timeval wait = {2, 0};
        FD_ZERO(&readers); FD_SET(to, &readers);
        if (select(0, &readers, NULL, NULL, &wait) != 1) return 0;
        int got = recv(to, copy + received, 4 - received, 0);
        if (got <= 0) return 0;
        received += got;
    }
    return received == 4 && !memcmp(bytes, copy, sizeof(bytes));
}

static void concurrent_forward(wire_client *client, const char *profiles, const char *name, int pilot) {
    struct sockaddr_in target = {0}, local;
    SOCKET listener = INVALID_SOCKET, front[2] = {INVALID_SOCKET,INVALID_SOCKET}, back[2] = {INVALID_SOCKET,INVALID_SOCKET};
    char args[300], id[33] = {0};
    cdx_json data = {0};
    int length = sizeof(target), valid = 0, count = pilot ? 1 : 2, node, port;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2), &wsa)) { record("Initialize TCP fixture", 0); return; }
    target.sin_family = AF_INET;
    target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET || bind(listener, (struct sockaddr *)&target, sizeof(target)) ||
        getsockname(listener, (struct sockaddr *)&target, &length) || listen(listener, 2)) goto done;
    snprintf(args, sizeof(args), "\"action\":\"tunnel_create\",\"remote_host\":\"127.0.0.1\","
        "\"remote_port\":%u,\"timeout_ms\":7000,\"ttl_ms\":20000", (unsigned)ntohs(target.sin_port));
    if (!profile_call(client, profiles, name, args, &data)) goto done;
    node = cdx_json_get(&data, 0, "tunnel_id");
    port = cdx_json_get(&data, 0, "local_port");
    if (node < 0 || !data.nodes[node].string || strlen(data.nodes[node].string) != 32u || port < 0 ||
        !bool_is(&data, "target_authenticated", 1) || !bool_is(&data, "active", 1) ||
        !string_is(&data, 0, "backend", !strcmp(name, "system") ? "openssh" : "native")) {
        int status = cdx_json_get(&data, 0, "status"), message = cdx_json_get(&data, 0, "message");
        fprintf(stderr, "Tunnel %s: %s %.120s\n", name, status < 0 ? "?" : data.nodes[status].string,
            message < 0 ? "?" : data.nodes[message].string);
        goto done;
    }
    memcpy(id, data.nodes[node].string, sizeof(id));
    local = target;
    local.sin_port = htons((unsigned short)data.nodes[port].number);
    cdx_json_free(&data);
    for (int i = 0; i < count && GetTickCount64() < deadline; ++i) {
        fd_set readers;
        struct timeval wait = {3, 0};
        front[i] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (front[i] == INVALID_SOCKET || connect(front[i], (struct sockaddr *)&local, sizeof(local))) goto done;
        FD_ZERO(&readers); FD_SET(listener, &readers);
        if (select(0, &readers, NULL, NULL, &wait) != 1) goto done;
        back[i] = accept(listener, NULL, NULL);
        if (back[i] == INVALID_SOCKET || !round_trip(front[i], back[i], (unsigned char)(7 + i))) goto done;
    }
    valid = by_id(client, "check", id, &data) && bool_is(&data, "forwarding", 1) &&
        number_is(&data, "active_connections", (unsigned)count);
    cdx_json_free(&data);
    for (int i = count - 1; valid && i >= 0; --i)
        valid = GetTickCount64() < deadline && round_trip(back[i], front[i], (unsigned char)(21 + i));
    if (valid && count == 2) {
        closesocket(front[1]); front[1] = INVALID_SOCKET;
        valid = round_trip(front[0], back[0], 37) && round_trip(back[0], front[0], 38);
    }
    valid = valid && by_id(client, "close", id, &data) && bool_is(&data, "cleanup_complete", 1);
done:
    cdx_json_free(&data);
    if (listener != INVALID_SOCKET) closesocket(listener);
    for (int i = 0; i < 2; ++i) {
        if (front[i] != INVALID_SOCKET) closesocket(front[i]);
        if (back[i] != INVALID_SOCKET) closesocket(back[i]);
    }
    WSACleanup();
    record(!strcmp(name, "system") ? "OpenSSH independent TCP streams and active close" :
        "Native independent TCP streams and active close", valid);
}

static void system_listener_cases(wire_client *client, const char *target, const char *empty, const char *profiles) {
    cdx_json_output args;
    cdx_json data = {0};
    char id[33] = {0};
    int node, valid;
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"action\":\"tunnel_create\",\"remote_host\":\"127.0.0.1\",\"remote_port\":22,"
        "\"timeout_ms\":5000,\"target\":");
    cdx_json_raw(&args, target);
    cdx_json_raw(&args, ",\"known_hosts_path\":");
    cdx_json_raw(&args, empty); cdx_json_raw(&args, "}");
    valid = !args.failed && tool_call(client, "ssh", args.data, total + 2u, &data);
    record("OpenSSH listener cannot start with an untrusted host key", valid &&
        string_is(&data, 0, "status", "openssh_error") && string_is(&data, 0, "error_kind", "host_key_untrusted") &&
        bool_is(&data, "cleanup_complete", 1) && cdx_json_get(&data, 0, "tunnel_id") < 0);
    cdx_json_free(&data);
    cdx_json_output_free(&args);
    valid = profile_call(client, profiles, "system",
        "\"action\":\"tunnel_create\",\"remote_host\":\"127.0.0.1\",\"remote_port\":22,"
        "\"timeout_ms\":5000,\"ttl_ms\":1000", &data);
    node = valid ? cdx_json_get(&data, 0, "tunnel_id") : -1;
    valid = node >= 0 && data.nodes[node].string && strlen(data.nodes[node].string) == 32u;
    if (valid) memcpy(id, data.nodes[node].string, sizeof(id));
    cdx_json_free(&data);
    if (valid) Sleep(1200);
    valid = valid && by_id(client, "check", id, &data) && string_is(&data, 0, "status", "inactive");
    cdx_json_free(&data);
    record("OpenSSH lease ends without an application connection", valid && by_id(client, "close", id, &data) &&
        bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&data);
}

static void handshake_samples(wire_client *client, const char *target, int pilot) {
    cdx_json_output args;
    unsigned int completed = 0, failed = 0, count = pilot ? 1u : 64u;
    char count_text[16];
    DWORD count_length;
    if (!pilot) {
        count_length = GetEnvironmentVariableA("CDX_SSH_PROBE_COUNT", count_text, sizeof(count_text));
        if (count_length && count_length < sizeof(count_text)) {
            char *end_text = NULL;
            unsigned long requested = strtoul(count_text, &end_text, 10);
            if (end_text && *end_text == 0 && requested >= 1u && requested <= 512u)
                count = (unsigned int)requested;
        }
    }
    ULONGLONG end = GetTickCount64() + 35000u;
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"action\":\"probe\",\"proxy\":\"direct\",\"timeout_ms\":1800,\"target\":");
    cdx_json_raw(&args, target); cdx_json_raw(&args, "}");
    for (unsigned int i = 0; i < count && GetTickCount64() < end && GetTickCount64() < deadline; ++i) {
        cdx_json data = {0};
        int ok = !args.failed && tool_call(client, "ssh", args.data, 7100u + i, &data);
        int kex = cdx_json_get(&data, 0, "kex_method"), host = cdx_json_get(&data, 0, "host_key_method");
        int ms = cdx_json_get(&data, 0, "handshake_ms"), calls = cdx_json_get(&data, 0, "handshake_calls");
        int rc = cdx_json_get(&data, 0, "libssh2_error");
        int detail = cdx_json_get(&data, 0, "libssh2_message");
        int cng_api = cdx_json_get(&data, 0, "cng_api");
        int cng_status = cdx_json_get(&data, 0, "cng_status");
        int negotiation = cdx_json_get(&data, 0, "libssh2_negotiation");
        int exchange_hash = cdx_json_get(&data, 0, "libssh2_exchange_hash");
        ok = ok && string_is(&data, 0, "status", "completed") && bool_is(&data, "cleanup_complete", 1) &&
            bool_is(&data, "target_authenticated", 0) && string_is(&data, 0, "remote_outcome", "not_run") &&
            kex >= 0 && data.nodes[kex].string && host >= 0 && data.nodes[host].string &&
            ms >= 0 && calls >= 0 && data.nodes[calls].number >= 1;
        if (ok) ++completed; else ++failed;
        if (!ok || !(i % 16u))
            printf("Handshake sample %u: kex=%s host=%s ms=%.0f calls=%.0f code=%.0f detail=%s cng=%s/%.0f negotiation=%s\n", i+1u,
                kex >= 0 && data.nodes[kex].string ? data.nodes[kex].string : "none",
                host >= 0 && data.nodes[host].string ? data.nodes[host].string : "none",
                ms >= 0 ? data.nodes[ms].number : 0, calls >= 0 ? data.nodes[calls].number : 0,
                rc >= 0 ? data.nodes[rc].number : 0,
                detail >= 0 && data.nodes[detail].type == CDX_JSON_STRING ? data.nodes[detail].string : "none",
                cng_api >= 0 && data.nodes[cng_api].type == CDX_JSON_STRING ? data.nodes[cng_api].string : "none",
                cng_status >= 0 && data.nodes[cng_status].type == CDX_JSON_NUMBER ? data.nodes[cng_status].number : 0,
                negotiation >= 0 && data.nodes[negotiation].type == CDX_JSON_STRING ? data.nodes[negotiation].string : "none");
        if (exchange_hash >= 0 && data.nodes[exchange_hash].type == CDX_JSON_STRING)
            printf("Handshake hash sample %u: %s\n", i + 1u, data.nodes[exchange_hash].string);
        cdx_json_free(&data);
        Sleep(15);
    }
    cdx_json_output_free(&args);
    printf("Independent probes: %u completed, %u failed\n", completed, failed);
    record("Independent handshake samples have negotiated metadata and no login", completed == count);
}

static void tunnel_loopback(wire_client *client, const char *target, const char *profiles, int pilot) {
    char fields[350], id[33], pin[65];
    cdx_json peer = {0}, data = {0};
    int valid = cdx_json_parse(&peer, target, strlen(target));
    int port = valid ? cdx_json_get(&peer, 0, "port") : -1;
    unsigned int remote = port >= 0 ? (unsigned int)peer.nodes[port].number : 0;
    int node;
    unsigned int local;
    cdx_json_free(&peer);
    valid = profile_call(client, profiles, "system", "\"action\":\"execute\",\"script\":\"printf profile\\n\"", &data);
    record("OpenSSH profile selects trusted identity and preserves script", valid && string_is(&data, 0, "status", "completed") &&
        string_is(&data, 0, "backend_reason", "known_hosts") && string_is(&data, 0, "stdout", "profile"));
    cdx_json_free(&data);
    snprintf(fields, sizeof(fields), "\"action\":\"tunnel_create\",\"remote_host\":\"127.0.0.1\","
        "\"remote_port\":%u,\"timeout_ms\":5000,\"ttl_ms\":20000", remote);
    valid = profile_call(client, profiles, "pinned", fields, &data);
    node = valid ? cdx_json_get(&data, 0, "proxy") : -1;
    if (node >= 0) {
        int local_hop = cdx_json_get(&data, node, "private_first_hop");
        int budget = cdx_json_get(&data, node, "direct_budget_ms");
        int fallback = cdx_json_get(&data, node, "fallback_budget_ms");
        record("Loopback retains the direct deadline and does not probe proxies", local_hop >= 0 &&
            data.nodes[local_hop].boolean && budget >= 0 && data.nodes[budget].number > 1000 &&
            data.nodes[budget].number <= 5000 && fallback >= 0 && !data.nodes[fallback].number);
    } else record("Loopback proxy budget present", 0);
    node = valid ? cdx_json_get(&data, 0, "local_port") : -1;
    local = node >= 0 ? (unsigned int)data.nodes[node].number : 0;
    node = valid ? cdx_json_get(&data, 0, "tunnel_id") : -1;
    valid = local && node >= 0 && data.nodes[node].string && strlen(data.nodes[node].string) == 32u &&
        string_is(&data, 0, "status", "completed") && string_is(&data, 0, "backend", "native") &&
        string_is(&data, 0, "local_host", "127.0.0.1") && bool_is(&data, "active", 1) &&
        bool_is(&data, "target_authenticated", 1);
    if (valid) memcpy(id, data.nodes[node].string, sizeof(id));
    node = valid ? cdx_json_get(&data, 0, "host_key_sha256") : -1;
    valid = valid && node >= 0 && data.nodes[node].string && strlen(data.nodes[node].string) == 64u;
    if (valid) memcpy(pin, data.nodes[node].string, sizeof(pin));
    record("Pinned profile creates an authenticated loopback listener", valid);
    cdx_json_free(&data);
    if (!valid) return;
    snprintf(fields, sizeof(fields), "{\"action\":\"probe\",\"target\":{\"host\":\"127.0.0.1\","
        "\"port\":%u,\"host_key_sha256\":\"%s\"},\"timeout_ms\":4500}", local, pin);
    valid = tool_call(client, "ssh", fields, total + 2u, &data);
    node = cdx_json_get(&data, 0, "proxy");
    record("A real SSH handshake crosses the tunnel and verifies the expected server", valid &&
        string_is(&data, 0, "status", "completed") && bool_is(&data, "target_ssh_verified", 1) &&
        string_is(&data, node, "selected_proxy", "direct"));
    cdx_json_free(&data);
    valid = by_id(client, "check", id, &data);
    record("Tunnel check observes a forwarded connection", valid && bool_is(&data, "active", 1) && number_is(&data, "connections", 1));
    cdx_json_free(&data);
    if (!pilot) {
        valid = by_id(client, "get", id, &data);
        record("Get preserves tunnel endpoints", valid && number_is(&data, "remote_port", remote) && number_is(&data, "local_port", local));
        cdx_json_free(&data);
        valid = tool_call(client, "ssh", "{\"action\":\"tunnel_list\"}", total + 2u, &data);
        node = valid ? cdx_json_get(&data, 0, "tunnels") : -1;
        record("Only the session's listener is listed", node >= 0 && string_is(&data, data.nodes[node].first, "tunnel_id", id));
        cdx_json_free(&data);
    }
    valid = by_id(client, "close", id, &data);
    record("Close waits for worker and channel cleanup", valid && bool_is(&data, "active", 0) && bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&data);
    valid = by_id(client, "check", id, &data);
    record("Closed tunnel ID disappears", valid && string_is(&data, 0, "status", "not_found"));
    cdx_json_free(&data);
    if (!pilot) {
        snprintf(fields, sizeof(fields), "\"action\":\"tunnel_create\",\"remote_host\":\"127.0.0.1\","
            "\"remote_port\":%u,\"local_port\":%u,\"ttl_ms\":1000", remote, local);
        valid = profile_call(client, profiles, "pinned", fields, &data);
        node = valid ? cdx_json_get(&data, 0, "tunnel_id") : -1;
        valid = node >= 0 && data.nodes[node].string && strlen(data.nodes[node].string) == 32u;
        record("Released port can be rebound", valid);
        if (valid) memcpy(id, data.nodes[node].string, sizeof(id));
        cdx_json_free(&data);
        if (valid) {
            Sleep(1150);
            valid = by_id(client, "check", id, &data);
            record("TTL stops an idle listener", valid && string_is(&data, 0, "status", "inactive") && bool_is(&data, "active", 0));
            cdx_json_free(&data);
        }
    }
}

static int observed_close(const wchar_t *marker) {
    for (unsigned i = 0; i < 55u && GetTickCount64() < deadline; ++i) {
        if (GetFileAttributesW(marker) != INVALID_FILE_ATTRIBUTES) return 1;
        Sleep(50);
    }
    return 0;
}

static int reuse_request(wire_client *client, const char *profiles, const char *name, const char *script,
                         const char *status, int reused, unsigned *auth, unsigned *channel) {
    cdx_json_output args;
    cdx_json data = {0};
    int ok, complete = !strcmp(status, "completed");
    int uncertain = !strcmp(status, "connection_error") || !strcmp(status, "timed_out") || !strcmp(status, "cancelled");
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"action\":\"execute\",\"profiles_path\":"); cdx_json_raw(&args, profiles);
    cdx_json_raw(&args, ",\"profile\":"); cdx_json_quote(&args, name, strlen(name));
    cdx_json_raw(&args, ",\"script\":"); cdx_json_quote(&args, script, strlen(script));
    cdx_json_raw(&args, strstr(script, "observe expiry") ? ",\"reuse_ms\":1000" : ",\"reuse_ms\":15000");
    cdx_json_raw(&args, !strcmp(status, "timed_out") ? ",\"timeout_ms\":450}" : ",\"timeout_ms\":3500}");
    if (!strcmp(status, "cancelled")) {
        static const char cancel[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":881}}\n";
        cdx_json response = {0};
        ok = !args.failed && wire_tool_send(client, "ssh", args.data, 881);
        Sleep(300);
        ok = ok && wire_send(client, cancel, sizeof(cancel) - 1u) && wire_read(client, &response) &&
            number_is(&response, "id", 881) && wire_tool_data(&response, &data);
        cdx_json_free(&response);
    } else ok = !args.failed && tool_call(client, "ssh", args.data, total + 2u, &data);
    ok = ok && string_is(&data, 0, "status", status) && bool_is(&data, "connection_reused", reused) &&
        bool_is(&data, "connection_retained", complete) && bool_is(&data, "cleanup_complete", 1) &&
        string_is(&data, 0, "remote_outcome", complete ? "known" : uncertain ? "unknown" : "not_run") &&
        (!reused || (number_is(&data, "handshake_calls", 0) && bool_is(&data, "target_ssh_verified", 1) &&
                     bool_is(&data, "target_authenticated", 1)));
    if (ok && auth) {
        int out = cdx_json_get(&data, 0, "stdout");
        ok = out >= 0 && data.nodes[out].string && sscanf_s(data.nodes[out].string, "%u-%u", auth, channel) == 2;
    }
    if (!ok) {
        int state = cdx_json_get(&data, 0, "status"), stage = cdx_json_get(&data, 0, "stage");
        int left = cdx_json_get(&data, 0, "session_allocations_remaining");
        fprintf(stderr, "Reuse %s expected %s, received %s at %s (retained %d, reused %d, remaining %.0f)\n", name, status,
            state >= 0 ? data.nodes[state].string : "none", stage >= 0 ? data.nodes[stage].string : "none",
            bool_is(&data, "connection_retained", 1), bool_is(&data, "connection_reused", 1),
            left >= 0 ? data.nodes[left].number : -1.0);
    }
    cdx_json_free(&data);
    cdx_json_output_free(&args);
    return ok;
}

static void reuse_loopback(wire_client *client, const char *profiles, int pilot) {
    const char *inspect = "printf %s-%s $CDX_AUTH $CDX_CHANNEL\n";
    unsigned first = 0, second = 0, a = 0, b = 0;
    record("Server observes one password authentication and distinct SSH channels",
        reuse_request(client, profiles, "pinned", inspect, "completed", 0, &first, &a) &&
        reuse_request(client, profiles, "pinned", inspect, "completed", 1, &second, &b) &&
        first && first == second && a != b);
    if (!pilot && passed == total) {
        record("Changing only the user cannot borrow a login",
            reuse_request(client, profiles, "other-user", "true\n", "authentication_failed", 0, NULL, NULL));
        record("Updating the same Generic Credential alias invalidates its login",
            reuse_request(client, profiles, "rotating", "# rotate fixture credential\ntrue\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "rotating", "true\n", "authentication_failed", 0, NULL, NULL));
        record("A different target pin requires host verification",
            reuse_request(client, profiles, "pinned", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "bad-pin", "true\n", "host_key_mismatch", 0, NULL, NULL));
        record("Proxy policy and jump route each open a fresh connection",
            reuse_request(client, profiles, "pinned", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "direct", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "jump", inspect, "completed", 0, &first, &a) &&
            reuse_request(client, profiles, "jump", inspect, "completed", 1, &second, &b) &&
            first && first == second && a != b);
        record("A changed bastion pin cannot reuse a jump",
            reuse_request(client, profiles, "bad-jump", "true\n", "host_key_mismatch", 0, NULL, NULL));
        record("Replacing key bytes at the same fixture path invalidates the connection",
            CopyFileW(L"fixture.pem", L"rotation.pem", TRUE) &&
            reuse_request(client, profiles, "key", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "key", "true\n", "completed", 1, NULL, NULL) &&
            sftp_create(L"replacement.pem", "invalid", 7) &&
            MoveFileExW(L"replacement.pem", L"rotation.pem", MOVEFILE_REPLACE_EXISTING) &&
            reuse_request(client, profiles, "key", "true\n", "authentication_failed", 0, NULL, NULL));
        record("Idle expiry closes the server transport before the next request",
            reuse_request(client, profiles, "pinned", "# observe expiry\ntrue\n", "completed", 0, NULL, NULL) &&
            observed_close(L"expiry.closed"));
        record("Timeout after dispatch discards the connection",
            reuse_request(client, profiles, "pinned", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "pinned", "sleep 2\n", "timed_out", 1, NULL, NULL));
        record("MCP cancellation after dispatch discards the connection",
            reuse_request(client, profiles, "pinned", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "pinned", "sleep 2\n", "cancelled", 1, NULL, NULL));
        record("Disconnect after a write stays unknown with one observed mutation",
            reuse_request(client, profiles, "pinned", "true\n", "completed", 0, NULL, NULL) &&
            reuse_request(client, profiles, "pinned", "# lose response\nprintf X >> executed\n", "connection_error", 1, NULL, NULL) &&
            file_equals(L"executed", "X"));
    }
    record("Leave a verified connection idle for shutdown",
        reuse_request(client, profiles, "pinned", "# observe shutdown\ntrue\n", "completed", pilot, NULL, NULL));
    printf("SSH peer evidence: authentication events %u/%u, channels %u/%u\n", first, second, a, b);
}

static void identity_cases(wire_client *client, const char *profiles, int pilot) {
    static const struct { const char *name, *failure; } cases[] = {
        {"exact", NULL}, {"hashed", NULL}, {"wrong-port", "host_key_untrusted"},
        {"revoked", "host_key_revoked"}, {"agent", NULL}, {"selected", NULL}, {"missing", "agent_identity_missing"},
        {"ed-key", NULL}
    };
    size_t limit = sizeof(cases) / sizeof(cases[0]), i;
    if (!GetEnvironmentVariableA("CDX_ED_FIXTURE", NULL, 0)) --limit;
    if (pilot) limit = 1u;
    for (i = 0; i < limit && GetTickCount64() < deadline; ++i) {
        cdx_json data = {0};
        int ok = profile_call(client, profiles, cases[i].name,
            "\"action\":\"execute\",\"timeout_ms\":5000,\"script\":\"printf native\\n\"", &data) &&
            string_is(&data, 0, "backend", "native") && bool_is(&data, "cleanup_complete", 1);
        if (cases[i].failure)
            ok = ok && string_is(&data, 0, "remote_outcome", "not_run") && string_is(&data, 0, "error_kind", cases[i].failure);
        else ok = ok && bool_is(&data, "target_authenticated", 1) && bool_is(&data, "target_ssh_verified", 1) &&
            string_is(&data, 0, "stdout", "native") && string_is(&data, 0, "remote_outcome", "known") &&
            number_is(&data, "exit_code", 0) && (!GetEnvironmentVariableA("CDX_ED_FIXTURE", NULL, 0) ||
            string_is(&data, 0, "host_key_type", "ssh-ed25519"));
        record(cases[i].name, ok);
        if (!ok && data.source) fprintf(stderr, "Native identity: %.900s\n", data.source);
        cdx_json_free(&data);
        if (!ok) break;
    }
    record("Native identity cases finished", i == limit);
}

static int ssh_loopback(const char *program, const char *target, const char *hosts, const char *empty, const char *profiles, int pilot) {
    wire_client client;
    cdx_json data = {0};
    int node, valid;
    deadline = GetTickCount64() + 40000;
    if (GetEnvironmentVariableA("CDX_GATE_FIXTURE", NULL, 0)) {
        record("Create isolated DPAPI and trust fixtures", gate_fixture(target));
        if (passed != total) return 1;
        record("Start GateShell MCP client", initialize_client(&client, program));
        if (passed == total) gate_cases(&client, pilot);
        record("Stop GateShell MCP client", wire_stop(&client));
        printf("GateShell checks passed %u/%u\n", passed, total);
        return passed == total ? 0 : 1;
    }
    record("Start SSH MCP client", initialize_client(&client, program));
    if (passed != total) { wire_stop(&client); return 1; }
    if (GetEnvironmentVariableA("CDX_IDENTITY_FIXTURE", NULL, 0)) {
        identity_cases(&client, profiles, pilot);
        record("Stop native SSH MCP client", wire_stop(&client));
        printf("Native checks passed %u/%u\n", passed, total);
        return passed == total ? 0 : 1;
    }
    if (GetEnvironmentVariableA("CDX_SSH_PROBE_ONLY", NULL, 0)) {
        handshake_samples(&client, target, pilot);
        record("Stop SSH MCP client", wire_stop(&client));
        printf("OpenSSH checks passed %u/%u\n", passed, total);
        return passed == total ? 0 : 1;
    }
    valid = openssh_call(&client, target, hosts,
        "\"script\":\"printf '%s' '中文 $(literal)'; printf 'err' >&2; exit 7\\n\",\"timeout_ms\":6000",
        "failed", "known", &data);
    record("OpenSSH uses Ed25519, preserves stdin and streams, and confirms remote failure", valid &&
        number_is(&data, "exit_code", 7) && number_is(&data, "client_exit_code", 7) &&
        bool_is(&data, "target_authenticated", 1) && bool_is(&data, "target_ssh_verified", 1) &&
        string_is(&data, 0, "stdout", "中文 $(literal)") && string_is(&data, 0, "stderr", "err"));
    cdx_json_free(&data);
    if (passed == total) tunnel_loopback(&client, target, profiles, pilot);
    if (passed == total) concurrent_forward(&client, profiles, "pinned", pilot);
    if (passed == total) concurrent_forward(&client, profiles, "system", pilot);
    if (!pilot && passed == total) system_listener_cases(&client, target, empty, profiles);
    if (!pilot && passed == total) {
        cdx_json_output probe;
        cdx_json_output_init(&probe);
        cdx_json_raw(&probe, "{\"action\":\"probe\",\"proxy\":\"direct\",\"target\":");
        cdx_json_raw(&probe, target);
        cdx_json_raw(&probe, ",\"timeout_ms\":3000}");
        valid = !probe.failed && tool_call(&client, "ssh", probe.data, total + 2u, &data);
        record("Native probe identifies the server key type without claiming a login", valid &&
            string_is(&data, 0, "backend", "native") && string_is(&data, 0, "status", "completed") &&
            string_is(&data, 0, "host_key_type", "ssh-rsa") && bool_is(&data, "target_authenticated", 0) &&
            bool_is(&data, "target_ssh_verified", 0) && string_is(&data, 0, "remote_outcome", "not_run"));
        cdx_json_output_free(&probe);
        cdx_json_free(&data);
        valid = openssh_call(&client, target, empty, "\"script\":\"printf should-not-run\\n\",\"timeout_ms\":5000",
                             "openssh_error", "unknown", &data);
        node = cdx_json_get(&data, 0, "exit_code");
        record("OpenSSH refuses unknown host keys and keeps client 255 separate", valid &&
            string_is(&data, 0, "error_kind", "host_key_untrusted") &&
            number_is(&data, "client_exit_code", 255) && node >= 0 && data.nodes[node].type == CDX_JSON_NULL &&
            string_is(&data, 0, "stdout", ""));
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts, "\"script\":\"printf ran; exit 255\\n\",\"timeout_ms\":5000",
                             "openssh_error", "unknown", &data);
        record("Actual remote exit 255 remains ambiguous", valid && string_is(&data, 0, "stdout", "ran") &&
            cdx_json_get(&data, 0, "error_kind") >= 0 && data.nodes[cdx_json_get(&data, 0, "error_kind")].type == CDX_JSON_NULL);
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts,
            "\"script\":\"yes x | head -c 131072\\n\",\"proxy\":\"direct\",\"output_limit_bytes\":131072,\"timeout_ms\":8000",
            "completed", "known", &data);
        node = cdx_json_get(&data, 0, "stdout");
        record("OpenSSH drains long output to the exact limit", valid && number_is(&data, "exit_code", 0) &&
            node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 131072u);
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts,
            "\"script\":\"printf '123456789'\\n\",\"output_limit_bytes\":4,\"timeout_ms\":5000",
            "output_limit", "unknown", &data);
        record("OpenSSH output cap retains an uncertain outcome", valid && string_is(&data, 0, "stdout", "1234"));
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts, "\"script\":\"sleep 2\\n\",\"timeout_ms\":650", "timed_out", "unknown", &data);
        record("OpenSSH timeout cleans up the owned client", valid);
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts, "\"script\":\"sleep 2\\n\",\"timeout_ms\":5000", "cancelled", "unknown", &data);
        record("OpenSSH cancellation does not promote a process termination code to a remote exit", valid);
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts,
            "\"script\":\"printf '\\\\377'\\n\",\"timeout_ms\":5000", "encoding_error", "known", &data);
        record("After cancellation the same MCP connection preserves invalid UTF-8 and the remote exit", valid &&
            string_is(&data, 0, "transport_status", "completed") && string_is(&data, 0, "stdout_base64", "/w==") &&
            number_is(&data, "exit_code", 0) && bool_is(&data, "target_authenticated", 1));
        cdx_json_free(&data);
    }
    if (passed == total && (pilot || GetEnvironmentVariableW(L"CDX_SSH_PROBE_SAMPLES", NULL, 0)))
        handshake_samples(&client, target, pilot);
    if (passed == total) reuse_loopback(&client, profiles, pilot);
    record("Stop SSH MCP client", wire_stop(&client));
    if (passed == total) record("Server observes retained transport close on MCP shutdown", observed_close(L"shutdown.closed"));
    printf("OpenSSH checks passed %u/%u\n", passed, total);
    return passed == total ? 0 : 1;
}
