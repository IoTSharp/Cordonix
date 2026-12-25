/* test_ssh.py supplies a temporary server and public host trust rows. */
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

static int ssh_loopback(const char *program, const char *target, const char *hosts, const char *empty, int pilot) {
    wire_client client;
    cdx_json data = {0};
    int node, valid;
    deadline = GetTickCount64() + 40000;
    record("Start SSH MCP client", initialize_client(&client, program));
    if (passed != total) { wire_stop(&client); return 1; }
    valid = openssh_call(&client, target, hosts,
        "\"script\":\"printf '%s' '中文 $(literal)'; printf 'err' >&2; exit 7\\n\",\"timeout_ms\":6000",
        "failed", "known", &data);
    record("OpenSSH uses Ed25519, preserves stdin and streams, and confirms remote failure", valid &&
        number_is(&data, "exit_code", 7) && number_is(&data, "client_exit_code", 7) &&
        bool_is(&data, "target_authenticated", 1) && bool_is(&data, "target_ssh_verified", 1) &&
        string_is(&data, 0, "stdout", "中文 $(literal)") && string_is(&data, 0, "stderr", "err"));
    cdx_json_free(&data);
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
            number_is(&data, "client_exit_code", 255) && node >= 0 && data.nodes[node].type == CDX_JSON_NULL &&
            string_is(&data, 0, "stdout", ""));
        cdx_json_free(&data);
        valid = openssh_call(&client, target, hosts, "\"script\":\"printf ran; exit 255\\n\",\"timeout_ms\":5000",
                             "openssh_error", "unknown", &data);
        record("Actual remote exit 255 remains ambiguous", valid && string_is(&data, 0, "stdout", "ran"));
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
    record("Stop SSH MCP client", wire_stop(&client));
    printf("OpenSSH checks passed %u/%u\n", passed, total);
    return passed == total ? 0 : 1;
}
