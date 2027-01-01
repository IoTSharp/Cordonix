#include "cdx/operations.h"
#include "cdx/ssh.h"
#include "execution_templates.h"
#include "cdx/process.h"
#include "cdx/document.h"
#include "cdx/create_file.h"
#include "cdx/filesystem.h"
#include "cdx/file_stat.h"
#include "cdx/process_query.h"
#include "cdx/phone.h"
#include "cdx/version.h"
#include "cdx/context.h"
#include "cdx/presentation.h"
#include "cdx/diagnostic_views.h"
#include "../cdx-core/file_ops_internal.h"
#include "../cdx-workspace/document_internal.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CDX_WORKSPACE_SLOTS 16
#define CDX_TEXT_PAGE 32768u
#define CDX_LINE_PAGE_MAX 262144u
#define CDX_LINE_COUNT_MAX 1000u
#define CDX_VERIFY_MAX_FILES 32u
#define CDX_BATCH_MAX_FILES 32u
#define CDX_BATCH_MAX_TOTAL_BYTES (4u * 1024u * 1024u)
#define CDX_BATCH_DEFAULT_TOTAL_BYTES (1024u * 1024u)
#define CDX_BATCH_DEFAULT_OUTPUT_BYTES (4u * 1024u * 1024u)
#define CDX_BATCH_RESPONSE_RESERVE 1024u
#define CDX_EXECUTION_OUTPUT_MAX_BYTES (8u * 1024u * 1024u)

typedef struct text_read_options {
    size_t start_line, line_count, max_bytes, tail_lines;
    int raw;
} text_read_options;

typedef struct workspace_slot { int active; unsigned long long id; cdx_document document; } workspace_slot;
static workspace_slot documents[CDX_WORKSPACE_SLOTS];
static unsigned long long next_document_id = 1;
static unsigned long long call_count;
static unsigned long long disk_reads;
static unsigned long long disk_writes;
static unsigned long long commit_checks;

static void error_result(cdx_json_output *output, const char *status, const char *message) {
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    cdx_json_raw(output, ",\"message\":"); cdx_json_quote(output, message, strlen(message));
    cdx_json_raw(output, "}");
}

static int signed_integer_arg(const cdx_json *json, int arguments, const char *key,
                              int fallback, int minimum, int maximum, int *valid) {
    int node = cdx_json_get(json, arguments, key);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || value < minimum || value > maximum || floor(value) != value) {
        *valid = 0;
        return fallback;
    }
    return (int)value;
}

static int current_time_utc(int64_t *seconds, unsigned *fraction_100ns) {
#ifdef _WIN32
    FILETIME now;
    ULARGE_INTEGER ticks;
    int64_t unix_100ns;
    GetSystemTimePreciseAsFileTime(&now);
    ticks.LowPart = now.dwLowDateTime;
    ticks.HighPart = now.dwHighDateTime;
    unix_100ns = (int64_t)(ticks.QuadPart - UINT64_C(116444736000000000));
    *seconds = unix_100ns / INT64_C(10000000);
    *fraction_100ns = (unsigned)(unix_100ns % INT64_C(10000000));
    if (*fraction_100ns > 9999999u) {
        --*seconds;
        *fraction_100ns = (unsigned)(10000000u - *fraction_100ns);
    }
    return 1;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) return 0;
    *seconds = (int64_t)now.tv_sec;
    *fraction_100ns = (unsigned)(now.tv_nsec / 100u);
    return 1;
#endif
}

static int format_iso8601(int64_t seconds, unsigned fraction_100ns, int offset_minutes,
                          char *buffer, size_t capacity) {
    time_t clock = (time_t)seconds;
    struct tm parts;
    int written;
    if (offset_minutes < -840 || offset_minutes > 840) return 0;
    clock += (time_t)offset_minutes * 60;
#ifdef _WIN32
    if (gmtime_s(&parts, &clock) != 0) return 0;
#else
    if (!gmtime_r(&clock, &parts)) return 0;
#endif
    written = snprintf(buffer, capacity, "%04d-%02d-%02dT%02d:%02d:%02d.%07u%c%02d:%02d",
        parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour,
        parts.tm_min, parts.tm_sec, fraction_100ns, offset_minutes < 0 ? '-' : '+',
        abs(offset_minutes) / 60, abs(offset_minutes) % 60);
    return written > 0 && (size_t)written < capacity;
}

static void current_time(const cdx_json *json, int arguments, cdx_json_output *output) {
    int valid = 1;
    int offset_minutes = signed_integer_arg(json, arguments, "offset_minutes", 480, -840, 840, &valid);
    int64_t seconds;
    unsigned fraction_100ns;
    char value[64], utc[64];
    if (!valid) {
        error_result(output, "validation_error", "offset_minutes must be an integer from -840 through 840");
        return;
    }
    if (!current_time_utc(&seconds, &fraction_100ns) ||
        !format_iso8601(seconds, fraction_100ns, offset_minutes, value, sizeof(value)) ||
        !format_iso8601(seconds, fraction_100ns, 0, utc, sizeof(utc))) {
        error_result(output, "time_error", "The native realtime clock could not be formatted");
        return;
    }
    cdx_json_raw(output, "{\"status\":\"ok\",\"value\":"); cdx_json_quote(output, value, strlen(value));
    cdx_json_raw(output, ",\"utc\":"); cdx_json_quote(output, utc, strlen(utc));
    {
        char number[16];
        (void)snprintf(number, sizeof(number), "%d", offset_minutes);
        cdx_json_raw(output, ",\"offset_minutes\":"); cdx_json_raw(output, number);
    }
    cdx_json_raw(output, ",\"source\":\"native_realtime_clock\"}");
}
static void json_int64(cdx_json_output *output, long long value) {
    char number[32];
    (void)snprintf(number, sizeof(number), "%lld", value);
    cdx_json_raw(output, number);
}
static const char *string_arg(const cdx_json *json, int arguments, const char *key, const char *fallback, int *valid) {
    int node = cdx_json_get(json, arguments, key);
    if (node < 0) { if (!fallback) *valid = 0; return fallback; }
    if (json->nodes[node].type != CDX_JSON_STRING) { *valid = 0; return fallback; }
    return json->nodes[node].string;
}
static unsigned long long integer_arg(const cdx_json *json, int arguments, const char *key,
                                      unsigned long long fallback, unsigned long long maximum, int *valid) {
    int node = cdx_json_get(json, arguments, key);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || value < 0 || value > (double)maximum || floor(value) != value) { *valid = 0; return fallback; }
    return (unsigned long long)value;
}
static int boolean_arg(const cdx_json *json, int arguments, const char *key, int fallback, int *valid) {
    int node = cdx_json_get(json, arguments, key);
    if (node < 0) return fallback;
    if (json->nodes[node].type != CDX_JSON_BOOL) { *valid = 0; return fallback; }
    return json->nodes[node].boolean;
}
static cdx_path_char *native_text(const char *text) {
#ifdef _WIN32
    int count;
    wchar_t *value;
    if (!text) return NULL;
    count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!count) return NULL;
    value = (wchar_t *)malloc((size_t)count * sizeof(*value));
    if (value && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, value, count)) { free(value); value = NULL; }
    return value;
#else
    size_t size;
    char *value;
    if (!text) return NULL;
    size = strlen(text) + 1u;
    value = (char *)malloc(size);
    if (value) memcpy(value, text, size);
    return value;
#endif
}
static cdx_encoding encoding_arg(const char *name, int *valid) {
    if (!strcmp(name, "auto")) return CDX_ENCODING_AUTO;
    if (!strcmp(name, "utf-8")) return CDX_ENCODING_UTF8;
    if (!strcmp(name, "utf-8-bom")) return CDX_ENCODING_UTF8_BOM;
    if (!strcmp(name, "utf-16-le")) return CDX_ENCODING_UTF16LE;
    if (!strcmp(name, "utf-16-be")) return CDX_ENCODING_UTF16BE;
    if (!strcmp(name, "cp936") || !strcmp(name, "gbk")) return CDX_ENCODING_CP936;
    *valid = 0; return CDX_ENCODING_AUTO;
}
static workspace_slot *find_document(unsigned long long id) {
    int i;
    for (i = 0; i < CDX_WORKSPACE_SLOTS; ++i) if (documents[i].active && documents[i].id == id) return &documents[i];
    return NULL;
}
static void document_result(cdx_json_output *output, unsigned long long id, const cdx_document *doc) {
    cdx_json_raw(output, "{\"status\":\"ok\",\"document_id\":"); cdx_json_uint(output, id);
    cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, cdx_encoding_name(doc->encoding), strlen(cdx_encoding_name(doc->encoding)));
    cdx_json_raw(output, ",\"eol\":"); cdx_json_quote(output, cdx_eol_name(doc->eol), strlen(cdx_eol_name(doc->eol)));
    cdx_json_raw(output, ",\"disk_sha256\":"); cdx_json_quote(output, doc->original_sha256, 64);
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, doc->current_sha256, 64);
    cdx_json_raw(output, ",\"bytes\":"); cdx_json_uint(output, doc->current_size);
    cdx_json_raw(output, ",\"dirty_in_memory\":"); cdx_json_raw(output, doc->dirty_in_memory ? "true" : "false");
    cdx_json_raw(output, ",\"written_to_disk\":false}");
}
static void open_document(const cdx_json *json, int arguments, cdx_json_output *output) {
    int valid = 1, i;
    const char *path = string_arg(json, arguments, "path", NULL, &valid);
    const char *name = string_arg(json, arguments, "encoding", "auto", &valid);
    cdx_encoding encoding = encoding_arg(name, &valid);
    cdx_path_char *wpath;
    cdx_document_status status;
    if (!valid || !(wpath = native_text(path))) { error_result(output, "validation_error", "path and encoding must be valid UTF-8 strings"); return; }
    for (i = 0; i < CDX_WORKSPACE_SLOTS; ++i) if (documents[i].active &&
#ifdef _WIN32
        !_wcsicmp(documents[i].document.path, wpath)) {
#else
        !strcmp(documents[i].document.path, wpath)) {
#endif
        if (encoding != CDX_ENCODING_AUTO && encoding != documents[i].document.encoding &&
            !(encoding == CDX_ENCODING_UTF8 && documents[i].document.encoding == CDX_ENCODING_UTF8_BOM)) {
            free(wpath); error_result(output, "validation_error", "This path is already open with a different encoding; close it explicitly first"); return;
        }
        free(wpath); document_result(output, documents[i].id, &documents[i].document); return;
    }
    for (i = 0; i < CDX_WORKSPACE_SLOTS && documents[i].active; ++i) { }
    if (i == CDX_WORKSPACE_SLOTS) { free(wpath); error_result(output, "workspace_full", "Close a document before opening another"); return; }
    status = cdx_document_open(&documents[i].document, wpath, encoding);
    free(wpath); ++disk_reads;
    if (status != CDX_STATUS_OK) { error_result(output, cdx_document_status_name(status), "Document was not opened; choose an explicit encoding if needed"); return; }
    documents[i].active = 1; documents[i].id = next_document_id++;
    document_result(output, documents[i].id, &documents[i].document);
}
static const char *parse_read_options(const cdx_json *json, int arguments, text_read_options *options) {
    int valid = 1;
    int has_tail = cdx_json_get(json, arguments, "tail_lines") >= 0;
    options->start_line = (size_t)integer_arg(json, arguments, "start_line", 1, CDX_DOCUMENT_MAX_UTF8_BYTES + 1u, &valid);
    if (!valid || !options->start_line) return ".start_line must be an integer in 1..25165825";
    options->line_count = (size_t)integer_arg(json, arguments, "line_count", 200, CDX_LINE_COUNT_MAX, &valid);
    if (!valid || !options->line_count) return ".line_count must be an integer in 1..1000";
    options->max_bytes = (size_t)integer_arg(json, arguments, "max_bytes", CDX_TEXT_PAGE, CDX_LINE_PAGE_MAX, &valid);
    if (!valid || !options->max_bytes) return ".max_bytes must be an integer in 1..262144";
    options->tail_lines = (size_t)integer_arg(json, arguments, "tail_lines", 0, CDX_LINE_COUNT_MAX, &valid);
    if (!valid || (has_tail && !options->tail_lines)) return ".tail_lines must be an integer in 1..1000";
    options->raw = boolean_arg(json, arguments, "raw", 0, &valid);
    if (!valid) return ".raw must be a boolean";
    if (options->raw && has_tail) return ".tail_lines cannot be combined with raw=true";
    if (options->raw || has_tail) {
        if (cdx_json_get(json, arguments, "start_line") >= 0) return ".start_line cannot be combined with tail_lines or raw=true";
        if (cdx_json_get(json, arguments, "line_count") >= 0) return ".line_count cannot be combined with tail_lines or raw=true";
    }
    if (cdx_json_get(json, arguments, "offset") >= 0) return ".offset is only supported by workspace_read byte paging";
    if (cdx_json_get(json, arguments, "limit") >= 0) return ".limit is only supported by workspace_read byte paging";
    return NULL;
}

