#include "install_win32.h"
#include "cdx/file_ops.h"
#include "cdx/filesystem.h"
#include "cdx/json.h"
#include "cdx/process.h"
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATH_CAP 4096u
#define URL_CAP 2048u
#define ARCHIVE_CAP (256u * 1024u * 1024u)
#define METADATA_CAP (1024u * 1024u)
#define INSTALL_BUDGET 155000u
#define LAUNCHER L"cdx-launch.exe"
#define SETTINGS L"update-settings.json"
#define CURRENT L"current.json"
#define PENDING L"pending-update.json"
#define ARCHIVE L".native-update.zip"
#define ATTEMPT L"last-update-check.json"
#define RETIRED L".native-retired.json"

typedef struct installation {
    wchar_t root[PATH_CAP], curl[PATH_CAP], tar[PATH_CAP];
    wchar_t github[URL_CAP], gitee[URL_CAP], proxy[URL_CAP];
    const char *source;
    ULONGLONG deadline;
    HANDLE lock;
    int enabled;
} installation;

typedef struct release {
    char version[32], asset[80], hash[65], source[8];
    wchar_t archive_url[URL_CAP], hash_url[URL_CAP];
} release;

static int join_path(wchar_t out[PATH_CAP], const wchar_t *parent, const wchar_t *name) {
    return swprintf_s(out, PATH_CAP, L"%ls\\%ls", parent, name) > 0;
}

static int regular(const wchar_t *path) {
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

static int exists(const wchar_t *root, const wchar_t *name) {
    wchar_t path[PATH_CAP];
    return join_path(path, root, name) && regular(path);
}

static const char *json_string(const cdx_json *json, int object, const char *key) {
    int i = cdx_json_get(json, object, key);
    return i >= 0 && json->nodes[i].type == CDX_JSON_STRING ? json->nodes[i].string : "";
}

static int json_flag(const cdx_json *json, int object, const char *key, int fallback) {
    int i = cdx_json_get(json, object, key);
    return i >= 0 && json->nodes[i].type == CDX_JSON_BOOL ? json->nodes[i].boolean : fallback;
}

static int json_file(const wchar_t *root, const wchar_t *name, cdx_json *out) {
    wchar_t path[PATH_CAP];
    char bytes[16384];
    FILE *file = NULL;
    size_t length;
    int ok;
    memset(out, 0, sizeof(*out));
    if (!join_path(path, root, name) || _wfopen_s(&file, path, L"rb")) return 0;
    length = fread(bytes, 1, sizeof(bytes), file);
    ok = !ferror(file) && length < sizeof(bytes);
    fclose(file);
    if (ok && cdx_json_parse(out, bytes, length) && out->nodes[0].type == CDX_JSON_OBJECT) return 1;
    cdx_json_free(out);
    return 0;
}

static int write_json(const wchar_t *root, const wchar_t *name, const cdx_json_output *out) {
    wchar_t path[PATH_CAP], temporary[PATH_CAP];
    HANDLE file;
    DWORD written = 0;
    int ok;
    if (out->failed || !out->data || !join_path(path, root, name) ||
        swprintf_s(temporary, PATH_CAP, L"%ls.tmp", path) <= 0) return 0;
    file = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(file, out->data, (DWORD)out->size, &written, NULL) &&
         written == out->size && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(temporary);
    return 0;
}

static int widen(wchar_t *out, size_t cap, const char *value) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, out, (int)cap) > 0;
}

static void quote_wide(cdx_json_output *out, const wchar_t *value) {
    char bytes[PATH_CAP * 4];
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, bytes, sizeof(bytes), NULL, NULL);
    if (size <= 0) out->failed = 1;
    else cdx_json_quote(out, bytes, (size_t)size - 1);
}

static int version_numbers(const char *text, unsigned out[3]) {
    size_t i, digits;
    for (i = 0; i < 3; ++i) {
        const char *start = text;
        out[i] = 0;
        for (digits = 0; digits < 9 && *text >= '0' && *text <= '9'; ++digits, ++text)
            out[i] = out[i] * 10 + (unsigned)(*text - '0');
        if (!digits || (digits > 1 && *start == '0') || *text != (i == 2 ? '\0' : '.')) return 0;
        if (i < 2) ++text;
    }
    return 1;
}

static int compare_versions(const char *a, const char *b) {
    unsigned av[3], bv[3], i;
    if (!version_numbers(a, av)) return -1;
    if (!version_numbers(b, bv)) return 1;
    for (i = 0; i < 3; ++i) if (av[i] != bv[i]) return av[i] > bv[i] ? 1 : -1;
    return 0;
}

static int read_version(const wchar_t *root, const wchar_t *name, char version[32]) {
    cdx_json json;
    const char *value;
    unsigned parts[3];
    int ok;
    if (!json_file(root, name, &json)) return 0;
    value = json_string(&json, 0, "version");
    ok = version_numbers(value, parts) && !strcpy_s(version, 32, value);
    cdx_json_free(&json);
    return ok;
}

static int release_version(release *item, const char *version) {
    unsigned parts[3];
    return version_numbers(version, parts) && !strcpy_s(item->version, sizeof(item->version), version) &&
           sprintf_s(item->asset, sizeof(item->asset), "cordonix-%s-win-x64.zip", version) > 0;
}

