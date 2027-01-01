#include "cdx/operations.h"
#include "cdx/filesystem.h"
#include "cdx/process.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <time.h>
#endif

int cdx_validate_utf8(const char *text, size_t length);

#define CDX_GIT_SNAPSHOT_MAX_ARGS 16u
#define CDX_GIT_SNAPSHOT_MAX_SHA 128u
#define CDX_GIT_SNAPSHOT_MAX_RECORDS 1000u
#define CDX_GIT_SNAPSHOT_OUTPUT_LIMIT 262144u

typedef struct snapshot_process {
    cdx_exec_result result;
    const char *status;
} snapshot_process;

static uint64_t snapshot_milliseconds(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return UINT64_MAX;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

static const char *snapshot_interrupted(cdx_cancel_handle cancellation, uint64_t deadline) {
#ifdef _WIN32
    if (cancellation && WaitForSingleObject(cancellation, 0) == WAIT_OBJECT_0) return "cancelled";
#else
    if (cancellation && atomic_load(cancellation)) return "cancelled";
#endif
    return snapshot_milliseconds() >= deadline ? "timed_out" : NULL;
}

static cdx_path_char *snapshot_native_text(const char *text) {
#ifdef _WIN32
    int length;
    wchar_t *value;
    if (!text) return NULL;
    length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!length) return NULL;
    value = (wchar_t *)malloc((size_t)length * sizeof(*value));
    if (value && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, value, length)) {
        free(value);
        return NULL;
    }
    return value;
#else
    size_t length;
    char *value;
    if (!text) return NULL;
    length = strlen(text) + 1u;
    value = (char *)malloc(length);
    if (value) memcpy(value, text, length);
    return value;
#endif
}

static int snapshot_string(const cdx_json *json, int object, const char *key,
                           const char **value, int required) {
    int node = cdx_json_get(json, object, key);
    if (node < 0) {
        *value = NULL;
        return !required;
    }
    if (json->nodes[node].type != CDX_JSON_STRING || !json->nodes[node].string) return 0;
    *value = json->nodes[node].string;
    return 1;
}

static size_t snapshot_integer(const cdx_json *json, int object, const char *key,
                               size_t fallback, size_t maximum, int *valid) {
    int node = cdx_json_get(json, object, key);
    double value;
    if (node < 0) return fallback;
    value = json->nodes[node].number;
    if (json->nodes[node].type != CDX_JSON_NUMBER || value < 1.0 ||
        value > (double)maximum || floor(value) != value) {
        *valid = 0;
        return fallback;
    }
    return (size_t)value;
}

static int snapshot_boolean(const cdx_json *json, int object, const char *key,
                            int fallback, int *valid) {
    int node = cdx_json_get(json, object, key);
    if (node < 0) return fallback;
    if (json->nodes[node].type != CDX_JSON_BOOL) {
        *valid = 0;
        return fallback;
    }
    return json->nodes[node].boolean;
}

static int snapshot_safe_text(const char *text, size_t maximum) {
    size_t i, length;
    if (!text) return 0;
    length = strlen(text);
    if (!length || length > maximum) return 0;
    for (i = 0; i < length; ++i) {
        if (text[i] == '\0' || text[i] == '\r' || text[i] == '\n') return 0;
    }
    return 1;
}

static int snapshot_sha_text(const char *text) {
    size_t i, length;
    if (!snapshot_safe_text(text, CDX_GIT_SNAPSHOT_MAX_SHA)) return 0;
    length = strlen(text);
    if (length != 40u && length != 64u) return 0;
    for (i = 0; i < length; ++i) {
        if (!isxdigit((unsigned char)text[i])) return 0;
    }
    return 1;
}

static const char *snapshot_status_name(cdx_status status) {
    return cdx_status_name(status);
}

