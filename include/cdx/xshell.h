#ifndef CDX_XSHELL_H
#define CDX_XSHELL_H

#include "cdx/platform.h"
#include "cdx/json.h"
#include <stddef.h>
#include <stdint.h>

#define CDX_XSHELL_MAX_SESSIONS 10000u
#define CDX_XSHELL_MAX_PATH 4096u

typedef struct cdx_xshell_session {
    char session_path[CDX_XSHELL_MAX_PATH + 1u];
    char session_name[256];
    char version[32];
    char protocol[32];
    char host[256];
    unsigned int port;
    char user[256];
    char auth_method[64];
    char password_status[32];
    char private_key_path[CDX_XSHELL_MAX_PATH + 1u];
} cdx_xshell_session;

typedef struct cdx_xshell_scan_result {
    const char *status;
    const char *message;
    cdx_xshell_session *sessions;
    size_t count;
    int truncated;
    int cleanup_complete;
} cdx_xshell_scan_result;

typedef struct cdx_xshell_credentials {
    cdx_xshell_session session;
    char *password;
    int password_available;
    int password_master_required;
} cdx_xshell_credentials;

typedef struct cdx_xshell_open_result {
    const char *status;
    const char *message;
    uint32_t process_id;
    uint32_t exit_code;
    int exit_code_known;
    int process_alive;
    int cleanup_complete;
} cdx_xshell_open_result;

void cdx_xshell_scan(const char *root_path, size_t max_entries,
                     cdx_cancel_handle cancellation, cdx_xshell_scan_result *result);
void cdx_xshell_scan_result_free(cdx_xshell_scan_result *result);
int cdx_xshell_load_credentials(const char *session_path, cdx_cancel_handle cancellation,
                               cdx_xshell_credentials *credentials, const char **error_message);
void cdx_xshell_credentials_free(cdx_xshell_credentials *credentials);
void cdx_xshell_open(const char *session_path, uint32_t wait_ms,
                     cdx_cancel_handle cancellation, cdx_xshell_open_result *result);
void cdx_xshell_call(const cdx_json *request, int arguments,
                     cdx_cancel_handle cancellation, cdx_json_output *output);

#endif