static uint64_t read_clock_ms(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return UINT64_MAX;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

static const char *line_scan_stopped(cdx_cancel_handle cancellation, uint64_t deadline) {
#ifdef _WIN32
    if (cancellation && WaitForSingleObject(cancellation, 0) == WAIT_OBJECT_0) return "cancelled";
#else
    if (cancellation && atomic_load(cancellation)) return "cancelled";
#endif
    return read_clock_ms() >= deadline ? "timed_out" : NULL;
}

static void read_output_limit(cdx_json_output *output, size_t required, size_t maximum) {
    cdx_json_raw(output, "{\"status\":\"output_limit\",\"bytes_required\":"); cdx_json_uint(output, required);
    cdx_json_raw(output, ",\"max_bytes\":"); cdx_json_uint(output, maximum);
    cdx_json_raw(output, ",\"message\":\"The complete requested text exceeds max_bytes; raise it up to 262144 or use line/byte paging\"}");
}

static const char *read_text_range(const cdx_document *doc, const text_read_options *options, const char *source,
                       cdx_cancel_handle cancellation, uint64_t deadline, size_t *text_bytes, cdx_json_output *output) {
    size_t position = 0, line = 1, begin, end, count = 0, first = options->start_line;
    const char *mode = options->raw ? "raw" : options->tail_lines ? "tail" : "lines";
    const char *stopped;
    if (options->raw || options->tail_lines) {
        size_t starts[CDX_LINE_COUNT_MAX], total = 0;
        if (options->raw && doc->text_length > options->max_bytes) {
            read_output_limit(output, doc->text_length, options->max_bytes); return "output_limit";
        }
        while (position < doc->text_length) {
            if (options->tail_lines) starts[total % options->tail_lines] = position;
            ++total;
            while (position < doc->text_length) {
                char c = doc->text_utf8[position++];
                if (c == '\r' && position < doc->text_length && doc->text_utf8[position] == '\n') ++position;
                if ((position & 4095u) < 2u && (stopped = line_scan_stopped(cancellation, deadline)) != NULL) {
                    error_result(output, stopped, "Text scan stopped without changing the document"); return stopped;
                }
                if (c == '\r' || c == '\n') break;
            }
        }
        count = options->tail_lines && total > options->tail_lines ? options->tail_lines : total;
        first = total - count + 1u;
        begin = options->tail_lines && total > options->tail_lines ? starts[total % options->tail_lines] : 0;
        end = doc->text_length;
        if (end - begin > options->max_bytes) { read_output_limit(output, end - begin, options->max_bytes); return "output_limit"; }
        goto page_complete;
    }
    while (position < doc->text_length && line < options->start_line) {
        char c = doc->text_utf8[position++];
        if (c == '\r') {
            if (position < doc->text_length && doc->text_utf8[position] == '\n') ++position;
            ++line;
        } else if (c == '\n') ++line;
        if ((position & 4095u) < 2u && (stopped = line_scan_stopped(cancellation, deadline)) != NULL) {
            error_result(output, stopped, "Line scan stopped without changing the document"); return stopped;
        }
    }
    begin = end = position;
    while (position < doc->text_length && count < options->line_count) {
        while (position < doc->text_length && doc->text_utf8[position] != '\r' && doc->text_utf8[position] != '\n') {
            ++position;
            if (position - begin > options->max_bytes) goto page_complete;
            if ((position & 4095u) == 0 && (stopped = line_scan_stopped(cancellation, deadline)) != NULL) {
                error_result(output, stopped, "Line scan stopped without changing the document"); return stopped;
            }
        }
        if (position < doc->text_length) {
            char c = doc->text_utf8[position++];
            if (c == '\r' && position < doc->text_length && doc->text_utf8[position] == '\n') ++position;
        }
        if (position - begin > options->max_bytes) break;
        end = position;
        ++count;
    }
page_complete:
    stopped = line_scan_stopped(cancellation, deadline);
    if (stopped) { error_result(output, stopped, "Line scan stopped without changing the document"); return stopped; }
    if (!count && begin < doc->text_length) {
        error_result(output, "line_too_long", "The next whole line exceeds max_bytes; raise it up to 262144 or use workspace_read byte paging"); return "line_too_long";
    }
    cdx_json_raw(output, "{\"status\":\"ok\",\"text\":"); cdx_json_quote(output, doc->text_utf8 + begin, end - begin);
    cdx_json_raw(output, ",\"mode\":"); cdx_json_quote(output, mode, strlen(mode));
    cdx_json_raw(output, ",\"start_line\":"); cdx_json_uint(output, first);
    cdx_json_raw(output, ",\"lines_returned\":"); cdx_json_uint(output, count);
    cdx_json_raw(output, ",\"next_line\":");
    if (end < doc->text_length) cdx_json_uint(output, first + count); else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"eof\":"); cdx_json_raw(output, end == doc->text_length ? "true" : "false");
    cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, end < doc->text_length && count < options->line_count ? "true" : "false");
    cdx_json_raw(output, ",\"source\":"); cdx_json_quote(output, source, strlen(source));
    cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, cdx_encoding_name(doc->encoding), strlen(cdx_encoding_name(doc->encoding)));
    cdx_json_raw(output, ",\"eol\":"); cdx_json_quote(output, cdx_eol_name(doc->eol), strlen(cdx_eol_name(doc->eol)));
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, doc->current_sha256, 64);
    cdx_json_raw(output, ",\"dirty_in_memory\":"); cdx_json_raw(output, doc->dirty_in_memory ? "true}" : "false}");
    if (text_bytes) *text_bytes = end - begin;
    return "ok";
}

static void read_file(const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    const char *path = string_arg(json, arguments, "path", NULL, &valid);
    const char *name = string_arg(json, arguments, "encoding", "auto", &valid);
    cdx_encoding encoding = encoding_arg(name, &valid);
    text_read_options options;
    cdx_document document;
    cdx_path_char *native_path;
    cdx_document_status status;
    if (!valid || parse_read_options(json, arguments, &options) || !(native_path = native_text(path))) {
        error_result(output, "validation_error", "Use path/encoding strings and one read mode: start_line/line_count, tail_lines (1..1000), or raw=true; max_bytes is 1..262144; omit byte offset/limit"); return;
    }
    status = cdx_document_open(&document, native_path, encoding);
    free(native_path); ++disk_reads;
    if (status == CDX_STATUS_OK) (void)read_text_range(&document, &options, "disk", cancellation, read_clock_ms() + 2000u, NULL, output);
    else error_result(output, cdx_document_status_name(status), "File was not read; choose an explicit encoding if needed");
    cdx_document_free(&document);
}

static void read_document(workspace_slot *slot, const cdx_json *json, int arguments,
                          cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    if (cdx_json_get(json, arguments, "start_line") >= 0 || cdx_json_get(json, arguments, "line_count") >= 0 ||
        cdx_json_get(json, arguments, "max_bytes") >= 0 || cdx_json_get(json, arguments, "tail_lines") >= 0 ||
        cdx_json_get(json, arguments, "raw") >= 0) {
        text_read_options options;
        if (parse_read_options(json, arguments, &options)) {
            error_result(output, "validation_error", "Choose start_line/line_count, tail_lines (1..1000), or raw=true; max_bytes is 1..262144; omit byte offset/limit"); return;
        }
        (void)read_text_range(&slot->document, &options, "memory", cancellation, read_clock_ms() + 2000u, NULL, output); return;
    }
    size_t offset = (size_t)integer_arg(json, arguments, "offset", 0, CDX_DOCUMENT_MAX_BYTES * 4u, &valid);
    size_t limit = (size_t)integer_arg(json, arguments, "limit", CDX_TEXT_PAGE, CDX_TEXT_PAGE, &valid);
    size_t end, length = slot->document.text_length;
    if (!valid || offset > length || !limit || (offset < length && ((unsigned char)slot->document.text_utf8[offset] & 0xc0u) == 0x80u)) {
        error_result(output, "validation_error", "offset must be a UTF-8 byte boundary; limit must be 1..32768"); return;
    }
    end = offset + limit < length ? offset + limit : length;
    while (end > offset && end < length && ((unsigned char)slot->document.text_utf8[end] & 0xc0u) == 0x80u) --end;
    if (end == offset && offset < length) { error_result(output, "validation_error", "limit is smaller than the next UTF-8 character; use at least 4 bytes"); return; }
    cdx_json_raw(output, "{\"status\":\"ok\",\"text\":"); cdx_json_quote(output, slot->document.text_utf8 + offset, end - offset);
    cdx_json_raw(output, ",\"next_offset\":"); cdx_json_uint(output, end);
    cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, end < length ? "true" : "false");
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, slot->document.current_sha256, 64);
    cdx_json_raw(output, ",\"dirty_in_memory\":"); cdx_json_raw(output, slot->document.dirty_in_memory ? "true}" : "false}");
}
typedef struct batch_file_request {
    const char *path;
    const char *name;
    int has_name;
    cdx_encoding encoding;
    text_read_options options;
    cdx_path_char *native_path;
    cdx_json_output result;
    size_t escaped_bytes;
} batch_file_request;

static const char *parse_batch_file(const cdx_json *json, int node, batch_file_request *file) {
    int valid = 1;
    const char *encoding;
    if (json->nodes[node].type != CDX_JSON_OBJECT) return " must be a file request object";
    file->path = string_arg(json, node, "path", NULL, &valid);
    if (!valid) return ".path must be an absolute file path string";
    file->has_name = cdx_json_get(json, node, "name") >= 0;
    if (file->has_name) {
        file->name = string_arg(json, node, "name", "", &valid);
        if (!valid) return ".name must be a string";
    }
    encoding = string_arg(json, node, "encoding", "auto", &valid);
    file->encoding = encoding_arg(encoding, &valid);
    if (!valid) return ".encoding must be auto, utf-8, utf-8-bom, utf-16-le, utf-16-be, cp936 or gbk";
    return parse_read_options(json, node, &file->options);
}

static void batch_item_error(cdx_json_output *output, size_t index, const char *status, const char *issue) {
    char message[192];
    (void)snprintf(message, sizeof(message), "files[%zu]%s. No files were read", index, issue);
    error_result(output, status, message);
}

static size_t mcp_text_escaped_length(const char *text, size_t length) {
    size_t i, result = length;
    for (i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == '"' || c == '\\') ++result;
        else if (c < 32u) result += 5u;
    }
    return result;
}

static void batch_item_result(cdx_json_output *item, size_t index, const char *name, int has_name,
                              const char *path,
                              const char *status, const cdx_json_output *result) {
    cdx_json_raw(item, "{\"index\":"); cdx_json_uint(item, index);
    if (has_name) {
        cdx_json_raw(item, ",\"name\":"); cdx_json_quote(item, name, strlen(name));
    }
    cdx_json_raw(item, ",\"path\":"); cdx_json_quote(item, path, strlen(path));
    cdx_json_raw(item, ",\"source\":\"disk\",\"status\":"); cdx_json_quote(item, status, strlen(status));
    cdx_json_raw(item, ",\"result\":");
    if (result && result->data && !result->failed) cdx_json_rawn(item, result->data, result->size);
    else {
        const char *message = !strcmp(status, "not_run") ?
            "NOT_RUN; the batch stopped before this item. Inspect the batch status for the reason" :
            "The complete item exceeds a batch result budget";
        error_result(item, status, message);
    }
    cdx_json_raw(item, "}");
}

static void read_files(const cdx_json *json, int arguments, cdx_cancel_handle cancellation,
                       cdx_json_output *output) {
    batch_file_request requests[CDX_BATCH_MAX_FILES] = {{0}};
    int valid = 1, array = cdx_json_get(json, arguments, "files"), node;
    size_t count = 0, i, completed = 0, failed = 0, text_bytes = 0;
    /* Reserve every item's fallback and 1024 escaped bytes for the bounded summary. */
    size_t max_total_bytes, max_output_bytes, escaped_bytes = CDX_BATCH_RESPONSE_RESERVE;
    unsigned long long timeout_ms;
    uint64_t started = read_clock_ms(), deadline;
    const char *stopped = NULL, *overall;
    unsigned long native_error = 0;

    timeout_ms = integer_arg(json, arguments, "timeout_ms", 10000, 60000, &valid);
    max_total_bytes = (size_t)integer_arg(json, arguments, "max_total_bytes",
                                         CDX_BATCH_DEFAULT_TOTAL_BYTES, CDX_BATCH_MAX_TOTAL_BYTES, &valid);
    max_output_bytes = (size_t)integer_arg(json, arguments, "max_output_bytes",
                                          CDX_BATCH_DEFAULT_OUTPUT_BYTES, CDX_BATCH_DEFAULT_OUTPUT_BYTES, &valid);
    deadline = started + timeout_ms;
    if (array < 0 || json->nodes[array].type != CDX_JSON_ARRAY) valid = 0;
    else for (node = json->nodes[array].first; node >= 0; node = json->nodes[node].next) {
        const char *issue;
        if (count == CDX_BATCH_MAX_FILES) { valid = 0; break; }
        issue = parse_batch_file(json, node, &requests[count]);
        if (issue) { batch_item_error(output, count, "validation_error", issue); goto done; }
        ++count;
    }
    if (!valid || !count || !timeout_ms || !max_total_bytes || max_output_bytes < CDX_BATCH_RESPONSE_RESERVE) {
        error_result(output, "validation_error",
            "Supply 1..32 read_file objects; timeout_ms 1..60000, max_total_bytes 1..4194304 and max_output_bytes 1024..4194304");
        goto done;
    }
    for (i = 0; i < count; ++i) {
        cdx_path_char *native = native_text(requests[i].path);
        cdx_fs_status path_status;
        if (!native) { error_result(output, "io_error", "Path allocation failed; no files were read"); goto done; }
        path_status = cdx_fs_normalize_path(native, NULL, &requests[i].native_path, &native_error);
        if (path_status != CDX_FS_OK) {
            free(native);
            batch_item_error(output, i, cdx_fs_status_name(path_status), ".path must be an absolute literal file path");
            goto done;
        }
        /* Open the validated original path: lexical '..' removal changes POSIX symlink traversal. */
        free(requests[i].native_path);
        requests[i].native_path = native;
#ifdef _WIN32
        if (wcslen(requests[i].native_path) >= MAX_PATH * 2u - 40u) {
#else
        if (strlen(requests[i].native_path) >= PATH_MAX - 40u) {
#endif
            batch_item_error(output, i, "validation_error", ".path exceeds the document reader's path limit");
            goto done;
        }
        batch_item_result(&requests[i].result, i, requests[i].name, requests[i].has_name,
                          requests[i].path, "not_run", NULL);
        if (requests[i].result.failed) { error_result(output, "io_error", "Result allocation failed; no files were read"); goto done; }
        requests[i].escaped_bytes = mcp_text_escaped_length(requests[i].result.data, requests[i].result.size);
        escaped_bytes += requests[i].escaped_bytes + 1u;
    }
    if (escaped_bytes > max_output_bytes) {
        error_result(output, "validation_error", "max_output_bytes cannot hold all per-file NOT_RUN metadata; no files were read");
        goto done;
    }

    for (i = 0; i < count; ++i) {
        cdx_document document;
        cdx_document_status open_status;
        cdx_json_output result, item;
        const char *status;
        size_t selected_bytes = 0, candidate_bytes;

        stopped = line_scan_stopped(cancellation, deadline);
        if (stopped) break;
        cdx_json_output_init(&result);
        cdx_json_output_init(&item);
        open_status = cdx_document_open(&document, requests[i].native_path, requests[i].encoding);
        ++disk_reads; ++completed;
        if (open_status == CDX_STATUS_OK) {
            status = read_text_range(&document, &requests[i].options, "disk", cancellation, deadline, &selected_bytes, &result);
        } else {
            status = cdx_document_status_name(open_status);
            error_result(&result, status, "File was not read; choose an explicit encoding if needed");
        }
        cdx_document_free(&document);
        if (result.failed) {
            cdx_json_output_free(&result);
            output->failed = 1;
            goto done;
        }
        batch_item_result(&item, i, requests[i].name, requests[i].has_name,
                          requests[i].path, status, &result);
        cdx_json_output_free(&result);
        candidate_bytes = item.failed ? SIZE_MAX : mcp_text_escaped_length(item.data, item.size);
        if (selected_bytes > max_total_bytes - text_bytes || candidate_bytes > max_output_bytes ||
            escaped_bytes - requests[i].escaped_bytes > max_output_bytes - candidate_bytes) {
            cdx_json_output_free(&item);
            status = stopped = "output_limit";
            selected_bytes = 0;
            batch_item_result(&item, i, requests[i].name, requests[i].has_name,
                              requests[i].path, status, NULL);
            candidate_bytes = item.failed ? SIZE_MAX : mcp_text_escaped_length(item.data, item.size);
        }
        if (item.failed) {
            cdx_json_output_free(&item);
            error_result(output, "io_error", "Could not allocate a bounded item result");
            goto done;
        }
        escaped_bytes = escaped_bytes - requests[i].escaped_bytes + candidate_bytes;
        cdx_json_output_free(&requests[i].result);
        requests[i].result = item;
        requests[i].escaped_bytes = candidate_bytes;
        text_bytes += selected_bytes;
        if (strcmp(status, "ok")) ++failed;
        if (!strcmp(status, "cancelled") || !strcmp(status, "timed_out")) stopped = status;
        if (!stopped) stopped = line_scan_stopped(cancellation, deadline);
        if (stopped) break;
    }
    overall = stopped ? stopped : failed ? "partial" : "ok";
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, overall, strlen(overall));
    cdx_json_raw(output, ",\"count\":"); cdx_json_uint(output, count);
    cdx_json_raw(output, ",\"completed\":"); cdx_json_uint(output, completed);
    cdx_json_raw(output, ",\"failed\":"); cdx_json_uint(output, failed);
    cdx_json_raw(output, ",\"not_run\":"); cdx_json_uint(output, count - completed);
    cdx_json_raw(output, ",\"text_bytes\":"); cdx_json_uint(output, text_bytes);
    cdx_json_raw(output, ",\"max_total_bytes\":"); cdx_json_uint(output, max_total_bytes);
    cdx_json_raw(output, ",\"max_output_bytes\":"); cdx_json_uint(output, max_output_bytes);
    cdx_json_raw(output, ",\"results\":[");
    for (i = 0; i < count; ++i) {
        if (i) cdx_json_raw(output, ",");
        cdx_json_rawn(output, requests[i].result.data, requests[i].result.size);
    }
    cdx_json_raw(output, "]}");
done:
    for (i = 0; i < count; ++i) {
        free(requests[i].native_path);
        cdx_json_output_free(&requests[i].result);
    }
}

