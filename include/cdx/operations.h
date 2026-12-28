#ifndef CDX_OPERATIONS_H
#define CDX_OPERATIONS_H
#include "cdx/json.h"
#include "cdx/platform.h"
#include "cdx/tool_profiles.h"
typedef struct cdx_execution_outcome {
    const char *status;
    unsigned long long exit_code;
    int exit_code_known;
    const char *process_status;
    const char *failure_kind;
    int stdout_invalid, stderr_invalid;
} cdx_execution_outcome;

cdx_execution_outcome cdx_execute_program_call(const cdx_json *json, int arguments,
                                                cdx_cancel_handle cancellation, cdx_json_output *output);
void cdx_call(const char *operation, const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
struct cdx_ssh_session;
void cdx_call_with_session(const char *operation, const cdx_json *request, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output, const cdx_tool_catalog *catalog, struct cdx_ssh_session *ssh);
void cdx_call_with_catalog(const char *operation, const cdx_json *request, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output, const cdx_tool_catalog *catalog);
void cdx_mcp_initialize_result(cdx_json_output *output, cdx_tool_profile profile);
void cdx_adapter_call(const char *operation, const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
void cdx_git_snapshot_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_git_snapshot_tool_schema(void);
void cdx_process_query_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
void cdx_ssh_session_call(struct cdx_ssh_session *session, const cdx_json *, int, cdx_cancel_handle, cdx_json_output *);
void cdx_sftp_session_call(struct cdx_ssh_session *session, const cdx_json *, int, cdx_cancel_handle, cdx_json_output *);
void cdx_ssh_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
void cdx_sftp_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
void cdx_emit_sftp_tool_schema(cdx_json_output *output);
void cdx_http_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_http_tool_schema(void);
void cdx_serial_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_serial_tool_schema(void);
void cdx_network_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_network_tool_schema(void);
void cdx_screenshot_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_screenshot_tool_schema(void);
void cdx_vnc_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_vnc_tool_schema(void);
int cdx_vnc_status_is_error(const char *status);
void cdx_data_query_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_data_query_tool_schema(void);
void cdx_batch_read_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_batch_read_tool_schema(void);
void cdx_read_metadata_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_read_metadata_tool_schema(void);
void cdx_file_ops_call(const char *operation, const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_file_ops_tool_schema(void);
void cdx_discovery_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_discovery_tool_schema(void);
void cdx_program_discovery_call(const cdx_json *request, int arguments, cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_program_discovery_tool_schema(void);
void cdx_workspace_clear(void);
void cdx_tool_list(cdx_json_output *output);
void cdx_tool_list_profile(cdx_json_output *output, cdx_tool_profile profile);
#endif