static int asset_url(const wchar_t *url) {
    return (!wcsncmp(url, L"https://", 8) || !wcsncmp(url, L"http://127.0.0.1:", 17)) &&
           !wcspbrk(url, L"\r\n\t {}[]");
}

static const char *source_name(const wchar_t *source) {
    if (!wcscmp(source, L"auto")) return "auto";
    if (!wcscmp(source, L"github")) return "github";
    if (!wcscmp(source, L"gitee")) return "gitee";
    return NULL;
}

static int settings_read(installation *state) {
    cdx_json json;
    wchar_t name[12];
    int ok = 1;
    state->enabled = 1;
    state->source = "auto";
    wcscpy_s(state->github, URL_CAP, L"https://api.github.com/repos/IoTSharp/Cordonix/releases?per_page=20");
    wcscpy_s(state->gitee, URL_CAP, L"https://gitee.com/api/v5/repos/IoTSharp/Cordonix/releases?per_page=20");
    if (!exists(state->root, SETTINGS)) return 1;
    if (!json_file(state->root, SETTINGS, &json)) return 0;
    state->enabled = json_flag(&json, 0, "enabled", 1);
    if (*json_string(&json, 0, "source")) {
        ok = widen(name, 12, json_string(&json, 0, "source"));
        if (ok) state->source = source_name(name);
    }
    if (ok && *json_string(&json, 0, "github_api")) ok = widen(state->github, URL_CAP, json_string(&json, 0, "github_api"));
    if (ok && *json_string(&json, 0, "gitee_api")) ok = widen(state->gitee, URL_CAP, json_string(&json, 0, "gitee_api"));
    if (ok) ok = widen(state->proxy, URL_CAP, json_string(&json, 0, "proxy"));
    cdx_json_free(&json);
    return ok && state->source && asset_url(state->github) && asset_url(state->gitee);
}

static int settings_write(const installation *state) {
    cdx_json_output out;
    int ok;
    cdx_json_output_init(&out);
    cdx_json_raw(&out, state->enabled ? "{\"enabled\":true,\"source\":" : "{\"enabled\":false,\"source\":");
    cdx_json_quote(&out, state->source, strlen(state->source));
    cdx_json_raw(&out, ",\"proxy\":"); quote_wide(&out, state->proxy);
    cdx_json_raw(&out, ",\"github_api\":"); quote_wide(&out, state->github);
    cdx_json_raw(&out, ",\"gitee_api\":"); quote_wide(&out, state->gitee);
    cdx_json_raw(&out, "}");
    ok = write_json(state->root, SETTINGS, &out);
    cdx_json_output_free(&out);
    return ok;
}

static int make_directory(const wchar_t *path) {
    cdx_fs_create_request request = {path, 1, 1, 2500, NULL};
    cdx_fs_create_result result;
    int ok = cdx_fs_create_directory(&request, &result) == CDX_FS_OK;
    cdx_fs_create_result_free(&result);
    return ok;
}

static int lock_install(installation *state) {
    wchar_t path[PATH_CAP];
    if (!join_path(path, state->root, L".update.lock")) return 0;
    state->lock = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    return state->lock != INVALID_HANDLE_VALUE;
}

static void unlock_install(installation *state) {
    if (state->lock != INVALID_HANDLE_VALUE) CloseHandle(state->lock);
    state->lock = INVALID_HANDLE_VALUE;
}

static int system_tools(installation *state) {
    wchar_t system[PATH_CAP];
    UINT n = GetSystemDirectoryW(system, PATH_CAP);
    return n && n < PATH_CAP && join_path(state->curl, system, L"curl.exe") &&
           join_path(state->tar, system, L"tar.exe") && regular(state->curl) && regular(state->tar);
}

static int run_child(const installation *state, const wchar_t *cwd, const wchar_t *program, const wchar_t *const *args,
                     size_t count, unsigned timeout, size_t output, cdx_exec_result *result) {
    cdx_exec_request req = {0};
    ULONGLONG now = GetTickCount64();
    cdx_result_init(result);
    if (now >= state->deadline) return 0;
    req.program = program;
    req.cwd = cwd;
    req.args = args;
    req.arg_count = count;
    req.timeout_ms = state->deadline - now < timeout ? (unsigned)(state->deadline - now) : timeout;
    req.output_limit_bytes = output;
    return cdx_execute(&req, result) == CDX_COMPLETED;
}

static int download(const installation *state, const wchar_t *url, const wchar_t *destination,
                    size_t limit, cdx_exec_result *result) {
    const wchar_t *args[32] = {
        L"-q", L"--silent", L"--show-error", L"--fail", L"--location", L"--max-redirs", L"5",
        L"--proto", L"=https,http", L"--proto-redir", L"=https", L"--globoff",
        L"--connect-timeout", L"5", L"--max-time", L"24", L"--max-filesize", NULL,
        L"--user-agent", L"Cordonix-Native-Installer/1", L"--proxy", state->proxy
    };
    wchar_t size[24];
    size_t count = 22;
    if (!asset_url(url)) { cdx_result_init(result); return 0; }
    swprintf_s(size, 24, L"%zu", limit);
    args[17] = size;
    if (*state->proxy) { args[count++] = L"--noproxy"; args[count++] = L""; }
    if (destination) { args[count++] = L"--output"; args[count++] = destination; }
    args[count++] = L"--"; args[count++] = url;
    return run_child(state, state->root, state->curl, args, count, 26500, destination ? 16384 : limit + 4096u, result) &&
           (destination || result->stdout_bytes.size <= limit);
}

