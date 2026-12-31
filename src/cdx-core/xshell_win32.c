#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#include "cdx/xshell.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define XSHELL_FILE_BYTES (1024u * 1024u)
#define XSHELL_MAX_DEPTH 8u

static int cancelled(cdx_cancel_handle cancellation) {
    return cancellation && WaitForSingleObject(cancellation, 0) == WAIT_OBJECT_0;
}

static int utf8_from_wide(const wchar_t *text, char *output, size_t capacity) {
    int needed;
    if (!text || !output || !capacity) return 0;
    needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, NULL, 0, NULL, NULL);
    if (needed <= 0 || (size_t)needed > capacity) return 0;
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, output, (int)capacity, NULL, NULL) > 0;
}

static wchar_t *wide_from_utf8(const char *text) {
    int needed;
    wchar_t *output;
    if (!text || !*text) return NULL;
    needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (needed <= 0) return NULL;
    output = (wchar_t *)calloc((size_t)needed, sizeof(*output));
    if (output && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, output, needed)) {
        free(output);
        return NULL;
    }
    return output;
}

static void trim_bounds(char **begin, char **end) {
    while (*begin < *end && (**begin == ' ' || **begin == '\t')) ++*begin;
    while (*end > *begin && ((*end)[-1] == ' ' || (*end)[-1] == '\t')) --*end;
}

static void copy_value(char *destination, size_t capacity, const char *begin, const char *end) {
    size_t length;
    while (begin < end && (*begin == ' ' || *begin == '\t')) ++begin;
    while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) --end;
    if (end > begin + 1u && ((*begin == '"' && end[-1] == '"') || (*begin == '\'' && end[-1] == '\''))) {
        ++begin;
        --end;
    }
    length = (size_t)(end - begin);
    if (length >= capacity) length = capacity - 1u;
    memcpy(destination, begin, length);
    destination[length] = 0;
}

static int truthy(const char *value) {
    return value && (!strcmp(value, "1") || !_stricmp(value, "true") || !_stricmp(value, "yes"));
}

static int read_session_file(const wchar_t *path, char **buffer, size_t *length) {
    HANDLE file;
    LARGE_INTEGER size = {0};
    DWORD got = 0;
    char *data;
    if (!path || !buffer || !length) return 0;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > XSHELL_FILE_BYTES) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        return 0;
    }
    data = (char *)calloc((size_t)size.QuadPart + 1u, 1);
    if (!data || !ReadFile(file, data, (DWORD)size.QuadPart, &got, NULL) || got != (DWORD)size.QuadPart) {
        free(data);
        CloseHandle(file);
        return 0;
    }
    CloseHandle(file);
    *buffer = data;
    *length = (size_t)size.QuadPart;
    return 1;
}

