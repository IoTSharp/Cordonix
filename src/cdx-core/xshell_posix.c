#include "cdx/xshell.h"
#include <stdlib.h>
#include <string.h>

void cdx_xshell_scan(const char *root_path, size_t max_entries,
                     cdx_cancel_handle cancellation, cdx_xshell_scan_result *result) {
    (void)root_path;
    (void)max_entries;
    (void)cancellation;
    if (!result) return;
    memset(result, 0, sizeof(*result));
    result->status = "not_supported";
    result->message = "Xshell compatibility is available on Windows only";
    result->cleanup_complete = 1;
}

void cdx_xshell_scan_result_free(cdx_xshell_scan_result *result) {
    if (!result) return;
    free(result->sessions);
    memset(result, 0, sizeof(*result));
}

int cdx_xshell_load_credentials(const char *session_path, cdx_cancel_handle cancellation,
                               cdx_xshell_credentials *credentials, const char **error_message) {
    (void)session_path;
    (void)cancellation;
    if (credentials) memset(credentials, 0, sizeof(*credentials));
    if (error_message) *error_message = "Xshell compatibility is available on Windows only";
    return 0;
}

void cdx_xshell_credentials_free(cdx_xshell_credentials *credentials) {
    if (!credentials) return;
    free(credentials->password);
    memset(credentials, 0, sizeof(*credentials));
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