static void edit_document_batch(workspace_slot *slot, const cdx_json *json, int arguments,
                                int edits_node, int preserve_mixed_eol,
                                cdx_cancel_handle cancellation, cdx_json_output *output) {
    cdx_document_edit edits[CDX_DOCUMENT_MAX_EDITS];
    cdx_edit_batch_result *result;
    size_t count = 0, i;
    int valid = 1, node;
    const char *hash = string_arg(json, arguments, "expected_sha256", NULL, &valid);
    int dry_run = boolean_arg(json, arguments, "dry_run", 1, &valid);
    unsigned timeout_ms = (unsigned)integer_arg(json, arguments, "timeout_ms", 15000, 60000, &valid);
    if (json->nodes[edits_node].type != CDX_JSON_ARRAY || !timeout_ms ||
        cdx_json_get(json, arguments, "old") >= 0 || cdx_json_get(json, arguments, "new") >= 0 ||
        cdx_json_get(json, arguments, "expected_count") >= 0) valid = 0;
    node = json->nodes[edits_node].first;
    for (i = 0; valid && node >= 0 && i < CDX_DOCUMENT_MAX_EDITS; ++i) {
        if (json->nodes[node].type != CDX_JSON_OBJECT || cdx_json_get(json, node, "preserve_mixed_eol") >= 0) { valid = 0; break; }
        edits[count].old_text = string_arg(json, node, "old", NULL, &valid);
        edits[count].new_text = string_arg(json, node, "new", NULL, &valid);
        edits[count].expected_count = (size_t)integer_arg(json, node, "expected_count", 1, 10000, &valid);
        if (!edits[count].old_text || !*edits[count].old_text || !edits[count].expected_count) valid = 0;
        ++count;
        node = json->nodes[node].next;
    }
    if (!valid || !count || node >= 0) {
        error_result(output, "validation_error", "Use 1..32 edits with nonempty old, string new and expected_count 1..10000; do not mix edits with old/new/expected_count; timeout_ms is 1..60000");
        return;
    }
    result = (cdx_edit_batch_result *)malloc(sizeof(*result));
    if (!result) { error_result(output, "io_error", "Could not allocate batch preview"); return; }
    (void)cdx_document_edit_batch_utf8_ex(&slot->document, hash, edits, count, dry_run, preserve_mixed_eol,
                                          cancellation, timeout_ms, result);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, cdx_document_status_name(result->status), strlen(cdx_document_status_name(result->status)));
    cdx_json_raw(output, ",\"edit_count\":"); cdx_json_uint(output, result->edit_count);
    cdx_json_raw(output, ",\"completed_edits\":"); cdx_json_uint(output, result->completed_edits);
    cdx_json_raw(output, ",\"failed_edit_index\":");
    if (result->failed_edit_index == SIZE_MAX) cdx_json_raw(output, "null"); else cdx_json_uint(output, result->failed_edit_index);
    cdx_json_raw(output, ",\"edits\":[");
    for (i = 0; i < result->edit_count; ++i) {
        const cdx_edit_result *item = &result->edit_results[i];
        if (i) cdx_json_raw(output, ",");
        cdx_json_raw(output, "{\"index\":"); cdx_json_uint(output, i);
        cdx_json_raw(output, ",\"status\":");
        if (i < result->completed_edits || i == result->failed_edit_index) cdx_json_quote(output, cdx_document_status_name(item->status), strlen(cdx_document_status_name(item->status)));
        else cdx_json_raw(output, "\"not_run\"");
        cdx_json_raw(output, ",\"expected_count\":"); cdx_json_uint(output, edits[i].expected_count);
        cdx_json_raw(output, ",\"actual_count\":"); cdx_json_uint(output, item->actual_count);
        cdx_json_raw(output, "}");
    }
    cdx_json_raw(output, "],\"bytes_before\":"); cdx_json_uint(output, result->bytes_before);
    cdx_json_raw(output, ",\"bytes_after\":"); cdx_json_uint(output, result->bytes_after);
    cdx_json_raw(output, ",\"written_to_disk\":false,\"dirty_in_memory\":"); cdx_json_raw(output, slot->document.dirty_in_memory ? "true" : "false");
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, slot->document.current_sha256, 64);
    cdx_json_raw(output, ",\"preview_sha256\":"); cdx_json_quote(output, result->preview_sha256, strlen(result->preview_sha256));
    cdx_json_raw(output, ",\"diff\":{\"prefix_bytes\":"); cdx_json_uint(output, result->prefix_bytes);
    cdx_json_raw(output, ",\"removed_bytes\":"); cdx_json_uint(output, result->removed_bytes);
    cdx_json_raw(output, ",\"added_bytes\":"); cdx_json_uint(output, result->added_bytes);
    cdx_json_raw(output, ",\"before\":"); cdx_json_quote(output, result->before, result->before_length);
    cdx_json_raw(output, ",\"after\":"); cdx_json_quote(output, result->after, result->after_length);
    cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, result->truncated ? "true" : "false");
    cdx_json_raw(output, "}}");
    free(result);
}

static void edit_document(workspace_slot *slot, const cdx_json *json, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    int edits_node = cdx_json_get(json, arguments, "edits");
    int preserve_mixed_eol = boolean_arg(json, arguments, "preserve_mixed_eol", 0, &valid);
    if (!valid) { error_result(output, "validation_error", "preserve_mixed_eol must be a boolean"); return; }
    if (edits_node >= 0) { edit_document_batch(slot, json, arguments, edits_node, preserve_mixed_eol, cancellation, output); return; }
    const char *hash = string_arg(json, arguments, "expected_sha256", NULL, &valid);
    const char *old_text = string_arg(json, arguments, "old", NULL, &valid);
    const char *new_text = string_arg(json, arguments, "new", NULL, &valid);
    size_t count = (size_t)integer_arg(json, arguments, "expected_count", 1, 10000, &valid);
    int dry_run = boolean_arg(json, arguments, "dry_run", 1, &valid);
    cdx_edit_result result;
    cdx_document_status status;
    if (!valid) { error_result(output, "validation_error", "Use string hash/old/new, integer count and boolean dry_run"); return; }
    status = cdx_document_edit_utf8_ex(&slot->document, hash, old_text, new_text, count, dry_run, preserve_mixed_eol, &result);
    if (status != CDX_STATUS_OK && status != CDX_STATUS_PREVIEW) { error_result(output, cdx_document_status_name(status), "No disk write; reread the current revision and regenerate the edit"); return; }
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, cdx_document_status_name(result.status), strlen(cdx_document_status_name(result.status)));
    cdx_json_raw(output, ",\"written_to_disk\":false,\"dirty_in_memory\":"); cdx_json_raw(output, slot->document.dirty_in_memory ? "true" : "false");
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, slot->document.current_sha256, 64);
    cdx_json_raw(output, ",\"matches\":"); cdx_json_uint(output, result.actual_count); cdx_json_raw(output, "}");
}
static void commit_document(workspace_slot *slot, cdx_json_output *output) {
    cdx_commit_result result;
    int dirty = slot->document.dirty_in_memory;
    cdx_document_status status = cdx_document_commit(&slot->document, &result);
    if (dirty) ++commit_checks;
    if (result.written_to_disk) ++disk_writes;
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, cdx_document_status_name(status), strlen(cdx_document_status_name(status)));
    cdx_json_raw(output, ",\"written_to_disk\":"); cdx_json_raw(output, result.written_to_disk ? "true" : "false");
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, result.cleanup_complete ? "true" : "false");
    cdx_json_raw(output, ",\"dirty_in_memory\":"); cdx_json_raw(output, slot->document.dirty_in_memory ? "true" : "false");
    cdx_json_raw(output, ",\"disk_sha256\":"); cdx_json_quote(output, result.disk_sha256, strlen(result.disk_sha256)); cdx_json_raw(output, "}");
}
static void convert_document(workspace_slot *slot, const cdx_json *json, int arguments, cdx_json_output *output) {
    int valid = 1;
    const char *hash = string_arg(json, arguments, "expected_sha256", NULL, &valid);
    const char *name = string_arg(json, arguments, "encoding", NULL, &valid);
    int dry_run = boolean_arg(json, arguments, "dry_run", 1, &valid);
    cdx_encoding target = name ? encoding_arg(name, &valid) : CDX_ENCODING_AUTO;
    cdx_edit_result result;
    cdx_document_status status;
    if (!valid || target == CDX_ENCODING_AUTO) { error_result(output, "validation_error", "Choose an explicit target encoding and supply the current memory SHA"); return; }
    status = cdx_document_convert_encoding(&slot->document, hash, target, dry_run, &result);
    if (status != CDX_STATUS_OK) { error_result(output, cdx_document_status_name(status), "Unicode content cannot be converted losslessly, or memory revision changed; nothing was written"); return; }
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, cdx_document_status_name(result.status), strlen(cdx_document_status_name(result.status)));
    cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, cdx_encoding_name(slot->document.encoding), strlen(cdx_encoding_name(slot->document.encoding)));
    cdx_json_raw(output, ",\"memory_sha256\":"); cdx_json_quote(output, slot->document.current_sha256, 64);
    cdx_json_raw(output, ",\"dirty_in_memory\":"); cdx_json_raw(output, slot->document.dirty_in_memory ? "true" : "false");
    cdx_json_raw(output, ",\"written_to_disk\":false}");
}
static void search_document(workspace_slot *slot, const cdx_json *json, int arguments, cdx_json_output *output) {
    int valid = 1;
    const char *pattern = string_arg(json, arguments, "pattern", NULL, &valid);
    const char *cursor = slot->document.text_utf8;
    size_t count = 0, pattern_size;
    if (!valid || !*pattern) { error_result(output, "validation_error", "pattern must be a nonempty literal UTF-8 string"); return; }
    pattern_size = strlen(pattern);
    cdx_json_raw(output, "{\"offsets\":[");
    for (count = 0; count < 100; ++count) {
        const char *found = strstr(cursor, pattern);
        if (!found) break;
        if (count) cdx_json_raw(output, ",");
        cdx_json_uint(output, (unsigned long long)(found - slot->document.text_utf8));
        cursor = found + pattern_size;
    }
    cdx_json_raw(output, "],\"status\":"); cdx_json_raw(output, count ? "\"ok\"" : "\"no_match\"");
    cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, count == 100 && strstr(cursor, pattern) ? "true" : "false");
    cdx_json_raw(output, ",\"source\":\"memory\"}");
}
typedef struct decoded_output {
    char *text;
    size_t length;
    int valid;
} decoded_output;

static int decode_cp936(const unsigned char *data, size_t length, char **text, size_t *bytes) {
    unsigned char *check = NULL;
    size_t check_size = 0;
    int valid = cdx_decode_to_utf8(data, length, CDX_ENCODING_CP936, text, bytes) &&
        cdx_encode_text(*text, *bytes, CDX_ENCODING_CP936, &check, &check_size) &&
        check_size == length && !memcmp(data, check, length);
    free(check);
    return valid;
}

