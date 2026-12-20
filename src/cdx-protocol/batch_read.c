#include "cdx/operations.h"
#include "../cdx-core/file_ops_internal.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define MAX_READS 16u
#define MAX_RESPONSE (1024u * 1024u)

typedef struct read_spec {
    const char *operation;
    unsigned default_ms;
    const char *program;
} read_spec;

static const read_spec readers[] = {
    {"current_time", 0, NULL}, {"read_file", 0, NULL}, {"stat", 5000, NULL},
    {"list_directory", 0, NULL}, {"resolve_path", 0, NULL}, {"hash_file", 10000, NULL},
    {"read_metadata", 10000, NULL}, {"verify_encoding", 10000, NULL}, {"data_query", 10000, NULL},
    {"find_program", 5000, NULL}, {"git_status", 30000, "git"},
    {"search_text", 30000, "rg"}, {"find_files", 10000, "rg"}
};

typedef struct read_item {
    const read_spec *spec;
    const char *name;
    int arguments;
    unsigned timeout;
} read_item;

static int only_fields(const cdx_json *json, int object, const char *a, const char *b, const char *c) {
    int n;
    if (object < 0 || json->nodes[object].type != CDX_JSON_OBJECT) return 0;
    for (n = json->nodes[object].first; n >= 0; n = json->nodes[n].next) {
        const char *key = json->nodes[n].key;
        if (strcmp(key, a) && strcmp(key, b) && strcmp(key, c)) return 0;
    }
    return 1;
}

static int positive(const cdx_json *json, int obj, const char *key, unsigned max, unsigned *value) {
    int n = cdx_json_get(json, obj, key);
    double v;
    if (n < 0) return 1;
    v = json->nodes[n].number;
    if (json->nodes[n].type != CDX_JSON_NUMBER || !(v >= 1 && v <= max) || floor(v) != v) return 0;
    *value = (unsigned)v;
    return 1;
}

static int adapter_program(const char *program, const char *name) {
    const char *base = strrchr(program, '/');
#ifdef _WIN32
    const char *back = strrchr(program, '\\');
    size_t len = strlen(name);
    if (back && (!base || back > base)) base = back;
    return base && !_strnicmp(base + 1, name, len) && !_stricmp(base + 1 + len, ".exe");
#else
    return base && !strcmp(base + 1, name);
#endif
}

static int plan_read(const cdx_json *json, int node, read_item *item) {
    int op = cdx_json_get(json, node, "operation"), label = cdx_json_get(json, node, "name");
    size_t i;
    item->arguments = cdx_json_get(json, node, "arguments");
    if (!only_fields(json, node, "operation", "arguments", "name") ||
        op < 0 || json->nodes[op].type != CDX_JSON_STRING ||
        item->arguments < 0 || json->nodes[item->arguments].type != CDX_JSON_OBJECT) return 0;
    if (label >= 0) {
        if (json->nodes[label].type != CDX_JSON_STRING || strlen(json->nodes[label].string) > 64u) return 0;
        item->name = json->nodes[label].string;
    }
    for (i = 0; i < sizeof(readers) / sizeof(readers[0]); ++i) {
        if (!strcmp(json->nodes[op].string, readers[i].operation)) {
            item->spec = &readers[i];
            break;
        }
    }
    if (!item->spec) return 0;
    if (item->spec->program) {
        int program = cdx_json_get(json, item->arguments, "program");
        if (program < 0 || json->nodes[program].type != CDX_JSON_STRING ||
            !adapter_program(json->nodes[program].string, item->spec->program)) return 0;
    }
    item->timeout = item->spec->default_ms;
    if (!item->timeout) return cdx_json_get(json, item->arguments, "timeout_ms") < 0;
    return positive(json, item->arguments, "timeout_ms", 60000, &item->timeout);
}

/* The borrowed strings and child lists stay valid for the synchronous call.
   Use a private node array so the caller's original request stays immutable. */