static int read_session_text(const wchar_t *path, char **buffer, size_t *length) {
    char *raw = NULL;
    size_t raw_length = 0;
    if (!read_session_file(path, &raw, &raw_length)) return 0;
    if (raw_length >= 2u && (unsigned char)raw[0] == 0xff && (unsigned char)raw[1] == 0xfe) {
        size_t chars = (raw_length - 2u) / 2u;
        wchar_t *wide;
        int needed;
        char *utf8;
        if ((raw_length - 2u) % 2u) { free(raw); return 0; }
        wide = (wchar_t *)calloc(chars + 1u, sizeof(*wide));
        if (!wide) { free(raw); return 0; }
        for (size_t i = 0; i < chars; ++i)
            wide[i] = (wchar_t)((unsigned char)raw[2u + 2u*i] | ((unsigned short)(unsigned char)raw[3u + 2u*i] << 8));
        needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)chars, NULL, 0, NULL, NULL);
        utf8 = needed > 0 ? (char *)calloc((size_t)needed + 1u, 1) : NULL;
        if (!utf8 || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)chars, utf8, needed, NULL, NULL)) {
            free(wide); free(utf8); free(raw); return 0;
        }
        free(wide); free(raw); *buffer = utf8; *length = (size_t)needed; return 1;
    }
    if (raw_length >= 2u && (unsigned char)raw[0] == 0xfe && (unsigned char)raw[1] == 0xff) {
        size_t chars = (raw_length - 2u) / 2u;
        wchar_t *wide;
        int needed;
        char *utf8;
        if ((raw_length - 2u) % 2u) { free(raw); return 0; }
        wide = (wchar_t *)calloc(chars + 1u, sizeof(*wide));
        if (!wide) { free(raw); return 0; }
        for (size_t i = 0; i < chars; ++i)
            wide[i] = (wchar_t)(((unsigned short)(unsigned char)raw[2u + 2u*i] << 8) | (unsigned char)raw[3u + 2u*i]);
        needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)chars, NULL, 0, NULL, NULL);
        utf8 = needed > 0 ? (char *)calloc((size_t)needed + 1u, 1) : NULL;
        if (!utf8 || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)chars, utf8, needed, NULL, NULL)) {
            free(wide); free(utf8); free(raw); return 0;
        }
        free(wide); free(raw); *buffer = utf8; *length = (size_t)needed; return 1;
    }
    if (raw_length >= 3u && (unsigned char)raw[0] == 0xef && (unsigned char)raw[1] == 0xbb && (unsigned char)raw[2] == 0xbf) {
        memmove(raw, raw + 3u, raw_length - 3u);
        raw_length -= 3u;
        raw[raw_length] = 0;
    }
    *buffer = raw; *length = raw_length;
    return 1;
}

static int base64_value(unsigned char value) {
    if (value >= 'A' && value <= 'Z') return value - 'A';
    if (value >= 'a' && value <= 'z') return value - 'a' + 26;
    if (value >= '0' && value <= '9') return value - '0' + 52;
    if (value == '+') return 62;
    if (value == '/') return 63;
    return -1;
}

static int decode_base64(const char *text, unsigned char **output, size_t *length) {
    size_t input_length, capacity, out = 0;
    int values[4], count = 0;
    unsigned char *bytes;
    if (!text || !output || !length) return 0;
    input_length = strlen(text);
    if (!input_length || (input_length % 4u)) return 0;
    capacity = input_length / 4u * 3u + 1u;
    bytes = (unsigned char *)calloc(capacity, 1);
    if (!bytes) return 0;
    for (size_t i = 0; i < input_length; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch == '=') values[count++] = -2;
        else {
            values[count] = base64_value(ch);
            if (values[count] < 0) { free(bytes); return 0; }
            ++count;
        }
        if (count == 4) {
            if (values[0] < 0 || values[1] < 0 || values[2] == -2 && values[3] != -2) { free(bytes); return 0; }
            bytes[out++] = (unsigned char)((values[0] << 2) | (values[1] >> 4));
            if (values[2] != -2) {
                bytes[out++] = (unsigned char)((values[1] << 4) | (values[2] >> 2));
                if (values[3] != -2) bytes[out++] = (unsigned char)((values[2] << 6) | values[3]);
            }
            if ((values[2] == -2 || values[3] == -2) && i + 1u != input_length) { free(bytes); return 0; }
            count = 0;
        }
    }
    *output = bytes; *length = out;
    return 1;
}

static int digest_bytes(LPCWSTR algorithm, const unsigned char *input, size_t length, unsigned char *output, size_t output_length) {
    BCRYPT_ALG_HANDLE provider = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    DWORD object_length = 0, returned = 0;
    unsigned char *object = NULL;
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&provider, algorithm, NULL, 0) != 0 ||
        BCryptGetProperty(provider, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_length, sizeof(object_length), &returned, 0) != 0) goto done;
    object = (unsigned char *)calloc(object_length, 1);
    if (!object || BCryptCreateHash(provider, &hash, object, object_length, NULL, 0, 0) != 0 ||
        BCryptHashData(hash, (PUCHAR)input, (ULONG)length, 0) != 0 ||
        BCryptFinishHash(hash, output, (ULONG)output_length, 0) != 0) goto done;
    ok = 1;