static int read_catalog(const installation *state, const wchar_t *url, const char *source, release *item) {
    cdx_exec_result result;
    cdx_json json;
    int row, best = -1, assets, asset;
    unsigned count, archive_count = 0, hash_count = 0;
    char hash_name[90];
    int ok = 0;
    if (!download(state, url, NULL, METADATA_CAP, &result)) { cdx_result_free(&result); return 0; }
    if (!cdx_json_parse(&json, (const char *)result.stdout_bytes.data, result.stdout_bytes.size)) goto done;
    if (json.nodes[0].type != CDX_JSON_ARRAY && json.nodes[0].type != CDX_JSON_OBJECT) goto done;
    row = json.nodes[0].type == CDX_JSON_OBJECT ? 0 : json.nodes[0].first;
    for (count = 0; row >= 0 && count < 100; row = json.nodes[row].next, ++count) {
        const char *tag = json_string(&json, row, "tag_name");
        if (*tag != 'v' || json_flag(&json, row, "draft", 0) || json_flag(&json, row, "prerelease", 0) ||
            compare_versions(tag + 1, item->version) <= 0) continue;
        if (release_version(item, tag + 1)) best = row;
    }
    if (row >= 0 || best < 0) goto done;
    assets = cdx_json_get(&json, best, "assets");
    if (assets < 0 || json.nodes[assets].type != CDX_JSON_ARRAY) goto done;
    sprintf_s(hash_name, sizeof(hash_name), "%s.sha256", item->asset);
    for (asset = json.nodes[assets].first, count = 0; asset >= 0 && count < 100; asset = json.nodes[asset].next, ++count) {
        const char *name = json_string(&json, asset, "name");
        const char *link = json_string(&json, asset, "browser_download_url");
        if (!strcmp(name, item->asset)) {
            if (!widen(item->archive_url, URL_CAP, link) || !asset_url(item->archive_url)) goto done;
            ++archive_count;
        } else if (!strcmp(name, hash_name)) {
            if (!widen(item->hash_url, URL_CAP, link) || !asset_url(item->hash_url)) goto done;
            ++hash_count;
        }
    }
    ok = asset < 0 && archive_count == 1 && hash_count == 1;
    if (ok) strcpy_s(item->source, sizeof(item->source), source);
done:
    cdx_json_free(&json);
    cdx_result_free(&result);
    return ok;
}

static int valid_hash(const char *value) {
    return strlen(value) == 64 && strspn(value, "0123456789abcdefABCDEF") == 64;
}

static int hash_matches(const wchar_t *path, const char *expected) {
    cdx_file_request request = {CDX_FILE_HASH, path, NULL, ARCHIVE_CAP, 7500, NULL};
    cdx_file_result result;
    cdx_file_execute(&request, &result);
    return !strcmp(result.status, "ok") && !_stricmp(result.sha256, expected);
}

/* Integrity failures stop source fallback. Only a failure to obtain data tries the other source. */
static int get_archive(const installation *state, release *item, const wchar_t *path) {
    cdx_exec_result result;
    char checksum[4097], expected[180];
    int ok;
    if (!download(state, item->hash_url, NULL, 4096, &result)) { cdx_result_free(&result); return 0; }
    memcpy(checksum, result.stdout_bytes.data, result.stdout_bytes.size);
    checksum[result.stdout_bytes.size] = '\0';
    cdx_result_free(&result);
    if (strlen(checksum) < 66) return -1;
    memcpy(item->hash, checksum, 64); item->hash[64] = '\0';
    sprintf_s(expected, sizeof(expected), "%s  %s", item->hash, item->asset);
    {
        size_t line = strlen(expected);
        if (!valid_hash(item->hash) || strncmp(checksum, expected, line) ||
            (strcmp(checksum + line, "") && strcmp(checksum + line, "\n") && strcmp(checksum + line, "\r\n")))
            return -1;
    }
    if (!download(state, item->archive_url, path, ARCHIVE_CAP, &result)) { cdx_result_free(&result); return 0; }
    cdx_result_free(&result);
    ok = hash_matches(path, item->hash);
    return ok ? 1 : -1;
}

static int read_pending(const installation *state, release *item) {
    cdx_json json;
    const char *hash, *source;
    int ok;
    if (!json_file(state->root, PENDING, &json)) return 0;
    hash = json_string(&json, 0, "sha256");
    source = json_string(&json, 0, "source");
    ok = !strcmp(json_string(&json, 0, "status"), "ready") &&
         release_version(item, json_string(&json, 0, "version")) &&
         !strcmp(json_string(&json, 0, "asset"), item->asset) &&
         valid_hash(hash) && (!strcmp(source, "github") || !strcmp(source, "gitee"));
    if (ok) {
        strcpy_s(item->hash, sizeof(item->hash), hash);
        strcpy_s(item->source, sizeof(item->source), source);
    }
    cdx_json_free(&json);
    return ok;
}

