/* test_sftp.py owns both temporary trees and the pinned loopback endpoint. */
typedef struct sftp_expected {
    const char *status;
    unsigned bytes, files, directories;
    const char *difference, *relative;
} sftp_expected;

static int sftp_check(wire_client *client, const char *target, const char *action, const wchar_t *local,
                      const char *remote, int recursive, sftp_expected expected) {
    wchar_t full[1024];
    char path[4096];
    DWORD length = GetFullPathNameW(local, _countof(full), full, NULL);
    cdx_json_output arguments;
    cdx_json data = {0};
    int valid, compare = !strcmp(action, "compare");
    if (!length || length >= _countof(full) ||
        !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, full, -1, path, sizeof(path), NULL, NULL)) return 0;
    cdx_json_output_init(&arguments);
    /* The fixture supplies either a target object or a quoted profile file path. */
    cdx_json_raw(&arguments, *target == '"' ? "{\"profile\":\"system\",\"profiles_path\":" : "{\"target\":");
    cdx_json_raw(&arguments, target);
    cdx_json_raw(&arguments, ",\"action\":"); cdx_json_quote(&arguments, action, strlen(action));
    cdx_json_raw(&arguments, ",\"local_path\":"); cdx_json_quote(&arguments, path, strlen(path));
    cdx_json_raw(&arguments, ",\"path\":"); cdx_json_quote(&arguments, remote, strlen(remote));
    if (!compare) cdx_json_raw(&arguments, ",\"allow_write\":true");
    if (recursive) cdx_json_raw(&arguments, ",\"recursive\":true");
    cdx_json_raw(&arguments, !strcmp(expected.status, "timed_out") ? ",\"timeout_ms\":600}" : ",\"timeout_ms\":3500}");
    valid = !arguments.failed && tool_call(client, "sftp", arguments.data, total + 2, &data) &&
        string_is(&data, 0, "status", expected.status) && bool_is(&data, "cleanup_complete", 1) &&
        number_is(&data, "session_allocations_remaining", 0);
    if (valid && *target == '"') valid = string_is(&data, 0, "backend", "openssh");
    if (valid && !strcmp(expected.status, "completed")) {
        valid = bool_is(&data, "matches", 1) && bool_is(&data, "target_ssh_verified", 1) &&
            string_is(&data, 0, "remote_outcome", "known") && string_is(&data, 0, "data_hex", "") &&
            number_is(&data, "files_verified", expected.files) &&
            number_is(&data, "directories_verified", expected.directories) &&
            number_is(&data, "verified_bytes", expected.bytes) &&
            number_is(&data, "transferred_bytes", compare ? 0 : expected.bytes);
    } else if (valid && expected.difference) {
        valid = bool_is(&data, "matches", 0) && string_is(&data, 0, "difference", expected.difference) &&
            (!expected.relative || string_is(&data, 0, "difference_path", expected.relative));
    } else if (valid && !strcmp(expected.status, "timed_out")) {
        valid = string_is(&data, 0, "remote_outcome", "unknown");
    } else if (valid && !strcmp(expected.status, "io_error")) {
        valid = string_is(&data, 0, "remote_outcome", "not_run") && number_is(&data, "transferred_bytes", 0);
    }
    if (!valid) {
        int status = cdx_json_get(&data, 0, "status"), message = cdx_json_get(&data, 0, "message");
        int code = cdx_json_get(&data, 0, "client_exit_code");
        fprintf(stderr, "SFTP %s %s expected %s, received %s (client %.0f, known %d) %.160s\n",
            action, remote, expected.status, status >= 0 ? data.nodes[status].string : "(no response)",
            code >= 0 ? data.nodes[code].number : -1.0, string_is(&data, 0, "remote_outcome", "known"),
            message >= 0 ? data.nodes[message].string : "");
    }
    cdx_json_free(&data);
    cdx_json_output_free(&arguments);
    return valid;
}

static int sftp_create(const wchar_t *path, const void *bytes, DWORD size) {
    DWORD written = 0;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    int ok = file != INVALID_HANDLE_VALUE && WriteFile(file, bytes, size, &written, NULL) && written == size;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    return ok;
}

static int sftp_equals(const wchar_t *path, const void *bytes, DWORD size) {
    DWORD got = 0;
    unsigned char *copy = malloc((size_t)size + 1);
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    int ok = copy && file != INVALID_HANDLE_VALUE && ReadFile(file, copy, size + 1, &got, NULL) &&
        got == size && !memcmp(copy, bytes, size);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    free(copy);
    return ok;
}