static decoded_output decode_output(const cdx_byte_buffer *buffer, const char *encoding) {
    decoded_output out = {0};
    if (!buffer->size) out.valid = 1;
    else if (!strcmp(encoding, "utf-8"))
        out.valid = cdx_decode_to_utf8(buffer->data, buffer->size, CDX_ENCODING_UTF8, &out.text, &out.length);
    else out.valid = decode_cp936(buffer->data, buffer->size, &out.text, &out.length);
    return out;
}

static void describe_decoding(cdx_json_output *output, const decoded_output *stream) {
    cdx_json_raw(output, stream->valid ? "{\"status\":\"ok\"}" : "{\"status\":\"encoding_error\"}");
}

static int byte_equal_case(unsigned char left, unsigned char right) {
    if (left >= 'A' && left <= 'Z') left = (unsigned char)(left + ('a' - 'A'));
    if (right >= 'A' && right <= 'Z') right = (unsigned char)(right + ('a' - 'A'));
    return left == right;
}
static int bytes_contain_case(const cdx_byte_buffer *buffer, const char *needle) {
    size_t i, j, length = strlen(needle);
    if (!length || !buffer || !buffer->data || buffer->size < length) return 0;
    for (i = 0; i + length <= buffer->size; ++i) {
        for (j = 0; j < length && byte_equal_case(buffer->data[i + j], (unsigned char)needle[j]); ++j) {}
        if (j == length) return 1;
    }
    return 0;
}
static int gh_message_contains(const cdx_exec_result *result, const char *needle) {
    return bytes_contain_case(&result->stderr_bytes, needle) || bytes_contain_case(&result->stdout_bytes, needle);
}
static const char *gh_failure_kind(const cdx_exec_result *result) {
    static const char *const network_terms[] = {
        "proxyconnect", "proxy error", "connection refused", "connection reset",
        "network is unreachable", "no such host", "temporary failure in name resolution",
        "tls handshake timeout", "i/o timeout", "timed out", "could not resolve",
        "unable to access", "error connecting", "failed to connect", "dial tcp"
    };
    static const char *const auth_terms[] = {
        "not logged in", "not authenticated", "authentication required",
        "gh auth login", "please run gh auth login", "bad credentials",
        "requires authentication", "authentication failed"
    };
    size_t i;
    for (i = 0; i < sizeof(network_terms) / sizeof(network_terms[0]); ++i)
        if (gh_message_contains(result, network_terms[i])) return "network_unavailable";
    for (i = 0; i < sizeof(auth_terms) / sizeof(auth_terms[0]); ++i)
        if (gh_message_contains(result, auth_terms[i])) return "authentication_required";
    if (result->exit_code_known && result->exit_code == 4u) return "authentication_required";
    return "gh_error";
}
static const char *execution_failure(int is_gh, const cdx_exec_result *result,
                                     const decoded_output *out, const decoded_output *err) {
    if (result->status == CDX_FAILED) return is_gh ? gh_failure_kind(result) : "exit_code";
    if (result->status != CDX_COMPLETED) return cdx_status_name(result->status);
    if (!result->cleanup_complete) return "cleanup";
    if (!out->valid || !err->valid) return "output_decoding";
    return NULL;
}

static int stdout_line_matches(const decoded_output *out, const char *expected) {
    size_t length = out->length;
    if (length && out->text[length - 1] == '\n') {
        --length;
        if (length && out->text[length - 1] == '\r') --length;
    }
    /* The expected value was validated as a single line, so any remaining CR/LF fails. */
    return length == strlen(expected) && (!length || !memcmp(out->text, expected, length));
}

static void execution_status(cdx_json_output *output, const cdx_exec_result *result, const cdx_execution_outcome *outcome,
                             const decoded_output *out, const decoded_output *err) {
    const char *failure = outcome->failure_kind;
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, outcome->status, strlen(outcome->status));
    cdx_json_raw(output, ",\"process_status\":"); cdx_json_quote(output, outcome->process_status, strlen(outcome->process_status));
    if (result->status == CDX_VALIDATION_ERROR) cdx_json_raw(output, ",\"started\":false");
    cdx_json_raw(output, ",\"exit_code\":"); if (result->exit_code_known) cdx_json_uint(output, result->exit_code); else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"failure_kind\":");
    if (failure) cdx_json_quote(output, failure, strlen(failure));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"stdout_decode\":"); describe_decoding(output, out);
    cdx_json_raw(output, ",\"stderr_decode\":"); describe_decoding(output, err);
    cdx_json_raw(output, ",\"pid\":"); cdx_json_uint(output, result->pid);
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, result->cleanup_complete ? "true" : "false");
    cdx_json_raw(output, ",\"active_processes_before_cleanup\":"); cdx_json_uint(output, result->job_active_before_cleanup);
    cdx_json_raw(output, ",\"active_processes_after_cleanup\":"); cdx_json_uint(output, result->job_active_after_cleanup);
}
static void base64_output(cdx_json_output *output, const cdx_byte_buffer *buffer) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i;
    cdx_json_raw(output, "\"");
    for (i = 0; i < buffer->size; i += 3) {
        unsigned a = buffer->data[i], b = i + 1 < buffer->size ? buffer->data[i + 1] : 0, c = i + 2 < buffer->size ? buffer->data[i + 2] : 0;
        char group[4] = {alphabet[a >> 2], alphabet[((a & 3u) << 4) | (b >> 4)],
            i + 1 < buffer->size ? alphabet[((b & 15u) << 2) | (c >> 6)] : '=', i + 2 < buffer->size ? alphabet[c & 63u] : '='};
        cdx_json_rawn(output, group, 4);
    }
    cdx_json_raw(output, "\"");
}

static void base64_slice(cdx_json_output *output, const unsigned char *bytes, size_t size) {
    cdx_byte_buffer buffer;
    buffer.data = (unsigned char *)bytes;
    buffer.size = size;
    buffer.observed = size;
    base64_output(output, &buffer);
}

cdx_create_status cdx_create_publish(const cdx_path_char *path, const unsigned char *bytes,
                                     size_t length, cdx_cancel_handle cancellation,
                                     cdx_create_result *result);

#define CAPTURE_PREFIX(field) "CDX-CAPTURE-1\nstdout_offset=" field "\nstdout_bytes="
#define CAPTURE_HEADER(field) CAPTURE_PREFIX(field) field "\nstderr_offset=" field "\nstderr_bytes=" field "\n\n"
#define CAPTURE_ZERO "00000000000000000000"
#define CAPTURE_HEADER_BYTES (sizeof(CAPTURE_HEADER(CAPTURE_ZERO)) - 1u)

static void capture_header(char header[CAPTURE_HEADER_BYTES + 1u], size_t out, size_t err) {
    (void)snprintf(header, CAPTURE_HEADER_BYTES + 1u, CAPTURE_HEADER("%020llu"),
                   (unsigned long long)CAPTURE_HEADER_BYTES, (unsigned long long)out,
                   (unsigned long long)(CAPTURE_HEADER_BYTES + out), (unsigned long long)err);
}

/* The split is the only independent field once the snapshot length is known. */
static int capture_split(const unsigned char *bytes, size_t length, size_t *split) {
    char expected[CAPTURE_HEADER_BYTES + 1u];
    size_t i, out = 0;
    if (length < CAPTURE_HEADER_BYTES) return 0;
    for (i = 0; i < sizeof(CAPTURE_ZERO) - 1u; ++i) {
        unsigned digit = bytes[sizeof(CAPTURE_PREFIX(CAPTURE_ZERO)) - 1u + i] - (unsigned)'0';
        if (digit > 9u) return 0;
        out = out * 10u + digit;
        if (out > length - CAPTURE_HEADER_BYTES) return 0;
    }
    capture_header(expected, out, length - CAPTURE_HEADER_BYTES - out);
    *split = CAPTURE_HEADER_BYTES + out;
    return !memcmp(bytes, expected, CAPTURE_HEADER_BYTES);
}

const char *cdx_read_capture_stream(const char *path, int use_stderr, int cp936, size_t start, cdx_cancel_handle cancellation,
                                    cdx_capture_stream *stream) {
    cdx_path_char *native = native_text(path), *normalized = NULL;
    cdx_file_version version;
    unsigned char *bytes = NULL;
    size_t length = 0, split = 0;
    uint64_t deadline = read_clock_ms() + 15000u;
    cdx_fs_status status = native ? cdx_fs_normalize_path(native, cancellation, &normalized, NULL) : CDX_FS_VALIDATION_ERROR;
    const char *error;
    free(native);
    if (status != CDX_FS_OK) return cdx_fs_status_name(status);
    error = line_scan_stopped(cancellation, deadline);
    if (!error) {
        int loaded = cdx_read_file(normalized, &bytes, &length, &version);
        ++disk_reads;
        error = line_scan_stopped(cancellation, deadline);
        if (!error && !loaded) error = "io_error";
    }
    free(normalized);
    if (!error && !capture_split(bytes, length, &split)) error = "invalid_input";
    if (!error) {
        stream->offset = use_stderr ? split : CAPTURE_HEADER_BYTES;
        stream->length = (use_stderr ? length : split) - stream->offset;
        if (stream->length > CDX_DIAGNOSTIC_MAX_INPUT_BYTES) error = "invalid_input";
        else if (start > stream->length || (start && bytes[stream->offset + start - 1u] != '\n')) error = "validation_error";
        else if (memchr(bytes + stream->offset, 0, stream->length)) error = "encoding_error";
        else if (!cdx_sha256(bytes + stream->offset, stream->length, stream->sha256)) error = "io_error";
        else error = line_scan_stopped(cancellation, deadline);
        if (!error && cp936) {
            const unsigned char *raw = bytes + stream->offset;
            char *prefix = NULL;
            size_t ignored = 0;
            /* An LF cannot split a CP936 character. Validate the skipped prefix too. */
            if ((start && !decode_cp936(raw, start, &prefix, &ignored)) ||
                (start < stream->length && !decode_cp936(raw + start, stream->length - start,
                                                         &stream->decoded, &stream->decoded_length)))
                error = "encoding_error";
            free(prefix);
        } else if (!error && !cdx_validate_utf8((const char *)bytes + stream->offset, stream->length))
            error = "encoding_error";
    }
    if (!error) error = line_scan_stopped(cancellation, deadline);
    if (error) { free(bytes); free(stream->decoded); }
    else stream->file_bytes = bytes;
    return error;
}

static int write_capture_log(const cdx_path_char *path, const cdx_byte_buffer *stdout_bytes,
                             const cdx_byte_buffer *stderr_bytes, cdx_cancel_handle cancellation,
                             cdx_create_result *result) {
    unsigned char *payload = NULL;
    size_t total = stdout_bytes->size + stderr_bytes->size;
    const size_t header_length = CAPTURE_HEADER_BYTES;
    char header[CAPTURE_HEADER_BYTES + 1u];
    memset(result, 0, sizeof(*result));
    result->cleanup_complete = 1;
    result->status = CDX_CREATE_IO_ERROR;
    capture_header(header, stdout_bytes->size, stderr_bytes->size);
    if (header_length + total > CDX_DOCUMENT_MAX_BYTES) return 0;
    payload = (unsigned char *)malloc(header_length + total);
    if (!payload) return 0;
    memcpy(payload, header, header_length);
    if (stdout_bytes->size) memcpy(payload + header_length, stdout_bytes->data, stdout_bytes->size);
    if (stderr_bytes->size) memcpy(payload + header_length + stdout_bytes->size, stderr_bytes->data, stderr_bytes->size);
    result->status = cdx_create_publish(path, payload, header_length + total, cancellation, result);
    free(payload);
    return result->status == CDX_CREATE_OK && result->written_to_disk;
}

static void capture_metadata(cdx_json_output *output, const cdx_exec_result *result,
                              const char *log_path, const cdx_create_result *log_result,
                              const char *digest) {
    cdx_file_sha256 hash;
    char stdout_digest[65], stderr_digest[65];
    const char *log_status = log_result ? cdx_create_status_name(log_result->status) : "not_requested";
    cdx_file_sha256_init(&hash);
    cdx_file_sha256_update(&hash, result->stdout_bytes.data, result->stdout_bytes.size);
    cdx_file_sha256_finish(&hash, stdout_digest);
    cdx_file_sha256_init(&hash);
    cdx_file_sha256_update(&hash, result->stderr_bytes.data, result->stderr_bytes.size);
    cdx_file_sha256_finish(&hash, stderr_digest);
    cdx_json_raw(output, ",\"stdout_bytes\":"); cdx_json_uint(output, result->stdout_bytes.size);
    cdx_json_raw(output, ",\"stderr_bytes\":"); cdx_json_uint(output, result->stderr_bytes.size);
    cdx_json_raw(output, ",\"captured_sha256\":"); cdx_json_quote(output, digest, 64u);
    cdx_json_raw(output, ",\"stdout_sha256\":"); cdx_json_quote(output, stdout_digest, 64u);
    cdx_json_raw(output, ",\"stderr_sha256\":"); cdx_json_quote(output, stderr_digest, 64u);
    cdx_json_raw(output, ",\"digest_scope\":\"captured_stdout_then_stderr\",\"capture_log_status\":"); cdx_json_quote(output, log_status, strlen(log_status));
    if (log_result) {
        const size_t header_length = CAPTURE_HEADER_BYTES;
        cdx_json_raw(output, ",\"capture_log\":{\"path\":"); cdx_json_quote(output, log_path, strlen(log_path));
        cdx_json_raw(output, ",\"written_to_disk\":"); cdx_json_raw(output, log_result->written_to_disk ? "true" : "false");
        cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, log_result->cleanup_complete ? "true" : "false");
        cdx_json_raw(output, ",\"header_bytes\":"); cdx_json_uint(output, header_length);
        cdx_json_raw(output, ",\"stdout_offset\":"); cdx_json_uint(output, header_length);
        cdx_json_raw(output, ",\"stderr_offset\":"); cdx_json_uint(output, header_length + result->stdout_bytes.size);
        cdx_json_raw(output, ",\"bytes\":"); cdx_json_uint(output, header_length + result->stdout_bytes.size + result->stderr_bytes.size);
        cdx_json_raw(output, "}");
    }
}

