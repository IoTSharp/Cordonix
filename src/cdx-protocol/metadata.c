#define _POSIX_C_SOURCE 200809L
#include "cdx/operations.h"
#include "cdx/filesystem.h"
#include "../cdx-workspace/document_internal.h"
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <time.h>
#endif

typedef struct metadata_request {
    cdx_cancel_handle cancellation;
    uint64_t deadline;
    unsigned offset, limit;
    const char *stop;
} metadata_request;

typedef struct span {
    const unsigned char *p;
    size_t n;
} span;

static uint64_t milliseconds(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return UINT64_MAX;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

static int stopped(metadata_request *request) {
#ifdef _WIN32
    if (request->cancellation && WaitForSingleObject(request->cancellation, 0) == WAIT_OBJECT_0) request->stop = "cancelled";
#else
    if (request->cancellation && atomic_load(request->cancellation)) request->stop = "cancelled";
#endif
    if (!request->stop && milliseconds() >= request->deadline) request->stop = "timed_out";
    return request->stop != NULL;
}

static int fits(span data, size_t at, size_t length) {
    return at <= data.n && length <= data.n - at;
}

static span slice(span data, size_t at, size_t length) {
    span r = {0};
    if (fits(data, at, length)) { r.p = data.p + at; r.n = length; }
    return r;
}

/* Decode only inside a previously checked record. */
static unsigned u16(const unsigned char *p) {
    return p[0] | ((unsigned)p[1] << 8);
}

static uint32_t u32(const unsigned char *p) {
    return u16(p) | ((uint32_t)u16(p + 2) << 16);
}

static void zip_entry(cdx_json_output *out, const unsigned char *entry, size_t length) {
    cdx_json_raw(out, "{\"name\":"); cdx_json_quote(out, (const char *)entry + 46, length);
    cdx_json_raw(out, ",\"compressed_size\":"); cdx_json_uint(out, u32(entry + 20));
    cdx_json_raw(out, ",\"size\":"); cdx_json_uint(out, u32(entry + 24));
    cdx_json_raw(out, ",\"crc32\":"); cdx_json_uint(out, u32(entry + 16));
    cdx_json_raw(out, ",\"method\":"); cdx_json_uint(out, u16(entry + 10));
    cdx_json_raw(out, ",\"flags\":"); cdx_json_uint(out, u16(entry + 8));
    cdx_json_raw(out, "}");
}

static const char *zip_directory(span file, metadata_request *request, cdx_json_output *out) {
    const unsigned char *end = NULL;
    size_t start, at, pos;
    unsigned comment, count, i, returned = 0;
    int full = 0;
    if (file.n < 22) return "invalid_zip";
    for (comment = 0; comment <= 65535 && comment <= file.n - 22; ++comment) {
        const unsigned char *p = file.p + file.n - 22 - comment;
        if ((comment & 255u) == 0 && stopped(request)) return request->stop;
        if (u32(p) == 0x06054b50 && u16(p + 20) == comment) { end = p; break; }
    }
    if (!end) return "invalid_zip";
    pos = (size_t)(end - file.p);
    count = u16(end + 10);
    start = u32(end + 16);
    if (u16(end + 4) || u16(end + 6) || u16(end + 8) != count || count == 65535 ||
        start == UINT32_MAX || u32(end + 12) == UINT32_MAX ||
        (pos >= 20 && u32(end - 20) == 0x07064b50)) return "not_supported";
    if (start > pos || pos - start != u32(end + 12) || (count == 0 && start != 0)) return "invalid_zip";
    if (request->offset > count) return "validation_error";
    cdx_json_raw(out, "{\"status\":\"ok\",\"format\":\"zip\",\"entries\":[");
    at = start;
    for (i = 0; i < count; ++i) {
        const unsigned char *entry, *local;
        size_t length, record, header, data, j;
        if (stopped(request)) return request->stop;
        if (pos - at < 46) return "invalid_zip";
        entry = file.p + at;
        length = u16(entry + 28);
        record = 46 + length + u16(entry + 30) + u16(entry + 32);
        if (u32(entry) != 0x02014b50 || !length || record > pos - at) return "invalid_zip";
        if (length > 4096) return "too_large";
        header = u32(entry + 42);
        if (u16(entry + 34) || header == UINT32_MAX || u32(entry + 20) == UINT32_MAX ||
            u32(entry + 24) == UINT32_MAX) return "not_supported";
        if (header > start || start - header < 30 + length) return "invalid_zip";
        local = file.p + header;
        if (u32(local) != 0x04034b50 || u16(local + 26) != length || u16(local + 8) != u16(entry + 10) ||
            memcmp(local + 30, entry + 46, length)) return "invalid_zip";
        data = header + 30 + length + u16(local + 28);
        if (data > start || u32(entry + 20) > start - data) return "invalid_zip";
        if (!(u16(entry + 8) & 0x800u)) {
            for (j = 0; j < length; ++j) {
                if ((j & 255u) == 0 && stopped(request)) return request->stop;
                if (entry[46 + j] >= 128) return "encoding_error";
            }
        }
        if (!cdx_validate_utf8((const char *)entry + 46, length)) return "encoding_error";
        if (i >= request->offset && returned < request->limit && !full) {
            size_t before = out->size;
            if (returned) cdx_json_raw(out, ",");
            zip_entry(out, entry, length);
            if (out->failed) return "io_error";
            if (out->size > 32768) { full = 1; out->size = before; }
            else ++returned;
        }
        at += record;
    }
    if (at != pos) return "invalid_zip";
    cdx_json_raw(out, "],\"total\":"); cdx_json_uint(out, count);
    cdx_json_raw(out, ",\"returned\":"); cdx_json_uint(out, returned);
    cdx_json_raw(out, ",\"next_offset\":");
    if (request->offset + returned < count) cdx_json_uint(out, request->offset + returned);
    else cdx_json_raw(out, "null");
    cdx_json_raw(out, "}");
    return NULL;
}

#include "metadata_assembly.h"

static unsigned number(const cdx_json *json, int args, const char *name, unsigned fallback,
                       unsigned minimum, unsigned maximum, int *valid) {
    int node = cdx_json_get(json, args, name);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || !isfinite(value) || value < minimum ||
        value > maximum || floor(value) != value) { *valid = 0; return fallback; }
    return (unsigned)value;
}