done:
    if (hash) BCryptDestroyHash(hash);
    if (provider) BCryptCloseAlgorithmProvider(provider, 0);
    if (object) { SecureZeroMemory(object, object_length); free(object); }
    return ok;
}

static void rc4_crypt(const unsigned char *key, size_t key_length, const unsigned char *input, unsigned char *output, size_t length) {
    unsigned char state[256];
    unsigned int j = 0, x = 0, y = 0;
    for (unsigned int i = 0; i < 256u; ++i) state[i] = (unsigned char)i;
    for (unsigned int i = 0; i < 256u; ++i) {
        unsigned char swap;
        j = (j + state[i] + key[i % key_length]) & 255u;
        swap = state[i]; state[i] = state[j]; state[j] = swap;
    }
    for (size_t i = 0; i < length; ++i) {
        unsigned char swap;
        x = (x + 1u) & 255u;
        y = (y + state[x]) & 255u;
        swap = state[x]; state[x] = state[y]; state[y] = swap;
        output[i] = input[i] ^ state[(state[x] + state[y]) & 255u];
    }
    SecureZeroMemory(state, sizeof(state));
}

static int current_windows_identity(char *username, size_t username_capacity, char *sid, size_t sid_capacity) {
    wchar_t user_w[256];
    DWORD user_length = (DWORD)(sizeof(user_w) / sizeof(user_w[0]));
    HANDLE token = NULL;
    DWORD required = 0;
    TOKEN_USER *token_user = NULL;
    LPWSTR sid_w = NULL;
    int ok = 0;
    if (!GetUserNameW(user_w, &user_length) || !utf8_from_wide(user_w, username, username_capacity) ||
        !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) goto done;
    (void)GetTokenInformation(token, TokenUser, NULL, 0, &required);
    token_user = required ? (TOKEN_USER *)calloc(required, 1) : NULL;
    if (!token_user || !GetTokenInformation(token, TokenUser, token_user, required, &required) ||
        !ConvertSidToStringSidW(token_user->User.Sid, &sid_w) || !utf8_from_wide(sid_w, sid, sid_capacity)) goto done;
    ok = 1;
done:
    if (sid_w) LocalFree(sid_w);
    if (token_user) { SecureZeroMemory(token_user, required); free(token_user); }
    if (token) CloseHandle(token);
    return ok;
}

static int decrypt_xshell_password(const cdx_xshell_session *session, const char *encoded, char **password) {
    double version;
    char username[256], sid[256], identity[512];
    unsigned char key[32], *cipher = NULL, *plain = NULL, checksum[32];
    size_t cipher_length = 0, plain_length = 0;
    const char *constant = "!X@s#h$e%l^l&";
    int ok = 0;
    if (!session || !encoded || !*encoded || !password || !*session->version ||
        !current_windows_identity(username, sizeof(username), sid, sizeof(sid))) return 0;
    version = strtod(session->version, NULL);
    if (version <= 0.0 || !decode_base64(encoded, &cipher, &cipher_length)) goto done;
    if (version < 5.1) {
        if (!digest_bytes(BCRYPT_MD5_ALGORITHM, (const unsigned char *)constant, strlen(constant), key, 16u)) goto done;
        plain_length = cipher_length;
    } else {
        if (cipher_length < 32u) goto done;
        plain_length = cipher_length - 32u;
        if (version <= 5.2) {
            if (!digest_bytes(BCRYPT_SHA256_ALGORITHM, (const unsigned char *)sid, strlen(sid), key, 32u)) goto done;
        } else {
            (void)snprintf(identity, sizeof(identity), "%s%s", username, sid);
            if (!digest_bytes(BCRYPT_SHA256_ALGORITHM, (const unsigned char *)identity, strlen(identity), key, 32u)) goto done;
        }
    }
    plain = (unsigned char *)calloc(plain_length + 1u, 1);
    if (!plain) goto done;
    rc4_crypt(key, version < 5.1 ? 16u : 32u, cipher, plain, plain_length);
    if (!plain_length || memchr(plain, 0, plain_length) || memchr(plain, '\r', plain_length) || memchr(plain, '\n', plain_length)) goto done;
    if (version >= 5.1 && (!digest_bytes(BCRYPT_SHA256_ALGORITHM, plain, plain_length, checksum, sizeof(checksum)) ||
        memcmp(checksum, cipher + plain_length, sizeof(checksum)))) goto done;
    *password = (char *)plain; plain = NULL; ok = 1;
done:
    if (cipher) { SecureZeroMemory(cipher, cipher_length); free(cipher); }
    if (plain) { SecureZeroMemory(plain, plain_length); free(plain); }
    SecureZeroMemory(key, sizeof(key)); SecureZeroMemory(checksum, sizeof(checksum));
    SecureZeroMemory(identity, sizeof(identity));
    return ok;
}