static void emit_full_execution_result(cdx_json_output *output, const cdx_exec_result *result,
                                        const decoded_output *stdout_text, const decoded_output *stderr_text,
                                        const cdx_execution_outcome *outcome, const char *encoding, const char *log_path,
                                        const cdx_create_result *log_result, const char *digest) {
    execution_status(output, result, outcome, stdout_text, stderr_text);
    cdx_json_raw(output, ",\"stdout\":"); if (stdout_text->valid) cdx_json_quote(output, stdout_text->text, stdout_text->length); else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"stderr\":"); if (stderr_text->valid) cdx_json_quote(output, stderr_text->text, stderr_text->length); else cdx_json_raw(output, "null");
    if (!stdout_text->valid) { cdx_json_raw(output, ",\"stdout_base64\":"); base64_output(output, &result->stdout_bytes); }
    if (!stderr_text->valid) { cdx_json_raw(output, ",\"stderr_base64\":"); base64_output(output, &result->stderr_bytes); }
    cdx_json_raw(output, ",\"output_truncated\":"); cdx_json_raw(output, result->output_truncated ? "true" : "false");
    cdx_json_raw(output, ",\"elapsed_ms\":"); cdx_json_uint(output, result->elapsed_ms);
    cdx_json_raw(output, ",\"output_encoding\":"); cdx_json_quote(output, encoding, strlen(encoding));
    cdx_json_raw(output, ",\"result_mode\":\"full\",\"summary_truncated\":false");
    capture_metadata(output, result, log_path, log_result, digest);
#ifdef _WIN32
    cdx_json_raw(output, ",\"win32_error\":"); cdx_json_uint(output, result->win32_error);
#else
    cdx_json_raw(output, ",\"posix_error\":"); cdx_json_uint(output, (unsigned)result->posix_error);
#endif
    cdx_json_raw(output, "}");
}

static void emit_summary_execution_result(cdx_json_output *output, const cdx_exec_result *result,
                                          const decoded_output *out, const decoded_output *err,
                                          const cdx_execution_outcome *outcome, const char *encoding, size_t tail_bytes,
                                          const char *log_path, const cdx_create_result *log_result,
                                          const char *digest) {
    size_t stdout_tail = result->stdout_bytes.size < tail_bytes ? result->stdout_bytes.size : tail_bytes;
    size_t stderr_tail = result->stderr_bytes.size < tail_bytes ? result->stderr_bytes.size : tail_bytes;
    int summary_truncated = stdout_tail != result->stdout_bytes.size || stderr_tail != result->stderr_bytes.size;
    execution_status(output, result, outcome, out, err);
    cdx_json_raw(output, ",\"output_encoding\":"); cdx_json_quote(output, encoding, strlen(encoding));
    cdx_json_raw(output, ",\"output_truncated\":"); cdx_json_raw(output, result->output_truncated ? "true" : "false");
    cdx_json_raw(output, ",\"summary_truncated\":"); cdx_json_raw(output, summary_truncated ? "true" : "false");
    cdx_json_raw(output, ",\"result_mode\":\"summary\",\"elapsed_ms\":"); cdx_json_uint(output, result->elapsed_ms);
    cdx_json_raw(output, ",\"stdout_tail_base64\":"); base64_slice(output, stdout_tail ? result->stdout_bytes.data + result->stdout_bytes.size - stdout_tail : NULL, stdout_tail);
    cdx_json_raw(output, ",\"stderr_tail_base64\":"); base64_slice(output, stderr_tail ? result->stderr_bytes.data + result->stderr_bytes.size - stderr_tail : NULL, stderr_tail);
    capture_metadata(output, result, log_path, log_result, digest);
#ifdef _WIN32
    cdx_json_raw(output, ",\"win32_error\":"); cdx_json_uint(output, result->win32_error);
#else
    cdx_json_raw(output, ",\"posix_error\":"); cdx_json_uint(output, (unsigned)result->posix_error);
#endif
    cdx_json_raw(output, "}");
}
typedef struct template_arguments {
    const char *items[40]; /* At most six fixed arguments plus 32 values. */
    size_t count;
    char decimal[16];
} template_arguments;

static const char *template_files(const cdx_json *json, int object, template_arguments *args,
                                 char detail[128]) {
    int list = cdx_json_get(json, object, "files"), node;
    unsigned i;
    if (list < 0) return NULL;
    if (json->nodes[list].type != CDX_JSON_ARRAY)
        return "template.files must be an array of paths";
    node = json->nodes[list].first;
    if (node < 0) return "template.files cannot be empty. Omit it for all files";
    for (i = 0; node >= 0 && i < 32u; ++i, node = json->nodes[node].next) {
        const char *value = json->nodes[node].string;
        if (json->nodes[node].type != CDX_JSON_STRING ||
            (!*value || strpbrk(value, "\r\n") || strstr(value, "$(") || strchr(value, '\x60'))) {
            (void)snprintf(detail, 128u, "template.files[%u] must be a nonempty literal single-line path", i);
            return detail;
        }
        args->items[args->count++] = value;
    }
    if (node >= 0) return "template.files accepts at most 32 paths";
    return NULL;
}

static int program_named(const char *program, const char *name) {
    const char *base = strrchr(program, '/');
#ifdef _WIN32
    {
        const char *back = strrchr(program, '\\');
        if (back && (!base || back > base)) base = back;
    }
#endif
    return named(base ? base + 1 : program, name);
}

static const char *expand_template(const cdx_json *json, int object, const char *program,
                                   template_arguments *args, char detail[128]) {
    const cdx_execution_template *spec;
    const char *kind, *value;
    unsigned i, n;
    int node, valid = 1;
    if (json->nodes[object].type != CDX_JSON_OBJECT) return "template must be an object";
    kind = string_arg(json, object, "kind", "", &valid);
    spec = execution_template(kind);
    if (!valid || !spec) return "template.kind must name a supported execution template";
    if (!program_named(program, spec->program)) {
        (void)snprintf(detail, 128u, "template.kind %s requires program %s", spec->kind, spec->program);
        return detail;
    }
    node = json->nodes[object].first;
    for (i = 0; node >= 0 && i < 5u; ++i, node = json->nodes[node].next) {
        const char *key = json->nodes[node].key;
        unsigned j;
        if (!strcmp(key, "kind")) continue;
        for (j = 0; j < 3u && spec->fields[j] && strcmp(key, spec->fields[j]); ++j) {}
        if (j == 3u || !spec->fields[j]) {
            (void)snprintf(detail, 128u, "template.%s only accepts kind, %s%s%s%s%s", spec->kind, spec->fields[0],
                           spec->fields[1] ? ", " : "", spec->fields[1] ? spec->fields[1] : "",
                           spec->fields[2] ? ", " : "", spec->fields[2] ? spec->fields[2] : "");
            return detail;
        }
    }
    switch (spec->id) {
    case GIT_DIFF:
    case GIT_LOG:
        args->items[args->count++] = "--no-pager";
        args->items[args->count++] = "--literal-pathspecs";
        if (spec->id == GIT_DIFF) {
            args->items[args->count++] = "diff";
            if (boolean_arg(json, object, "staged", 0, &valid)) args->items[args->count++] = "--cached";
            if (!valid) return "template.staged must be a boolean";
            if (boolean_arg(json, object, "stat", 0, &valid)) args->items[args->count++] = "--stat";
            if (!valid) return "template.stat must be a boolean";
        } else {
            n = (unsigned)integer_arg(json, object, "limit", 10, 100, &valid);
            if (!valid || !n) return "template.limit must be an integer in 1..100";
            (void)snprintf(args->decimal, sizeof(args->decimal), "%u", n);
            args->items[args->count++] = "log";
            args->items[args->count++] = "--oneline";
            args->items[args->count++] = "-n";
            args->items[args->count++] = args->decimal;
        }
        args->items[args->count++] = "--";
        return template_files(json, object, args, detail);
    case DOTNET_BUILD:
    case DOTNET_TEST: {
        cdx_path_char *native, *normalized = NULL;
        cdx_fs_status status;
        value = string_arg(json, object, "project", "", &valid);
        native = native_text(value);
        status = native ? cdx_fs_normalize_path(native, NULL, &normalized, NULL) : CDX_FS_VALIDATION_ERROR;
        free(native);
        free(normalized);
        if (!valid || status != CDX_FS_OK) return "template.project must be an absolute path";
        args->items[args->count++] = spec->id == DOTNET_BUILD ? "build" : "test";
        args->items[args->count++] = value;
        if (cdx_json_get(json, object, "configuration") >= 0) {
            value = string_arg(json, object, "configuration", "", &valid);
            if (!valid || !*value || *value == '-' || strpbrk(value, "\r\n"))
                return "template.configuration must be a configuration name";
            args->items[args->count++] = "--configuration";
            args->items[args->count++] = value;
        }
        if (boolean_arg(json, object, "no_restore", 0, &valid)) args->items[args->count++] = "--no-restore";
        return valid ? NULL : "template.no_restore must be a boolean";
    }
    case DOCKER_PS:
        args->items[args->count++] = "ps";
        if (boolean_arg(json, object, "all", 0, &valid)) args->items[args->count++] = "--all";
        return valid ? NULL : "template.all must be a boolean";
    case DOCKER_LOGS:
        value = string_arg(json, object, "container", "", &valid);
        if (!valid || !*value || *value == '-' || strspn(value, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != strlen(value))
            return "template.container must be a container name or ID";
        n = (unsigned)integer_arg(json, object, "tail", 100, 1000, &valid);
        if (!valid || !n) return "template.tail must be an integer in 1..1000";
        (void)snprintf(args->decimal, sizeof(args->decimal), "%u", n);
        args->items[args->count++] = "logs";
        args->items[args->count++] = "--tail";
        args->items[args->count++] = args->decimal;
        args->items[args->count++] = value;
        return NULL;
    case GH_PR_VIEW:
    case GH_ISSUE_VIEW:
        value = string_arg(json, object, "repo", "", &valid);
        if (!valid || *value == '-' || !github_repo(value, strlen(value))) return "template.repo must be owner/name";
        n = (unsigned)integer_arg(json, object, "number", 0, 2147483647, &valid);
        if (!valid || !n) return "template.number must be an integer in 1..2147483647";
        (void)snprintf(args->decimal, sizeof(args->decimal), "%u", n);
        args->items[args->count++] = spec->id == GH_PR_VIEW ? "pr" : "issue";
        args->items[args->count++] = "view";
        args->items[args->count++] = args->decimal;
        args->items[args->count++] = "--repo";
        args->items[args->count++] = value;
        return NULL;
    }
    return "unsupported template.kind";
}

#define CDX_MAX_EXEC_STEPS 8u

typedef struct execution_step {
    cdx_exec_request request;
    cdx_path_char *argv[CDX_MAX_ARGS], *wlog;
    cdx_env_entry environment[CDX_MAX_ENV];
    int expected[32];
    const char *encoding, *capture_log_path, *expect_stdout_line;
    int summary;
    int is_gh;
    int gh_proxy_defaulted;
    size_t summary_tail_bytes;
} execution_step;

static void free_execution_step(execution_step *step) {
    size_t i;
    for (i = 0; i < step->request.arg_count; ++i) free(step->argv[i]);
    for (i = 0; i < step->request.env_count; ++i) {
        free((void *)step->environment[i].name);
        free((void *)step->environment[i].value);
    }
    free((void *)step->request.program);
    free((void *)step->request.cwd);
    free(step->wlog);
}
static int environment_name_equal(const cdx_path_char *left, const char *right) {
#ifdef _WIN32
    wchar_t native[64];
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, right, -1, native, (int)(sizeof(native) / sizeof(native[0])));
    return length > 0 && _wcsicmp(left, native) == 0;
#else
    return strcmp(left, right) == 0;
#endif
}
static int environment_has_name(const execution_step *step, const char *name) {
    size_t i;
    for (i = 0; i < step->request.env_count; ++i)
        if (environment_name_equal(step->environment[i].name, name)) return 1;
    return 0;
}
static int inherited_proxy_configured(void) {
    static const char *const names[] = {
        "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY",
        "http_proxy", "https_proxy", "all_proxy"
    };
    size_t i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
#ifdef _WIN32
        char *value = NULL;
        size_t length = 0;
        if (_dupenv_s(&value, &length, names[i]) == 0 && value != NULL) {
            free(value);
            return 1;
        }
        free(value);
#else
        if (getenv(names[i]) != NULL) return 1;
#endif
    }
    return 0;
}
static int append_environment(execution_step *step, const char *name, const char *value) {
    size_t index = step->request.env_count;
    if (index >= CDX_MAX_ENV || environment_has_name(step, name)) return 0;
    step->environment[index].name = native_text(name);
    step->environment[index].value = native_text(value);
    if (!step->environment[index].name || !step->environment[index].value) {
        free((void *)step->environment[index].name);
        free((void *)step->environment[index].value);
        step->environment[index].name = NULL;
        step->environment[index].value = NULL;
        return 0;
    }
    ++step->request.env_count;
    return 1;
}
static const char *prepare_gh_proxy(execution_step *step) {
    if (!step->is_gh || inherited_proxy_configured() ||
        environment_has_name(step, "HTTP_PROXY") || environment_has_name(step, "HTTPS_PROXY") ||
        environment_has_name(step, "ALL_PROXY") || environment_has_name(step, "http_proxy") ||
        environment_has_name(step, "https_proxy") || environment_has_name(step, "all_proxy")) return NULL;
    if (!append_environment(step, "HTTP_PROXY", "http://127.0.0.1:7890") ||
        !append_environment(step, "HTTPS_PROXY", "http://127.0.0.1:7890")) return "gh proxy defaults could not be prepared";
    step->gh_proxy_defaulted = 1;
    return NULL;
}