static int write_release(const installation *state, const wchar_t *name, const release *item, int pending) {
    cdx_json_output out;
    char json[512];
    int ok;
    sprintf_s(json, sizeof(json),
        "{\"format_version\":1,\"status\":\"%s\",\"version\":\"%s\",\"tag\":\"v%s\","
        "\"asset\":\"%s\",\"source\":\"%s\",\"sha256\":\"%s\",\"supports_checkupgrade\":true}",
        pending ? "ready" : "installed", item->version, item->version, item->asset, item->source, item->hash);
    cdx_json_output_init(&out); cdx_json_raw(&out, json);
    ok = write_json(state->root, name, &out);
    cdx_json_output_free(&out);
    return ok;
}

static void delete_named(const installation *state, const wchar_t *name) {
    wchar_t path[PATH_CAP];
    if (join_path(path, state->root, name)) DeleteFileW(path);
}

static int remove_owned_tree(const wchar_t *path, unsigned level, unsigned *remaining, ULONGLONG deadline) {
    wchar_t glob[PATH_CAP], child[PATH_CAP];
    WIN32_FIND_DATAW info;
    HANDLE find;
    DWORD attr = GetFileAttributesW(path);
    int ok = 1;
    if (attr == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    if (!*remaining || level > 12 || GetTickCount64() >= deadline) return 0;
    --*remaining;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(path);
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(path);
    if (!join_path(glob, path, L"*")) return 0;
    find = FindFirstFileW(glob, &info);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND && RemoveDirectoryW(path);
    do {
        if (!wcscmp(info.cFileName, L".") || !wcscmp(info.cFileName, L"..")) continue;
        if (!join_path(child, path, info.cFileName) || !remove_owned_tree(child, level + 1, remaining, deadline)) {
            ok = 0;
            break;
        }
    } while (*remaining && GetTickCount64() < deadline && FindNextFileW(find, &info));
    FindClose(find);
    return ok && RemoveDirectoryW(path);
}

static int version_path(const installation *state, const char *version, wchar_t out[PATH_CAP]) {
    wchar_t name[32];
    return widen(name, 32, version) && swprintf_s(out, PATH_CAP, L"%ls\\versions\\%ls", state->root, name) > 0;
}

static void retry_retired(const installation *state, const char *current) {
    wchar_t directory[PATH_CAP], binary[PATH_CAP];
    char old[32];
    unsigned remaining = 512;
    if (!read_version(state->root, RETIRED, old) || compare_versions(old, current) >= 0 ||
        !version_path(state, old, directory) || !join_path(binary, directory, L"cdx.exe")) return;
    /* A mapped runtime cannot be deleted. Leave all of its version files available in that case. */
    if ((regular(binary) && !DeleteFileW(binary)) || !remove_owned_tree(directory, 0, &remaining, GetTickCount64() + 2000)) return;
    delete_named(state, RETIRED);
}

static void retire_version(const installation *state, const char *old, const char *current) {
    cdx_json_output out;
    if (!*old) return;
    retry_retired(state, current);
    if (exists(state->root, RETIRED)) return;
    cdx_json_output_init(&out);
    cdx_json_raw(&out, "{\"version\":"); cdx_json_quote(&out, old, strlen(old)); cdx_json_raw(&out, "}");
    if (write_json(state->root, RETIRED, &out)) retry_retired(state, current);
    cdx_json_output_free(&out);
}

static int safe_archive_path(char *name) {
    char *part = name;
    size_t n = strlen(name);
    if (!n || n >= 240 || *name == '/' || strpbrk(name, "\\:\r\t*?<>|\"")) return 0;
    for (size_t i = 0; i < n; ++i) {
        if (name[i] != '/') continue;
        if (&name[i] == part || name[i - 1] == '.' || name[i - 1] == ' ') return 0;
        part = &name[i + 1];
    }
    return part == name + n || (name[n - 1] != '.' && name[n - 1] != ' ');
}

static unsigned zip_u16(const unsigned char *bytes) {
    return (unsigned)bytes[0] | ((unsigned)bytes[1] << 8);
}

static unsigned zip_u32(const unsigned char *bytes) {
    return zip_u16(bytes) | (zip_u16(bytes + 2) << 16);
}

static int check_archive(const wchar_t *archive) {
    unsigned char tail[65535 + 22], entry[46];
    FILE *file = NULL;
    long length, tail_length, offset, central_end;
    unsigned count, total = 0;
    int ok = 0;
    ULONGLONG deadline = GetTickCount64() + 3000u;
    if (_wfopen_s(&file, archive, L"rb")) return 0;
    if (fseek(file, 0, SEEK_END) || (length = ftell(file)) < 22 || length > ARCHIVE_CAP) goto done;
    tail_length = length < (long)sizeof(tail) ? length : (long)sizeof(tail);
    if (fseek(file, length - tail_length, SEEK_SET) ||
        fread(tail, 1, (size_t)tail_length, file) != (size_t)tail_length) goto done;
    for (offset = tail_length - 22; offset >= 0 && GetTickCount64() < deadline; --offset) {
        if (zip_u32(tail + offset) == 0x06054b50u &&
            zip_u16(tail + offset + 20) == (unsigned)(tail_length - offset - 22)) break;
    }
    if (offset < 0 || GetTickCount64() >= deadline) goto done;
    count = zip_u16(tail + offset + 10);
    {
        unsigned central_size = zip_u32(tail + offset + 12);
        unsigned central_start = zip_u32(tail + offset + 16);
        central_end = length - tail_length + offset;
        if (zip_u32(tail + offset + 4) || zip_u16(tail + offset + 8) != count ||
            !count || count > 160 || central_start >= (unsigned)central_end ||
            central_size != (unsigned)central_end - central_start || fseek(file, (long)central_start, SEEK_SET)) goto done;
    }
    for (unsigned i = 0; i < count && GetTickCount64() < deadline; ++i) {
        char name[240];
        unsigned size, name_length, skip, type;
        if (fread(entry, 1, sizeof(entry), file) != sizeof(entry) || zip_u32(entry) != 0x02014b50u) goto done;
        size = zip_u32(entry + 24);
        name_length = zip_u16(entry + 28);
        skip = zip_u16(entry + 30) + zip_u16(entry + 32);
        type = (zip_u32(entry + 38) >> 16) & 0170000u;
        if (!name_length || name_length >= sizeof(name) || size > ARCHIVE_CAP - total ||
            (zip_u16(entry + 8) & 1u) || zip_u16(entry + 34) ||
            (type && type != 0100000u && type != 0040000u) ||
            fread(name, 1, name_length, file) != name_length || memchr(name, 0, name_length)) goto done;
        name[name_length] = '\0';
        if (!safe_archive_path(name) || fseek(file, (long)skip, SEEK_CUR)) goto done;
        total += size;
        if (ftell(file) > central_end) goto done;
    }
    ok = GetTickCount64() < deadline && ftell(file) == central_end;
done:
    fclose(file);
    return ok;
}

static int validate_binary(const installation *state, const wchar_t *directory, const wchar_t *exe, const char *version) {
    const wchar_t *version_args[] = {L"--version"};
    const wchar_t *info_args[] = {L"--request", NULL};
    wchar_t path[PATH_CAP];
    cdx_exec_result result;
    cdx_json_output request;
    cdx_json info;
    char expected[80];
    int ok;
    if (!regular(exe)) return 0;
    sprintf_s(expected, sizeof(expected), "Cordonix cdx %s", version);
    ok = run_child(state, state->root, exe, version_args, 1, 5000, 4096, &result) &&
         result.stdout_bytes.size >= strlen(expected) &&
         !memcmp(result.stdout_bytes.data, expected, strlen(expected)) &&
         strspn((const char *)result.stdout_bytes.data + strlen(expected), "\r\n") ==
             result.stdout_bytes.size - strlen(expected);
    cdx_result_free(&result);
    if (!ok || !join_path(path, directory, L".tool-info.json")) return 0;
    cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"operation\":\"tool_info\",\"arguments\":{}}");
    ok = write_json(directory, L".tool-info.json", &request);
    cdx_json_output_free(&request);
    if (!ok) return 0;
    info_args[1] = path;
    ok = run_child(state, state->root, exe, info_args, 2, 5000, 8192, &result);
    if (ok) {
        ok = cdx_json_parse(&info, (const char *)result.stdout_bytes.data, result.stdout_bytes.size) &&
             !strcmp(json_string(&info, 0, "status"), "ok") &&
             !strcmp(json_string(&info, 0, "name"), "Cordonix") &&
             !strcmp(json_string(&info, 0, "version"), version) &&
             !strcmp(json_string(&info, 0, "platform"), "windows") &&
             !strcmp(json_string(&info, 0, "runtime"), "C11");
        cdx_json_free(&info);
    }
    cdx_result_free(&result);
    DeleteFileW(path);
    return ok;
}