static void session_name_from_path(const char *path, char *name, size_t capacity) {
    const char *begin = strrchr(path, '\\');
    const char *slash = strrchr(path, '/');
    const char *dot;
    size_t length;
    if (!begin || (slash && slash > begin)) begin = slash;
    begin = begin ? begin + 1 : path;
    dot = strrchr(begin, '.');
    length = dot && !_stricmp(dot, ".xsh") ? (size_t)(dot - begin) : strlen(begin);
    if (length >= capacity) length = capacity - 1u;
    memcpy(name, begin, length);
    name[length] = 0;
}

static int parse_session_values(const wchar_t *path, cdx_xshell_session *session, char *password_out, size_t password_capacity) {
    char *bytes = NULL;
    size_t length = 0, offset = 0;
    char path_utf8[CDX_XSHELL_MAX_PATH + 1u];
    int password_seen = 0, password_saved = 0;
    char encoded_password[8192] = {0};
    if (!path || !session || !read_session_text(path, &bytes, &length)) return 0;
    memset(session, 0, sizeof(*session));
    if (!utf8_from_wide(path, path_utf8, sizeof(path_utf8))) goto fail;
    (void)strcpy_s(session->session_path, sizeof(session->session_path), path_utf8);
    session_name_from_path(path_utf8, session->session_name, sizeof(session->session_name));
    (void)strcpy_s(session->protocol, sizeof(session->protocol), "ssh");
    if (length >= 3u && (unsigned char)bytes[0] == 0xef && (unsigned char)bytes[1] == 0xbb && (unsigned char)bytes[2] == 0xbf) offset = 3u;
    while (offset <= length) {
        char *line = bytes + offset;
        char *end = line;
        char *separator;
        char key[128];
        char value[CDX_XSHELL_MAX_PATH + 1u];
        while ((size_t)(end - bytes) < length && *end != '\r' && *end != '\n') ++end;
        if ((size_t)(end - bytes) < length) {
            *end = 0;
            ++end;
            while ((size_t)(end - bytes) < length && (bytes[end - bytes] == '\r' || bytes[end - bytes] == '\n')) ++end;
            offset = (size_t)(end - bytes);
        } else offset = length + 1u;
        while (*line == ' ' || *line == '\t') ++line;
        if (!*line || *line == ';' || *line == '#') continue;
        if (*line == '[') continue;
        separator = strchr(line, '=');
        if (!separator) continue;
        {
            char *key_begin = line;
            char *key_end = separator;
            trim_bounds(&key_begin, &key_end);
            if ((size_t)(key_end - key_begin) >= sizeof(key)) continue;
            memcpy(key, key_begin, (size_t)(key_end - key_begin));
            key[key_end - key_begin] = 0;
        }
        copy_value(value, sizeof(value), separator + 1, line + strlen(line));
        if (!_stricmp(key, "Version"))
            (void)strcpy_s(session->version, sizeof(session->version), value);
        else if (!_stricmp(key, "Host") || !_stricmp(key, "Hostname") || !_stricmp(key, "RemoteHost"))
            (void)strcpy_s(session->host, sizeof(session->host), value);
        else if (!_stricmp(key, "Port")) session->port = (unsigned int)strtoul(value, NULL, 10);
        else if (!_stricmp(key, "UserName") || !_stricmp(key, "Username") || !_stricmp(key, "User") || !_stricmp(key, "Login"))
            (void)strcpy_s(session->user, sizeof(session->user), value);
        else if (!_stricmp(key, "Protocol")) (void)strcpy_s(session->protocol, sizeof(session->protocol), value);
        else if (!_stricmp(key, "Method") || !_stricmp(key, "AuthMethod") || !_stricmp(key, "AuthenticationMethod") || !_stricmp(key, "AuthType"))
            (void)strcpy_s(session->auth_method, sizeof(session->auth_method), value);
        else if (!_stricmp(key, "PrivateKey") || !_stricmp(key, "PrivateKeyPath") || !_stricmp(key, "UserKey") || !_stricmp(key, "KeyFile"))
            (void)strcpy_s(session->private_key_path, sizeof(session->private_key_path), value);
        else if (!_stricmp(key, "Password")) {
            password_seen = 1;
            if (*value) { password_saved = 1; (void)strcpy_s(encoded_password, sizeof(encoded_password), value); }
        } else if (!_stricmp(key, "SavePassword") || !_stricmp(key, "RememberPassword")) {
            if (truthy(value)) password_saved = 1;
        }
    }
    if (!*session->auth_method) {
        if (*session->private_key_path) (void)strcpy_s(session->auth_method, sizeof(session->auth_method), "publickey");
        else if (password_saved) (void)strcpy_s(session->auth_method, sizeof(session->auth_method), "password");
        else (void)strcpy_s(session->auth_method, sizeof(session->auth_method), "unknown");
    }
    if (password_saved) (void)strcpy_s(session->password_status, sizeof(session->password_status), "stored_in_xshell");
    else if (password_seen) (void)strcpy_s(session->password_status, sizeof(session->password_status), "not_stored");
    else (void)strcpy_s(session->password_status, sizeof(session->password_status), "unknown");
    if (password_out && password_capacity) (void)strcpy_s(password_out, password_capacity, encoded_password);
    free(bytes);
    return 1;
fail:
    free(bytes);
    return 0;
}