static const char *prepare_execution(const cdx_json *json, int arguments, cdx_cancel_handle cancellation,
                                     execution_step *step, char detail[128]) {
    int valid = 1, array, node;
    const char *program, *cwd, *stdin_text, *encoding, *result_mode, *capture_log_path;
    const char *issue = NULL;
    size_t i;
    cdx_exec_request *request = &step->request;
    request->expected_exit_count = 1;
    (void)string_arg(json, arguments, "purpose", "", &valid);
    if (!valid) return "purpose must be a string";
    program = string_arg(json, arguments, "program", NULL, &valid);
    if (!program || !*program) return "program must be an absolute executable path string";
    step->is_gh = program_named(program, "gh");
    cwd = string_arg(json, arguments, "cwd", NULL, &valid);
    if (!cwd || !*cwd) return "cwd must be an absolute directory path string";
    node = cdx_json_get(json, arguments, "expect_stdout_line");
    if (node >= 0) {
        if (json->nodes[node].type != CDX_JSON_STRING || strpbrk(json->nodes[node].string, "\r\n"))
            return "expect_stdout_line must be a string without CR or LF";
        if (!program_named(program, "git")) return "expect_stdout_line requires git or git.exe";
        step->expect_stdout_line = json->nodes[node].string;
    }
    array = cdx_json_get(json, arguments, "args");
    node = cdx_json_get(json, arguments, "template");
    if (node >= 0) {
        template_arguments expanded = {0};
        if (array >= 0) return "Use either args or template, not both";
        issue = expand_template(json, node, program, &expanded, detail);
        if (issue) return issue;
        for (i = 0; i < expanded.count; ++i) {
            step->argv[i] = native_text(expanded.items[i]);
            if (!step->argv[i]) return "template arguments could not be converted to native strings";
            ++request->arg_count;
        }
    } else if (array < 0 || json->nodes[array].type != CDX_JSON_ARRAY) {
        return "args must be an array of strings, use [] for no arguments";
    } else for (node = json->nodes[array].first; node >= 0; node = json->nodes[node].next) {
        if (request->arg_count == CDX_MAX_ARGS) return "args accepts at most 512 strings";
        if (json->nodes[node].type != CDX_JSON_STRING) {
            (void)snprintf(detail, 128u, "args[%zu] must be a string", request->arg_count);
            return detail;
        }
        step->argv[request->arg_count] = native_text(json->nodes[node].string);
        if (!step->argv[request->arg_count]) return "args could not be converted to native strings";
        ++request->arg_count;
    }
    request->timeout_ms = (uint32_t)integer_arg(json, arguments, "timeout_ms", 30000, CDX_MAX_TIMEOUT_MS, &valid);
    if (!valid || !request->timeout_ms) return "timeout_ms must be an integer in 1..1800000";
    request->output_limit_bytes = (size_t)integer_arg(json, arguments, "output_limit_bytes", 32768, CDX_EXECUTION_OUTPUT_MAX_BYTES, &valid);
    if (!valid || !request->output_limit_bytes) return "output_limit_bytes must be an integer in 1..8388608";
    stdin_text = string_arg(json, arguments, "stdin", "", &valid);
    if (!valid) return "stdin must be a UTF-8 string";
    encoding = string_arg(json, arguments, "output_encoding", "utf-8", &valid);
    if (!valid || (strcmp(encoding, "utf-8") && strcmp(encoding, "cp936") && strcmp(encoding, "gbk"))) {
        return "output_encoding must be utf-8, cp936 or gbk";
    }
    result_mode = string_arg(json, arguments, "result_mode", "full", &valid);
    if (!valid || (strcmp(result_mode, "full") && strcmp(result_mode, "summary"))) {
        return "result_mode must be full or summary";
    }
    step->summary_tail_bytes = (size_t)integer_arg(json, arguments, "summary_tail_bytes", 1024, 8192, &valid);
    if (!valid || !step->summary_tail_bytes) return "summary_tail_bytes must be an integer in 1..8192";
    capture_log_path = string_arg(json, arguments, "capture_log_path", "", &valid);
    if (!valid) return "capture_log_path must be an absolute file path string";
    if (!strcmp(result_mode, "summary") && !*capture_log_path) {
        return "capture_log_path is required for result_mode=summary";
    }
    if (*capture_log_path) {
        cdx_path_char *native_log = native_text(capture_log_path);
        if (!native_log || cdx_fs_normalize_path(native_log, NULL, &step->wlog, NULL) != CDX_FS_OK)
            issue = "capture_log_path must be an absolute literal file path";
        free(native_log);
        if (issue) return issue;
    }
    array = cdx_json_get(json, arguments, "expected_exit_codes");
    if (array >= 0) {
        request->expected_exit_count = 0;
        if (json->nodes[array].type != CDX_JSON_ARRAY) return "expected_exit_codes must be an array of integers";
        for (node = json->nodes[array].first; node >= 0; node = json->nodes[node].next) {
            double code = json->nodes[node].number;
            if (request->expected_exit_count == 32) return "expected_exit_codes accepts at most 32 integers";
            if (json->nodes[node].type != CDX_JSON_NUMBER || code < 0 || code > 2147483647 || floor(code) != code) {
                (void)snprintf(detail, 128u, "expected_exit_codes[%zu] must be an integer in 0..2147483647", request->expected_exit_count);
                return detail;
            }
            step->expected[request->expected_exit_count++] = (int)code;
        }
    }
    array = cdx_json_get(json, arguments, "env");
    if (array >= 0) {
        if (json->nodes[array].type != CDX_JSON_OBJECT) return "env must be an object of string or null values";
        for (node = json->nodes[array].first; node >= 0; node = json->nodes[node].next) {
            if (request->env_count == CDX_MAX_ENV) return "env accepts at most 64 entries";
            if (json->nodes[node].type != CDX_JSON_STRING && json->nodes[node].type != CDX_JSON_NULL) {
                (void)snprintf(detail, 128u, "env entry at index %zu must have a string or null value", request->env_count);
                return detail;
            }
            step->environment[request->env_count].name = native_text(json->nodes[node].key);
            if (json->nodes[node].type == CDX_JSON_STRING)
                step->environment[request->env_count].value = native_text(json->nodes[node].string);
            ++request->env_count;
            if (!step->environment[request->env_count - 1].name || (json->nodes[node].type == CDX_JSON_STRING &&
                !step->environment[request->env_count - 1].value)) return "env could not be converted to native strings";
        }
    }
    issue = prepare_gh_proxy(step);
    if (issue) return issue;
    request->program = native_text(program);
    request->cwd = native_text(cwd);
    if (!request->program || !request->cwd) return "program or cwd could not be converted to a native path";
    step->encoding = encoding;
    step->capture_log_path = capture_log_path;
    step->summary = !strcmp(result_mode, "summary");
    request->args = (const cdx_path_char *const *)step->argv;
    request->expected_exit_codes = step->expected;
    request->env = step->environment;
    request->stdin_utf8 = (const unsigned char *)stdin_text;
    request->stdin_size = strlen(stdin_text);
    request->cancel_event = cancellation;
    return NULL;
}

static cdx_execution_outcome run_execution(const execution_step *step, cdx_json_output *output) {
    cdx_execution_outcome outcome = {0};
    cdx_exec_result result;
    decoded_output stdout_text, stderr_text;
    const char *encoding = step->encoding, *capture_log_path = step->capture_log_path;
    cdx_cancel_handle cancellation = step->request.cancel_event;
    char digest[CDX_SHA256_HEX_LENGTH + 1] = {0};
    cdx_create_result log_result;
    int log_written = 0;
    (void)cdx_execute(&step->request, &result);
    stdout_text = decode_output(&result.stdout_bytes, encoding);
    stderr_text = decode_output(&result.stderr_bytes, encoding);
    outcome.process_status = cdx_status_name(result.status);
    outcome.stdout_invalid = !stdout_text.valid;
    outcome.stderr_invalid = !stderr_text.valid;
    outcome.status = stdout_text.valid && stderr_text.valid ? outcome.process_status : "encoding_error";
    outcome.failure_kind = execution_failure(step->is_gh, &result, &stdout_text, &stderr_text);
    if (step->expect_stdout_line && !outcome.failure_kind) {
        if (result.output_truncated) outcome.status = outcome.failure_kind = "output_limit";
        else if (!stdout_line_matches(&stdout_text, step->expect_stdout_line))
            outcome.status = outcome.failure_kind = "assertion_failed";
    }
    outcome.exit_code_known = result.exit_code_known;
    outcome.exit_code = result.exit_code;
    {
        cdx_file_sha256 hash;
        cdx_file_sha256_init(&hash);
        cdx_file_sha256_update(&hash, result.stdout_bytes.data, result.stdout_bytes.size);
        cdx_file_sha256_update(&hash, result.stderr_bytes.data, result.stderr_bytes.size);
        cdx_file_sha256_finish(&hash, digest);
    }
    if (*capture_log_path) {
        log_written = write_capture_log(step->wlog, &result.stdout_bytes, &result.stderr_bytes, cancellation, &log_result);
    }
    if (step->summary && log_written)
        emit_summary_execution_result(output, &result, &stdout_text, &stderr_text, &outcome, encoding, step->summary_tail_bytes, capture_log_path, &log_result, digest);
    else
        emit_full_execution_result(output, &result, &stdout_text, &stderr_text, &outcome, encoding, capture_log_path, *capture_log_path ? &log_result : NULL, digest);
    cdx_result_free(&result); free(stdout_text.text); free(stderr_text.text);
    return outcome;
}

static void batch_step_value(cdx_json_output *output, unsigned index, const cdx_json_output *value, size_t limit) {
    cdx_json_raw(output, "{\"index\":"); cdx_json_uint(output, index);
    if (limit) {
        cdx_json_raw(output, ",\"effective_output_limit_bytes\":"); cdx_json_uint(output, limit);
    }
    if (!value) cdx_json_raw(output, ",\"status\":\"not_run\"}");
    else if (value->data && value->size > 0u && value->data[0] == '{') {
        cdx_json_raw(output, ","); cdx_json_rawn(output, value->data + 1u, value->size - 1u);
    } else cdx_json_raw(output, ",\"status\":\"execution_error\"}");
}

static cdx_execution_outcome reject_execution(cdx_json_output *output, const char *message) {
    cdx_execution_outcome result = {0};
    result.status = "validation_error";
    cdx_json_raw(output, "{\"status\":\"validation_error\",\"failure_kind\":\"validation_error\",\"started\":false,\"message\":");
    cdx_json_quote(output, message, strlen(message));
    cdx_json_raw(output, "}");
    return result;
}

static const char *prepare_batch_step(const cdx_json *json, int node, cdx_cancel_handle cancellation,
                                      execution_step *step, char detail[128]) {
    static const char *const fields[] = {
        "program", "cwd", "args", "template", "purpose", "timeout_ms", "output_limit_bytes",
        "output_encoding", "expected_exit_codes", "env", "stdin", "result_mode",
        "summary_tail_bytes", "capture_log_path", "expect_stdout_line"
    };
    size_t i, count = sizeof(fields) / sizeof(fields[0]);
    int child;
    cdx_path_char *normalized = NULL;
    const char *issue;
    cdx_fs_status status;
    if (json->nodes[node].type != CDX_JSON_OBJECT) return "expected a single program object";
    for (child = json->nodes[node].first; child >= 0; child = json->nodes[child].next) {
        for (i = 0; i < count && strcmp(json->nodes[child].key, fields[i]); ++i) {}
        if (i == count) return "unknown step field or nested steps";
    }
    issue = prepare_execution(json, node, cancellation, step, detail);
    if (issue) return issue;
    status = cdx_fs_normalize_path(step->request.program, NULL, &normalized, NULL);
    free(normalized);
    if (status != CDX_FS_OK) return "program must be an absolute literal executable path";
    normalized = NULL;
    status = cdx_fs_normalize_path(step->request.cwd, NULL, &normalized, NULL);
    free(normalized);
    if (status != CDX_FS_OK) return "cwd must be an absolute literal directory path";
    if (!cdx_can_execute(&step->request))
        return "program, cwd, arguments or environment failed native validation";
    return NULL;
}

