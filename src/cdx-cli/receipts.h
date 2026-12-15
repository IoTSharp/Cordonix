#ifndef CDX_CLI_RECEIPTS_H
#define CDX_CLI_RECEIPTS_H

#include "cdx/filesystem.h"
#include "../cdx-core/file_ops_internal.h"
#include "../cdx-workspace/document_internal.h"

typedef struct receipt_counts {
    unsigned passed, checks, calls, failed_checks, escaped_nuls;
    unsigned long long retries;
    int cleaned;
} receipt_counts;

/* The execution fixture captures binary stderr as JSON \u0000. Preserve the
   spelling as text in the parser's copy. A literal \\u0000 stays untouched. */
static const char *receipt_parse(cdx_json *json, const char *bytes, size_t length, unsigned *escaped,
                                 cdx_cancel_handle cancel, uint64_t deadline) {
    cdx_json_output copy = {0};
    size_t i, start = 0;
    const char *error = NULL;
    if (length > INPUT_LIMIT) return "output_limit";
    for (i = 0; i + 1u < length; ++i) {
        if ((i & 4095u) == 0u && (error = cdx_file_checkpoint(cancel, deadline)) != NULL) goto done;
        if (bytes[i] != '\\') continue;
        if (length - i >= 6u && !memcmp(bytes + i, "\\u0000", 6u)) {
            cdx_json_rawn(&copy, bytes + start, i - start);
            cdx_json_raw(&copy, "\\");
            start = i;
            ++*escaped;
        }
        ++i;
    }
    if (start) {
        cdx_json_rawn(&copy, bytes + start, length - start);
        if (copy.failed || copy.size > INPUT_LIMIT) { error = "output_limit"; goto done; }
        bytes = copy.data;
        length = copy.size;
    }
    if (!cdx_json_parse(json, bytes, length)) error = "invalid_input";
done:
    cdx_json_output_free(&copy);
    return error;
}

static int receipt_totals(const cdx_json *json, receipt_counts *total) {
    int status = cdx_json_get(json, 0, "status"), cleanup = cdx_json_get(json, 0, "cleanup_complete");
    int checks = cdx_json_get(json, 0, "checks"), calls = cdx_json_get(json, 0, "calls");
    int retries = cdx_json_get(json, 0, "retries"), node;
    int passed = string_node(json, status, "PASS");
    unsigned groups = 0, attempts = 0, failed = 0;
    double retry_count;
    if ((!passed && !string_node(json, status, "FAIL")) ||
        checks < 0 || json->nodes[checks].type != CDX_JSON_ARRAY ||
        calls < 0 || json->nodes[calls].type != CDX_JSON_ARRAY ||
        cleanup < 0 || json->nodes[cleanup].type != CDX_JSON_BOOL ||
        retries < 0 || json->nodes[retries].type != CDX_JSON_NUMBER) return 0;
    retry_count = json->nodes[retries].number;
    if (retry_count < 0 || retry_count > 2147483647 || retry_count != (unsigned)retry_count) return 0;
    for (node = json->nodes[checks].first; node >= 0 && groups < 128u; node = json->nodes[node].next, ++groups) {
        int verdict = cdx_json_get(json, node, "status");
        if (string_node(json, verdict, "FAIL")) ++failed;
        else if (!string_node(json, verdict, "PASS")) return 0;
    }
    if (node >= 0 || (passed && (!groups || failed || !json->nodes[cleanup].boolean))) return 0;
    for (node = json->nodes[calls].first; node >= 0 && attempts < 128u; node = json->nodes[node].next) ++attempts;
    if (node >= 0) return 0;
    total->passed += (unsigned)passed;
    total->checks += groups;
    total->failed_checks += failed;
    total->calls += attempts;
    total->retries += (unsigned)retry_count;
    total->cleaned = total->cleaned && json->nodes[cleanup].boolean;
    return 1;
}

static const char *read_receipt(const cdx_path_char *path, receipt_counts *total,
                                cdx_cancel_handle cancel, uint64_t deadline) {
    cdx_path_char *normalized = NULL;
    cdx_file_version version;
    unsigned char *bytes = NULL;
    size_t length = 0;
    cdx_json json = {0};
    const char *error = cdx_file_checkpoint(cancel, deadline);
    cdx_fs_status status;
    if (error) return error;
    status = cdx_fs_normalize_path(path, cancel, &normalized, NULL);
    free(normalized);
    if (status != CDX_FS_OK) return cdx_fs_status_name(status);
    if (!cdx_read_file(path, &bytes, &length, &version)) return "io_error";
    error = receipt_parse(&json, (const char *)bytes, length, &total->escaped_nuls, cancel, deadline);
    free(bytes);
    if (!error && !receipt_totals(&json, total)) error = "invalid_input";
    cdx_json_free(&json);
    return error ? error : cdx_file_checkpoint(cancel, deadline);
}

static int summarize_receipts(int count, cdx_path_char **paths) {
    receipt_counts total = {0};
    uint64_t deadline = cdx_file_clock_ms() + 10000u;
    int i, ok;
#ifdef _WIN32
    cdx_cancel_handle cancel = NULL;
#else
    cdx_cancel_handle cancel = &request_cancel;
#endif
    if (count < 1 || count > 16) {
        (void)puts("{\"status\":\"validation_error\",\"message\":\"Supply 1..16 absolute receipt paths\"}");
        (void)fputs("汇总验收回执 · 需要 1 到 16 个绝对路径\n", stderr);
        return 2;
    }
    total.cleaned = 1;
    for (i = 0; i < count; ++i) {
        const char *error = read_receipt(paths[i], &total, cancel, deadline);
        if (error) {
            (void)printf("{\"status\":\"%s\",\"index\":%d}\n", error, i);
            (void)fprintf(stderr, "汇总验收回执 · 第 %d 份 · %s\n", i + 1, error);
            return 2;
        }
    }
    ok = total.passed == (unsigned)count;
    (void)printf("{\"status\":\"%s\",\"count\":%d,\"passed\":%u,\"failed\":%u,\"checks\":%u,"
                 "\"failed_checks\":%u,\"calls\":%u,\"retries\":%llu,\"cleanup_complete\":%s,"
                 "\"escaped_nul_count\":%u,\"first_attempt_success\":\"UNKNOWN\"}\n",
                 ok ? "PASS" : "FAIL", count, total.passed, (unsigned)count - total.passed,
                 total.checks, total.failed_checks, total.calls, total.retries,
                 total.cleaned ? "true" : "false", total.escaped_nuls);
    (void)fprintf(stderr, "汇总验收回执 · 通过 %u/%d 份 · %u 组检查 · %u 次调用 · %llu 次重试\n",
                  total.passed, count, total.checks, total.calls, total.retries);
    return ok ? 0 : 1;
}

#endif