static void run_read(cdx_json *view, const read_item *item, uint64_t remaining,
                     cdx_cancel_handle cancel, cdx_json_output *result) {
    if (item->timeout) {
        int n = cdx_json_get(view, item->arguments, "timeout_ms");
        if (n < 0) {
            n = (int)view->count++;
            view->nodes[n].key = "timeout_ms";
            view->nodes[n].type = CDX_JSON_NUMBER;
            view->nodes[n].first = -1;
            view->nodes[n].next = view->nodes[item->arguments].first;
            view->nodes[item->arguments].first = n;
        }
        view->nodes[n].number = (double)(remaining < item->timeout ? remaining : item->timeout);
    }
    cdx_call(item->spec->operation, view, item->arguments, cancel, result);
}

static void emit_item(cdx_json_output *out, const read_item *item, size_t index, const char *status,
                      const cdx_json_output *result) {
    if (index) cdx_json_raw(out, ",");
    cdx_json_raw(out, "{\"index\":"); cdx_json_uint(out, index);
    cdx_json_raw(out, ",\"operation\":"); cdx_json_quote(out, item->spec->operation, strlen(item->spec->operation));
    if (item->name) {
        cdx_json_raw(out, ",\"name\":"); cdx_json_quote(out, item->name, strlen(item->name));
    }
    cdx_json_raw(out, ",\"status\":"); cdx_json_quote(out, status, strlen(status));
    cdx_json_raw(out, ",\"result\":");
    if (result) cdx_json_rawn(out, result->data, result->size);
    else cdx_json_raw(out, "null");
    cdx_json_raw(out, "}");
}

void cdx_batch_read_call(const cdx_json *json, int args, cdx_cancel_handle cancel, cdx_json_output *out) {
    read_item plan[MAX_READS] = {{0}};
    unsigned timeout = 10000u, budget = 262144u;
    size_t count = 0, completed = 0, failed = 0, i, reserve = 256, nodes = 0;
    int array = cdx_json_get(json, args, "operations"), child;
    uint64_t deadline = cdx_file_clock_ms();
    cdx_json view = *json;
    const char *stop = NULL, *overall;
    if (!only_fields(json, args, "operations", "timeout_ms", "max_output_bytes") ||
        array < 0 || json->nodes[array].type != CDX_JSON_ARRAY || json->nodes[array].first < 0 ||
        !positive(json, args, "timeout_ms", 60000, &timeout) ||
        !positive(json, args, "max_output_bytes", MAX_RESPONSE, &budget) || budget < 1024u) {
        cdx_json_raw(out, "{\"status\":\"validation_error\",\"message\":\"Expected 1..16 operations, timeout_ms 1..60000 and max_output_bytes 1024..1048576\"}");
        return;
    }
    deadline += timeout;
    for (child = json->nodes[array].first; child >= 0; child = json->nodes[child].next) {
        if (count >= MAX_READS || !plan_read(json, child, &plan[count])) {
            cdx_json_raw(out, "{\"status\":\"validation_error\",\"failed_index\":");
            cdx_json_uint(out, count);
            cdx_json_raw(out, ",\"message\":\"Expected a supported read operation and arguments object. Use trusted git/rg adapter paths. No items started.\"}");
            return;
        }
        /* Space for index, operation, status, a null fallback and escaped label. */
        reserve += 128u + (plan[count].name ? 6u * strlen(plan[count].name) : 0u);
        ++count;
    }
    if (reserve > budget) {
        cdx_json_raw(out, "{\"status\":\"validation_error\",\"message\":\"Increase max_output_bytes to hold item labels and not_run results\"}");
        return;
    }
    view.capacity = json->count + count;
    view.nodes = (cdx_json_node *)calloc(view.capacity, sizeof(*view.nodes));
    if (!view.nodes) { cdx_json_raw(out, "{\"status\":\"io_error\"}"); return; }
    memcpy(view.nodes, json->nodes, json->count * sizeof(*view.nodes));
    cdx_json_raw(out, "{\"results\":[");
    for (i = 0; i < count; ++i) {
        cdx_json_output value = {0};
        cdx_json parsed = {0};
        uint64_t now;
        int n;
        const char *status;
        if (!stop) stop = cdx_file_checkpoint(cancel, deadline);
        now = cdx_file_clock_ms();
        if (!stop && now >= deadline) stop = "timed_out";
        if (stop) { emit_item(out, &plan[i], i, "not_run", NULL); continue; }
        run_read(&view, &plan[i], deadline - now, cancel, &value);
        ++completed;
        if (value.failed || !value.size) status = stop = "io_error";
        else if (value.size > budget - reserve ||
                 !cdx_json_parse(&parsed, value.data, value.size) || parsed.count > 65000u - nodes)
            status = stop = "output_limit";
        else {
            n = cdx_json_get(&parsed, 0, "status");
            if (n < 0 || parsed.nodes[n].type != CDX_JSON_STRING) status = stop = "io_error";
            else {
                status = parsed.nodes[n].string;
                nodes += parsed.count;
                reserve += value.size;
            }
        }
        emit_item(out, &plan[i], i, status, stop ? NULL : &value);
        if (strcmp(status, "ok") && strcmp(status, "completed") && strcmp(status, "no_match")) ++failed;
        if (!strcmp(status, "cancelled")) stop = "cancelled";
        if (!strcmp(status, "timed_out")) stop = "timed_out";
        if (!stop) stop = cdx_file_checkpoint(cancel, deadline);
        cdx_json_free(&parsed);
        cdx_json_output_free(&value);
    }
    free(view.nodes);
    overall = stop ? stop : failed ? "partial" : "ok";
    cdx_json_raw(out, "],\"status\":"); cdx_json_quote(out, overall, strlen(overall));
    cdx_json_raw(out, ",\"count\":"); cdx_json_uint(out, count);
    cdx_json_raw(out, ",\"completed\":"); cdx_json_uint(out, completed);
    cdx_json_raw(out, ",\"failed\":"); cdx_json_uint(out, failed);
    cdx_json_raw(out, ",\"not_run\":"); cdx_json_uint(out, count - completed);
    cdx_json_raw(out, "}");
}