static cdx_execution_outcome execute_program_batch_call(const cdx_json *json, int arguments, int steps,
                                                        cdx_cancel_handle cancellation, cdx_json_output *output) {
    cdx_execution_outcome outcome = {0};
    execution_step plan[CDX_MAX_EXEC_STEPS] = {0};
    int valid = 1, node, auto_budget, report_limits;
    unsigned count = 0, index, attempted = 0;
    size_t budget = 262144u, unassigned = 0;
    uint64_t timeout = integer_arg(json, arguments, "timeout_ms", 30000u, CDX_MAX_TIMEOUT_MS, &valid);
    uint64_t deadline = read_clock_ms() + timeout;
    const char *stopped = NULL, *failure = NULL;
    if (!valid || !timeout) return reject_execution(output, "timeout_ms must be an integer in 1..1800000");
    auto_budget = boolean_arg(json, arguments, "auto_output_budget", 0, &valid);
    if (!valid) return reject_execution(output, "auto_output_budget must be a boolean");
    for (node = json->nodes[arguments].first; node >= 0; node = json->nodes[node].next)
        if (node != steps && strcmp(json->nodes[node].key, "timeout_ms") && strcmp(json->nodes[node].key, "auto_output_budget"))
            return reject_execution(output, "Batch arguments accept only steps, shared timeout_ms and auto_output_budget");
    if (json->nodes[steps].type != CDX_JSON_ARRAY || json->nodes[steps].first < 0)
        return reject_execution(output, "steps must be an array of 1..8 objects");
    for (node = json->nodes[steps].first; node >= 0 && count < CDX_MAX_EXEC_STEPS; node = json->nodes[node].next)
        ++count;
    if (node >= 0) return reject_execution(output, "steps must contain 1..8 objects");

    node = json->nodes[steps].first;
    for (index = 0; index < count; ++index, node = json->nodes[node].next) {
        char detail[128], message[192];
        execution_step *step = &plan[index];
        const char *issue;
        stopped = line_scan_stopped(cancellation, deadline);
        if (stopped) break;
        issue = prepare_batch_step(json, node, cancellation, step, detail);
        if (!issue && auto_budget && cdx_json_get(json, node, "output_limit_bytes") < 0) {
            step->request.output_limit_bytes = 0;
            ++unassigned;
        }
        if (!issue && step->request.output_limit_bytes + unassigned > budget)
            issue = auto_budget
                ? "output_limit_bytes total must not exceed 262144. Reduce explicit limits to leave at least one byte per unspecified step or split the batch"
                : "output_limit_bytes total must not exceed 262144. Reduce limits, split the batch or omit limits with auto_output_budget=true";
        if (issue) {
            (void)snprintf(message, sizeof(message), "steps[%u].%s", index, issue);
            outcome = reject_execution(output, message);
            goto done;
        }
        budget -= step->request.output_limit_bytes;
    }

    report_limits = auto_budget && !stopped;
    cdx_json_raw(output, "{\"steps\":[");
    for (index = 0; index < count; ++index) {
        cdx_json_output value = {0};
        cdx_execution_outcome result;
        size_t limit = report_limits ? plan[index].request.output_limit_bytes : 0;
        uint64_t now;
        /* Only a validated, omitted limit is zero. Earlier such steps get any spare bytes. */
        if (report_limits && !limit) {
            limit = (budget + unassigned - 1u) / unassigned;
            plan[index].request.output_limit_bytes = limit;
            budget -= limit;
            --unassigned;
        }
        if (index) cdx_json_raw(output, ",");
        if (!stopped) stopped = line_scan_stopped(cancellation, deadline);
        now = read_clock_ms();
        if (!stopped && now >= deadline) stopped = "timed_out";
        if (stopped) {
            batch_step_value(output, index, NULL, limit);
            continue;
        }
        if (plan[index].request.timeout_ms > deadline - now)
            plan[index].request.timeout_ms = (uint32_t)(deadline - now);
        result = run_execution(&plan[index], &value);
        ++attempted;
        batch_step_value(output, index, &value, limit);
        cdx_json_output_free(&value);
        if (result.failure_kind) {
            failure = result.failure_kind;
            stopped = !strcmp(result.status, "completed") ? "execution_error" : result.status;
        }
    }
    outcome.status = stopped ? stopped : "completed";
    outcome.process_status = outcome.status;
    outcome.failure_kind = failure ? failure : stopped;
    cdx_json_raw(output, "],\"status\":"); cdx_json_quote(output, outcome.status, strlen(outcome.status));
    if (auto_budget) cdx_json_raw(output, ",\"auto_output_budget\":true");
    cdx_json_raw(output, ",\"started\":"); cdx_json_raw(output, attempted ? "true" : "false");
    cdx_json_raw(output, ",\"count\":"); cdx_json_uint(output, count);
    cdx_json_raw(output, ",\"attempted\":"); cdx_json_uint(output, attempted);
    cdx_json_raw(output, ",\"not_run\":"); cdx_json_uint(output, count - attempted);
    cdx_json_raw(output, ",\"failure_kind\":");
    if (outcome.failure_kind) cdx_json_quote(output, outcome.failure_kind, strlen(outcome.failure_kind));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, "}");
done:
    for (index = 0; index < count; ++index) free_execution_step(&plan[index]);
    return outcome;
}

cdx_execution_outcome cdx_execute_program_call(const cdx_json *json, int arguments,
                                                cdx_cancel_handle cancellation, cdx_json_output *output) {
    int steps = cdx_json_get(json, arguments, "steps");
    execution_step step = {0};
    cdx_execution_outcome result;
    const char *issue;
    char detail[128];
    if (steps >= 0) return execute_program_batch_call(json, arguments, steps, cancellation, output);
    if (cdx_json_get(json, arguments, "auto_output_budget") >= 0)
        return reject_execution(output, "auto_output_budget requires steps");
    issue = prepare_execution(json, arguments, cancellation, &step, detail);
    result = issue ? reject_execution(output, issue) : run_execution(&step, output);
    free_execution_step(&step);
    return result;
}

typedef struct encoding_verification {
    const char *status;
    cdx_encoding actual_encoding;
    size_t bytes;
    char sha256[CDX_SHA256_HEX_LENGTH + 1];
    int checked, has_metadata;
} encoding_verification;

static const char *prepare_verification_paths(const char *const *paths, size_t count, const char *root,
                                              cdx_path_char **normalized, cdx_cancel_handle cancellation,
                                              uint64_t deadline, const char **message) {
    cdx_path_char *native = NULL, *normalized_root = NULL;
    cdx_fs_status status;
    unsigned long native_error = 0;
    const char *error = NULL;
    size_t i;
    *message = "Expected normalized absolute file paths and an absolute allowed_root";
    if (*root) {
        native = native_text(root);
        if (!native) { error = "io_error"; goto done; }
        status = cdx_fs_normalize_path(native, cancellation, &normalized_root, &native_error);
        free(native); native = NULL;
        if (status != CDX_FS_OK) { error = cdx_fs_status_name(status); goto done; }
    }
    for (i = 0; i < count; ++i) {
        error = line_scan_stopped(cancellation, deadline);
        if (error) goto done;
        native = native_text(paths[i]);
        if (!native) { error = "io_error"; goto done; }
        status = cdx_fs_normalize_path(native, cancellation, &normalized[i], &native_error);
        free(native); native = NULL;
        if (status != CDX_FS_OK) { error = cdx_fs_status_name(status); goto done; }
        if (normalized_root && !cdx_fs_path_within(normalized[i], normalized_root)) {
            *message = "A normalized path is outside allowed_root; no file contents were read";
            error = "validation_error"; goto done;
        }
    }
    error = line_scan_stopped(cancellation, deadline);
done:
    free(native); free(normalized_root);
    return error;
}

static void encoding_verification_result(const char *const *paths, size_t count, cdx_encoding encoding,
                                         const encoding_verification *results, size_t checked, size_t passed,
                                         const char *stopped, cdx_json_output *output) {
    size_t i, failed = checked - passed;
    int complete = !stopped && passed == count;
    const char *status = stopped ? stopped : complete ? "ok" : "failed";
    const char *name = cdx_encoding_name(encoding);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, name, strlen(name));
    cdx_json_raw(output, ",\"files\":"); cdx_json_uint(output, count);
    cdx_json_raw(output, ",\"checked\":"); cdx_json_uint(output, checked);
    cdx_json_raw(output, ",\"passed\":"); cdx_json_uint(output, passed);
    cdx_json_raw(output, ",\"failed\":"); cdx_json_uint(output, failed);
    cdx_json_raw(output, ",\"not_run\":"); cdx_json_uint(output, count - checked);
    cdx_json_raw(output, complete ?
        ",\"strict_decode\":\"PASS\",\"no_nul\":\"PASS\",\"roundtrip\":\"PASS\"" :
        ",\"strict_decode\":\"UNKNOWN\",\"no_nul\":\"UNKNOWN\",\"roundtrip\":\"UNKNOWN\"");
    cdx_json_raw(output, ",\"written_to_disk\":false,\"results\":[");
    for (i = 0; i < count; ++i) {
        const encoding_verification *item = &results[i];
        const char *item_status = item->checked ? item->status : "not_run";
        const char *verification = !item->checked ? "NOT_RUN" : !strcmp(item_status, "ok") ? "PASS" : "FAIL";
        if (i) cdx_json_raw(output, ",");
        cdx_json_raw(output, "{\"path\":"); cdx_json_quote(output, paths[i], strlen(paths[i]));
        cdx_json_raw(output, ",\"status\":"); cdx_json_quote(output, item_status, strlen(item_status));
        cdx_json_raw(output, ",\"verification\":"); cdx_json_quote(output, verification, strlen(verification));
        if (item->has_metadata) {
            name = cdx_encoding_name(item->actual_encoding);
            cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, name, strlen(name));
            cdx_json_raw(output, ",\"bytes\":"); cdx_json_uint(output, item->bytes);
            cdx_json_raw(output, ",\"sha256\":"); cdx_json_quote(output, item->sha256, CDX_SHA256_HEX_LENGTH);
        }
        cdx_json_raw(output, "}");
    }
    cdx_json_raw(output, "]}");
}

static void verify_encoding(const cdx_json *json, int arguments, cdx_cancel_handle cancellation,
                            cdx_json_output *output) {
    int valid = 1, array = cdx_json_get(json, arguments, "paths"), node;
    const char *paths[CDX_VERIFY_MAX_FILES] = {0};
    cdx_path_char *normalized[CDX_VERIFY_MAX_FILES] = {0};
    encoding_verification results[CDX_VERIFY_MAX_FILES] = {{0}};
    const char *name = string_arg(json, arguments, "encoding", NULL, &valid);
    const char *root = string_arg(json, arguments, "allowed_root", "", &valid);
    const char *stopped = NULL, *message = NULL;
    cdx_encoding encoding = name ? encoding_arg(name, &valid) : CDX_ENCODING_AUTO;
    size_t count = 0, checked = 0, passed = 0, expected, i;
    unsigned long long timeout = integer_arg(json, arguments, "timeout_ms", 10000, 60000, &valid);
    uint64_t deadline = read_clock_ms() + timeout;
    if (array < 0 || json->nodes[array].type != CDX_JSON_ARRAY) valid = 0;
    else for (node = json->nodes[array].first; node >= 0; node = json->nodes[node].next) {
        if (count == CDX_VERIFY_MAX_FILES || json->nodes[node].type != CDX_JSON_STRING) { valid = 0; break; }
        paths[count++] = json->nodes[node].string;
    }
    expected = (size_t)integer_arg(json, arguments, "expected_count", count, CDX_VERIFY_MAX_FILES, &valid);
    if (!valid || !count || expected != count || !timeout || encoding == CDX_ENCODING_AUTO ||
        (cdx_json_get(json, arguments, "allowed_root") >= 0 && !*root)) {
        error_result(output, "validation_error", "Supply 1..32 paths, an explicit encoding (not auto), an optional matching expected_count, nonempty allowed_root and timeout_ms 1..60000"); return;
    }
    stopped = prepare_verification_paths(paths, count, root, normalized, cancellation, deadline, &message);
    if (stopped && strcmp(stopped, "timed_out") && strcmp(stopped, "cancelled")) {
        error_result(output, stopped, message); goto done;
    }
    for (i = 0; !stopped && i < count; ++i) {
        cdx_document document;
        cdx_document_status status;
        stopped = line_scan_stopped(cancellation, deadline);
        if (stopped) break;
        status = cdx_document_open(&document, normalized[i], encoding);
        ++disk_reads; ++checked;
        results[i].checked = 1;
        results[i].status = cdx_document_status_name(status);
        if (status == CDX_STATUS_OK) {
            results[i].has_metadata = 1;
            results[i].actual_encoding = document.encoding;
            results[i].bytes = document.original_size;
            memcpy(results[i].sha256, document.original_sha256, sizeof(results[i].sha256));
            /* A BOM may select a different decoder during document_open. */
            if (document.encoding != encoding && !(encoding == CDX_ENCODING_UTF8 && document.encoding == CDX_ENCODING_UTF8_BOM))
                results[i].status = "encoding_mismatch";
            else ++passed;
        }
        cdx_document_free(&document);
        stopped = line_scan_stopped(cancellation, deadline);
    }
    encoding_verification_result(paths, count, encoding, results, checked, passed, stopped, output);
done:
    for (i = 0; i < count; ++i) free(normalized[i]);
}

static const char *parse_create_file_arguments(const cdx_json *json, int arguments,
                                              const char **path, const char **content, cdx_encoding *encoding);

static void create_file(const cdx_json *json, int arguments,
                        cdx_cancel_handle cancellation, cdx_json_output *output) {
    const char *path, *content, *name, *message;
    cdx_encoding encoding;
    cdx_path_char *native_path;
    cdx_create_result result;
    const char *status;
    message = parse_create_file_arguments(json, arguments, &path, &content, &encoding);
    if (message) {
        error_result(output, "validation_error", message);
        return;
    }
    native_path = native_text(path);
    if (!native_path) {
        error_result(output, "validation_error", "Cannot convert parameter 'path' to a native filesystem path");
        return;
    }
    (void)cdx_create_file(native_path, content, strlen(content), encoding, cancellation, &result);
    free(native_path);
    status = cdx_create_status_name(result.status);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    cdx_json_raw(output, ",\"written_to_disk\":"); cdx_json_raw(output, result.written_to_disk ? "true" : "false");
    cdx_json_raw(output, ",\"cleanup_complete\":"); cdx_json_raw(output, result.cleanup_complete ? "true" : "false");
    cdx_json_raw(output, ",\"bytes\":"); cdx_json_uint(output, result.bytes);
    name = cdx_encoding_name(result.encoding);
    cdx_json_raw(output, ",\"encoding\":"); cdx_json_quote(output, name, strlen(name));
    cdx_json_raw(output, ",\"disk_sha256\":"); cdx_json_quote(output, result.disk_sha256, strlen(result.disk_sha256));
    cdx_json_raw(output, "}");
}

static const char *parse_create_file_arguments(const cdx_json *json, int arguments,
                                              const char **path, const char **content, cdx_encoding *encoding) {
    int valid = 1;
    const char *name;
    *path = string_arg(json, arguments, "path", NULL, &valid);
    if (!valid) return "Parameter 'path' is required and must be an absolute path string";
    *content = string_arg(json, arguments, "content", NULL, &valid);
    if (!valid) {
        if (cdx_json_get(json, arguments, "content") < 0 && cdx_json_get(json, arguments, "text") >= 0)
            return "Missing required string parameter 'content'; rename 'text' to 'content'";
        return "Parameter 'content' is required and must be a string; use an empty string for an empty file";
    }
    name = string_arg(json, arguments, "encoding", "utf-8", &valid);
    if (!valid) return "Parameter 'encoding' must be a string; omit it to use 'utf-8'";
    *encoding = encoding_arg(name, &valid);
    if (!valid)
        return "Unsupported 'encoding'; use 'utf-8', 'utf-8-bom', 'utf-16-le', 'utf-16-be', 'cp936' or 'gbk'";
    if (*encoding == CDX_ENCODING_AUTO)
        return "Parameter 'encoding' cannot be 'auto' when creating a file; omit it to use 'utf-8' or select an explicit encoding";
    return NULL;
}