static void sftp_files(wire_client *client, const char *target, int pilot) {
    const DWORD size = pilot ? 17 : 262147;
    const sftp_expected copied = {"completed", size, 1, 0};
    const sftp_expected corrupt = {"mismatch", 0, 0, 0, "content", "."};
    unsigned char *bytes = malloc(size);
    record("Allocate SFTP binary fixture", bytes != NULL);
    if (!bytes) return;
    memset(bytes, 0xff, size);
    bytes[0] = 0;
    bytes[size - 2] = '\r';
    bytes[size - 1] = '\n';
    record("Upload raw file with binary bytes and Unicode path",
           sftp_create(L"文件 A.bin", bytes, size) &&
           sftp_check(client, target, "upload", L"文件 A.bin", "/raw.bin", 0, copied));
    record("Download preserves all binary bytes",
           sftp_check(client, target, "download", L"copy.bin", "/raw.bin", 0, copied) &&
           sftp_equals(L"copy.bin", bytes, size));
    record("Read-only file comparison",
           sftp_check(client, target, "compare", L"copy.bin", "/raw.bin", 0, copied));
    bytes[size - 1] ^= 1;
    record("Upload refuses an existing remote destination",
           sftp_create(L"changed.bin", bytes, size) &&
           sftp_check(client, target, "upload", L"changed.bin", "/raw.bin", 0, (sftp_expected){"sftp_error"}));
    record("Download refuses an existing local destination",
           sftp_check(client, target, "download", L"changed.bin", "/raw.bin", 0, (sftp_expected){"already_exists"}) &&
           sftp_equals(L"changed.bin", bytes, size));
    record("Compare detects a changed last byte at identical length",
           sftp_check(client, target, "compare", L"changed.bin", "/raw.bin", 0, corrupt));
    record("Compare detects a shorter file",
           sftp_create(L"short.bin", bytes, size - 1) &&
           sftp_check(client, target, "compare", L"short.bin", "/raw.bin", 0,
                      (sftp_expected){"mismatch", 0, 0, 0, "size", "."}));
    record("Upload verification detects corruption during server readback",
           sftp_check(client, target, "upload", L"copy.bin", "/corrupt.bin", 0, corrupt));
    record("A missing remote root is local-only",
           sftp_check(client, target, "compare", L"copy.bin", "/absent.bin", 0,
                      (sftp_expected){"mismatch", 0, 0, 0, "local_only", "."}));
    record("A missing local root is remote-only",
           sftp_check(client, target, "compare", L"absent.bin", "/raw.bin", 0,
                      (sftp_expected){"mismatch", 0, 0, 0, "remote_only", "."}));
    {
        HANDLE lock = CreateFileW(L"copy.bin", GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        record("Local sharing error occurs before SFTP upload dispatch",
               lock != INVALID_HANDLE_VALUE &&
               sftp_check(client, target, "upload", L"copy.bin", "/locked.bin", 0, (sftp_expected){"io_error"}));
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    }
    record("Interrupted download leaves no published file",
           sftp_check(client, target, "download", L"slow.bin", "/slow.bin", 0, (sftp_expected){"timed_out"}) &&
           GetFileAttributesW(L"slow.bin") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
    free(bytes);
}

static void sftp_directories(wire_client *client, const char *target) {
    const sftp_expected tree = {"completed", 4, 2, 3};
    const sftp_expected invalid = {"validation_error"};
    const char *remote = "/目录 A";
    DWORD attrs;
    record("SFTP directory fixture",
           CreateDirectoryW(L"tree", NULL) && CreateDirectoryW(L"tree\\子", NULL) &&
           CreateDirectoryW(L"tree\\子\\empty", NULL) && sftp_create(L"tree\\zero", "", 0) &&
           sftp_create(L"tree\\子\\text A", "A\0\r\n", 4));
    if (total != passed) return;
    record("Directory transfer needs recursive opt-in",
           sftp_check(client, target, "upload", L"tree", remote, 0, invalid));
    record("Upload nested tree with empty file and empty directory",
           sftp_check(client, target, "upload", L"tree", remote, 1, tree));
    record("Download nested directory", sftp_check(client, target, "download", L"received", remote, 1, tree));
    record("Directory upload refuses an existing tree",
           sftp_check(client, target, "upload", L"tree", remote, 1, (sftp_expected){"sftp_error"}));
    record("Directory download refuses an existing tree",
           sftp_check(client, target, "download", L"received", remote, 1, (sftp_expected){"already_exists"}));
    attrs = GetFileAttributesW(L"received\\子\\empty");
    record("Download preserves empty directories and nested Unicode names",
           sftp_equals(L"received\\子\\text A", "A\0\r\n", 4) && sftp_equals(L"received\\zero", "", 0) &&
           attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY));
    if (total != passed) return;
    record("Compare both sides of a directory tree",
           sftp_check(client, target, "compare", L"received", remote, 1, tree));
    record("Compare reports local-only file",
           sftp_create(L"received\\extra", "!", 1) &&
           sftp_check(client, target, "compare", L"received", remote, 1,
                      (sftp_expected){"mismatch", 0, 0, 0, "local_only", "extra"}));
    if (total != passed) return;
    record("Compare reports remote-only nested file",
           DeleteFileW(L"received\\extra") && DeleteFileW(L"received\\子\\text A") &&
           sftp_check(client, target, "compare", L"received", remote, 1,
                      (sftp_expected){"mismatch", 0, 0, 0, "remote_only", "子/text A"}));
    record("Compare reports file versus directory",
           CreateDirectoryW(L"received\\子\\text A", NULL) &&
           sftp_check(client, target, "compare", L"received", remote, 1,
                      (sftp_expected){"mismatch", 0, 0, 0, "type", "子/text A"}));
    record("Download rejects an escaping child supplied by the server",
           sftp_check(client, target, "download", L"unsafe", "/unsafe", 1, invalid) &&
           GetFileAttributesW(L"escape.bin") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
    record("Windows name collisions are rejected before local directory creation",
           sftp_check(client, target, "download", L"case", "/case", 1, invalid) &&
           GetFileAttributesW(L"case") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
}

static void sftp_inline_profile(wire_client *client, const char *profiles) {
    static const struct { const char *fields, *status, *outcome; } cases[] = {
        {"\"action\":\"write\",\"path\":\"/inline.bin\",\"allow_write\":true,\"data_hex\":\"00ff0d0a\"",
            "completed", "known"},
        {"\"action\":\"stat\",\"path\":\"/inline.bin\"", "completed", "known"},
        {"\"action\":\"read\",\"path\":\"/inline.bin\",\"offset\":1,\"read_bytes\":2", "completed", "known"},
        {"\"action\":\"write\",\"path\":\"/inline.bin\",\"allow_write\":true,\"data_hex\":\"01\"",
            "sftp_error", "known"},
        {"\"action\":\"read\",\"path\":\"/inline.bin\"", "completed", "known"},
        {"\"action\":\"write\",\"path\":\"/second-lost-open.bin\",\"allow_write\":true,\"data_hex\":\"ab\"",
            "openssh_error", "unknown"}
    };
    size_t i;
    for (i = 0; i < sizeof(cases)/sizeof(cases[0]) && GetTickCount64() < deadline; ++i) {
        cdx_json_output args;
        cdx_json data = {0};
        int valid;
        cdx_json_output_init(&args);
        cdx_json_raw(&args, "{\"profile\":\"system\",\"profiles_path\":"); cdx_json_raw(&args, profiles);
        cdx_json_raw(&args, ","); cdx_json_raw(&args, cases[i].fields); cdx_json_raw(&args, ",\"timeout_ms\":4500}");
        valid = !args.failed && tool_call(client, "sftp", args.data, total + 2u, &data) &&
            string_is(&data, 0, "backend", "openssh") && string_is(&data, 0, "status", cases[i].status) &&
            string_is(&data, 0, "remote_outcome", cases[i].outcome) && bool_is(&data, "cleanup_complete", 1);
        if (i == 0) valid = valid && number_is(&data, "transferred_bytes", 4);
        if (i == 1) valid = valid && number_is(&data, "file_size", 4);
        if (i == 2) valid = valid && string_is(&data, 0, "data_hex", "ff0d");
        if (i == 4) valid = valid && string_is(&data, 0, "data_hex", "00ff0d0a");
        record(i == 5 ? "Lost OpenSSH SFTP create reply stays unknown" : "OpenSSH SFTP inline bytes and metadata", valid);
        cdx_json_output_free(&args);
        cdx_json_free(&data);
    }
    record("OpenSSH inline sequence stays within deadline", i == sizeof(cases)/sizeof(cases[0]));
}

static int sftp_loopback(const char *program, const char *target, int pilot) {
    wire_client client;
    deadline = GetTickCount64() + 40000;
    record("Start SFTP MCP client", initialize_client(&client, program));
    if (passed == total) sftp_files(&client, target, pilot);
    if (passed == total) sftp_directories(&client, target);
    if (passed == total && *target == '"' && !pilot) sftp_inline_profile(&client, target);
    record("Stop SFTP MCP client", wire_stop(&client));
    printf("SFTP path checks passed %u/%u\n", passed, total);
    return passed == total ? 0 : 1;
}