const char *cdx_batch_read_tool_schema(void) {
    return "{\"name\":\"batch_read\",\"title\":\"组合只读查询\","
        "\"description\":\"Combine 1..16 different local reads in order. Each item has operation, arguments and optional name. Use read_files for text-only slices. "
        "Use trusted absolute git/rg programs for fixed adapters. No execute_program, writes or nested batches. "
        "Shared deadline and result budget. Inspect status, per-item result, truncation, scan_complete and not_run. Independent reads, no snapshot.\","
        "\"inputSchema\":{\"type\":\"object\",\"required\":[\"operations\"],\"additionalProperties\":false,\"properties\":{"
        "\"operations\":{\"type\":\"array\",\"description\":\"Ordered independent reads. All operation names are checked before dispatch.\","
        "\"minItems\":1,\"maxItems\":16,\"items\":{\"type\":\"object\",\"additionalProperties\":false,"
        "\"required\":[\"operation\",\"arguments\"],\"properties\":{"
        "\"operation\":{\"type\":\"string\",\"description\":\"Read-only tool name.\",\"enum\":["
        "\"current_time\",\"read_file\",\"stat\",\"list_directory\",\"resolve_path\",\"hash_file\",\"read_metadata\","
        "\"verify_encoding\",\"data_query\",\"find_program\",\"git_status\",\"search_text\",\"find_files\"]},"
        "\"arguments\":{\"type\":\"object\",\"description\":\"Use the selected tool's arguments. Item timeouts are capped at the remaining deadline.\"},"
        "\"name\":{\"type\":\"string\",\"maxLength\":64,\"description\":\"Optional label up to 64 UTF-8 bytes.\"}}}},"
        "\"timeout_ms\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":60000,\"default\":10000,\"description\":\"Shared milliseconds. Blocking file I/O can overrun.\"},"
        "\"max_output_bytes\":{\"type\":\"integer\",\"minimum\":1024,\"maximum\":1048576,\"default\":262144,"
        "\"description\":\"Cap on the unwrapped JSON result. Reserve space for each label and not_run item.\"}}},"
        "\"annotations\":{\"readOnlyHint\":true,\"destructiveHint\":false}}";
}