static int parse_session(const wchar_t *path, cdx_xshell_session *session) {
    return parse_session_values(path, session, NULL, 0);
}

static int is_session_file(const wchar_t *name) {
    const wchar_t *dot = wcsrchr(name, L'.');
    return dot && !_wcsicmp(dot, L".xsh");
}

static int scan_directory(const wchar_t *root, unsigned int depth, size_t max_entries,
                          cdx_cancel_handle cancellation, cdx_xshell_scan_result *result) {
    wchar_t pattern[CDX_XSHELL_MAX_PATH + 1u];
    WIN32_FIND_DATAW data;
    HANDLE find;
    if (depth > XSHELL_MAX_DEPTH || result->count >= max_entries || cancelled(cancellation)) return 1;
    if (swprintf_s(pattern, sizeof(pattern) / sizeof(pattern[0]), L"%ls\\*", root) < 0) return 0;
    find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return 1;
    do {
        wchar_t child[CDX_XSHELL_MAX_PATH + 1u];
        if (cancelled(cancellation)) { FindClose(find); return 0; }
        if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
        if (swprintf_s(child, sizeof(child) / sizeof(child[0]), L"%ls\\%ls", root, data.cFileName) < 0) continue;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < XSHELL_MAX_DEPTH) (void)scan_directory(child, depth + 1u, max_entries, cancellation, result);
        } else if (is_session_file(data.cFileName)) {
            if (result->count >= max_entries) { result->truncated = 1; break; }
            if (parse_session(child, &result->sessions[result->count])) ++result->count;
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return 1;
}

static void add_default_root(wchar_t roots[][CDX_XSHELL_MAX_PATH + 1u], size_t *count, size_t capacity, const wchar_t *base, const wchar_t *suffix) {
    if (!base || !*base || *count >= capacity) return;
    if (swprintf_s(roots[*count], CDX_XSHELL_MAX_PATH + 1u, L"%ls\\%ls", base, suffix) >= 0) ++*count;
}