static const char *snapshot_run(const char *program, const char *cwd,
                                const char *const *arguments, size_t argument_count,
                                uint32_t timeout_ms, cdx_cancel_handle cancellation,
                                snapshot_process *process) {
    cdx_path_char *native_program = NULL;
    cdx_path_char *native_cwd = NULL;
    cdx_path_char *native_args[CDX_GIT_SNAPSHOT_MAX_ARGS] = {0};
    const cdx_path_char *argv[CDX_GIT_SNAPSHOT_MAX_ARGS] = {0};
    cdx_exec_request request;
    size_t i;
    const char *status = NULL;

    if (argument_count > CDX_GIT_SNAPSHOT_MAX_ARGS || !timeout_ms) return "validation_error";
    native_program = snapshot_native_text(program);
    native_cwd = snapshot_native_text(cwd);
    if (!native_program || !native_cwd) {
        status = "validation_error";
        goto cleanup;
    }
    for (i = 0; i < argument_count; ++i) {
        native_args[i] = snapshot_native_text(arguments[i]);
        if (!native_args[i]) {
            status = "validation_error";
            goto cleanup;
        }
        argv[i] = native_args[i];
    }
    memset(&request, 0, sizeof(request));
    request.program = native_program;
    request.cwd = native_cwd;
    request.args = argv;
    request.arg_count = argument_count;
    request.timeout_ms = timeout_ms;
    {
        static const int expected_exit_code = 0;
        request.expected_exit_codes = &expected_exit_code;
        request.expected_exit_count = 1u;
    }
    request.output_limit_bytes = CDX_GIT_SNAPSHOT_OUTPUT_LIMIT;
    request.cancel_event = cancellation;
    cdx_result_init(&process->result);
    (void)cdx_execute(&request, &process->result);
    process->status = snapshot_status_name(process->result.status);
    status = process->status;

cleanup:
    for (i = 0; i < argument_count && i < CDX_GIT_SNAPSHOT_MAX_ARGS; ++i) free(native_args[i]);
    free(native_program);
    free(native_cwd);
    return status;
}

static void snapshot_process_free(snapshot_process *process) {
    if (process) cdx_result_free(&process->result);
}

static int snapshot_object_value(const cdx_json *json, int object, const char *key,
                                 const char **value) {
    return snapshot_string(json, object, key, value, 0);
}

static const char *snapshot_status_value(const cdx_json *json) {
    const char *value = NULL;
    if (snapshot_object_value(json, 0, "status", &value)) return value;
    return "parse_error";
}

static void snapshot_emit_status(cdx_json_output *output, const cdx_json_output *status_output) {
    cdx_json_raw(output, ",\"git_status\":");
    if (status_output && status_output->data && !status_output->failed)
        cdx_json_rawn(output, status_output->data, status_output->size);
    else
        cdx_json_raw(output, "null");
}


static int snapshot_append_worktree(cdx_json_output *output, const char *path,
                                    const char *head, const char *branch,
                                    const char *locked, const char *prunable,
                                    size_t *count, size_t maximum) {
    const char *branch_name = branch;
    if (*count >= maximum) return 0;
    if (*count) cdx_json_raw(output, ",");
    cdx_json_raw(output, "{\"path\":");
    cdx_json_quote(output, path, strlen(path));
    cdx_json_raw(output, ",\"head\":");
    cdx_json_quote(output, head, strlen(head));
    cdx_json_raw(output, ",\"branch\":");
    if (branch_name && !strncmp(branch_name, "refs/heads/", 11u)) branch_name += 11u;
    if (branch_name) cdx_json_quote(output, branch_name, strlen(branch_name));
    else cdx_json_raw(output, "null");
    cdx_json_raw(output, ",\"detached\":");
    cdx_json_raw(output, branch ? "false" : "true");
    if (locked) {
        cdx_json_raw(output, ",\"locked\":");
        cdx_json_quote(output, locked, strlen(locked));
    }
    if (prunable) {
        cdx_json_raw(output, ",\"prunable\":");
        cdx_json_quote(output, prunable, strlen(prunable));
    }
    cdx_json_raw(output, "}");
    ++*count;
    return !output->failed;
}