static int publish_release(const installation *state, const release *item, const char *old) {
    wchar_t archive[PATH_CAP], temporary[PATH_CAP], directory[PATH_CAP], versions[PATH_CAP], executable[PATH_CAP];
    wchar_t identifier[40], staged_archive[PATH_CAP];
    const wchar_t *args[] = {L"-xf", L".cdx-package.zip", L"--exclude", L".cdx-package.zip"};
    GUID guid;
    cdx_exec_result result;
    ULONGLONG cleanup_deadline;
    unsigned remaining = 512;
    int ok;
    if (!join_path(archive, state->root, ARCHIVE) || !hash_matches(archive, item->hash) || !check_archive(archive)) {
        fputs("Cordonix could not verify the ZIP digest or archive inventory.\n", stderr);
        return 0;
    }
    if (
        !version_path(state, item->version, directory) || !join_path(versions, state->root, L"versions") ||
        FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(&guid, identifier, 40) ||
        swprintf_s(temporary, PATH_CAP, L"%ls\\.native-stage-%ls", state->root, identifier) <= 0 ||
        !CreateDirectoryW(temporary, NULL)) return 0;
    ok = join_path(staged_archive, temporary, L".cdx-package.zip") &&
         CreateHardLinkW(staged_archive, archive, NULL);
    if (ok) {
        ok = run_child(state, temporary, state->tar, args, 4, 20000, 16384, &result);
        cdx_result_free(&result);
        if (!DeleteFileW(staged_archive)) ok = 0;
    }
    if (!ok) fputs("Cordonix could not extract the verified ZIP.\n", stderr);
    if (ok) {
        ok = join_path(executable, temporary, L"cdx.exe") && validate_binary(state, temporary, executable, item->version);
        if (!ok) fputs("Cordonix could not verify the extracted runtime identity.\n", stderr);
    }
    if (ok) {
        ok = 0;
        if (make_directory(versions)) {
            for (unsigned attempt = 0; attempt < 6 && GetTickCount64() < state->deadline; ++attempt) {
                DWORD error;
                if (MoveFileExW(temporary, directory, MOVEFILE_WRITE_THROUGH)) { ok = 1; break; }
                error = GetLastError();
                if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION) break;
                Sleep(200);
            }
        }
        if (!ok) fputs("Cordonix could not publish the verified version directory.\n", stderr);
    }
    if (!ok) {
        cleanup_deadline = GetTickCount64() + 2000;
        (void)remove_owned_tree(temporary, 0, &remaining, cleanup_deadline);
        return 0;
    }
    if (!write_release(state, CURRENT, item, 0)) {
        (void)remove_owned_tree(directory, 0, &remaining, GetTickCount64() + 2000);
        return 0;
    }
    retire_version(state, old, item->version);
    return 1;
}