static size_t default_roots(wchar_t roots[][CDX_XSHELL_MAX_PATH + 1u], size_t capacity) {
    wchar_t user_profile[CDX_XSHELL_MAX_PATH + 1u] = {0};
    wchar_t app_data[CDX_XSHELL_MAX_PATH + 1u] = {0};
    size_t count = 0;
    DWORD got;
    got = GetEnvironmentVariableW(L"USERPROFILE", user_profile, CDX_XSHELL_MAX_PATH + 1u);
    if (got && got < CDX_XSHELL_MAX_PATH + 1u) {
        for (unsigned int version = 4u; version <= 9u; ++version) {
            wchar_t suffix[256];
            (void)swprintf_s(suffix, sizeof(suffix) / sizeof(suffix[0]), L"Documents\\NetSarang Computer\\%u\\Xshell\\Sessions", version);
            add_default_root(roots, &count, capacity, user_profile, suffix);
        }
        add_default_root(roots, &count, capacity, user_profile, L"Documents\\NetSarang\\Xshell\\Sessions");
    }
    got = GetEnvironmentVariableW(L"APPDATA", app_data, CDX_XSHELL_MAX_PATH + 1u);
    if (got && got < CDX_XSHELL_MAX_PATH + 1u) {
        for (unsigned int version = 4u; version <= 9u; ++version) {
            wchar_t suffix[256];
            (void)swprintf_s(suffix, sizeof(suffix) / sizeof(suffix[0]), L"NetSarang Computer\\%u\\Xshell\\Sessions", version);
            add_default_root(roots, &count, capacity, app_data, suffix);
        }
        add_default_root(roots, &count, capacity, app_data, L"NetSarang\\Xshell\\Sessions");
    }
    return count;
}

void cdx_xshell_scan(const char *root_path, size_t max_entries,
                     cdx_cancel_handle cancellation, cdx_xshell_scan_result *result) {
    wchar_t roots[16][CDX_XSHELL_MAX_PATH + 1u];
    size_t root_count = 0;
    if (!result) return;
    memset(result, 0, sizeof(*result));
    result->status = "validation_error";
    result->message = "Supply a bounded Xshell session root or use the default user data roots";
    result->cleanup_complete = 1;
    if (!max_entries || max_entries > CDX_XSHELL_MAX_SESSIONS) max_entries = CDX_XSHELL_MAX_SESSIONS;
    result->sessions = (cdx_xshell_session *)calloc(max_entries, sizeof(*result->sessions));
    if (!result->sessions) { result->status = "execution_error"; result->message = "Cannot allocate bounded Xshell session results"; return; }
    if (root_path && *root_path) {
        wchar_t *root = wide_from_utf8(root_path);
        if (!root) { result->status = "validation_error"; goto done; }
        if (GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES) { free(root); result->status = "not_found"; result->message = "Xshell session root does not exist"; goto done; }
        root_count = 1;
        (void)wcsncpy_s(roots[0], CDX_XSHELL_MAX_PATH + 1u, root, _TRUNCATE);
        free(root);
    } else root_count = default_roots(roots, sizeof(roots) / sizeof(roots[0]));
    result->status = "completed";
    result->message = "Xshell session scan completed without returning password material";
    for (size_t i = 0; i < root_count && result->count < max_entries; ++i) {
        DWORD attributes = GetFileAttributesW(roots[i]);
        if (attributes == INVALID_FILE_ATTRIBUTES) continue;
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) (void)scan_directory(roots[i], 0u, max_entries, cancellation, result);
        else if (is_session_file(roots[i])) (void)parse_session(roots[i], &result->sessions[result->count++]);
        if (cancelled(cancellation)) { result->status = "cancelled"; result->message = "Xshell session scan cancelled"; break; }
    }
    if (!result->count && !result->truncated && !strcmp(result->status, "completed"))
        result->message = "No Xshell session files found in the bounded roots";
done:
    return;
}

void cdx_xshell_scan_result_free(cdx_xshell_scan_result *result) {
    if (!result) return;
    free(result->sessions);
    memset(result, 0, sizeof(*result));
}