static const char *snapshot_parse_worktrees(const cdx_exec_result *process,
                                            cdx_json_output *entries, size_t maximum,
                                            int *truncated) {
    size_t offset = 0, count = 0;
    const char *path = NULL, *head = NULL, *branch = NULL, *locked = NULL, *prunable = NULL;
    if (!process->stdout_bytes.data) return "encoding_error";
    while (offset < process->stdout_bytes.size) {
        const char *token = (const char *)process->stdout_bytes.data + offset;
        const char *end = (const char *)memchr(token, 0, process->stdout_bytes.size - offset);
        size_t length;
        const char *space;
        if (!end) return "parse_error";
        length = (size_t)(end - token);
        offset += length + 1u;
        if (length && !cdx_validate_utf8(token, length)) return "encoding_error";
        if (!length) {
            if (path && head) {
                if (!snapshot_append_worktree(entries, path, head, branch, locked, prunable,
                                              &count, maximum)) *truncated = 1;
            }
            path = head = branch = locked = prunable = NULL;
            continue;
        }
        space = (const char *)memchr(token, ' ', length);
        if (!space || space == token) return "parse_error";
        if ((size_t)(space - token) == 8u && !memcmp(token, "worktree", 8u)) path = space + 1u;
        else if ((size_t)(space - token) == 4u && !memcmp(token, "HEAD", 4u)) head = space + 1u;
        else if ((size_t)(space - token) == 6u && !memcmp(token, "branch", 6u)) branch = space + 1u;
        else if ((size_t)(space - token) == 6u && !memcmp(token, "locked", 6u)) locked = space + 1u;
        else if ((size_t)(space - token) == 8u && !memcmp(token, "prunable", 8u)) prunable = space + 1u;
        else return "parse_error";
        if (space[1] == '\0') return "parse_error";
    }
    if (path && head) {
        if (!snapshot_append_worktree(entries, path, head, branch, locked, prunable,
                                      &count, maximum)) *truncated = 1;
    }
    if (count >= maximum) *truncated = 1;
    return NULL;
}

static const char *snapshot_first_line(const cdx_exec_result *process, char *output, size_t capacity) {
    const char *start = (const char *)process->stdout_bytes.data;
    const char *end;
    size_t length;
    if (!start || !process->stdout_bytes.size) return "not_found";
    end = (const char *)memchr(start, '\n', process->stdout_bytes.size);
    length = end ? (size_t)(end - start) : process->stdout_bytes.size;
    if (length && start[length - 1u] == '\r') --length;
    if (!length || length + 1u > capacity || !cdx_validate_utf8(start, length)) return "parse_error";
    memcpy(output, start, length);
    output[length] = '\0';
    return NULL;
}

static const char *snapshot_ref_line_sha(const cdx_exec_result *process, char *output, size_t capacity) {
    char line[CDX_GIT_SNAPSHOT_MAX_SHA + 256u];
    const char *tab;
    const char *status = snapshot_first_line(process, line, sizeof(line));
    size_t length;
    if (status) return status;
    tab = strchr(line, '\t');
    if (!tab) return "parse_error";
    length = (size_t)(tab - line);
    if (length != 40u && length != 64u) return "parse_error";
    if (length + 1u > capacity) return "parse_error";
    {
        size_t i;
        for (i = 0; i < length; ++i)
            if (!isxdigit((unsigned char)line[i])) return "parse_error";
    }
    memcpy(output, line, length);
    output[length] = '\0';
    return NULL;
}

static const char *snapshot_tool_status(const char *status, int truncated) {
    if (!status) return truncated ? "output_limit" : "completed";
    return status;
}

