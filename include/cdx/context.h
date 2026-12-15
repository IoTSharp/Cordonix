#ifndef CDX_CONTEXT_H
#define CDX_CONTEXT_H

#include "cdx/json.h"
#include "cdx/platform.h"

/* Deterministic host-side context helpers exposed through three small tools. */
void cdx_project_facts_call(const cdx_json *request, int arguments,
                            cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_project_facts_tool_schema(void);
void cdx_failure_loop_call(const cdx_json *request, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_failure_loop_tool_schema(void);
typedef struct cdx_capture_stream {
    unsigned char *file_bytes;
    size_t offset;
    size_t length;
    char sha256[65];
    char *decoded;
    size_t decoded_length;
} cdx_capture_stream;

/* The caller owns file_bytes and decoded. Offsets refer to the original capture. */
const char *cdx_read_capture_stream(const char *path, int use_stderr, int cp936, size_t start, cdx_cancel_handle cancellation,
                                    cdx_capture_stream *stream);
void cdx_diagnostic_view_call(const cdx_json *request, int arguments,
                              cdx_cancel_handle cancellation, cdx_json_output *output);
const char *cdx_diagnostic_view_tool_schema(void);

#endif