static const char *read_bytes(const char *path, metadata_request *request, unsigned char **bytes, size_t *size) {
    cdx_file_version version;
    cdx_path_char *normalized = NULL;
    cdx_fs_status status;
    unsigned long error;
#ifdef _WIN32
    wchar_t *native;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (n < 1 || n > 32768) return "validation_error";
    native = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!native) return "io_error";
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, native, n)) {
        free(native); return "encoding_error";
    }
    status = cdx_fs_normalize_path(native, request->cancellation, &normalized, &error);
    free(native);
    if (status != CDX_FS_OK) return cdx_fs_status_name(status);
    if (!cdx_read_file_bounded(normalized, bytes, size, &version, CDX_BINARY_MAX_BYTES, request->deadline, request->cancellation)) {
        DWORD code = GetLastError();
        free(normalized);
        if (code == ERROR_FILE_TOO_LARGE) return "too_large";
        if (code == ERROR_PATH_NOT_FOUND || code == ERROR_FILE_NOT_FOUND) return "not_found";
        if (code == ERROR_ACCESS_DENIED) return "permission_denied";
        return code == ERROR_INVALID_PARAMETER ? "validation_error" : "io_error";
    }
    free(normalized);
#else
    status = cdx_fs_normalize_path(path, request->cancellation, &normalized, &error);
    free(normalized);
    if (status != CDX_FS_OK) return cdx_fs_status_name(status);
    if (!cdx_read_file_bounded(path, bytes, size, &version, CDX_BINARY_MAX_BYTES, request->deadline, request->cancellation)) {
        if (errno == EFBIG) return "too_large";
        if (errno == ENOENT || errno == ENOTDIR) return "not_found";
        if (errno == EACCES || errno == EPERM) return "permission_denied";
        return errno == EINVAL || errno == ELOOP ? "validation_error" : "io_error";
    }