void cdx_git_snapshot_call(const cdx_json *json, int arguments,
                           cdx_cancel_handle cancellation, cdx_json_output *output) {
    int valid = 1;
    const char *program = NULL, *cwd = NULL, *remote = NULL, *ref = NULL;
    const char *expected_sha = NULL, *status_text;
    const char *untracked = NULL;
    size_t timeout_ms, output_limit, max_entries;
    int include_worktrees, remote_requested, local_ref_requested;
    cdx_json_output status_output, worktree_entries;
    cdx_json status_json;
    snapshot_process worktree_process, local_ref_process, remote_process, head_process;
    const char *worktree_status = NULL, *local_ref_status = NULL, *remote_status = NULL, *head_status = NULL;
    char local_sha[CDX_GIT_SNAPSHOT_MAX_SHA + 1u] = {0};
    char remote_sha[CDX_GIT_SNAPSHOT_MAX_SHA + 1u] = {0};
    char head_sha[CDX_GIT_SNAPSHOT_MAX_SHA + 1u] = {0};
    char refspec[CDX_GIT_SNAPSHOT_MAX_SHA + 16u];
    int status_parsed = 0, worktree_truncated = 0;
    uint64_t deadline;
    cdx_json_output_init(&status_output);
    cdx_json_output_init(&worktree_entries);
    cdx_result_init(&worktree_process.result);
    cdx_result_init(&local_ref_process.result);
    cdx_result_init(&remote_process.result);
    cdx_result_init(&head_process.result);
    worktree_process.status = local_ref_process.status = remote_process.status = head_process.status = NULL;

    if (!snapshot_string(json, arguments, "program", &program, 1) ||
        !snapshot_string(json, arguments, "cwd", &cwd, 1) ||
        !snapshot_string(json, arguments, "remote", &remote, 0) ||
        !snapshot_string(json, arguments, "ref", &ref, 0) ||
        !snapshot_string(json, arguments, "expected_sha", &expected_sha, 0)) {
        cdx_json_raw(output, "{\"status\":\"validation_error\",\"message\":\"Use string program/cwd and optional remote/ref/expected_sha fields\"}");
        goto cleanup;
    }
    timeout_ms = snapshot_integer(json, arguments, "timeout_ms", 30000u, 60000u, &valid);
    output_limit = snapshot_integer(json, arguments, "output_limit_bytes", CDX_GIT_SNAPSHOT_OUTPUT_LIMIT,
                                    CDX_GIT_SNAPSHOT_OUTPUT_LIMIT, &valid);
    max_entries = snapshot_integer(json, arguments, "max_entries", 200u, CDX_GIT_SNAPSHOT_MAX_RECORDS, &valid);
    include_worktrees = snapshot_boolean(json, arguments, "include_worktrees", 1, &valid);
    untracked = NULL;
    if (!snapshot_string(json, arguments, "untracked", &untracked, 0)) valid = 0;
    if (!untracked) untracked = "normal";
    if (strcmp(untracked, "normal") && strcmp(untracked, "all") && strcmp(untracked, "no")) valid = 0;
    remote_requested = remote != NULL;
    local_ref_requested = ref != NULL;
    if ((remote_requested && !local_ref_requested) || (expected_sha && !snapshot_sha_text(expected_sha)) ||
        !snapshot_safe_text(program, 32768u) || !snapshot_safe_text(cwd, 32768u) ||
        (remote && !snapshot_safe_text(remote, 32768u)) || (ref && !snapshot_safe_text(ref, 1024u))) valid = 0;
    if (!valid) {
        cdx_json_raw(output, "{\"status\":\"validation_error\",\"message\":\"Invalid Git snapshot bounds, untracked mode, ref or SHA\"}");
        goto cleanup;
    }
    deadline = snapshot_milliseconds() + timeout_ms;
    (void)deadline;

    /* Keep the working-tree status as Git's own raw result. */
    cdx_adapter_call("git_status", json, arguments, cancellation, &status_output);
    if (!status_output.data || status_output.failed || !cdx_json_parse(&status_json,
                                                                        status_output.data,
                                                                        status_output.size)) {
        cdx_json_raw(output, "{\"status\":\"parse_error\",\"git_status\":null}");
        goto cleanup;
    }
    status_parsed = 1;
    status_text = snapshot_status_value(&status_json);
    {
        const char *stopped = snapshot_interrupted(cancellation, deadline);
        if (stopped) {
            cdx_json_raw(output, "{\"status\":");
            cdx_json_quote(output, stopped, strlen(stopped));
            cdx_json_raw(output, ",\"git_status\":null}");
            goto cleanup;
        }
    }
    {
        const char *args[] = {"rev-parse", "--verify", "--quiet", "HEAD"};
        head_status = snapshot_run(program, cwd, args, 4u, (uint32_t)timeout_ms,
                                   cancellation, &head_process);
        if (!strcmp(head_status, "completed")) {
            const char *parsed = snapshot_first_line(&head_process.result, head_sha, sizeof(head_sha));
            if (parsed) head_status = parsed;
            else if (!snapshot_sha_text(head_sha)) head_status = "parse_error";
        } else if (head_process.result.exit_code_known && head_process.result.exit_code != 0u &&
                   head_process.result.stdout_bytes.size == 0u) {
            head_status = "not_found";
        }
    }

    if (include_worktrees) {
        const char *args[] = {"worktree", "list", "--porcelain", "-z"};
        worktree_status = snapshot_run(program, cwd, args, 4u, (uint32_t)timeout_ms,
                                       cancellation, &worktree_process);
        if (!strcmp(worktree_status, "completed")) {
            worktree_status = snapshot_parse_worktrees(&worktree_process.result, &worktree_entries,
                                                       max_entries, &worktree_truncated);
            if (!worktree_status) worktree_status = snapshot_tool_status(NULL, worktree_truncated);
        }
    }
    if (local_ref_requested) {
        (void)snprintf(refspec, sizeof(refspec), "%s^{commit}", ref);
        {
            const char *args[] = {"rev-parse", "--verify", "--quiet", refspec};
            local_ref_status = snapshot_run(program, cwd, args, 4u, (uint32_t)timeout_ms,
                                            cancellation, &local_ref_process);
            if (!strcmp(local_ref_status, "completed")) {
                const char *parsed = snapshot_first_line(&local_ref_process.result, local_sha,
                                                         sizeof(local_sha));
                if (parsed) local_ref_status = parsed;
                else if (!snapshot_sha_text(local_sha)) local_ref_status = "parse_error";
                else local_ref_status = "completed";
            }
        }
    }
    if (remote_requested && local_ref_status && !strcmp(local_ref_status, "not_found")) {
        remote_status = "not_found";
    } else if (remote_requested) {
        const char *args[] = {"ls-remote", "--", remote, ref};
        remote_status = snapshot_run(program, cwd, args, 4u, (uint32_t)timeout_ms,
                                     cancellation, &remote_process);
        if (!strcmp(remote_status, "completed")) {
            const char *parsed = snapshot_ref_line_sha(&remote_process.result, remote_sha,
                                                       sizeof(remote_sha));
            remote_status = parsed ? parsed : "completed";
        }
    }

    {
        const char *head = head_sha[0] ? head_sha : NULL;
        const char *overall = status_text;
        int sha_equal = 0, sha_equal_known = 0, expected_match = 0, expected_known = 0;
        const char *comparison_sha = remote_requested ? remote_sha : local_ref_requested ? local_sha : head_sha;
        const char *comparison_status = remote_requested ? remote_status : local_ref_requested ? local_ref_status : head_status;
        if (remote_requested && local_ref_status && remote_status &&
            !strcmp(local_ref_status, "completed") && !strcmp(remote_status, "completed")) {
            sha_equal_known = 1;
            sha_equal = !strcmp(local_sha, remote_sha);
        }
        if (expected_sha && comparison_status && !strcmp(comparison_status, "completed")) {
            expected_known = 1;
            expected_match = !strcmp(comparison_sha, expected_sha);
        }
        if (strcmp(status_text, "completed") && strcmp(status_text, "output_limit")) overall = status_text;
        else if (worktree_status && strcmp(worktree_status, "completed") && strcmp(worktree_status, "output_limit")) overall = worktree_status;
        else if (local_ref_requested && local_ref_status && strcmp(local_ref_status, "completed")) overall = local_ref_status;
        else if (remote_requested && remote_status && strcmp(remote_status, "completed")) overall = remote_status;
        else if (head_status && strcmp(head_status, "completed") && strcmp(head_status, "not_found")) overall = head_status;
        cdx_json_output_init(output);
        cdx_json_raw(output, "{\"status\":"); cdx_json_quote(output, overall, strlen(overall));
        snapshot_emit_status(output, &status_output);
        cdx_json_raw(output, ",\"head\":");
        if (head) cdx_json_quote(output, head, strlen(head)); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"head_status\":"); cdx_json_quote(output, head_status, strlen(head_status));
        if (remote_requested) {
            cdx_json_raw(output, ",\"remote\":"); cdx_json_quote(output, remote, strlen(remote));
            cdx_json_raw(output, ",\"ref\":"); cdx_json_quote(output, ref, strlen(ref));
            cdx_json_raw(output, ",\"local_ref_sha\":");
            if (local_sha[0]) cdx_json_quote(output, local_sha, strlen(local_sha)); else cdx_json_raw(output, "null");
            cdx_json_raw(output, ",\"remote_sha\":");
            if (remote_sha[0]) cdx_json_quote(output, remote_sha, strlen(remote_sha)); else cdx_json_raw(output, "null");
            cdx_json_raw(output, ",\"sha_equal\":");
            if (sha_equal_known) cdx_json_raw(output, sha_equal ? "true" : "false"); else cdx_json_raw(output, "null");
            cdx_json_raw(output, ",\"local_ref_status\":"); cdx_json_quote(output, local_ref_status, strlen(local_ref_status));
            cdx_json_raw(output, ",\"remote_ref_status\":"); cdx_json_quote(output, remote_status, strlen(remote_status));
        } else if (local_ref_requested) {
            cdx_json_raw(output, ",\"ref\":"); cdx_json_quote(output, ref, strlen(ref));
            cdx_json_raw(output, ",\"local_ref_sha\":");
            if (local_sha[0]) cdx_json_quote(output, local_sha, strlen(local_sha)); else cdx_json_raw(output, "null");
            cdx_json_raw(output, ",\"local_ref_status\":"); cdx_json_quote(output, local_ref_status, strlen(local_ref_status));
        }
        if (expected_sha) {
            cdx_json_raw(output, ",\"expected_sha\":"); cdx_json_quote(output, expected_sha, strlen(expected_sha));
            cdx_json_raw(output, ",\"expected_match\":");
            if (expected_known) cdx_json_raw(output, expected_match ? "true" : "false"); else cdx_json_raw(output, "null");
        }
        cdx_json_raw(output, ",\"worktrees_status\":");
        if (include_worktrees) cdx_json_quote(output, worktree_status, strlen(worktree_status)); else cdx_json_raw(output, "null");
        cdx_json_raw(output, ",\"worktrees\":[");
        if (worktree_entries.data) cdx_json_rawn(output, worktree_entries.data, worktree_entries.size);
        cdx_json_raw(output, "]");
        if (worktree_truncated) { cdx_json_raw(output, ",\"worktrees_truncated\":true"); }
        cdx_json_raw(output, "}");
        if (output->size > output_limit) {
            cdx_json_output_free(output);
            cdx_json_output_init(output);
            cdx_json_raw(output, "{\"status\":\"output_limit\",\"truncated\":true,\"message\":\"Git snapshot result exceeded output_limit_bytes\"}");
        }
    }