static void create_directory(const cdx_json *json, int arguments,
                             cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    const char *path = string_arg(json, arguments, "path", NULL, &valid);
    cdx_fs_create_request request;
    cdx_fs_create_result result;
    cdx_path_char *native_path;
    const char *status;
    memset(&request, 0, sizeof(request));
    request.parents = boolean_arg(json, arguments, "parents", 0, &valid);
    request.exist_ok = boolean_arg(json, arguments, "exist_ok", 0, &valid);
    request.timeout_ms = (unsigned)integer_arg(json, arguments, "timeout_ms", 5000, 60000, &valid);
    request.cancellation = cancellation;
    if (!valid || !request.timeout_ms || !(native_path = native_text(path))) {
        error_result(output, "validation_error", "Use an absolute path string, boolean parents/exist_ok and timeout_ms 1..60000"); return;
    }
    request.path = native_path;
    (void)cdx_fs_create_directory(&request, &result);
    free(native_path);
    status = cdx_fs_status_name(result.status);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    if (result.path) { cdx_json_raw(output, ",\"path\":"); cdx_json_quote(output, result.path, strlen(result.path)); }
    cdx_json_raw(output, ",\"created\":"); cdx_json_raw(output, result.created ? "true" : "false");
    cdx_json_raw(output, ",\"directories_created\":"); cdx_json_uint(output, result.directories_created);
    if (result.status == CDX_FS_OK) cdx_json_raw(output, ",\"type\":\"directory\"");
    else {
        cdx_json_raw(output, ",\"message\":\"Directory creation did not complete; inspect created/count before retrying. Created parents are retained\""
#ifdef _WIN32
            ",\"win32_error\":");
#else
            ",\"posix_error\":");
#endif
        cdx_json_uint(output, result.native_error);
    }
    cdx_json_raw(output, "}");
    cdx_fs_create_result_free(&result);
}

static void query_filesystem(const cdx_json *json, int arguments, int list,
                             cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    const char *path = string_arg(json, arguments, "path", NULL, &valid);
    cdx_fs_request request;
    cdx_fs_result result;
    cdx_path_char *native_path;
    const char *status, *kind;
    size_t i;
    memset(&request, 0, sizeof(request));
    request.list_directory = list;
    request.include_hidden = list ? boolean_arg(json, arguments, "include_hidden", 0, &valid) : 0;
    request.max_entries = list ? (size_t)integer_arg(json, arguments, "max_entries", 200, CDX_FS_MAX_ENTRIES, &valid) : 200;
    request.cancellation = cancellation;
    if (!valid || !request.max_entries || !(native_path = native_text(path))) {
        error_result(output, "validation_error", "Use an absolute path string; list_directory accepts boolean include_hidden and max_entries 1..1000"); return;
    }
    request.path = native_path;
    (void)cdx_fs_query(&request, &result);
    free(native_path);
    status = cdx_fs_status_name(result.status);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    if (result.path) { cdx_json_raw(output, ",\"path\":"); cdx_json_quote(output, result.path, strlen(result.path)); }
    if (result.status == CDX_FS_OK) {
        kind = cdx_fs_kind_name(result.kind);
        cdx_json_raw(output, ",\"type\":"); cdx_json_quote(output, kind, strlen(kind));
        if (list) {
            cdx_json_raw(output, ",\"entries\":[");
            for (i = 0; i < result.entry_count; ++i) {
                const cdx_fs_entry *entry = &result.entries[i];
                if (i) cdx_json_raw(output, ",");
                cdx_json_raw(output, "{\"name\":"); cdx_json_quote(output, entry->name, strlen(entry->name));
                kind = cdx_fs_kind_name(entry->kind);
                cdx_json_raw(output, ",\"type\":"); cdx_json_quote(output, kind, strlen(kind));
                cdx_json_raw(output, ",\"size_bytes\":");
                if (entry->size_known) cdx_json_uint(output, entry->size_bytes); else cdx_json_raw(output, "null");
                cdx_json_raw(output, ",\"hidden\":"); cdx_json_raw(output, entry->hidden ? "true" : "false");
                cdx_json_raw(output, ",\"system\":"); cdx_json_raw(output, entry->system ? "true}" : "false}");
            }
            cdx_json_raw(output, "],\"returned\":"); cdx_json_uint(output, result.entry_count);
            cdx_json_raw(output, ",\"truncated\":"); cdx_json_raw(output, result.truncated ? "true" : "false");
            cdx_json_raw(output, ",\"include_hidden\":"); cdx_json_raw(output, request.include_hidden ? "true" : "false");
        }
    } else {
        cdx_json_raw(output, ",\"message\":\"Filesystem query did not complete; no files were changed\""
#ifdef _WIN32
            ",\"win32_error\":");
#else
            ",\"posix_error\":");
#endif
        cdx_json_uint(output, result.native_error);
    }
    cdx_json_raw(output, "}");
    cdx_fs_result_free(&result);
}

static void query_file_stat(const cdx_json *json, int arguments, cdx_cancel_handle cancellation,
                            cdx_json_output *output) {
    int valid = 1;
    const char *path = string_arg(json, arguments, "path", NULL, &valid);
    cdx_stat_request request;
    cdx_stat_result result;
    cdx_path_char *native_path;
    const char *status;
    memset(&request, 0, sizeof(request));
    request.timeout_ms = (unsigned)integer_arg(json, arguments, "timeout_ms", 5000, CDX_STAT_MAX_TIMEOUT_MS, &valid);
    request.cancellation = cancellation;
    if (!valid || !request.timeout_ms || !(native_path = native_text(path))) {
        error_result(output, "validation_error", "Use an absolute path string and timeout_ms 1..60000");
        return;
    }
    request.path = native_path;
    (void)cdx_stat_query(&request, &result);
    free(native_path);
    status = cdx_fs_status_name(result.status);
    cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, status, strlen(status));
    if (result.path) { cdx_json_raw(output, ",\"path\":"); cdx_json_quote(output, result.path, strlen(result.path)); }
    if (result.status == CDX_FS_OK) {
        cdx_json_raw(output, ",\"type\":"); cdx_json_quote(output, cdx_fs_kind_name(result.kind), strlen(cdx_fs_kind_name(result.kind)));
        cdx_json_raw(output, ",\"size_bytes\":");
        if (result.size_known) cdx_json_uint(output, result.size_bytes); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"size_known\":"); cdx_json_raw(output, result.size_known ? "true" : "false");
        cdx_json_raw(output, ",\"mode_bits\":");
        if (result.mode_known) cdx_json_uint(output, result.mode_bits); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"mode_known\":"); cdx_json_raw(output, result.mode_known ? "true" : "false");
        cdx_json_raw(output, ",\"hidden\":"); cdx_json_raw(output, result.hidden ? "true" : "false");
        cdx_json_raw(output, ",\"hidden_known\":"); cdx_json_raw(output, result.hidden_known ? "true" : "false");
        cdx_json_raw(output, ",\"system\":"); cdx_json_raw(output, result.system ? "true" : "false");
        cdx_json_raw(output, ",\"system_known\":"); cdx_json_raw(output, result.system_known ? "true" : "false");
        cdx_json_raw(output, ",\"creation_time_ns\":");
        if (result.creation_time_known) json_int64(output, (long long)result.creation_time_ns); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"access_time_ns\":");
        if (result.access_time_known) json_int64(output, (long long)result.access_time_ns); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"modification_time_ns\":");
        if (result.modification_time_known) json_int64(output, (long long)result.modification_time_ns); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"time_precision_ns\":");
        if (result.time_precision_known) cdx_json_uint(output, result.time_precision_ns); else cdx_json_raw(output, "null");
    } else {
        cdx_json_raw(output, ",\"message\":\"Metadata query did not complete; no files were changed\"");
#ifdef _WIN32
        cdx_json_raw(output, ",\"win32_error\":");
#else
        cdx_json_raw(output, ",\"posix_error\":");
#endif
        cdx_json_uint(output, result.native_error);
    }
    cdx_json_raw(output, "}");
    cdx_stat_result_free(&result);
}

void cdx_call(const char *operation, const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output) {
    cdx_call_with_catalog(operation, request, arguments, cancellation, output, NULL);
}

void cdx_call_with_catalog(const char *operation, const cdx_json *request, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output, const cdx_tool_catalog *catalog) {
    cdx_call_with_session(operation, request, arguments, cancellation, output, catalog, NULL);
}

void cdx_call_with_session(const char *operation, const cdx_json *request, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output, const cdx_tool_catalog *catalog, struct cdx_ssh_session *ssh) {
    int valid = 1;
    unsigned long long id;
    workspace_slot *slot;
    ++call_count;
    if (arguments >= 0 && request->nodes[arguments].type != CDX_JSON_OBJECT) { error_result(output, "validation_error", "arguments must be an object"); return; }
    if (!strcmp(operation, "tool_info")) {
        cdx_json_raw(output, "{\"status\":\"ok\",\"name\":\"Cordonix\",\"version\":\"" CDX_VERSION "\",\"platform\":\""
#ifdef _WIN32
            "windows"
#else
            "linux"
#endif
            "\",\"runtime\":\"C11\",\"calls\":");
        cdx_json_uint(output, call_count); cdx_json_raw(output, ",\"document_loads\":"); cdx_json_uint(output, disk_reads);
        cdx_json_raw(output, ",\"document_commits\":"); cdx_json_uint(output, disk_writes);
        cdx_json_raw(output, ",\"commit_checks\":"); cdx_json_uint(output, commit_checks);
        cdx_json_raw(output, ",\"build_revision\":\"" CDX_BUILD_REVISION "\",\"build_dirty\":");
        cdx_json_raw(output, CDX_BUILD_DIRTY < 0 ? "null" : CDX_BUILD_DIRTY ? "true" : "false");
#ifdef _WIN32
        const char *crypto = cdx_native_ssh_crypto();
        cdx_json_raw(output, ",\"native_ssh_crypto\":");
        cdx_json_quote(output, crypto, strlen(crypto));
#endif
        if (catalog && catalog->profile) {
            size_t i;
            cdx_json_raw(output, ",\"tool_profile\":");
            cdx_json_quote(output, catalog->profile, strlen(catalog->profile));
            cdx_json_raw(output, ",\"advertised_tools\":[");
            for (i = 0; i < catalog->count; ++i) {
                if (i) cdx_json_raw(output, ",");
                cdx_json_quote(output, catalog->names[i], strlen(catalog->names[i]));
            }
            cdx_json_raw(output, "]");
        }
        cdx_json_raw(output, ",\"update_command\":\"--checkupgrade\",\"counter_scope\":\"logical operations, not physical disk IO\",\"max_documents\":16,\"max_document_bytes\":8388608}"); return;
    }
    if (arguments < 0) { error_result(output, "validation_error", "arguments must be an object"); return; }
    if (!strcmp(operation, "current_time")) { current_time(request, arguments, output); return; }
    if (!strcmp(operation, "execute_program")) { (void)cdx_execute_program_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "ssh")) { cdx_ssh_session_call(ssh, request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "sftp")) { cdx_sftp_session_call(ssh, request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "http")) { cdx_http_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "serial")) { cdx_serial_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "network")) { cdx_network_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "screenshot")) { cdx_screenshot_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "vnc_screenshot")) { cdx_vnc_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "data_query")) { cdx_data_query_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "batch_read")) { cdx_batch_read_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "read_metadata")) { cdx_read_metadata_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "find_files")) { cdx_discovery_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "find_program")) { cdx_program_discovery_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "hash_file") || !strcmp(operation, "copy_file") || !strcmp(operation, "move_file")) {
        cdx_file_ops_call(operation, request, arguments, cancellation, output); return;
    }
    if (!strcmp(operation, "query_processes")) { cdx_query_processes_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "phone")) { cdx_phone_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "project_facts")) { cdx_project_facts_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "failure_loop")) { cdx_failure_loop_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "diagnostic_view")) { cdx_diagnostic_view_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "git_snapshot")) { cdx_git_snapshot_call(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "search_text") || !strcmp(operation, "git_status")) {
        cdx_adapter_call(operation, request, arguments, cancellation, output); return;
    }
    if (!strcmp(operation, "create_file")) { create_file(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "create_directory")) { create_directory(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "workspace_open")) { open_document(request, arguments, output); return; }
    if (!strcmp(operation, "read_file")) { read_file(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "read_files")) { read_files(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "verify_encoding")) { verify_encoding(request, arguments, cancellation, output); return; }
    if (!strcmp(operation, "list_directory")) { query_filesystem(request, arguments, 1, cancellation, output); return; }
    if (!strcmp(operation, "resolve_path")) { query_filesystem(request, arguments, 0, cancellation, output); return; }
    if (!strcmp(operation, "stat")) { query_file_stat(request, arguments, cancellation, output); return; }
    id = integer_arg(request, arguments, "document_id", 0, 9007199254740991ull, &valid);
    slot = valid ? find_document(id) : NULL;
    if (!slot) { error_result(output, "not_found", "No live document with this id; open it in this MCP session"); return; }
    if (!strcmp(operation, "workspace_read")) read_document(slot, request, arguments, cancellation, output);
    else if (!strcmp(operation, "workspace_edit")) edit_document(slot, request, arguments, cancellation, output);
    else if (!strcmp(operation, "workspace_commit")) commit_document(slot, output);
    else if (!strcmp(operation, "workspace_convert_encoding")) convert_document(slot, request, arguments, output);
    else if (!strcmp(operation, "workspace_status")) document_result(output, id, &slot->document);
    else if (!strcmp(operation, "workspace_search")) search_document(slot, request, arguments, output);
    else if (!strcmp(operation, "workspace_close")) {
        int discard = boolean_arg(request, arguments, "discard", 0, &valid);
        if (!valid || (slot->document.dirty_in_memory && !discard)) { error_result(output, "dirty_in_memory", "Commit first, or explicitly set discard=true"); return; }
        cdx_document_free(&slot->document); memset(slot, 0, sizeof(*slot)); cdx_json_raw(output, "{\"status\":\"ok\",\"closed\":true}");
    } else error_result(output, "validation_error", "Unknown operation");
}
void cdx_workspace_clear(void) {
    int i;
    for (i = 0; i < CDX_WORKSPACE_SLOTS; ++i) if (documents[i].active) {
        if (documents[i].document.dirty_in_memory) (void)fprintf(stderr, "Cordonix: discarded uncommitted document %llu on session end\n", documents[i].id);
        cdx_document_free(&documents[i].document); memset(&documents[i], 0, sizeof(documents[i]));
    }
}