#endif
    return NULL;
}

void cdx_read_metadata_call(const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    int path = cdx_json_get(json, arguments, "path"), format = cdx_json_get(json, arguments, "format");
    int valid = 1, zip, child;
    unsigned fields = 0;
    unsigned char *bytes = NULL;
    size_t size = 0;
    const char *status;
    metadata_request request = {0};
    cdx_json_output body;
    request.cancellation = cancellation;
    request.deadline = milliseconds() + number(json, arguments, "timeout_ms", 10000, 1, 60000, &valid);
    request.offset = number(json, arguments, "offset", 0, 0, 65534, &valid);
    request.limit = number(json, arguments, "limit", 50, 1, 100, &valid);
    if (path < 0 || json->nodes[path].type != CDX_JSON_STRING || !*json->nodes[path].string ||
        format < 0 || json->nodes[format].type != CDX_JSON_STRING) valid = 0;
    zip = valid && !strcmp(json->nodes[format].string, "zip");
    if (valid && !zip && (strcmp(json->nodes[format].string, "assembly") || cdx_json_get(json, arguments, "offset") >= 0 ||
        cdx_json_get(json, arguments, "limit") >= 0)) valid = 0;
    child = valid ? json->nodes[arguments].first : -1;
    for (; child >= 0 && fields < 5 && !stopped(&request); child = json->nodes[child].next, ++fields) {
        const char *key = json->nodes[child].key;
        if (strcmp(key, "path") && strcmp(key, "format") && strcmp(key, "offset") &&
            strcmp(key, "limit") && strcmp(key, "timeout_ms")) valid = 0;
    }
    cdx_json_output_init(&body);
    if (!valid || child >= 0) status = "validation_error";
    else status = read_bytes(json->nodes[path].string, &request, &bytes, &size);
    if (!stopped(&request) && !status) {
        span file = {bytes, size};
        status = zip ? zip_directory(file, &request, &body) : assembly_metadata(file, &request, &body);
    }
    free(bytes);
    if (stopped(&request)) status = request.stop;
    else if (body.failed) status = "io_error";
    if (status) {
        cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status)); cdx_json_raw(output, "}");
    } else cdx_json_rawn(output, body.data, body.size);
    cdx_json_output_free(&body);
}

const char *cdx_read_metadata_tool_schema(void) {
    return "{\"name\":\"read_metadata\",\"title\":\"读取 ZIP 目录或 .NET 程序集元数据\","
        "\"annotations\":{\"readOnlyHint\":true},"
        "\"description\":\"Read one regular single-link file up to 64 MiB without loading code or extracting entries. "
        "Use format zip for ZIP32/NuGet/XLSX directory names, sizes, methods and declared CRC32. Follow next_offset until null. "
        "Use assembly for PE/CLI name, version, culture and optional file/product version resources. "
        "Requires path and format. Only ZIP takes limit (1..100) and offset. No signature or content verification.\","
        "\"inputSchema\":{\"type\":\"object\",\"required\":[\"path\",\"format\"],\"additionalProperties\":false,\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Absolute literal regular file path. No final link or reparse point.\"},"
        "\"format\":{\"type\":\"string\",\"enum\":[\"zip\",\"assembly\"],\"description\":\"zip for an archive directory, assembly for a managed PE file.\"},"
        "\"offset\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":65534,\"description\":\"ZIP only. Zero-based entry offset, default 0.\"},"
        "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":100,\"description\":\"ZIP only. Maximum entries returned, default 50.\"},"
        "\"timeout_ms\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":60000,\"description\":\"Cooperative deadline in milliseconds, default 10000. Synchronous reads may exceed it.\"}}}}";
}