static int ensure_launcher(const installation *state) {
    wchar_t launcher[PATH_CAP], executable[PATH_CAP], temporary[PATH_CAP];
    DWORD length;
    if (!join_path(launcher, state->root, LAUNCHER) || !join_path(temporary, state->root, L".native-launcher.tmp")) return 0;
    if (regular(launcher)) return 1;
    length = GetModuleFileNameW(NULL, executable, PATH_CAP);
    if (!length || length >= PATH_CAP || !CopyFileW(executable, temporary, FALSE)) return 0;
    if (MoveFileExW(temporary, launcher, MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(temporary);
    return 0;
}

static int show_result(const installation *state, const char *operation, const release *item, int success) {
    wchar_t launcher[PATH_CAP];
    cdx_json_output out;
    cdx_json_output_init(&out);
    cdx_json_raw(&out, success ? "{\"status\":\"PASS\",\"operation\":" : "{\"status\":\"FAIL\",\"operation\":");
    cdx_json_quote(&out, operation, strlen(operation));
    if (item) {
        cdx_json_raw(&out, ",\"version\":"); cdx_json_quote(&out, item->version, strlen(item->version));
        cdx_json_raw(&out, ",\"asset\":"); cdx_json_quote(&out, item->asset, strlen(item->asset));
        cdx_json_raw(&out, ",\"source\":"); cdx_json_quote(&out, item->source, strlen(item->source));
        cdx_json_raw(&out, ",\"sha256\":"); cdx_json_quote(&out, item->hash, strlen(item->hash));
    }
    if (join_path(launcher, state->root, LAUNCHER)) {
        cdx_json_raw(&out, ",\"launcher\":"); quote_wide(&out, launcher);
    }
    cdx_json_raw(&out, state->enabled ? ",\"auto_update_enabled\":true" : ",\"auto_update_enabled\":false");
    cdx_json_raw(&out, ",\"config_updated\":false}");
    if (!out.failed) puts(out.data);
    cdx_json_output_free(&out);
    return success ? 0 : 1;
}

static int select_release(const installation *state, release *item, const char *current, int check_only,
                          const wchar_t *archive) {
    const char *sources[] = {"github", "gitee"};
    const wchar_t *urls[] = {state->github, state->gitee};
    for (size_t i = 0; i < 2 && GetTickCount64() < state->deadline; ++i) {
        int status;
        if (strcmp(state->source, "auto") && strcmp(state->source, sources[i])) continue;
        memset(item, 0, sizeof(*item));
        if (!read_catalog(state, urls[i], sources[i], item)) continue;
        if (check_only || compare_versions(item->version, current) <= 0) return 1;
        status = get_archive(state, item, archive);
        if (status > 0) return 1;
        delete_named(state, ARCHIVE);
        if (status < 0) return -1;
    }
    return 0;
}

static void local_day(char day[16]) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    sprintf_s(day, 16, "%04u-%02u-%02u", (unsigned)now.wYear, (unsigned)now.wMonth, (unsigned)now.wDay);
}

static int attempt_today(const installation *state) {
    cdx_json json;
    char day[16];
    int same;
    if (!json_file(state->root, ATTEMPT, &json)) return 0;
    local_day(day);
    same = !strcmp(json_string(&json, 0, "day"), day);
    cdx_json_free(&json);
    return same;
}

static int record_attempt(const installation *state, const char *status) {
    char day[16], text[128];
    cdx_json_output out;
    int ok;
    local_day(day);
    sprintf_s(text, sizeof(text), "{\"day\":\"%s\",\"status\":\"%s\"}", day, status);
    cdx_json_output_init(&out); cdx_json_raw(&out, text);
    ok = write_json(state->root, ATTEMPT, &out);
    cdx_json_output_free(&out);
    return ok;
}

static int download_pending(installation *state) {
    wchar_t archive[PATH_CAP];
    char current[32];
    release item = {0};
    int selected;
    if (!state->enabled) return show_result(state, "disabled", NULL, 1);
    if (!read_version(state->root, CURRENT, current)) return show_result(state, "invalid_current", NULL, 0);
    if (read_pending(state, &item) && compare_versions(item.version, current) > 0) {
        (void)record_attempt(state, "pending");
        return show_result(state, "pending_update_ready", &item, 1);
    }
    delete_named(state, PENDING);
    delete_named(state, ARCHIVE);
    if (!system_tools(state) || !join_path(archive, state->root, ARCHIVE)) {
        (void)record_attempt(state, "failed");
        return show_result(state, "system_tools_unavailable", NULL, 0);
    }
    selected = select_release(state, &item, current, 0, archive);
    if (selected > 0 && compare_versions(item.version, current) > 0) {
        if (write_release(state, PENDING, &item, 1)) {
            (void)record_attempt(state, "pending");
            return show_result(state, "downloaded", &item, 1);
        }
        delete_named(state, ARCHIVE);
        selected = 0;
    }
    (void)record_attempt(state, selected > 0 ? "up_to_date" : "failed");
    return show_result(state, selected > 0 ? "up_to_date" : selected < 0 ? "integrity_error" : "download_failed",
                       selected > 0 ? &item : NULL, selected > 0);
}

int cdx_install_native_present(const wchar_t *root) {
    return exists(root, LAUNCHER);
}

int cdx_install_native_check(const wchar_t *root) {
    installation state = {0};
    int status;
    if (wcscpy_s(state.root, PATH_CAP, root)) return 2;
    state.deadline = GetTickCount64() + INSTALL_BUDGET;
    if (!lock_install(&state)) return show_result(&state, "busy", NULL, 0);
    status = settings_read(&state) ? download_pending(&state) : show_result(&state, "invalid_settings", NULL, 0);
    unlock_install(&state);
    return status;
}

static int start_runtime(const wchar_t *exe, const wchar_t *cwd, const wchar_t *const *args,
                         size_t count, int background) {
    cdx_exec_request request = {0};
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION process = {0};
    wchar_t *command;
    HANDLE job = NULL;
    DWORD code = 1;
    BOOL started;
    si.cb = sizeof(si);
    request.program = exe; request.args = args; request.arg_count = count;
    command = cdx_win32_build_command(&request);
    if (!command) return 1;
    if (!background) {
        const DWORD ids[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
        HANDLE handles[3] = {NULL, NULL, NULL};
        HANDLE parent = GetCurrentProcess();
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
        size_t i;
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        job = CreateJobObjectW(NULL, NULL);
        if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
            if (job) CloseHandle(job);
            free(command);
            return 1;
        }
        for (i = 0; i < 3; ++i) {
            HANDLE handle = GetStdHandle(ids[i]);
            if (!handle || handle == INVALID_HANDLE_VALUE ||
                !DuplicateHandle(parent, handle, parent, &handles[i], 0, TRUE, DUPLICATE_SAME_ACCESS)) break;
        }
        if (i == 3) {
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = handles[0]; si.hStdOutput = handles[1]; si.hStdError = handles[2];
        }
        started = i == 3 && CreateProcessW(exe, command, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, cwd, &si, &process);
        for (i = 0; i < 3; ++i) if (handles[i]) CloseHandle(handles[i]);
    } else {
        started = CreateProcessW(exe, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, cwd, &si, &process);
    }
    free(command);
    if (!started) {
        if (job) CloseHandle(job);
        return 1;
    }
    if (job && (!AssignProcessToJobObject(job, process.hProcess) || ResumeThread(process.hThread) == (DWORD)-1)) {
        TerminateProcess(process.hProcess, 1);
        (void)WaitForSingleObject(process.hProcess, 2000u);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(job);
        return 1;
    }
    CloseHandle(process.hThread);
    if (background) code = 0;
    else if (WaitForSingleObject(process.hProcess, 24u * 60u * 60u * 1000u + 10000u) == WAIT_OBJECT_0)
        (void)GetExitCodeProcess(process.hProcess, &code);
    else {
        TerminateProcess(process.hProcess, 1);
        (void)WaitForSingleObject(process.hProcess, 2000u);
    }
    CloseHandle(process.hProcess);
    if (job) CloseHandle(job);
    return (int)code;
}

int cdx_install_native_launch(int argc, wchar_t **argv) {
    installation state = {0};
    wchar_t directory[PATH_CAP], executable[PATH_CAP], cwd[PATH_CAP], *leaf;
    const wchar_t *worker[] = {L"--checkupgrade", L"--install-root", state.root};
    char current[32];
    release pending = {0};
    DWORD length;
    int claimed = 0, applied = 0;
    if (argc < 1 || argc > 4) return 2;
    length = GetModuleFileNameW(NULL, state.root, PATH_CAP);
    if (!length || length >= PATH_CAP || !(leaf = wcsrchr(state.root, L'\\'))) return 2;
    *leaf = L'\0';
    length = GetCurrentDirectoryW(PATH_CAP, cwd);
    if (!length || length >= PATH_CAP || !read_version(state.root, CURRENT, current)) return 2;
    state.deadline = GetTickCount64() + 45000u;
    if (lock_install(&state)) {
        if (!read_version(state.root, CURRENT, current)) {
            unlock_install(&state);
            return 2;
        }
        retry_retired(&state, current);
        if (read_pending(&state, &pending) && compare_versions(pending.version, current) > 0) {
            if (system_tools(&state) && publish_release(&state, &pending, current)) {
                fprintf(stderr, "Cordonix updated from %s to %s.\n", current, pending.version);
                strcpy_s(current, sizeof(current), pending.version);
                delete_named(&state, PENDING); delete_named(&state, ARCHIVE);
                applied = 1;
            } else {
                fputs("Cordonix pending update failed verification or installation. Using the current version.\n", stderr);
                delete_named(&state, PENDING); delete_named(&state, ARCHIVE);
                (void)record_attempt(&state, "apply_failed");
            }
        }
        if (!applied && settings_read(&state) && state.enabled && !attempt_today(&state))
            claimed = record_attempt(&state, "checking");
        unlock_install(&state);
    }
    if (!version_path(&state, current, directory) || !join_path(executable, directory, L"cdx.exe")) return 2;
    if (!regular(executable) &&
        (!read_version(state.root, CURRENT, current) || !version_path(&state, current, directory) ||
         !join_path(executable, directory, L"cdx.exe") || !regular(executable))) return 2;
    if (claimed && start_runtime(executable, state.root, worker, 3, 1))
        fputs("Cordonix could not start the daily update worker.\n", stderr);
    return start_runtime(executable, cwd, (const wchar_t *const *)argv, (size_t)argc, 0);
}

int cdx_install_native(int argc, wchar_t **argv) {
    installation state = {0};
    wchar_t archive[PATH_CAP], requested[PATH_CAP] = L"", normalized[PATH_CAP], local[PATH_CAP];
    const wchar_t *option_source = NULL, *proxy = NULL, *github = NULL, *gitee = NULL;
    char current[32] = "";
    release item = {0};
    const char *operation = "install_failed";
    int check_only = 0, toggle = -1, selected, success = 0, i, owns_download = 0;
    DWORD n;
    if (argc > 14) return 2;
    for (i = 0; i < argc; ++i) {
        const wchar_t *arg = argv[i];
        if (!wcscmp(arg, L"--check-only")) check_only = 1;
        else if (!wcscmp(arg, L"--enable-auto-update")) toggle = 1;
        else if (!wcscmp(arg, L"--disable-auto-update")) toggle = 0;
        else if (i + 1 >= argc) return 2;
        else if (!wcscmp(arg, L"--install-root")) {
            if (wcscpy_s(requested, PATH_CAP, argv[++i])) return 2;
        } else if (!wcscmp(arg, L"--source")) option_source = argv[++i];
        else if (!wcscmp(arg, L"--proxy")) proxy = argv[++i];
        else if (!wcscmp(arg, L"--github-api")) github = argv[++i];
        else if (!wcscmp(arg, L"--gitee-api")) gitee = argv[++i];
        else return 2;
    }
    if (!*requested) {
        n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, PATH_CAP);
        if (!n || n >= PATH_CAP || !join_path(requested, local, L"Cordonix")) return 2;
    }
    if (!((requested[0] && requested[1] == L':' && (requested[2] == L'\\' || requested[2] == L'/')) ||
          (requested[0] == L'\\' && requested[1] == L'\\'))) return 2;
    n = GetFullPathNameW(requested, PATH_CAP, normalized, NULL);
    if (!n || n >= PATH_CAP || wcscpy_s(state.root, PATH_CAP, normalized)) return 2;
    state.deadline = GetTickCount64() + INSTALL_BUDGET;
    if (!check_only && (!make_directory(state.root) || !lock_install(&state)))
        return show_result(&state, "install_root_unavailable_or_busy", NULL, 0);
    if (!settings_read(&state)) { operation = "invalid_settings"; goto done; }
    if ((option_source && !(state.source = source_name(option_source))) ||
        (proxy && wcscpy_s(state.proxy, URL_CAP, proxy)) ||
        (github && (wcscpy_s(state.github, URL_CAP, github) || !asset_url(state.github))) ||
        (gitee && (wcscpy_s(state.gitee, URL_CAP, gitee) || !asset_url(state.gitee)))) {
        operation = "invalid_options"; goto done;
    }
    if (toggle >= 0) {
        state.enabled = toggle;
        if (!toggle) {
            operation = "disable_auto_update";
            success = check_only || settings_write(&state);
            goto done;
        }
    }
    if (exists(state.root, CURRENT) && !read_version(state.root, CURRENT, current)) {
        operation = "invalid_current"; goto done;
    }
    if (!system_tools(&state) || !join_path(archive, state.root, ARCHIVE)) {
        operation = "system_tools_unavailable"; goto done;
    }
    if (!check_only) {
        if (!ensure_launcher(&state) || !settings_write(&state)) goto done;
        if (read_pending(&state, &item) && compare_versions(item.version, current) > 0) {
            operation = *current ? "update" : "install";
            success = publish_release(&state, &item, current);
            if (!success) operation = "pending_install_failed";
            delete_named(&state, PENDING);
            owns_download = 1;
            goto done;
        }
        delete_named(&state, ARCHIVE);
        delete_named(&state, PENDING);
        owns_download = 1;
    }
    /* A read-only check on a clean machine can run from the Windows directory. */
    if (check_only && GetFileAttributesW(state.root) == INVALID_FILE_ATTRIBUTES) {
        installation queried = state;
        n = GetSystemDirectoryW(queried.root, PATH_CAP);
        selected = n && n < PATH_CAP ? select_release(&queried, &item, current, 1, archive) : 0;
    } else selected = select_release(&state, &item, current, check_only, archive);
    if (selected <= 0) {
        operation = selected < 0 ? "integrity_error" : "download_failed";
        goto done;
    }
    selected = compare_versions(item.version, current);
    operation = selected < 0 ? "older_release" : !selected ? "up_to_date" : *current ? "update" : "install";
    success = check_only || selected <= 0 || publish_release(&state, &item, current);
    if (!success) operation = "install_failed";
done:
    if (!check_only) {
        if (owns_download) delete_named(&state, ARCHIVE);
        unlock_install(&state);
    }
    return show_result(&state, operation, *item.source ? &item : NULL, success);
}