cleanup:
    if (status_parsed) cdx_json_free(&status_json);
    cdx_json_output_free(&status_output);
    cdx_json_output_free(&worktree_entries);
    snapshot_process_free(&worktree_process);
    snapshot_process_free(&local_ref_process);
    snapshot_process_free(&remote_process);
    snapshot_process_free(&head_process);
}

const char *cdx_git_snapshot_tool_schema(void) {
    return "{\"name\":\"git_snapshot\",\"title\":\"读取 Git 仓库快照\",\"description\":\"Read a bounded repository snapshot for parallel-work protection and delivery readback. It returns the existing Git status, current HEAD, optional local and remote ref SHAs, SHA comparison, expected SHA comparison and associated worktrees. The tool only invokes the supplied absolute Git executable with literal arguments. It never commits, pushes, cleans, checks out or changes files. Remote ref lookup uses git ls-remote and does not update local refs. Inspect nested statuses, truncated, cleanup and unknown results before using the snapshot as evidence.\",\"inputSchema\":{\"type\":\"object\",\"required\":[\"program\",\"cwd\"],\"additionalProperties\":false,\"properties\":{\"program\":{\"type\":\"string\",\"description\":\"Absolute installed Git executable; no bare command name.\"},\"cwd\":{\"type\":\"string\",\"description\":\"Absolute existing directory inside the Git worktree.\"},\"remote\":{\"type\":\"string\",\"description\":\"Optional remote name or URL. Requires ref and enables git ls-remote readback.\"},\"ref\":{\"type\":\"string\",\"description\":\"Optional local ref. With remote, the same ref is read from both local Git and the remote.\"},\"expected_sha\":{\"type\":\"string\",\"pattern\":\"^[0-9A-Fa-f]{40}|[0-9A-Fa-f]{64}$\",\"description\":\"Optional exact 40- or 64-hex SHA compared with the selected local or remote ref.\"},\"include_worktrees\":{\"type\":\"boolean\",\"default\":true,\"description\":\"Include git worktree list --porcelain -z records.\"},\"untracked\":{\"type\":\"string\",\"enum\":[\"normal\",\"all\",\"no\"],\"default\":\"normal\",\"description\":\"Git status untracked-file mode.\"},\"max_entries\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":1000,\"default\":200,\"description\":\"Maximum changed paths and worktree records.\"},\"timeout_ms\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":60000,\"default\":30000,\"description\":\"Bound for each Git subprocess. Cancellation and child cleanup remain explicit.\"},\"output_limit_bytes\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":262144,\"default\":262144,\"description\":\"Serialized snapshot result byte cap.\"}}},\"annotations\":{\"readOnlyHint\":true,\"destructiveHint\":false,\"idempotentHint\":true}}";
}