void cdx_xshell_credentials_free(cdx_xshell_credentials *credentials) {
    if (!credentials) return;
    if (credentials->password) { SecureZeroMemory(credentials->password, strlen(credentials->password)); free(credentials->password); }
    SecureZeroMemory(credentials, sizeof(*credentials));
}

int cdx_xshell_load_credentials(const char *session_path, cdx_cancel_handle cancellation,
                               cdx_xshell_credentials *credentials, const char **error_message) {
    wchar_t *path = NULL;
    char encoded[8192] = {0};
    const char *error = "Xshell session could not be read";
    if (error_message) *error_message = error;
    if (!credentials || !session_path || !*session_path || cancelled(cancellation)) {
        if (error_message) *error_message = cancelled(cancellation) ? "Xshell session load cancelled" : "Supply an existing Xshell session path";
        return 0;
    }
    memset(credentials, 0, sizeof(*credentials));
    path = wide_from_utf8(session_path);
    if (!path || !is_session_file(path) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES ||
        !parse_session_values(path, &credentials->session, encoded, sizeof(encoded))) {
        error = "Xshell session file was not found or could not be parsed";
        goto fail;
    }
    if (!credentials->session.port) credentials->session.port = 22u;
    if (_stricmp(credentials->session.protocol, "ssh") && _stricmp(credentials->session.protocol, "SSH")) {
        error = "The Xshell session is not an SSH session";
        goto fail;
    }
    if (!*credentials->session.host || !*credentials->session.user) {
        error = "The Xshell session does not contain a host and user";
        goto fail;
    }
    if (*encoded) {
        if (!decrypt_xshell_password(&credentials->session, encoded, &credentials->password)) {
            credentials->password_master_required = 1;
            error = "The Xshell password requires a compatible current-user identity or an Xshell master password";
            goto fail;
        }
        credentials->password_available = 1;
    }
    if (!*credentials->session.private_key_path && !credentials->password_available) {
        error = "The Xshell session contains no usable password or private-key identity";
        goto fail;
    }
    free(path);
    return 1;
fail:
    if (error_message) *error_message = error;
    free(path);
    cdx_xshell_credentials_free(credentials);
    return 0;
}

static int xshell_executable(wchar_t *path, size_t capacity) {
    wchar_t *program_files = NULL;
    wchar_t *program_files_x86 = NULL;
    const wchar_t *bases[2];
    DWORD length;
    program_files = (wchar_t *)calloc(32768u, sizeof(wchar_t));
    program_files_x86 = (wchar_t *)calloc(32768u, sizeof(wchar_t));
    if (!program_files || !program_files_x86) { free(program_files); free(program_files_x86); return 0; }
    length = GetEnvironmentVariableW(L"ProgramFiles", program_files, 32768u);
    if (!length || length >= 32768u) program_files[0] = 0;
    length = GetEnvironmentVariableW(L"ProgramFiles(x86)", program_files_x86, 32768u);
    if (!length || length >= 32768u) program_files_x86[0] = 0;
    bases[0] = program_files_x86;
    bases[1] = program_files;
    for (size_t b = 0; b < 2u; ++b) {
        for (unsigned int version = 9u; version >= 4u; --version) {
            if (!*bases[b] || swprintf_s(path, capacity, L"%ls\\NetSarang\\Xshell %u\\Xshell.exe", bases[b], version) < 0) continue;
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) { free(program_files); free(program_files_x86); return 1; }
        }
    }
    free(program_files); free(program_files_x86);
    return 0;
}

void cdx_xshell_open(const char *session_path, uint32_t wait_ms,
                     cdx_cancel_handle cancellation, cdx_xshell_open_result *result) {
    (void)session_path;
    (void)wait_ms;
    (void)cancellation;
    if (!result) return;
    memset(result, 0, sizeof(*result));
    result->status = "not_supported";
    result->message = "Cordonix reads Xshell sessions natively and does not launch Xshell";
    result->cleanup_complete = 1;
}