#ifndef _WIN32
#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "cdx/json.h"
#include "../../src/cdx-cli/request_queue.h"
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include "cdx/proxy.h"
#include "../../src/cdx-core/ssh_terminal.h"
#else
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
typedef unsigned long long ULONGLONG;
static ULONGLONG GetTickCount64(void) {
    struct timespec now;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (ULONGLONG)now.tv_sec * 1000u + (ULONGLONG)now.tv_nsec / 1000000u;
}
static void Sleep(unsigned ms) {
    struct timespec duration = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    (void)nanosleep(&duration, NULL);
}
#define ExitProcess _Exit
#define DeleteFileW unlink
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "cdx/version.h"

static unsigned passed, total;
static ULONGLONG deadline;

static void record(const char *name, int success) {
    ++total;
    if (success) ++passed;
    printf("%s: %s\n", name, success ? "PASS" : "FAIL");
}

#ifdef _WIN32
typedef struct wire_client {
    HANDLE job, process, input, output, error;
} wire_client;

static int wire_start(wire_client *client, const char *program) {
    wchar_t executable[32768], command[32768];
    SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
    HANDLE input_read = NULL, output_write = NULL, error_write = NULL;
    int success = 0;
    memset(client, 0, sizeof(*client)); memset(&startup, 0, sizeof(startup)); memset(&process, 0, sizeof(process)); memset(&limits, 0, sizeof(limits));
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, program, -1, executable, _countof(executable))) return 0;
    if (swprintf_s(command, _countof(command), L"\"%ls\" --mcp", executable) < 0) return 0;
    client->job = CreateJobObjectW(NULL, NULL);
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!client->job || !SetInformationJobObject(client->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) goto done;
    if (!CreatePipe(&input_read, &client->input, &security, 0) || !CreatePipe(&client->output, &output_write, &security, 0) || !CreatePipe(&client->error, &error_write, &security, 0)) goto done;
    SetHandleInformation(client->input, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(client->output, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(client->error, HANDLE_FLAG_INHERIT, 0);
    startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input_read; startup.hStdOutput = output_write; startup.hStdError = error_write;
    if (!CreateProcessW(executable, command, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &startup, &process)) goto done;
    client->process = process.hProcess;
    if (!AssignProcessToJobObject(client->job, client->process)) { TerminateProcess(client->process, 3); goto done; }
    if (ResumeThread(process.hThread) == (DWORD)-1) goto done;
    printf("mcp_owner_pid=%lu parent_pid=%lu\n", (unsigned long)process.dwProcessId, (unsigned long)GetCurrentProcessId());
    success = 1;
done:
    if (process.hThread) CloseHandle(process.hThread);
    if (input_read) CloseHandle(input_read);
    if (output_write) CloseHandle(output_write);
    if (error_write) CloseHandle(error_write);
    return success;
}

static int wire_stop(wire_client *client) {
    int graceful = 0;
    DWORD code = 1;
    if (client->input) { CloseHandle(client->input); client->input = NULL; }
    if (client->process) {
        if (WaitForSingleObject(client->process, 3000) == WAIT_OBJECT_0) graceful = GetExitCodeProcess(client->process, &code) && code == 0;
        else TerminateJobObject(client->job, 4);
    }
    if (client->job) { TerminateJobObject(client->job, 4); CloseHandle(client->job); }
    if (client->process) { WaitForSingleObject(client->process, 1000); CloseHandle(client->process); }
    if (client->output) CloseHandle(client->output);
    if (client->error) CloseHandle(client->error);
    return graceful;
}

static int wire_send(wire_client *client, const char *text, size_t length) {
    DWORD written;
    return length <= 16384 && GetTickCount64() < deadline && WriteFile(client->input, text, (DWORD)length, &written, NULL) && written == length;
}

static int wire_read_with_timeout(wire_client *client, cdx_json *json, DWORD timeout) {
    char bytes[4096];
    cdx_json_output frame;
    int valid = 0;
    ULONGLONG local_deadline = GetTickCount64() + timeout;
    memset(json, 0, sizeof(*json));
    cdx_json_output_init(&frame);
    /* Embedded JSON can expand 128 KiB of SSH output. Leave the next frame in the pipe. */
    for (unsigned i = 0; i < 8192 && GetTickCount64() < local_deadline && GetTickCount64() < deadline; ++i) {
        DWORD available = 0, got, take;
        char *newline;
        if (!PeekNamedPipe(client->output, bytes, sizeof(bytes), &available, NULL, NULL)) break;
        if (!available) { Sleep(10); continue; }
        newline = memchr(bytes, '\n', available);
        take = newline ? (DWORD)(newline - bytes) + 1u : available;
        if (frame.size + take > 1024u * 1024u || !ReadFile(client->output, bytes, take, &got, NULL) || got != take) break;
        cdx_json_rawn(&frame, bytes, got);
        if (frame.failed) break;
        if (newline) { valid = cdx_json_parse(json, frame.data, frame.size); break; }
    }
    cdx_json_output_free(&frame);
    return valid;
}

static int wire_read(wire_client *client, cdx_json *json) {
    return wire_read_with_timeout(client, json, 4000);
}
#else
typedef struct process_identity {
    pid_t pid, parent, group;
    unsigned long long started;
    char state;
} process_identity;

typedef struct wire_client {
    pid_t process;
    int input, output, error;
    const char *fixture;
    unsigned cleaned_fixtures;
} wire_client;

static int read_identity(pid_t pid, process_identity *identity) {
    char path[80], bytes[1024], *cursor, *token, *state;
    FILE *file;
    unsigned field;
    (void)snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
    file = fopen(path, "r");
    if (!file) return 0;
    cursor = fgets(bytes, sizeof(bytes), file);
    fclose(file);
    if (!cursor || !(cursor = strrchr(bytes, ')'))) return 0;
    memset(identity, 0, sizeof(*identity)); identity->pid = pid;
    cursor += 2;
    for (field = 3; field <= 22; ++field) {
        token = strtok_r(field == 3 ? cursor : NULL, " \n", &state);
        if (!token) return 0;
        if (field == 3) identity->state = *token;
        else if (field == 4) identity->parent = (pid_t)strtol(token, NULL, 10);
        else if (field == 5) identity->group = (pid_t)strtol(token, NULL, 10);
        else if (field == 22) identity->started = strtoull(token, NULL, 10);
    }
    return identity->started != 0;
}

static int matching_identity(const process_identity *before, process_identity *after) {
    return read_identity(before->pid, after) && before->parent == after->parent &&
        before->group == after->group && before->started == after->started;
}

static unsigned fixture_children(wire_client *client, process_identity children[16]) {
    char path[128], expected[4096], actual[4096];
    process_identity server, current;
    DIR *tasks;
    struct dirent *task;
    unsigned count = 0, scanned = 0, thread_count;
    long pid;
    ULONGLONG end = GetTickCount64() + 500;
    if (!client->fixture || !realpath(client->fixture, expected) ||
        !read_identity(client->process, &server) || server.parent != getpid()) return 0;
    (void)snprintf(path, sizeof(path), "/proc/%ld/task", (long)client->process);
    tasks = opendir(path);
    if (!tasks) return 0;
    /* execute_program forks in its worker thread, whose children list is separate. */
    for (thread_count = 0; thread_count < 18 && scanned < 16 && GetTickCount64() < end && (task = readdir(tasks)); ++thread_count) {
        FILE *file;
        long thread_id;
        char *tail;
        if (*task->d_name < '0' || *task->d_name > '9') continue;
        thread_id = strtol(task->d_name, &tail, 10);
        if (*tail) continue;
        (void)snprintf(path, sizeof(path), "/proc/%ld/task/%ld/children", (long)client->process, thread_id);
        file = fopen(path, "r");
        if (!file) continue;
        for (; scanned < 16 && GetTickCount64() < end && fscanf(file, "%ld", &pid) == 1; ++scanned) {
            process_identity child;
            ssize_t length;
            if (!read_identity((pid_t)pid, &child) || child.parent != client->process || child.group != child.pid) continue;
            (void)snprintf(path, sizeof(path), "/proc/%ld/exe", pid);
            length = readlink(path, actual, sizeof(actual) - 1u);
            if (length < 0) continue;
            actual[length] = 0;
            if (strcmp(actual, expected) || !matching_identity(&child, &current) || !matching_identity(&server, &current)) continue;
            children[count++] = child;
        }
        fclose(file);
    }
    closedir(tasks);
    return count;
}

static void stop_fixture_children(wire_client *client) {
    process_identity children[16], current;
    unsigned count = fixture_children(client, children), index;
    ULONGLONG end = GetTickCount64() + 500;
    for (index = 0; index < count && GetTickCount64() < end; ++index) {
        if (matching_identity(&children[index], &current) && kill(-current.group, SIGKILL) == 0) ++client->cleaned_fixtures;
    }
}

static int wait_child(pid_t pid, int *status, unsigned timeout_ms) {
    unsigned iteration;
    ULONGLONG end = GetTickCount64() + timeout_ms;
    for (iteration = 0; iteration <= timeout_ms / 10u && GetTickCount64() < end; ++iteration) {
        pid_t got = waitpid(pid, status, WNOHANG);
        if (got == pid) return 1;
        if (got < 0 && errno != EINTR) return 0;
        Sleep(10);
    }
    return 0;
}

static int wire_start(wire_client *client, const char *program) {
    int in[2] = {-1, -1}, out[2] = {-1, -1}, error[2] = {-1, -1};
    int i;
    memset(client, 0, sizeof(*client));
    client->input = client->output = client->error = -1;
    if (pipe(in) || pipe(out) || pipe(error)) goto fail;
    client->process = fork();
    if (client->process < 0) goto fail;
    if (!client->process) {
        if (setpgid(0, 0) || dup2(in[0], 0) < 0 || dup2(out[1], 1) < 0 || dup2(error[1], 2) < 0) _exit(126);
        for (i = 0; i < 2; ++i) { close(in[i]); close(out[i]); close(error[i]); }
        execl(program, program, "--mcp", (char *)NULL);
        _exit(127);
    }
    close(in[0]); close(out[1]); close(error[1]);
    client->input = in[1]; client->output = out[0]; client->error = error[0];
    (void)fcntl(client->input, F_SETFL, O_NONBLOCK);
    (void)fcntl(client->output, F_SETFL, O_NONBLOCK);
    printf("mcp_owner_pid=%ld parent_pid=%ld\n", (long)client->process, (long)getpid());
    return 1;
fail:
    for (i = 0; i < 2; ++i) {
        if (in[i] >= 0) close(in[i]);
        if (out[i] >= 0) close(out[i]);
        if (error[i] >= 0) close(error[i]);
    }
    return 0;
}

static int wire_stop(wire_client *client) {
    int status = 0, exited = 0, graceful = 0;
    if (client->input >= 0) { close(client->input); client->input = -1; }
    if (client->process > 0) {
        exited = wait_child(client->process, &status, 4000);
        graceful = exited && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
    if (client->process > 0 && !exited) {
        (void)kill(client->process, SIGTERM);
        exited = wait_child(client->process, &status, 4000);
        if (!exited) {
            stop_fixture_children(client);
            (void)kill(client->process, SIGKILL);
            exited = wait_child(client->process, &status, 1000);
        }
    }
    if (exited) client->process = 0;
    if (client->output >= 0) close(client->output);
    if (client->error >= 0) close(client->error);
    return graceful;
}

static int wire_send(wire_client *client, const char *text, size_t length) {
    unsigned i;
    size_t used = 0;
    ULONGLONG end = GetTickCount64() + 2000;
    if (length > 16384) return 0;
    for (i = 0; i < 16484 && used < length && GetTickCount64() < end && GetTickCount64() < deadline; ++i) {
        struct pollfd target = {client->input, POLLOUT, 0};
        ssize_t written;
        if (poll(&target, 1, 20) <= 0) continue;
        written = write(client->input, text + used, length - used);
        if (written < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (written <= 0) return 0;
        used += (size_t)written;
    }
    return used == length;
}

static int wire_read(wire_client *client, cdx_json *json) {
    char bytes[131072];
    size_t used = 0;
    unsigned i;
    ULONGLONG end = GetTickCount64() + 4000;
    memset(json, 0, sizeof(*json));
    for (i = 0; i < sizeof(bytes) && used < sizeof(bytes) && GetTickCount64() < end && GetTickCount64() < deadline; ++i) {
        struct pollfd source = {client->output, POLLIN, 0};
        ssize_t got;
        if (poll(&source, 1, 10) <= 0) continue;
        got = read(client->output, bytes + used, 1);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (got != 1) return 0;
        if (bytes[used++] == '\n') return cdx_json_parse(json, bytes, used);
    }
    return 0;
}
#endif

static int wire_tool_data(const cdx_json *response, cdx_json *data) {
    int result = cdx_json_get(response, 0, "result");
    int content = cdx_json_get(response, result, "content");
    int text;
    memset(data, 0, sizeof(*data));
    if (content < 0 || response->nodes[content].type != CDX_JSON_ARRAY) return 0;
    text = cdx_json_get(response, response->nodes[content].first, "text");
    if (text < 0 || response->nodes[text].type != CDX_JSON_STRING) return 0;
    return cdx_json_parse(data, response->nodes[text].string, strlen(response->nodes[text].string));
}

static int string_is(const cdx_json *json, int object, const char *key, const char *value) {
    int node = cdx_json_get(json, object, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_STRING && strcmp(json->nodes[node].string, value) == 0;
}

static void process_query_cases(wire_client *client);
static void current_time_cases(wire_client *client);
static void ssh_cases(wire_client *client);

static int wire_tool_send(wire_client *client, const char *name, const char *arguments, unsigned id) {
    cdx_json_output request;
    int valid;
    cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"id\":"); cdx_json_uint(&request, id);
    cdx_json_raw(&request, ",\"params\":{\"name\":"); cdx_json_quote(&request, name, strlen(name));
    cdx_json_raw(&request, ",\"arguments\":"); cdx_json_raw(&request, arguments); cdx_json_raw(&request, "}}\n");
    valid = !request.failed && wire_send(client, request.data, request.size);
    cdx_json_output_free(&request);
    return valid;
}

static int tool_call(wire_client *client, const char *name, const char *arguments, unsigned id, cdx_json *data) {
    cdx_json response;
    int valid, response_id;
    memset(&response, 0, sizeof(response)); memset(data, 0, sizeof(*data));
    valid = wire_tool_send(client, name, arguments, id) && wire_read(client, &response);
    response_id = valid ? cdx_json_get(&response, 0, "id") : -1;
    valid = valid && response_id >= 0 && response.nodes[response_id].type == CDX_JSON_NUMBER && response.nodes[response_id].number == id && wire_tool_data(&response, data);
    cdx_json_free(&response);
    return valid;
}

static int tool_rpc_error(wire_client *client, const char *name, const char *arguments, unsigned id, int code) {
    cdx_json_output request;
    cdx_json response;
    int valid, error, code_node;
    memset(&response, 0, sizeof(response));
    cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"id\":"); cdx_json_uint(&request, id);
    cdx_json_raw(&request, ",\"params\":{\"name\":"); cdx_json_quote(&request, name, strlen(name));
    cdx_json_raw(&request, ",\"arguments\":"); cdx_json_raw(&request, arguments); cdx_json_raw(&request, "}}\n");
    valid = !request.failed && wire_send(client, request.data, request.size) && wire_read(client, &response);
    error = valid ? cdx_json_get(&response, 0, "error") : -1;
    code_node = error >= 0 ? cdx_json_get(&response, error, "code") : -1;
    valid = valid && error >= 0 && code_node >= 0 && response.nodes[code_node].type == CDX_JSON_NUMBER &&
        response.nodes[code_node].number == code && cdx_json_get(&response, 0, "result") < 0;
    cdx_json_free(&response); cdx_json_output_free(&request);
    return valid;
}

static int tool_result_is_error(wire_client *client, const char *name, const char *arguments, unsigned id, const char *status) {
    cdx_json_output request;
    cdx_json response, data;
    int valid, result, error;
    memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
    cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"id\":"); cdx_json_uint(&request, id);
    cdx_json_raw(&request, ",\"params\":{\"name\":"); cdx_json_quote(&request, name, strlen(name));
    cdx_json_raw(&request, ",\"arguments\":"); cdx_json_raw(&request, arguments); cdx_json_raw(&request, "}}\n");
    valid = !request.failed && wire_send(client, request.data, request.size) && wire_read(client, &response);
    result = valid ? cdx_json_get(&response, 0, "result") : -1;
    error = result >= 0 ? cdx_json_get(&response, result, "isError") : -1;
    valid = valid && result >= 0 && error >= 0 && response.nodes[error].type == CDX_JSON_BOOL && response.nodes[error].boolean &&
        wire_tool_data(&response, &data) && string_is(&data, 0, "status", status);
    cdx_json_free(&data); cdx_json_free(&response); cdx_json_output_free(&request);
    return valid;
}

#ifdef _WIN32
static int file_equals(const wchar_t *path, const char *expected) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    char bytes[128]; DWORD got = 0;
    int same;
    if (file == INVALID_HANDLE_VALUE) return 0;
    same = ReadFile(file, bytes, sizeof(bytes), &got, NULL) && got == strlen(expected) && memcmp(bytes, expected, got) == 0;
    CloseHandle(file);
    return same;
}
#else
static int file_equals(const char *path, const char *expected) {
    char bytes[128];
    FILE *file = fopen(path, "rb");
    size_t got;
    if (!file) return 0;
    got = fread(bytes, 1, sizeof(bytes), file);
    fclose(file);
    return got == strlen(expected) && !memcmp(bytes, expected, got);
}
#endif

static void workspace_cases(wire_client *client) {
#ifdef _WIN32
    wchar_t path[32768], *tail;
#else
    char path[4096], cwd[4000];
#endif
    char utf8_path[65536], arguments[1024], hash[65];
    static const char original[] = "old \xe4\xb8\xad\r\n";
    static const char changed[] = "new \xe4\xb8\xad\r\n";
    cdx_json_output open_args;
    cdx_json data;
    int valid, node;
    unsigned long long document_id = 0;
#ifdef _WIN32
    HANDLE file;
    DWORD written;
    if (!GetModuleFileNameW(NULL, path, _countof(path))) { record("workspace fixture create", 0); return; }
    tail = wcsrchr(path, L'\\');
    if (!tail || swprintf_s(tail + 1, _countof(path) - (size_t)(tail + 1 - path), L"cdx-stdio-%lu.txt", (unsigned long)GetCurrentProcessId()) < 0) { record("workspace fixture create", 0); return; }
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) { record("workspace fixture create", 0); return; }
    valid = WriteFile(file, original, sizeof(original) - 1, &written, NULL) && written == sizeof(original) - 1;
    CloseHandle(file);
    if (!valid || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, utf8_path, sizeof(utf8_path), NULL, NULL)) { record("workspace fixture create", 0); DeleteFileW(path); return; }
#else
    int file;
    if (!getcwd(cwd, sizeof(cwd))) { record("workspace fixture create", 0); return; }
    (void)snprintf(path, sizeof(path), "%s/cdx-stdio-%ld.txt", cwd, (long)getpid());
    file = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0) { record("workspace fixture create", 0); return; }
    valid = write(file, original, sizeof(original) - 1) == (ssize_t)(sizeof(original) - 1);
    close(file);
    if (!valid) { record("workspace fixture create", 0); unlink(path); return; }
    memcpy(utf8_path, path, strlen(path) + 1u);
#endif
    cdx_json_output_init(&open_args);
    cdx_json_raw(&open_args, "{\"path\":"); cdx_json_quote(&open_args, utf8_path, strlen(utf8_path)); cdx_json_raw(&open_args, ",\"encoding\":\"utf-8\"}");
    valid = tool_call(client, "workspace_open", open_args.data, 20, &data);
    node = valid ? cdx_json_get(&data, 0, "document_id") : -1;
    if (node >= 0) document_id = (unsigned long long)data.nodes[node].number;
    node = valid ? cdx_json_get(&data, 0, "memory_sha256") : -1;
    valid = valid && document_id && node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 64;
    if (valid) memcpy(hash, data.nodes[node].string, sizeof(hash));
    record("workspace opens with live revision", valid);
    cdx_json_free(&data); cdx_json_output_free(&open_args);
    if (!valid) { DeleteFileW(path); return; }
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"limit\":128}", document_id);
    valid = tool_call(client, "workspace_read", arguments, 21, &data);
    record("workspace read preserves UTF8 CRLF", valid && string_is(&data, 0, "text", original)); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"expected_count\":1}", document_id, hash);
    valid = tool_call(client, "workspace_edit", arguments, 22, &data);
    record("workspace dry-run leaves disk unchanged", valid && string_is(&data, 0, "status", "preview") && file_equals(path, original)); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"expected_count\":1,\"dry_run\":false}", document_id, hash);
    valid = tool_call(client, "workspace_edit", arguments, 23, &data);
    node = valid ? cdx_json_get(&data, 0, "dirty_in_memory") : -1;
    record("workspace edit changes memory only", valid && string_is(&data, 0, "status", "ok") && node >= 0 && data.nodes[node].boolean && file_equals(path, original)); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"offset\":4,\"limit\":1}", document_id);
    valid = tool_call(client, "workspace_read", arguments, 24, &data);
    record("UTF8 page never returns unchanged continuation", valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu}", document_id);
    valid = tool_call(client, "workspace_commit", arguments, 25, &data);
    node = valid ? cdx_json_get(&data, 0, "written_to_disk") : -1;
    record("workspace commit and byte readback", valid && string_is(&data, 0, "status", "ok") && node >= 0 && data.nodes[node].boolean && file_equals(path, changed)); cdx_json_free(&data);
    valid = tool_call(client, "workspace_close", arguments, 26, &data);
    record("workspace close releases document", valid && string_is(&data, 0, "status", "ok")); cdx_json_free(&data);
    (void)DeleteFileW(path);
}

typedef struct line_fixture {
#ifdef _WIN32
    wchar_t path[32768];
#else
    char path[4096];
#endif
    char utf8_path[65536];
    int owned;
} line_fixture;

static int write_line_fixture(line_fixture *fixture, const void *bytes, size_t length, int create) {
    int valid;
#ifdef _WIN32
    DWORD written = 0;
    HANDLE file = CreateFileW(fixture->path, GENERIC_WRITE, 0, NULL, create ? CREATE_NEW : TRUNCATE_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    fixture->owned = 1;
    valid = length <= 8192 && WriteFile(file, bytes, (DWORD)length, &written, NULL) && written == length;
    CloseHandle(file);
#else
    int file = open(fixture->path, O_WRONLY | (create ? O_CREAT | O_EXCL : O_TRUNC), 0600);
    if (file < 0) return 0;
    fixture->owned = 1;
    valid = length <= 8192 && write(file, bytes, length) == (ssize_t)length;
    close(file);
#endif
    return valid;
}

static int create_line_fixture(line_fixture *fixture, unsigned id, const void *bytes, size_t length) {
#ifdef _WIN32
    wchar_t *tail;
    if (!GetModuleFileNameW(NULL, fixture->path, _countof(fixture->path))) return 0;
    tail = wcsrchr(fixture->path, L'\\');
    if (!tail || swprintf_s(tail + 1, _countof(fixture->path) - (size_t)(tail + 1 - fixture->path),
                           L"cdx-lines-%lu-%u.txt", (unsigned long)GetCurrentProcessId(), id) < 0) return 0;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, fixture->path, -1, fixture->utf8_path,
                             sizeof(fixture->utf8_path), NULL, NULL)) return 0;
#else
    char *tail;
    ssize_t size = readlink("/proc/self/exe", fixture->path, sizeof(fixture->path) - 1u);
    if (size < 0) return 0;
    fixture->path[size] = 0;
    tail = strrchr(fixture->path, '/');
    if (!tail || snprintf(tail + 1, sizeof(fixture->path) - (size_t)(tail + 1 - fixture->path),
                          "cdx-lines-%ld-%u.txt", (long)getpid(), id) < 0) return 0;
    memcpy(fixture->utf8_path, fixture->path, strlen(fixture->path) + 1u);
#endif
    return write_line_fixture(fixture, bytes, length, 1);
}

static void remove_line_fixture(line_fixture *fixture) {
    if (fixture->owned) { (void)DeleteFileW(fixture->path); fixture->owned = 0; }
}

static int call_file_tool(wire_client *client, const char *tool, const line_fixture *fixture,
                          const char *options, unsigned id, cdx_json *data) {
    cdx_json_output arguments;
    int valid;
    memset(data, 0, sizeof(*data));
    cdx_json_output_init(&arguments);
    cdx_json_raw(&arguments, "{\"path\":");
    cdx_json_quote(&arguments, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&arguments, options); cdx_json_raw(&arguments, "}");
    valid = !arguments.failed && tool_call(client, tool, arguments.data, id, data);
    cdx_json_output_free(&arguments);
    return valid;
}

static int number_is(const cdx_json *json, const char *key, unsigned long long expected) {
    int node = cdx_json_get(json, 0, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_NUMBER && json->nodes[node].number == (double)expected;
}

static int bool_is(const cdx_json *json, const char *key, int expected) {
    int node = cdx_json_get(json, 0, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_BOOL && json->nodes[node].boolean == expected;
}

static int schema_documented(const cdx_json *json, int schema, unsigned depth, unsigned *remaining) {
    static const char *const groups[] = {"properties", "$defs"};
    int node, group, properties, required;
    unsigned i, count;
    if (schema < 0 || json->nodes[schema].type != CDX_JSON_OBJECT || depth > 8 ||
        !*remaining || GetTickCount64() >= deadline) return 0;
    --*remaining;
    properties = cdx_json_get(json, schema, "properties");
    required = cdx_json_get(json, schema, "required");
    if (required >= 0) {
        if (json->nodes[required].type != CDX_JSON_ARRAY) return 0;
        node = json->nodes[required].first;
        for (count = 0; node >= 0 && count < 128 && GetTickCount64() < deadline; ++count) {
            if (json->nodes[node].type != CDX_JSON_STRING ||
                cdx_json_get(json, properties, json->nodes[node].string) < 0) return 0;
            node = json->nodes[node].next;
        }
        if (node >= 0) return 0;
    }
    for (i = 0; i < 2 && GetTickCount64() < deadline; ++i) {
        group = cdx_json_get(json, schema, groups[i]);
        if (group < 0) continue;
        if (json->nodes[group].type != CDX_JSON_OBJECT) return 0;
        node = json->nodes[group].first;
        for (count = 0; node >= 0 && count < 128 && GetTickCount64() < deadline; ++count) {
            int description = cdx_json_get(json, node, "description");
            if (i == 0 && (description < 0 || json->nodes[description].type != CDX_JSON_STRING ||
                strspn(json->nodes[description].string, " \t\r\n") == strlen(json->nodes[description].string))) return 0;
            if (!schema_documented(json, node, depth + 1, remaining)) return 0;
            node = json->nodes[node].next;
        }
        if (node >= 0) return 0;
    }
    node = cdx_json_get(json, schema, "items");
    return i == 2 && (node < 0 || schema_documented(json, node, depth + 1, remaining));
}

static int document_loads(wire_client *client, unsigned id, unsigned long long *loads);

static void batch_read_cases(wire_client *client) {
    static const char original[] = "head\r\n\xe4\xb8\xad\nlast";
    line_fixture *fixture = (line_fixture *)calloc(1, sizeof(*fixture));
    cdx_json_output args;
    cdx_json data;
    int valid, results, first, second, nested;
    unsigned id = 2800;
    if (!fixture || !create_line_fixture(fixture, id, original, sizeof(original) - 1u)) {
        record("batch read fixture setup", 0);
        if (fixture) { remove_line_fixture(fixture); free(fixture); }
        return;
    }
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"files\":[{\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, ",\"name\":\"line slice\",\"start_line\":2,\"line_count\":1},{\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, ",\"tail_lines\":1}]}");
    valid = tool_call(client, "read_files", args.data, id++, &data);
    results = cdx_json_get(&data, 0, "results");
    first = results >= 0 ? data.nodes[results].first : -1;
    second = first >= 0 ? data.nodes[first].next : -1;
    nested = cdx_json_get(&data, first, "result");
    record("MCP batch preserves ordered line and tail text", valid && number_is(&data, "count", 2) &&
        number_is(&data, "completed", 2) && number_is(&data, "not_run", 0) &&
        string_is(&data, 0, "status", "ok") && string_is(&data, nested, "text", "\xe4\xb8\xad\n") &&
        string_is(&data, cdx_json_get(&data, second, "result"), "text", "last") &&
        string_is(&data, first, "source", "disk") && string_is(&data, first, "name", "line slice") &&
        cdx_json_get(&data, second, "name") < 0 && second >= 0 && data.nodes[second].next < 0);
    cdx_json_free(&data); cdx_json_output_free(&args);

    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"max_total_bytes\":1,\"files\":[{\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, ",\"raw\":true},{\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, ",\"raw\":true}]}");
    valid = tool_call(client, "read_files", args.data, id++, &data);
    results = cdx_json_get(&data, 0, "results");
    first = results >= 0 ? data.nodes[results].first : -1;
    second = first >= 0 ? data.nodes[first].next : -1;
    record("MCP batch text budget retains limit and NOT_RUN entries", valid &&
        string_is(&data, 0, "status", "output_limit") && number_is(&data, "completed", 1) &&
        number_is(&data, "not_run", 1) && number_is(&data, "text_bytes", 0) &&
        string_is(&data, first, "status", "output_limit") && string_is(&data, second, "status", "not_run"));
    cdx_json_free(&data); cdx_json_output_free(&args);
    {
        unsigned long long before = 0, after = 0;
        cdx_json_output_init(&args);
        cdx_json_raw(&args, "{\"files\":[{\"path\":");
        cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
        cdx_json_raw(&args, "},{\"path\":");
        cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
        cdx_json_raw(&args, ",\"name\":\"private label\",\"line_count\":1001}]}");
        valid = document_loads(client, id++, &before);
        valid = tool_call(client, "read_files", args.data, id++, &data) && valid;
        record("MCP batch identifies the invalid second item before opening any document", valid &&
            string_is(&data, 0, "status", "validation_error") &&
            string_is(&data, 0, "message", "files[1].line_count must be an integer in 1..1000. No files were read") &&
            document_loads(client, id++, &after) && before == after);
        cdx_json_free(&data); cdx_json_output_free(&args);
    }
    {
        static const struct { const char *args, *detail; } invalid[] = {
            {"{\"files\":[]}", "1..32"},
            {"{\"files\":[false]}", "files[0] must be a file request object"},
            {"{\"files\":[{\"path\":false}]}", "files[0].path"},
            {"{\"files\":[{\"path\":\"relative.txt\"}]}", "files[0].path"},
            {"{\"files\":[{}]}", "files[0].path"},
            {"{\"files\":[{\"path\":\"x\",\"name\":false}]}", "files[0].name"},
            {"{\"files\":[{\"path\":\"x\",\"encoding\":\"invalid\"}]}", "files[0].encoding"},
            {"{\"files\":[{\"path\":\"x\",\"start_line\":0}]}", "files[0].start_line"},
            {"{\"files\":[{\"path\":\"x\",\"max_bytes\":262145}]}", "files[0].max_bytes"},
            {"{\"files\":[{\"path\":\"x\",\"tail_lines\":0}]}", "files[0].tail_lines"},
            {"{\"files\":[{\"path\":\"x\",\"raw\":1}]}", "files[0].raw"},
            {"{\"files\":[{\"path\":\"x\",\"raw\":true,\"tail_lines\":1}]}", "files[0].tail_lines cannot be combined with raw=true"},
            {"{\"files\":[{\"path\":\"x\",\"raw\":true,\"line_count\":5}]}", "files[0].line_count"},
            {"{\"files\":[{\"path\":\"x\",\"offset\":0}]}", "files[0].offset"},
            {"{\"files\":[{\"path\":\"x\"}],\"timeout_ms\":false}", "timeout_ms"}
        };
        unsigned i;
        int all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            int message;
            valid = tool_call(client, "read_files", invalid[i].args, id++, &data);
            message = cdx_json_get(&data, 0, "message");
            all = all && valid && string_is(&data, 0, "status", "validation_error") &&
                message >= 0 && data.nodes[message].type == CDX_JSON_STRING &&
                strstr(data.nodes[message].string, invalid[i].detail);
            cdx_json_free(&data);
        }
        record("MCP batch validates modes paths and typed limits", all && i == sizeof(invalid) / sizeof(invalid[0]));
    }
    remove_line_fixture(fixture); free(fixture);
}

static int presentation_call(wire_client *client, const char *name, const char *arguments,
                             const char *token, int progress, const char *fragment, unsigned id, cdx_json *data) {
    cdx_json_output request;
    cdx_json response = {0};
    char message[512] = "";
    int valid, node, meta, result, content;
    memset(data, 0, sizeof(*data)); cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"id\":"); cdx_json_uint(&request, id);
    cdx_json_raw(&request, ",\"method\":\"tools/call\",\"params\":{\"name\":"); cdx_json_quote(&request, name, strlen(name));
    cdx_json_raw(&request, ",\"arguments\":"); cdx_json_raw(&request, arguments);
    if (token) { cdx_json_raw(&request, ",\"_meta\":{\"progressToken\":"); cdx_json_raw(&request, token); cdx_json_raw(&request, "}"); }
    cdx_json_raw(&request, "}}\n");
    valid = !request.failed && wire_send(client, request.data, request.size) && wire_read(client, &response);
    if (progress) {
        int params = valid ? cdx_json_get(&response, 0, "params") : -1;
        node = cdx_json_get(&response, params, "message");
        valid = valid && string_is(&response, 0, "method", "notifications/progress") && node >= 0 &&
            response.nodes[node].type == CDX_JSON_STRING && strlen(response.nodes[node].string) < sizeof(message);
        if (valid) memcpy(message, response.nodes[node].string, strlen(response.nodes[node].string) + 1u);
        node = cdx_json_get(&response, params, "progressToken");
        valid = valid && node >= 0 && (token[0] == '"' ? string_is(&response, params, "progressToken", "slice-token") :
            response.nodes[node].type == CDX_JSON_NUMBER && response.nodes[node].number_length == strlen(token) &&
            !memcmp(response.nodes[node].number_text, token, strlen(token)));
        cdx_json_free(&response);
        valid = wire_read(client, &response) && valid;
    }
    result = valid ? cdx_json_get(&response, 0, "result") : -1;
    meta = cdx_json_get(&response, result, "_meta"); node = cdx_json_get(&response, meta, "cordonix/summary");
    content = cdx_json_get(&response, result, "content");
    valid = valid && node >= 0 && response.nodes[node].type == CDX_JSON_STRING &&
        strlen(response.nodes[node].string) < 512 && strstr(response.nodes[node].string, fragment) &&
        (!progress || !strcmp(message, response.nodes[node].string)) &&
        number_is(&response, "id", id) && content >= 0 && response.nodes[content].type == CDX_JSON_ARRAY &&
        response.nodes[content].first >= 0 && response.nodes[response.nodes[content].first].next < 0 && wire_tool_data(&response, data) &&
        cdx_json_get(data, 0, "_meta") < 0;
    valid = valid && cdx_json_get(data, 0, "call_summary") < 0;
    cdx_json_free(&response); cdx_json_output_free(&request); return valid;
}

static int sftp_schema(const cdx_json *json, int schema) {
    static const char *const actions[] = {"stat", "read", "write", "upload", "download", "compare"};
    int fields = cdx_json_get(json, schema, "properties");
    int action = cdx_json_get(json, fields, "action");
    int values = cdx_json_get(json, action, "enum"), node;
    size_t i, count = sizeof(actions) / sizeof(actions[0]);
    if (!string_is(json, action, "default", "stat") ||
        !string_is(json, cdx_json_get(json, fields, "backend"), "default", "auto") ||
        !string_is(json, cdx_json_get(json, fields, "profile"), "type", "string") ||
        !string_is(json, cdx_json_get(json, fields, "reuse_ms"), "type", "integer") ||
        !string_is(json, cdx_json_get(json, fields, "local_path"), "type", "string") ||
        !string_is(json, cdx_json_get(json, fields, "recursive"), "type", "boolean") ||
        values < 0 || json->nodes[values].type != CDX_JSON_ARRAY) return 0;
    node = json->nodes[values].first;
    for (i = 0; node >= 0 && i < count && GetTickCount64() < deadline; ++i) {
        if (json->nodes[node].type != CDX_JSON_STRING || strcmp(json->nodes[node].string, actions[i])) return 0;
        node = json->nodes[node].next;
    }
    return i == count && node < 0;
}

static int program_fields_schema(const cdx_json *json, int fields, int requirements) {
    static const char *const encodings[] = {"utf-8", "cp936", "gbk"};
    int encoding = cdx_json_get(json, fields, "output_encoding");
    int allowed = cdx_json_get(json, encoding, "enum");
    int spec = cdx_json_get(json, fields, "template");
    int options = cdx_json_get(json, spec, "properties");
    int values = cdx_json_get(json, cdx_json_get(json, options, "kind"), "enum");
    int required = cdx_json_get(json, requirements, "required"), node;
    unsigned count;
    if (!string_is(json, cdx_json_get(json, fields, "args"), "type", "array") ||
        !string_is(json, encoding, "default", "utf-8") ||
        allowed < 0 || json->nodes[allowed].type != CDX_JSON_ARRAY ||
        values < 0 || json->nodes[values].type != CDX_JSON_ARRAY ||
        required < 0 || json->nodes[required].type != CDX_JSON_ARRAY) return 0;
    node = json->nodes[allowed].first;
    for (count = 0; node >= 0 && count < 3u && GetTickCount64() < deadline; ++count) {
        if (json->nodes[node].type != CDX_JSON_STRING || strcmp(json->nodes[node].string, encodings[count])) return 0;
        node = json->nodes[node].next;
    }
    if (count != 3u || node >= 0) return 0;
    node = json->nodes[required].first;
    for (count = 0; node >= 0 && count < 2u && GetTickCount64() < deadline; ++count) {
        if (json->nodes[node].type != CDX_JSON_STRING || strcmp(json->nodes[node].string, count ? "cwd" : "program")) return 0;
        node = json->nodes[node].next;
    }
    if (count != 2u || node >= 0) return 0;
    node = json->nodes[values].first;
    for (count = 0; node >= 0 && count < 8u && GetTickCount64() < deadline; ++count) {
        if (json->nodes[node].type != CDX_JSON_STRING) return 0;
        node = json->nodes[node].next;
    }
    return count == 8u && node < 0;
}

static int execution_template_schema(const cdx_json *json, int schema) {
    int fields = cdx_json_get(json, schema, "properties");
    int steps = cdx_json_get(json, fields, "steps");
    int minimum = cdx_json_get(json, steps, "minItems"), maximum = cdx_json_get(json, steps, "maxItems");
    int item = cdx_json_get(json, steps, "items");
    int step_fields = cdx_json_get(json, item, "properties");
    int extra = cdx_json_get(json, item, "additionalProperties");
    return cdx_json_get(json, schema, "required") < 0 && string_is(json, steps, "type", "array") &&
        string_is(json, cdx_json_get(json, fields, "auto_output_budget"), "type", "boolean") &&
        string_is(json, cdx_json_get(json, fields, "expect_stdout_line"), "type", "string") &&
        string_is(json, cdx_json_get(json, step_fields, "expect_stdout_line"), "type", "string") &&
        cdx_json_get(json, step_fields, "auto_output_budget") < 0 &&
        minimum >= 0 && json->nodes[minimum].number == 1 && maximum >= 0 && json->nodes[maximum].number == 8 &&
        extra >= 0 && json->nodes[extra].type == CDX_JSON_BOOL && !json->nodes[extra].boolean &&
        cdx_json_get(json, step_fields, "steps") < 0 &&
        program_fields_schema(json, fields, cdx_json_get(json, schema, "else")) &&
        program_fields_schema(json, step_fields, item);
}

static int decode_is(const cdx_json *data, const char *stream, const char *status) {
    return string_is(data, cdx_json_get(data, 0, stream), "status", status);
}

static int decode_fixture(wire_client *client, const char *program, const char *mode, const char *encoding,
                          unsigned id, cdx_json *data) {
    cdx_json_output args;
    int valid;
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, program, strlen(program));
    cdx_json_raw(&args, ",\"args\":["); cdx_json_quote(&args, mode, strlen(mode));
#ifdef _WIN32
    cdx_json_raw(&args, "],\"cwd\":\"C:/Windows\"");
#else
    cdx_json_raw(&args, "],\"cwd\":\"/tmp\"");
#endif
    if (encoding) {
        cdx_json_raw(&args, ",\"output_encoding\":");
        cdx_json_quote(&args, encoding, strlen(encoding));
    }
    cdx_json_raw(&args, ",\"timeout_ms\":2000,\"purpose\":\"核对输出编码\"}");
    memset(data, 0, sizeof(*data));
    valid = !args.failed && presentation_call(client, "execute_program", args.data, NULL, 0, "核对输出编码", id, data);
    cdx_json_output_free(&args);
    return valid && bool_is(data, "cleanup_complete", 1);
}

static void presentation_cases(wire_client *client, const char *program) {
    line_fixture *fixture = (line_fixture *)calloc(1, sizeof(*fixture));
    cdx_json data;
    cdx_json_output arguments;
    int valid;
    if (!fixture || !create_line_fixture(fixture, 2200, "one\ntwo\n", 8)) {
        record("presentation real fixture setup", 0); if (fixture) { remove_line_fixture(fixture); free(fixture); } return;
    }
    cdx_json_output_init(&arguments); cdx_json_raw(&arguments, "{\"path\":");
    cdx_json_quote(&arguments, fixture->utf8_path, strlen(fixture->utf8_path)); cdx_json_raw(&arguments, ",\"start_line\":2,\"line_count\":1}");
    valid = presentation_call(client, "read_file", arguments.data, "\"slice-token\"", 1, "第 2～2 行", 2200, &data);
    record("MCP file summary and progress retain exact read content", valid && string_is(&data, 0, "text", "two\n") && number_is(&data, "lines_returned", 1));
    cdx_json_free(&data); cdx_json_output_free(&arguments);
    valid = presentation_call(client, "tool_info", "{}", "9007199254740993", 1, "Cordonix", 2201, &data);
    record("MCP summary progress preserves exact numeric token", valid && string_is(&data, 0, "status", "ok")); cdx_json_free(&data);
    valid = presentation_call(client, "tool_info", "{}", "true", 0, "Cordonix", 2202, &data);
    record("MCP invalid progress token adds no notification", valid && string_is(&data, 0, "status", "ok")); cdx_json_free(&data);
    cdx_json_output_init(&arguments); cdx_json_raw(&arguments, "{\"program\":"); cdx_json_quote(&arguments, program, strlen(program));
    cdx_json_raw(&arguments, ",\"cwd\":");
#ifdef _WIN32
    cdx_json_raw(&arguments, "\"C:/Windows\"");
#else
    cdx_json_raw(&arguments, "\"/tmp\"");
#endif
    cdx_json_raw(&arguments, ",\"args\":[\"streams\"],\"purpose\":\"检查标准流\",\"timeout_ms\":2000,\"output_limit_bytes\":8192}");
    valid = presentation_call(client, "execute_program", arguments.data, "\"slice-token\"", 1, "用途：检查标准流", 2203, &data);
    record("MCP execution summary leads the JSON result and preserves process fields", valid && string_is(&data, 0, "status", "completed") &&
        string_is(&data, 0, "stdout", "stdout\r\n\n") && bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&data); cdx_json_output_free(&arguments);
    valid = presentation_call(client, "read_file", "{\"path\":false}", NULL, 0, "读取文件", 2204, &data);
    record("MCP presentation preserves validation errors", valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    valid = presentation_call(client, "execute_program", "{\"program\":\"gh.exe\",\"args\":[\"issue\",\"comment\",\"2101\",\"-R\",\"org/project\"]}",
        NULL, 0, "发布 Issue 评论 · org/project #2101", 2205, &data);
    record("MCP execution without a progress token still shows the requested action on failure",
        valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    valid = presentation_call(client, "execute_program",
        "{\"program\":\"docker.exe\",\"args\":[\"exec\",\"container\",\"secret\"],\"purpose\":\"核对容器进程\"}",
        "\"slice-token\"", 1, "在容器内执行命令 · 用途：核对容器进程", 2206, &data);
    record("MCP Docker summary agrees across progress, metadata and visible JSON without launching Docker",
        valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    cdx_json_output_init(&arguments); cdx_json_raw(&arguments, "{\"files\":[{\"path\":");
    cdx_json_quote(&arguments, fixture->utf8_path, strlen(fixture->utf8_path)); cdx_json_raw(&arguments, "}]}");
    valid = presentation_call(client, "read_files", arguments.data, "\"slice-token\"", 1, "批量读取 1 项", 2207, &data);
    record("MCP batch summary stays outside the operation byte budget", valid && number_is(&data, "completed", 1));
    cdx_json_free(&data); cdx_json_output_free(&arguments);
    valid = decode_fixture(client, program, "incompatible-lines", NULL, 2208, &data);
    record("MCP default UTF-8 retains incompatible stdout bytes and successful process status", valid &&
        string_is(&data, 0, "status", "encoding_error") && string_is(&data, 0, "process_status", "completed") &&
        number_is(&data, "exit_code", 0) && string_is(&data, 0, "failure_kind", "output_decoding") &&
        string_is(&data, 0, "stdout_base64", "5LitDQrW0M7ECm9r") && string_is(&data, 0, "stderr", "中\n") &&
        decode_is(&data, "stdout_decode", "encoding_error") && decode_is(&data, "stderr_decode", "ok"));
    cdx_json_free(&data);
    valid = decode_fixture(client, program, "incompatible-lines", "cp936", 2209, &data);
    record("MCP strict CP936 rejects UTF-8-only bytes in both streams without fallback", valid &&
        string_is(&data, 0, "status", "encoding_error") && string_is(&data, 0, "process_status", "completed") &&
        string_is(&data, 0, "stdout_base64", "5LitDQrW0M7ECm9r") && string_is(&data, 0, "stderr_base64", "5LitCg==") &&
        decode_is(&data, "stdout_decode", "encoding_error") && decode_is(&data, "stderr_decode", "encoding_error"));
    cdx_json_free(&data);
    valid = decode_fixture(client, program, "cp936-lines", "cp936", 2210, &data);
    {
        int failure = cdx_json_get(&data, 0, "failure_kind");
        /* C2 A9 represents 漏 in CP936 and © in UTF-8. */
        record("MCP explicit CP936 applies even to lines also valid in UTF-8", valid &&
            string_is(&data, 0, "status", "completed") && number_is(&data, "exit_code", 0) &&
            failure >= 0 && data.nodes[failure].type == CDX_JSON_NULL &&
            string_is(&data, 0, "stdout", "漏\r\n中文\nok") && string_is(&data, 0, "stderr", "中文\n") &&
            decode_is(&data, "stdout_decode", "ok") && decode_is(&data, "stderr_decode", "ok"));
    }
    cdx_json_free(&data);
    valid = decode_fixture(client, program, "broken-lines", "utf-8", 2211, &data);
    record("MCP failed process with broken output retains exit status and Base64", valid &&
        string_is(&data, 0, "status", "encoding_error") && string_is(&data, 0, "process_status", "failed") &&
        number_is(&data, "exit_code", 23) && string_is(&data, 0, "failure_kind", "exit_code") &&
        string_is(&data, 0, "stdout_base64", "b2sK/w==") && decode_is(&data, "stdout_decode", "encoding_error"));
    cdx_json_free(&data);
    remove_line_fixture(fixture); free(fixture);
}

static void process_snapshot_cases(wire_client *client) {
    cdx_json data;
    int valid;
#ifdef _WIN32
    int entries;
#endif
    valid = tool_call(client, "query_processes", "{\"max_entries\":8,\"timeout_ms\":10000,\"output_limit_bytes\":262144}", 5, &data);
#ifdef _WIN32
    entries = valid ? cdx_json_get(&data, 0, "entries") : -1;
    record("MCP process query returns a bounded Windows snapshot", valid &&
        (string_is(&data, 0, "status", "ok") || string_is(&data, 0, "status", "partial") || string_is(&data, 0, "status", "output_limit")) &&
        entries >= 0 && data.nodes[entries].type == CDX_JSON_ARRAY);
#else
    record("MCP process query is explicit on POSIX", valid && string_is(&data, 0, "status", "not_supported"));
#endif
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "query_processes", "{\"max_entries\":0}", 6, &data);
    record("MCP process query rejects zero max_entries", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
}

static void screenshot_cases(wire_client *client) {
    cdx_json data;
    int valid = tool_call(client, "screenshot", "{\"action\":\"list_windows\",\"max_entries\":3}", 2700, &data);
#ifdef _WIN32
    int windows = valid ? cdx_json_get(&data, 0, "windows") : -1;
    record("MCP screenshot lists bounded native windows", valid && string_is(&data, 0, "status", "ok") &&
        windows >= 0 && data.nodes[windows].type == CDX_JSON_ARRAY);
#else
    record("MCP screenshot reports the Linux boundary", valid && string_is(&data, 0, "status", "not_supported"));
#endif
    cdx_json_free(&data);
    valid = tool_call(client, "screenshot", "{\"target\":\"window\",\"window_handle\":123}", 2701, &data);
    record("MCP screenshot rejects invalid handle types before capture", valid && string_is(&data, 0, "status", "validation_error") && bool_is(&data, "written_to_disk", 0));
    cdx_json_free(&data);
#ifdef _WIN32
    {
        wchar_t temporary[32768], path[32768];
        char utf8[131072];
        cdx_json_output arguments, wire;
        HANDLE file;
        BYTE signature[8]; DWORD length = 0;
        static const BYTE png[] = {137, 80, 78, 71, 13, 10, 26, 10};
        valid = GetTempPathW(32768, temporary) > 0;
        (void)swprintf_s(path, 32768, L"%scdx-mcp-screenshot-%lu-%llu.png", temporary, GetCurrentProcessId(), GetTickCount64());
        valid = valid && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, utf8, sizeof(utf8), NULL, NULL) > 0;
        cdx_json_output_init(&arguments); cdx_json_raw(&arguments, "{\"target\":\"region\",\"x\":0,\"y\":0,\"width\":32,\"height\":24,\"path\":");
        cdx_json_quote(&arguments, utf8, strlen(utf8)); cdx_json_raw(&arguments, "}");
        valid = valid && tool_call(client, "screenshot", arguments.data, 2702, &data);
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        valid = valid && file != INVALID_HANDLE_VALUE && ReadFile(file, signature, sizeof(signature), &length, NULL) &&
            length == sizeof(signature) && !memcmp(signature, png, sizeof(png));
        record("MCP screenshot creates a real PNG and returns its dimensions", valid && string_is(&data, 0, "status", "ok") &&
            bool_is(&data, "written_to_disk", 1) && number_is(&data, "width", 32) && number_is(&data, "height", 24));
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file); cdx_json_free(&data);
        valid = tool_call(client, "screenshot", arguments.data, 2703, &data);
        record("MCP screenshot preserves existing files", valid && string_is(&data, 0, "status", "already_exists") && bool_is(&data, "written_to_disk", 0));
        cdx_json_free(&data); (void)DeleteFileW(path);
        cdx_json_output_init(&wire);
        cdx_json_raw(&wire, "{\"jsonrpc\":\"2.0\",\"id\":2704,\"method\":\"tools/call\",\"params\":{\"name\":\"screenshot\",\"arguments\":");
        cdx_json_raw(&wire, arguments.data); cdx_json_raw(&wire, "}}\n{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":2704}}\n");
        {
            cdx_json response;
            valid = wire_send(client, wire.data, wire.size) && wire_read(client, &response);
            memset(&data, 0, sizeof(data)); valid = valid && wire_tool_data(&response, &data);
            record("MCP screenshot cancellation is asynchronous and creates no file", valid && string_is(&data, 0, "status", "cancelled") &&
                bool_is(&data, "written_to_disk", 0) && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
            cdx_json_free(&response); cdx_json_free(&data);
        }
        cdx_json_output_free(&wire); cdx_json_output_free(&arguments);
    }
#endif
}

static void phone_cases(wire_client *client) {
    cdx_json data;
    int valid;
    valid = tool_call(client, "phone", "{\"action\":\"dial\",\"device_address\":\"001122334455\",\"recipient\":\"+15555550123\"}", 7, &data);
    record("MCP phone dial defaults to preview without Bluetooth IO", valid && string_is(&data, 0, "status", "preview") && bool_is(&data, "submitted", 0));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"sms_send\",\"device_address\":\"001122334455\",\"recipient\":\"123;ATA\",\"body\":\"test\"}", 8, &data);
    record("MCP phone rejects injected recipient before IO", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"read_code\",\"device_address\":\"001122334455\",\"message_handle\":\"0000000000000001\"}", 9, &data);
    record("MCP verification code read requires inbox snapshot", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"call_history\",\"device_address\":\"001122334455\",\"offset\":65536}", 704, &data);
    record("MCP call history rejects out-of-range pages before Bluetooth IO", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"app_notifications\",\"device_address\":\"001122334455\",\"timeout_ms\":0}", 705, &data);
    record("MCP application notification timeout is validated before BLE", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"pair\",\"device_address\":\"001122334455\"}", 701, &data);
    record("MCP pairing requires explicit submission before UI", valid && string_is(&data, 0, "status", "preview") && bool_is(&data, "submitted", 0));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"connect\",\"device_address\":\"001122334455\",\"connection_ttl_ms\":0}", 702, &data);
    record("MCP connection lease is validated before Bluetooth IO", valid && string_is(&data, 0, "status", "validation_error"));
    if (valid) cdx_json_free(&data);
    valid = tool_call(client, "phone", "{\"action\":\"connection_status\"}", 703, &data);
#ifdef _WIN32
    record("MCP owns an initially disconnected phone session", valid && string_is(&data, 0, "connection_state", "disconnected") && bool_is(&data, "connection_retained", 0));
#else
    record("MCP Linux connection status is explicitly unsupported", valid && string_is(&data, 0, "status", "not_supported"));
#endif
    if (valid) cdx_json_free(&data);
}

static void create_file_cases(wire_client *client, int pilot) {
    static const char content[] = "new \xe4\xb8\xad \"$(literal)\"\r\n";
    static const char encoded[] = "\xd6\xd0\r\n";
    static const char bom[] = "\xef\xbb\xbf" "new\n";
    static const struct { const char *name, *options, *hint; } invalid[] = {
        {"create_file identifies text/content typo before writing", ",\"text\":\"new\",\"encoding\":\"utf-8\"", "rename 'text' to 'content'"},
        {"create_file identifies missing content before writing", "", "'content' is required"},
        {"create_file identifies numeric content before writing", ",\"content\":42", "'content' is required"},
        {"create_file identifies null content before writing", ",\"content\":null", "'content' is required"},
        {"create_file identifies non-string encoding before writing", ",\"content\":\"new\",\"encoding\":null", "'encoding' must be a string"},
        {"create_file identifies unsupported encoding before writing", ",\"content\":\"new\",\"encoding\":\"utf8\"", "Unsupported 'encoding'"},
        {"create_file identifies auto encoding before writing", ",\"content\":\"new\",\"encoding\":\"auto\"", "'encoding' cannot be 'auto'"}
    };
    line_fixture *fixtures = (line_fixture *)calloc(2, sizeof(*fixtures));
    cdx_json data;
    char hash[65] = {0};
    unsigned i, id = 740, count = pilot ? 1u : (unsigned)(sizeof(invalid) / sizeof(invalid[0]));
    int valid, node, all;
    if (!fixtures) { record("create_file fixture allocation", 0); return; }
    if (!create_line_fixture(&fixtures[0], 740, "", 0) ||
        !create_line_fixture(&fixtures[1], 741, "", 0)) {
        record("create_file fixture setup", 0); goto done;
    }
    remove_line_fixture(&fixtures[0]); remove_line_fixture(&fixtures[1]);
    for (i = 0; i < count && GetTickCount64() < deadline; ++i) {
        valid = call_file_tool(client, "create_file", &fixtures[0], invalid[i].options, id++, &data);
        fixtures[0].owned = valid && bool_is(&data, "written_to_disk", 1);
        node = valid ? cdx_json_get(&data, 0, "message") : -1;
        all = valid && string_is(&data, 0, "status", "validation_error") && node >= 0 &&
            data.nodes[node].type == CDX_JSON_STRING && strstr(data.nodes[node].string, invalid[i].hint) &&
            (strstr(invalid[i].options, "auto") || !strstr(data.nodes[node].string, "auto"));
        cdx_json_free(&data);
        valid = call_file_tool(client, "read_file", &fixtures[0], "", id++, &data);
        record(invalid[i].name, all && valid && string_is(&data, 0, "status", "not_found"));
        cdx_json_free(&data);
        remove_line_fixture(&fixtures[0]);
    }
    record("create_file diagnostic cases finish within deadline", i == count);
    if (pilot) goto done;
    valid = tool_call(client, "create_file", "{\"content\":\"new\",\"encoding\":\"utf-8\"}", id++, &data);
    node = valid ? cdx_json_get(&data, 0, "message") : -1;
    record("create_file identifies missing path", valid && string_is(&data, 0, "status", "validation_error") &&
        node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strstr(data.nodes[node].string, "'path'") &&
        !strstr(data.nodes[node].string, "encoding"));
    cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[0], ",\"content\":\"\"", id++, &data);
    fixtures[0].owned = valid && bool_is(&data, "written_to_disk", 1);
    record("create_file empty UTF8 file is written", fixtures[0].owned && string_is(&data, 0, "status", "ok") &&
           number_is(&data, "bytes", 0) && bool_is(&data, "cleanup_complete", 1) && file_equals(fixtures[0].path, ""));
    cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[0], ",\"content\":\"replacement\"", id++, &data);
    record("create_file never overwrites an existing file", valid && string_is(&data, 0, "status", "already_exists") &&
           bool_is(&data, "written_to_disk", 0) && bool_is(&data, "cleanup_complete", 1) && file_equals(fixtures[0].path, ""));
    cdx_json_free(&data); remove_line_fixture(&fixtures[0]);

    valid = call_file_tool(client, "create_file", &fixtures[0],
                           ",\"content\":\"new \u4e2d \\\"$(literal)\\\"\\r\\n\"", id++, &data);
    fixtures[0].owned = valid && bool_is(&data, "written_to_disk", 1);
    node = valid ? cdx_json_get(&data, 0, "disk_sha256") : -1;
    all = node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 64;
    if (all) memcpy(hash, data.nodes[node].string, sizeof(hash));
    record("create_file preserves Unicode quotes literals and CRLF", fixtures[0].owned && all &&
           string_is(&data, 0, "status", "ok") && string_is(&data, 0, "encoding", "utf-8") &&
           number_is(&data, "bytes", sizeof(content) - 1u) && file_equals(fixtures[0].path, content));
    cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"raw\":true", id++, &data);
    record("created file reads through native disk API with matching hash", valid && string_is(&data, 0, "status", "ok") &&
           string_is(&data, 0, "text", content) && string_is(&data, 0, "memory_sha256", hash));
    cdx_json_free(&data);

    valid = call_file_tool(client, "create_file", &fixtures[1], ",\"content\":\"\\ud83d\\ude00\",\"encoding\":\"cp936\"", id++, &data);
    all = valid && string_is(&data, 0, "status", "encoding_error") && bool_is(&data, "written_to_disk", 0);
    cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], "", id++, &data);
    record("create_file rejects lossy encoding before file creation", all && valid && string_is(&data, 0, "status", "not_found"));
    cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[1], ",\"content\":\"\u4e2d\\r\\n\",\"encoding\":\"gbk\"", id++, &data);
    fixtures[1].owned = valid && bool_is(&data, "written_to_disk", 1);
    record("create_file GBK alias writes exact CP936 bytes", fixtures[1].owned && string_is(&data, 0, "status", "ok") &&
           number_is(&data, "bytes", sizeof(encoded) - 1u) && file_equals(fixtures[1].path, encoded));
    cdx_json_free(&data); remove_line_fixture(&fixtures[1]);
    valid = call_file_tool(client, "create_file", &fixtures[1], ",\"content\":\"new\\n\",\"encoding\":\"utf-8-bom\"", id++, &data);
    fixtures[1].owned = valid && bool_is(&data, "written_to_disk", 1);
    record("create_file UTF8 BOM uses declared bytes", fixtures[1].owned && string_is(&data, 0, "status", "ok") &&
           number_is(&data, "bytes", sizeof(bom) - 1u) && file_equals(fixtures[1].path, bom));
    cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[1], ",\"content\":\"new\",\"encoding\":\"auto\"", id++, &data);
    all = valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[1], ",\"content\":42", id++, &data);
    all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &fixtures[1], "", id++, &data);
    record("create_file validates content and explicit encoding at boundary", all && valid &&
           string_is(&data, 0, "status", "validation_error") && file_equals(fixtures[1].path, bom));
    cdx_json_free(&data);
done:
    remove_line_fixture(&fixtures[0]); remove_line_fixture(&fixtures[1]); free(fixtures);
}

static int page_is(const cdx_json *json, const char *text, unsigned start, unsigned lines,
                   unsigned next, int eof, int truncated, const char *source) {
    int node = cdx_json_get(json, 0, "next_line");
    int hash = cdx_json_get(json, 0, "memory_sha256");
    return string_is(json, 0, "status", "ok") && string_is(json, 0, "text", text) &&
        number_is(json, "start_line", start) && number_is(json, "lines_returned", lines) &&
        (next ? number_is(json, "next_line", next) : node >= 0 && json->nodes[node].type == CDX_JSON_NULL) &&
        bool_is(json, "eof", eof) && bool_is(json, "truncated", truncated) &&
        string_is(json, 0, "source", source) && hash >= 0 && json->nodes[hash].type == CDX_JSON_STRING &&
        strlen(json->nodes[hash].string) == 64;
}

static void mixed_edit_cases(wire_client *client) {
    static const char original[] = "old\r\ndrop\nkeep\r\n";
    line_fixture *fixture = (line_fixture *)calloc(1, sizeof(*fixture));
    cdx_json data;
    char arguments[512], hash[65];
    int valid, node;
    unsigned long long document_id = 0;
    if (!fixture) { record("mixed edit fixture allocated", 0); return; }
    if (!create_line_fixture(fixture, 6800, original, sizeof(original) - 1u)) {
        record("mixed edit fixture created", 0);
        goto done;
    }
    valid = call_file_tool(client, "workspace_open", fixture, "", 6800, &data);
    node = valid ? cdx_json_get(&data, 0, "document_id") : -1;
    if (node >= 0 && data.nodes[node].type == CDX_JSON_NUMBER) document_id = (unsigned long long)data.nodes[node].number;
    node = valid ? cdx_json_get(&data, 0, "memory_sha256") : -1;
    valid = valid && document_id && node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 64;
    if (valid) memcpy(hash, data.nodes[node].string, sizeof(hash));
    cdx_json_free(&data);
    if (!valid) { record("mixed edit opens current revision", 0); goto done; }
    (void)snprintf(arguments, sizeof(arguments),
        "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\"}", document_id, hash);
    record("MCP mixed edit requires opt-in", tool_result_is_error(client, "workspace_edit", arguments, 6801, "mixed_eol"));
    (void)snprintf(arguments, sizeof(arguments),
        "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"preserve_mixed_eol\":1}", document_id, hash);
    record("MCP mixed edit flag requires a boolean", tool_result_is_error(client, "workspace_edit", arguments, 6802, "validation_error"));
    (void)snprintf(arguments, sizeof(arguments),
        "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"preserve_mixed_eol\":true}", document_id, hash);
    valid = tool_call(client, "workspace_edit", arguments, 6803, &data);
    record("MCP mixed single edit previews", valid && string_is(&data, 0, "status", "preview") &&
           string_is(&data, 0, "memory_sha256", hash) && bool_is(&data, "dirty_in_memory", 0));
    cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments),
        "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"preserve_mixed_eol\":true,\"dry_run\":false,"
        "\"edits\":[{\"old\":\"old\",\"new\":\"new\"},{\"old\":\"drop\\n\",\"new\":\"\"}]}", document_id, hash);
    valid = tool_call(client, "workspace_edit", arguments, 6804, &data);
    record("MCP mixed batch applies in memory", valid && string_is(&data, 0, "status", "ok") &&
           number_is(&data, "completed_edits", 2) && bool_is(&data, "dirty_in_memory", 1) && file_equals(fixture->path, original));
    cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"raw\":true}", document_id);
    valid = tool_call(client, "workspace_read", arguments, 6805, &data);
    record("MCP mixed batch updates EOL metadata", valid && string_is(&data, 0, "text", "new\r\nkeep\r\n") &&
           string_is(&data, 0, "eol", "crlf"));
    cdx_json_free(&data);
done:
    if (document_id) {
        (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"discard\":true}", document_id);
        valid = tool_call(client, "workspace_close", arguments, 6806, &data);
        record("MCP mixed edit discard preserves disk", valid && string_is(&data, 0, "status", "ok") && file_equals(fixture->path, original));
        cdx_json_free(&data);
    }
    remove_line_fixture(fixture);
    free(fixture);
}

static void line_read_cases(wire_client *client) {
    static const char mixed[] = "first\r\n\r\n\xe4\xb8\xad\nthird\rfourth";
    static const unsigned char cp936[] = {0xd6, 0xd0, 0xce, 0xc4, 13, 10, 'T'};
    static const unsigned char utf16be[] = {0xfe, 0xff, 0x4e, 0x2d, 0, 13, 0, 10, 0, 'T'};
    static const unsigned char utf8bom[] = {0xef, 0xbb, 0xbf, 'A', 10, 'B', 10};
    line_fixture *fixtures = (line_fixture *)calloc(8, sizeof(*fixtures));
    char large[8192], expected[2048], arguments[256], original_hash[65];
    size_t used = 0, wanted = 0;
    unsigned i, id = 100;
    unsigned long long document_id = 0;
    cdx_json data;
    int valid, node, all;
    if (!fixtures) { record("line read fixtures allocated", 0); return; }
    for (i = 0; i < 950 && GetTickCount64() < deadline; ++i) { memcpy(large + used, "skip\n", 5); used += 5; }
    if (i != 950) goto fixture_failure;
    memcpy(large + used, "begin\n", 6); used += 6;
    memcpy(expected + wanted, "begin\n", 6); wanted += 6;
    for (i = 0; i < 243 && GetTickCount64() < deadline; ++i) {
        memcpy(large + used, "take\n", 5); used += 5;
        memcpy(expected + wanted, "take\n", 5); wanted += 5;
    }
    if (i != 243) goto fixture_failure;
    memcpy(large + used, "last\nend\n", 9); used += 9;
    memcpy(expected + wanted, "last\n", 5); wanted += 5; expected[wanted] = 0;
    if (!create_line_fixture(&fixtures[0], 0, large, used) ||
        !create_line_fixture(&fixtures[1], 1, mixed, sizeof(mixed) - 1u) ||
        !create_line_fixture(&fixtures[2], 2, "", 0) ||
        !create_line_fixture(&fixtures[3], 3, cp936, sizeof(cp936)) ||
        !create_line_fixture(&fixtures[4], 4, utf16be, sizeof(utf16be)) ||
        !create_line_fixture(&fixtures[5], 5, utf8bom, sizeof(utf8bom)) ||
        !create_line_fixture(&fixtures[6], 6, "one\n", 4) ||
        !create_line_fixture(&fixtures[7], 7, "old\nkeep\n", 9)) goto fixture_failure;

    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"start_line\":951,\"line_count\":245", id++, &data);
    record("read_file line 951 returns 245 exact lines", valid && page_is(&data, expected, 951, 245, 1196, 0, 0, "disk") &&
           bool_is(&data, "dirty_in_memory", 0) && string_is(&data, 0, "encoding", "utf-8") && string_is(&data, 0, "eol", "lf"));
    cdx_json_free(&data);

    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"start_line\":2,\"line_count\":3", id++, &data);
    record("read_file preserves mixed EOL and empty lines", valid && page_is(&data, "\r\n\xe4\xb8\xad\nthird\r", 2, 3, 5, 0, 0, "disk") && string_is(&data, 0, "eol", "mixed"));
    cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"start_line\":5", id++, &data);
    record("read_file includes unterminated final line", valid && page_is(&data, "fourth", 5, 1, 0, 1, 0, "disk"));
    cdx_json_free(&data);

    valid = call_file_tool(client, "read_file", &fixtures[6], "", id++, &data);
    all = valid && page_is(&data, "one\n", 1, 1, 0, 1, 0, "disk"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[6], ",\"start_line\":2", id++, &data);
    all = all && valid && page_is(&data, "", 2, 0, 0, 1, 0, "disk"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[6], ",\"start_line\":99", id++, &data);
    record("read_file trailing newline and beyond EOF", all && valid && page_is(&data, "", 99, 0, 0, 1, 0, "disk"));
    cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[2], "", id++, &data);
    record("read_file empty file has zero lines", valid && page_is(&data, "", 1, 0, 0, 1, 0, "disk")); cdx_json_free(&data);

    valid = call_file_tool(client, "read_file", &fixtures[3], ",\"encoding\":\"cp936\",\"line_count\":1", id++, &data);
    record("read_file explicit CP936 line decoding", valid && page_is(&data, "\xe4\xb8\xad\xe6\x96\x87\r\n", 1, 1, 2, 0, 0, "disk") &&
           string_is(&data, 0, "encoding", "cp936") && string_is(&data, 0, "eol", "crlf")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[4], ",\"start_line\":2", id++, &data);
    record("read_file recognizes UTF16BE BOM", valid && page_is(&data, "T", 2, 1, 0, 1, 0, "disk") && string_is(&data, 0, "encoding", "utf-16be")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[5], "", id++, &data);
    record("read_file removes UTF8 BOM from text", valid && page_is(&data, "A\nB\n", 1, 2, 0, 1, 0, "disk") && string_is(&data, 0, "encoding", "utf-8-bom")); cdx_json_free(&data);

    valid = call_file_tool(client, "read_file", &fixtures[3], "", id++, &data);
    all = valid && string_is(&data, 0, "status", "encoding_error"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"encoding\":\"unsupported\"", id++, &data);
    record("read_file rejects guessed and unknown encoding", all && valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    {
        static const char *const invalid[] = {",\"start_line\":0", ",\"line_count\":0", ",\"line_count\":1001", ",\"max_bytes\":0", ",\"max_bytes\":262145"};
        all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            valid = call_file_tool(client, "read_file", &fixtures[1], invalid[i], id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        record("read_file validates line and byte bounds", all && i == sizeof(invalid) / sizeof(invalid[0]));
    }

    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"line_count\":5,\"max_bytes\":7", id++, &data);
    all = valid && page_is(&data, "first\r\n", 1, 1, 2, 0, 1, "disk"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"start_line\":2,\"max_bytes\":2", id++, &data);
    record("read_file byte budget keeps whole line pages", all && valid && page_is(&data, "\r\n", 2, 1, 3, 0, 1, "disk")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"start_line\":3,\"max_bytes\":3", id++, &data);
    record("read_file oversized first line is not split", valid && string_is(&data, 0, "status", "line_too_long")); cdx_json_free(&data);

    valid = call_file_tool(client, "workspace_open", &fixtures[7], "", id++, &data);
    node = valid ? cdx_json_get(&data, 0, "document_id") : -1;
    if (node >= 0 && data.nodes[node].type == CDX_JSON_NUMBER) document_id = (unsigned long long)data.nodes[node].number;
    node = valid ? cdx_json_get(&data, 0, "memory_sha256") : -1;
    all = valid && document_id && node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 64;
    if (all) memcpy(original_hash, data.nodes[node].string, sizeof(original_hash));
    cdx_json_free(&data);
    if (!all) { record("line workspace fixture opens", 0); goto cleanup; }
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"start_line\":1,\"offset\":0}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"max_bytes\":10,\"limit\":10}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    record("workspace line mode rejects byte mode mixing", all && valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);

    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"dry_run\":false}", document_id, original_hash);
    valid = tool_call(client, "workspace_edit", arguments, id++, &data);
    all = valid && string_is(&data, 0, "status", "ok"); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"line_count\":1}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = all && valid && page_is(&data, "new\n", 1, 1, 2, 0, 0, "memory") && bool_is(&data, "dirty_in_memory", 1) && !string_is(&data, 0, "memory_sha256", original_hash); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[7], ",\"line_count\":1", id++, &data);
    record("memory line reads and disk snapshots stay separate", all && valid && page_is(&data, "old\n", 1, 1, 2, 0, 0, "disk") && bool_is(&data, "dirty_in_memory", 0) && string_is(&data, 0, "memory_sha256", original_hash)); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"discard\":true}", document_id);
    valid = tool_call(client, "workspace_close", arguments, id++, &data); cdx_json_free(&data);
    if (valid) document_id = 0;

    all = write_line_fixture(&fixtures[7], "disk\nkeep\n", 10, 0);
    valid = call_file_tool(client, "read_file", &fixtures[7], ",\"line_count\":1", id++, &data);
    record("read_file refreshes disk without a memory cache", all && valid && page_is(&data, "disk\n", 1, 1, 2, 0, 0, "disk") && !string_is(&data, 0, "memory_sha256", original_hash)); cdx_json_free(&data);
    all = 1;
    for (i = 0; i < 17 && GetTickCount64() < deadline; ++i) {
        line_fixture one = {0};
        if (!create_line_fixture(&one, 100 + i, "x\n", 2)) { remove_line_fixture(&one); all = 0; break; }
        valid = call_file_tool(client, "read_file", &one, "", id++, &data);
        all = all && valid && page_is(&data, "x\n", 1, 1, 0, 1, 0, "disk"); cdx_json_free(&data);
        remove_line_fixture(&one);
    }
    record("read_file does not consume workspace document slots", all && i == 17);
    goto cleanup;

fixture_failure:
    record("line read fixtures created", 0);
cleanup:
    if (document_id) {
        (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"discard\":true}", document_id);
        (void)tool_call(client, "workspace_close", arguments, id++, &data); cdx_json_free(&data);
    }
    for (i = 0; i < 8; ++i) remove_line_fixture(&fixtures[i]);
    free(fixtures);
}

static int whole_text_is(const cdx_json *json, const char *text, unsigned start, unsigned lines,
                         const char *source, const char *mode, int dirty) {
    return page_is(json, text, start, lines, 0, 1, 0, source) &&
        string_is(json, 0, "mode", mode) && bool_is(json, "dirty_in_memory", dirty);
}

static int whole_text_limit_is(const cdx_json *json, unsigned required, unsigned limit) {
    return string_is(json, 0, "status", "output_limit") && number_is(json, "bytes_required", required) &&
        number_is(json, "max_bytes", limit) && cdx_json_get(json, 0, "text") < 0;
}

static void tail_raw_cases(wire_client *client) {
    static const char mixed[] = "head\r\n\r\n\xe4\xb8\xad\nthird\rfourth";
    static const unsigned char cp936[] = {0xd6, 0xd0, 0xce, 0xc4, 13, 10, 'T'};
    static const unsigned char utf16be[] = {0xfe, 0xff, 0x4e, 0x2d, 0, 13, 0, 10, 0, 'T'};
    static const unsigned char utf8bom[] = {0xef, 0xbb, 0xbf, 'A', 10, 'B', 10};
    static const char *const invalid_modes[] = {
        ",\"tail_lines\":1,\"start_line\":1", ",\"tail_lines\":1,\"line_count\":1",
        ",\"tail_lines\":1,\"offset\":0", ",\"tail_lines\":1,\"limit\":10",
        ",\"raw\":true,\"tail_lines\":1", ",\"raw\":true,\"start_line\":1",
        ",\"raw\":true,\"line_count\":1", ",\"raw\":true,\"offset\":0", ",\"raw\":true,\"limit\":10"
    };
    line_fixture *fixtures = (line_fixture *)calloc(7, sizeof(*fixtures));
    char large[8192], tail[512], arguments[256], original_hash[65];
    size_t used = 0, tail_size = 0;
    unsigned i, id = 300;
    unsigned long long document_id = 0;
    cdx_json data;
    int valid, node, all;
    if (!fixtures) { record("tail/raw fixtures allocated", 0); return; }
    for (i = 0; i < 1001 && GetTickCount64() < deadline; ++i) { memcpy(large + used, "skip\n", 5); used += 5; }
    if (i != 1001) goto fixture_failure;
    memcpy(tail + tail_size, "begin\n", 6); tail_size += 6;
    for (i = 0; i < 53 && GetTickCount64() < deadline; ++i) { memcpy(tail + tail_size, "take\n", 5); tail_size += 5; }
    if (i != 53) goto fixture_failure;
    memcpy(tail + tail_size, "last\n", 5); tail_size += 5; tail[tail_size] = 0;
    memcpy(large + used, tail, tail_size); used += tail_size; large[used] = 0;
    if (!create_line_fixture(&fixtures[0], 200, large, used) ||
        !create_line_fixture(&fixtures[1], 201, mixed, sizeof(mixed) - 1u) ||
        !create_line_fixture(&fixtures[2], 202, "", 0) ||
        !create_line_fixture(&fixtures[3], 203, cp936, sizeof(cp936)) ||
        !create_line_fixture(&fixtures[4], 204, utf16be, sizeof(utf16be)) ||
        !create_line_fixture(&fixtures[5], 205, utf8bom, sizeof(utf8bom)) ||
        !create_line_fixture(&fixtures[6], 206, "head\nold\n", 9)) goto fixture_failure;

    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"tail_lines\":55", id++, &data);
    record("read_file tail55 returns exact last 55 lines", valid && whole_text_is(&data, tail, 1002, 55, "disk", "tail", 0) &&
           string_is(&data, 0, "eol", "lf") && string_is(&data, 0, "encoding", "utf-8")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"tail_lines\":55", id++, &data);
    record("read_file tail above count returns whole document", valid && whole_text_is(&data, mixed, 1, 5, "disk", "tail", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[1], ",\"tail_lines\":4", id++, &data);
    record("read_file tail preserves empty mixed EOL final line", valid && whole_text_is(&data, "\r\n\xe4\xb8\xad\nthird\rfourth", 2, 4, "disk", "tail", 0) && string_is(&data, 0, "eol", "mixed")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[2], ",\"tail_lines\":55", id++, &data);
    all = valid && whole_text_is(&data, "", 1, 0, "disk", "tail", 0); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[5], ",\"tail_lines\":1", id++, &data);
    record("read_file tail handles empty and trailing newline", all && valid && whole_text_is(&data, "B\n", 2, 1, "disk", "tail", 0) && string_is(&data, 0, "encoding", "utf-8-bom")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"tail_lines\":55,\"max_bytes\":275", id++, &data);
    all = valid && whole_text_limit_is(&data, 276, 275); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"tail_lines\":55,\"max_bytes\":276", id++, &data);
    record("read_file tail budget fails whole then accepts increase", all && valid && whole_text_is(&data, tail, 1002, 55, "disk", "tail", 0)); cdx_json_free(&data);

    valid = call_file_tool(client, "read_file", &fixtures[0], ",\"raw\":true", id++, &data);
    record("read_file raw returns all 1056 lines", valid && whole_text_is(&data, large, 1, 1056, "disk", "raw", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[2], ",\"raw\":true", id++, &data);
    record("read_file raw empty document has zero lines", valid && whole_text_is(&data, "", 1, 0, "disk", "raw", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[3], ",\"raw\":true,\"encoding\":\"cp936\"", id++, &data);
    all = valid && whole_text_is(&data, "\xe4\xb8\xad\xe6\x96\x87\r\nT", 1, 2, "disk", "raw", 0) && string_is(&data, 0, "encoding", "cp936"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[4], ",\"raw\":true", id++, &data);
    all = all && valid && whole_text_is(&data, "\xe4\xb8\xad\r\nT", 1, 2, "disk", "raw", 0) && string_is(&data, 0, "encoding", "utf-16be"); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[5], ",\"raw\":true", id++, &data);
    record("read_file raw preserves decoded encodings without BOM", all && valid && whole_text_is(&data, "A\nB\n", 1, 2, "disk", "raw", 0) && string_is(&data, 0, "encoding", "utf-8-bom")); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[3], ",\"raw\":true,\"encoding\":\"cp936\",\"max_bytes\":8", id++, &data);
    all = valid && whole_text_limit_is(&data, 9, 8); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[3], ",\"raw\":true,\"encoding\":\"cp936\",\"max_bytes\":9", id++, &data);
    record("read_file raw budget uses decoded UTF8 bytes", all && valid && whole_text_is(&data, "\xe4\xb8\xad\xe6\x96\x87\r\nT", 1, 2, "disk", "raw", 0)); cdx_json_free(&data);
    all = 1;
    for (i = 0; i < sizeof(invalid_modes) / sizeof(invalid_modes[0]) && GetTickCount64() < deadline; ++i) {
        valid = call_file_tool(client, "read_file", &fixtures[1], invalid_modes[i], id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    }
    record("read_file rejects conflicting raw tail line byte modes", all && i == sizeof(invalid_modes) / sizeof(invalid_modes[0]));
    {
        static const char *const invalid[] = {
            ",\"tail_lines\":0", ",\"tail_lines\":1001", ",\"tail_lines\":-1", ",\"tail_lines\":1.5",
            ",\"tail_lines\":\"2\"", ",\"tail_lines\":true", ",\"raw\":1", ",\"raw\":\"true\"", ",\"raw\":null"
        };
        all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            valid = call_file_tool(client, "read_file", &fixtures[1], invalid[i], id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        record("read_file validates tail bounds and raw boolean", all && i == sizeof(invalid) / sizeof(invalid[0]));
    }

    valid = call_file_tool(client, "workspace_open", &fixtures[6], "", id++, &data);
    node = valid ? cdx_json_get(&data, 0, "document_id") : -1;
    if (node >= 0 && data.nodes[node].type == CDX_JSON_NUMBER) document_id = (unsigned long long)data.nodes[node].number;
    node = valid ? cdx_json_get(&data, 0, "memory_sha256") : -1;
    all = valid && document_id && node >= 0 && data.nodes[node].type == CDX_JSON_STRING && strlen(data.nodes[node].string) == 64;
    if (all) memcpy(original_hash, data.nodes[node].string, sizeof(original_hash));
    cdx_json_free(&data);
    if (!all) { record("tail/raw workspace fixture opens", 0); goto cleanup; }
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"expected_sha256\":\"%s\",\"old\":\"old\",\"new\":\"new\",\"dry_run\":false}", document_id, original_hash);
    valid = tool_call(client, "workspace_edit", arguments, id++, &data);
    all = valid && string_is(&data, 0, "status", "ok"); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"raw\":true,\"max_bytes\":8}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = all && valid && whole_text_limit_is(&data, 9, 8); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"raw\":true}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = all && valid && whole_text_is(&data, "head\nnew\n", 1, 2, "memory", "raw", 1) && !string_is(&data, 0, "memory_sha256", original_hash); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[6], ",\"raw\":true", id++, &data);
    record("workspace raw returns dirty memory distinct from disk", all && valid && whole_text_is(&data, "head\nold\n", 1, 2, "disk", "raw", 0) && string_is(&data, 0, "memory_sha256", original_hash)); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"tail_lines\":1,\"max_bytes\":3}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = valid && whole_text_limit_is(&data, 4, 3); cdx_json_free(&data);
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"tail_lines\":1}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    all = all && valid && whole_text_is(&data, "new\n", 2, 1, "memory", "tail", 1) && !string_is(&data, 0, "memory_sha256", original_hash); cdx_json_free(&data);
    valid = call_file_tool(client, "read_file", &fixtures[6], ",\"tail_lines\":1", id++, &data);
    record("workspace tail returns dirty memory distinct from disk", all && valid && whole_text_is(&data, "old\n", 2, 1, "disk", "tail", 0) && string_is(&data, 0, "memory_sha256", original_hash)); cdx_json_free(&data);
    all = 1;
    for (i = 0; i < sizeof(invalid_modes) / sizeof(invalid_modes[0]) && GetTickCount64() < deadline; ++i) {
        (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu%s}", document_id, invalid_modes[i]);
        valid = tool_call(client, "workspace_read", arguments, id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    }
    (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"raw\":false,\"line_count\":1}", document_id);
    valid = tool_call(client, "workspace_read", arguments, id++, &data);
    record("workspace validates modes and raw false selects lines", all && i == sizeof(invalid_modes) / sizeof(invalid_modes[0]) && valid &&
           page_is(&data, "head\n", 1, 1, 2, 0, 0, "memory") && string_is(&data, 0, "mode", "lines") && bool_is(&data, "dirty_in_memory", 1)); cdx_json_free(&data);
    goto cleanup;

fixture_failure:
    record("tail/raw fixtures created", 0);
cleanup:
    if (document_id) {
        (void)snprintf(arguments, sizeof(arguments), "{\"document_id\":%llu,\"discard\":true}", document_id);
        (void)tool_call(client, "workspace_close", arguments, id++, &data); cdx_json_free(&data);
    }
    for (i = 0; i < 7; ++i) remove_line_fixture(&fixtures[i]);
    free(fixtures);
}

static int filesystem_root(line_fixture *fixture) {
#ifdef _WIN32
    wchar_t *tail;
    if (!GetModuleFileNameW(NULL, fixture->path, _countof(fixture->path))) return 0;
    tail = wcsrchr(fixture->path, L'\\');
    if (!tail || swprintf_s(tail + 1, _countof(fixture->path) - (size_t)(tail + 1 - fixture->path),
                           L"cdx-fs-%lu \x4e2d\x6587 \x7a7a\x683c", (unsigned long)GetCurrentProcessId()) < 0) return 0;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, fixture->path, -1, fixture->utf8_path,
                             sizeof(fixture->utf8_path), NULL, NULL)) return 0;
    fixture->owned = CreateDirectoryW(fixture->path, NULL) != 0;
#else
    char *tail;
    ssize_t size = readlink("/proc/self/exe", fixture->path, sizeof(fixture->path) - 1u);
    int written;
    size_t capacity;
    if (size < 0) return 0;
    fixture->path[size] = 0;
    tail = strrchr(fixture->path, '/');
    if (!tail) return 0;
    capacity = sizeof(fixture->path) - (size_t)(tail + 1 - fixture->path);
    written = snprintf(tail + 1, capacity, "cdx-fs-%ld \xe4\xb8\xad\xe6\x96\x87 \xe7\xa9\xba\xe6\xa0\xbc", (long)getpid());
    if (written < 0 || (size_t)written >= capacity) return 0;
    memcpy(fixture->utf8_path, fixture->path, strlen(fixture->path) + 1u);
    fixture->owned = mkdir(fixture->path, 0700) == 0;
#endif
    return fixture->owned;
}

static int filesystem_child(line_fixture *fixture, const line_fixture *root, const char *name) {
    int written = snprintf(fixture->utf8_path, sizeof(fixture->utf8_path), "%s%s%s", root->utf8_path,
#ifdef _WIN32
                           "\\",
#else
                           "/",
#endif
                           name);
    if (written < 0 || (size_t)written >= sizeof(fixture->utf8_path)) return 0;
#ifdef _WIN32
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, fixture->utf8_path, -1,
                                fixture->path, _countof(fixture->path)) != 0;
#else
    if ((size_t)written >= sizeof(fixture->path)) return 0;
    memcpy(fixture->path, fixture->utf8_path, (size_t)written + 1u);
    return 1;
#endif
}

static int make_fixture_directory(line_fixture *fixture) {
#ifdef _WIN32
    fixture->owned = CreateDirectoryW(fixture->path, NULL) != 0;
#else
    fixture->owned = mkdir(fixture->path, 0700) == 0;
#endif
    return fixture->owned;
}

static void remove_fixture_directory(line_fixture *fixture) {
    if (!fixture->owned) return;
#ifdef _WIN32
    (void)RemoveDirectoryW(fixture->path);
#else
    (void)rmdir(fixture->path);
#endif
    fixture->owned = 0;
}

static void create_directory_cases(wire_client *client) {
    line_fixture *paths = (line_fixture *)calloc(8, sizeof(*paths));
    cdx_json data;
    unsigned i, id = 2600;
    int valid, all;
    if (!paths) { record("create_directory fixture allocation", 0); return; }
    if (!filesystem_root(&paths[0]) || !filesystem_child(&paths[1], &paths[0], "new \xe4\xb8\xad\xe6\x96\x87 directory") ||
        !filesystem_child(&paths[2], &paths[0], "parent") || !filesystem_child(&paths[3], &paths[2], "leaf") ||
        !filesystem_child(&paths[4], &paths[0], "file.txt") || !filesystem_child(&paths[5], &paths[4], "blocked") ||
        !filesystem_child(&paths[7], &paths[3], "new.txt")) {
        record("create_directory fixture setup", 0); goto cleanup;
    }
    valid = call_file_tool(client, "create_directory", &paths[1], "", id++, &data);
    paths[1].owned = valid && bool_is(&data, "created", 1);
    record("MCP creates a Unicode spaced directory and returns its absolute path", paths[1].owned &&
        string_is(&data, 0, "status", "ok") && string_is(&data, 0, "path", paths[1].utf8_path) &&
        string_is(&data, 0, "type", "directory") && number_is(&data, "directories_created", 1)); cdx_json_free(&data);
    valid = call_file_tool(client, "resolve_path", &paths[1], "", id++, &data);
    record("created directory reads back through resolve_path", valid && string_is(&data, 0, "status", "ok") &&
        string_is(&data, 0, "type", "directory")); cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[1], "", id++, &data);
    record("MCP existing directory defaults to already_exists", valid && string_is(&data, 0, "status", "already_exists") &&
        bool_is(&data, "created", 0) && number_is(&data, "directories_created", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[1], ",\"exist_ok\":true", id++, &data);
    record("MCP exist_ok reports success without a new directory", valid && string_is(&data, 0, "status", "ok") &&
        bool_is(&data, "created", 0) && number_is(&data, "directories_created", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[3], "", id++, &data);
    all = valid && string_is(&data, 0, "status", "not_found") && bool_is(&data, "created", 0) && number_is(&data, "directories_created", 0);
    cdx_json_free(&data);
    valid = call_file_tool(client, "resolve_path", &paths[2], "", id++, &data);
    record("MCP default leaves missing parents absent", all && valid && string_is(&data, 0, "status", "not_found")); cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[3], ",\"parents\":true,\"exist_ok\":true", id++, &data);
    paths[3].owned = valid && bool_is(&data, "created", 1);
    paths[2].owned = valid && cdx_json_get(&data, 0, "directories_created") >= 0 &&
        data.nodes[cdx_json_get(&data, 0, "directories_created")].number > 0;
    record("MCP ensures nested directories with an explicit created count", paths[3].owned && paths[2].owned &&
        string_is(&data, 0, "status", "ok") && number_is(&data, "directories_created", 2)); cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[3], ",\"parents\":true,\"exist_ok\":true", id++, &data);
    record("MCP repeated ensure is a no-op", valid && string_is(&data, 0, "status", "ok") &&
        bool_is(&data, "created", 0) && number_is(&data, "directories_created", 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "create_file", &paths[7], ",\"content\":\"inside\"", id++, &data);
    paths[7].owned = valid && bool_is(&data, "written_to_disk", 1);
    record("created nested directory accepts a native create_file write", paths[7].owned && file_equals(paths[7].path, "inside")); cdx_json_free(&data);
    if (!write_line_fixture(&paths[4], "keep", 4, 1)) { record("create_directory file collision fixture", 0); goto cleanup; }
    valid = call_file_tool(client, "create_directory", &paths[4], ",\"parents\":true,\"exist_ok\":true", id++, &data);
    all = valid && string_is(&data, 0, "status", "not_directory") && bool_is(&data, "created", 0) && number_is(&data, "directories_created", 0);
    cdx_json_free(&data);
    valid = call_file_tool(client, "create_directory", &paths[5], ",\"parents\":true,\"exist_ok\":true", id++, &data);
    record("MCP file and file-ancestor collisions preserve content", all && valid && string_is(&data, 0, "status", "not_directory") &&
        number_is(&data, "directories_created", 0) && file_equals(paths[4].path, "keep")); cdx_json_free(&data);
    {
        static const char *const invalid[] = {",\"parents\":\"true\"", ",\"exist_ok\":1", ",\"timeout_ms\":0", ",\"timeout_ms\":60001", ",\"timeout_ms\":true", ",\"timeout_ms\":1.5"};
        all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            valid = call_file_tool(client, "create_directory", &paths[1], invalid[i], id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        record("MCP create_directory validates boolean options and deadline bounds", all && i == sizeof(invalid) / sizeof(invalid[0]));
    }
    {
        static const char *const invalid[] = {"{\"path\":false}", "{\"path\":\"relative\"}", "{\"path\":\"\"}", "{}"};
        all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            valid = tool_call(client, "create_directory", invalid[i], id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        valid = filesystem_child(&paths[6], &paths[0], "$(literal)") && call_file_tool(client, "create_directory", &paths[6], "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = filesystem_child(&paths[6], &paths[0], "bad\nname") && call_file_tool(client, "create_directory", &paths[6], "", id++, &data);
        record("MCP create_directory rejects invalid and code-shaped paths", all && i == sizeof(invalid) / sizeof(invalid[0]) &&
            valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    }
cleanup:
    remove_line_fixture(&paths[7]); remove_line_fixture(&paths[4]);
    remove_fixture_directory(&paths[3]); remove_fixture_directory(&paths[2]);
    remove_fixture_directory(&paths[1]); remove_fixture_directory(&paths[0]);
    if (*paths[0].utf8_path) {
        valid = call_file_tool(client, "resolve_path", &paths[0], "", id++, &data);
        record("MCP create_directory owned fixtures cleaned", valid && string_is(&data, 0, "status", "not_found")); cdx_json_free(&data);
    }
    free(paths);
}

static int directory_entry(const cdx_json *json, const char *name) {
    int entries = cdx_json_get(json, 0, "entries"), entry;
    unsigned count;
    if (entries < 0 || json->nodes[entries].type != CDX_JSON_ARRAY) return -1;
    for (entry = json->nodes[entries].first, count = 0; entry >= 0 && count < 1000 && GetTickCount64() < deadline;
         entry = json->nodes[entry].next, ++count)
        if (string_is(json, entry, "name", name)) return entry;
    return -1;
}

static int entry_metadata(const cdx_json *json, const char *name, const char *type, int size, int hidden, int system) {
    int entry = directory_entry(json, name);
    int size_node = cdx_json_get(json, entry, "size_bytes");
    int hidden_node = cdx_json_get(json, entry, "hidden");
    int system_node = cdx_json_get(json, entry, "system");
    return entry >= 0 && string_is(json, entry, "type", type) && size_node >= 0 &&
        (size < 0 ? json->nodes[size_node].type == CDX_JSON_NULL :
         json->nodes[size_node].type == CDX_JSON_NUMBER && json->nodes[size_node].number == size) &&
        hidden_node >= 0 && json->nodes[hidden_node].type == CDX_JSON_BOOL && json->nodes[hidden_node].boolean == hidden &&
        system_node >= 0 && json->nodes[system_node].type == CDX_JSON_BOOL && json->nodes[system_node].boolean == system;
}

static int directory_result(const cdx_json *json, const char *path, unsigned returned, int truncated, int hidden) {
    int entries = cdx_json_get(json, 0, "entries"), entry;
    unsigned count = 0;
    if (entries < 0 || json->nodes[entries].type != CDX_JSON_ARRAY) return 0;
    for (entry = json->nodes[entries].first; entry >= 0 && count < 1001 && GetTickCount64() < deadline;
         entry = json->nodes[entry].next) ++count;
    return string_is(json, 0, "status", "ok") && string_is(json, 0, "path", path) &&
        string_is(json, 0, "type", "directory") && number_is(json, "returned", returned) && count == returned &&
        bool_is(json, "truncated", truncated) && bool_is(json, "include_hidden", hidden) &&
        directory_entry(json, ".") < 0 && directory_entry(json, "..") < 0;
}

static void filesystem_cases(wire_client *client) {
    static const char name[] = "data \xe6\x96\x87\xe4\xbb\xb6.txt";
#ifdef _WIN32
    static const char hidden_name[] = "hidden.txt", system_name[] = "system.txt";
#else
    static const char hidden_name[] = ".hidden.txt", system_name[] = ".system.txt";
#endif
    line_fixture *paths = (line_fixture *)calloc(10, sizeof(*paths));
    cdx_json data;
    unsigned i, id = 500;
    int valid, all;
    if (!paths) { record("filesystem fixtures allocated", 0); return; }
    if (!filesystem_root(&paths[0]) || !filesystem_child(&paths[1], &paths[0], name) ||
        !filesystem_child(&paths[2], &paths[0], "nested") || !filesystem_child(&paths[3], &paths[2], "sentinel.txt") ||
        !filesystem_child(&paths[4], &paths[0], "empty") || !filesystem_child(&paths[5], &paths[0], hidden_name) ||
        !filesystem_child(&paths[6], &paths[0], system_name) ||
        !filesystem_child(&paths[7], &paths[0], "nested/.././data \xe6\x96\x87\xe4\xbb\xb6.txt") ||
        !filesystem_child(&paths[8], &paths[0], "missing.txt") || !filesystem_child(&paths[9], &paths[0], "nested/../.") ||
        !make_fixture_directory(&paths[2]) || !make_fixture_directory(&paths[4]) ||
        !write_line_fixture(&paths[1], "abc\n", 4, 1) || !write_line_fixture(&paths[3], "secret", 6, 1) ||
        !write_line_fixture(&paths[5], "h", 1, 1) || !write_line_fixture(&paths[6], "s", 1, 1)) goto fixture_failure;
#ifdef _WIN32
    if (!SetFileAttributesW(paths[5].path, FILE_ATTRIBUTE_HIDDEN) ||
        !SetFileAttributesW(paths[6].path, FILE_ATTRIBUTE_SYSTEM)) goto fixture_failure;
#endif

    valid = call_file_tool(client, "resolve_path", &paths[7], "", id++, &data);
    record("resolve_path normalizes Unicode spaced file path", valid && string_is(&data, 0, "status", "ok") &&
           string_is(&data, 0, "path", paths[1].utf8_path) && string_is(&data, 0, "type", "file")); cdx_json_free(&data);
    valid = call_file_tool(client, "resolve_path", &paths[9], "", id++, &data);
    record("resolve_path normalizes directory dot segments", valid && string_is(&data, 0, "status", "ok") &&
           string_is(&data, 0, "path", paths[0].utf8_path) && string_is(&data, 0, "type", "directory")); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[0], "", id++, &data);
    record("list_directory reports visible names types sizes", valid && directory_result(&data, paths[0].utf8_path, 3, 0, 0) &&
           entry_metadata(&data, name, "file", 4, 0, 0) && entry_metadata(&data, "nested", "directory", -1, 0, 0) &&
           entry_metadata(&data, "empty", "directory", -1, 0, 0) && directory_entry(&data, hidden_name) < 0 && directory_entry(&data, system_name) < 0);
    all = valid && directory_entry(&data, "sentinel.txt") < 0; cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[2], "", id++, &data);
    record("list_directory does not recurse into nested directories", all && valid && directory_result(&data, paths[2].utf8_path, 1, 0, 0) &&
           entry_metadata(&data, "sentinel.txt", "file", 6, 0, 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[0], ",\"include_hidden\":true", id++, &data);
    all = valid && directory_result(&data, paths[0].utf8_path, 5, 0, 1) && entry_metadata(&data, hidden_name, "file", 1, 1, 0);
#ifdef _WIN32
    all = all && entry_metadata(&data, system_name, "file", 1, 0, 1);
#else
    all = all && entry_metadata(&data, system_name, "file", 1, 1, 0);
#endif
    record("list_directory includes platform hidden system flags", all); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[4], "", id++, &data);
    record("list_directory empty directory succeeds", valid && directory_result(&data, paths[4].utf8_path, 0, 0, 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[1], "", id++, &data);
    record("list_directory rejects ordinary file root", valid && string_is(&data, 0, "status", "not_directory")); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[0], ",\"max_entries\":1", id++, &data);
    record("list_directory signals remaining visible entries", valid && directory_result(&data, paths[0].utf8_path, 1, 1, 0) &&
           (directory_entry(&data, name) >= 0 || directory_entry(&data, "nested") >= 0 || directory_entry(&data, "empty") >= 0)); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[0], ",\"max_entries\":3", id++, &data);
    all = valid && directory_result(&data, paths[0].utf8_path, 3, 0, 0); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[0], ",\"include_hidden\":true,\"max_entries\":5", id++, &data);
    record("list_directory exact visible bound is not truncated", all && valid && directory_result(&data, paths[0].utf8_path, 5, 0, 1)); cdx_json_free(&data);
    valid = call_file_tool(client, "resolve_path", &paths[8], "", id++, &data);
    all = valid && string_is(&data, 0, "status", "not_found"); cdx_json_free(&data);
    valid = call_file_tool(client, "list_directory", &paths[8], "", id++, &data);
    record("filesystem missing paths stay not_found", all && valid && string_is(&data, 0, "status", "not_found")); cdx_json_free(&data);
    {
        static const char *const tools[] = {"resolve_path", "list_directory"};
        line_fixture malformed = {0};
        all = 1;
        for (i = 0; i < 2 && GetTickCount64() < deadline; ++i) {
            valid = tool_call(client, tools[i], "{\"path\":\"relative\"}", id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
            valid = filesystem_child(&malformed, &paths[0], "$(Get-Content x)") && call_file_tool(client, tools[i], &malformed, "", id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
            valid = filesystem_child(&malformed, &paths[0], "bad\nname") && call_file_tool(client, tools[i], &malformed, "", id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        record("filesystem rejects relative and code-shaped paths", all && i == 2);
    }
    {
        static const char *const invalid[] = {",\"include_hidden\":\"false\"", ",\"max_entries\":0", ",\"max_entries\":1001", ",\"max_entries\":true", ",\"max_entries\":1.5"};
        all = 1;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++i) {
            valid = call_file_tool(client, "list_directory", &paths[0], invalid[i], id++, &data);
            all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        }
        all = all && i == sizeof(invalid) / sizeof(invalid[0]);
        valid = tool_call(client, "resolve_path", "{\"path\":7}", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = tool_call(client, "list_directory", "{\"path\":7}", id++, &data);
        record("filesystem validates typed path boolean and bounds", all && valid && string_is(&data, 0, "status", "validation_error")); cdx_json_free(&data);
    }
    goto cleanup;

fixture_failure:
    record("filesystem fixtures created", 0);
cleanup:
#ifdef _WIN32
    if (paths[5].owned) (void)SetFileAttributesW(paths[5].path, FILE_ATTRIBUTE_NORMAL);
    if (paths[6].owned) (void)SetFileAttributesW(paths[6].path, FILE_ATTRIBUTE_NORMAL);
#endif
    remove_line_fixture(&paths[1]); remove_line_fixture(&paths[3]);
    remove_line_fixture(&paths[5]); remove_line_fixture(&paths[6]);
    remove_fixture_directory(&paths[2]); remove_fixture_directory(&paths[4]); remove_fixture_directory(&paths[0]);
    free(paths);
}

static int fixture_bytes_equal(const line_fixture *fixture, const unsigned char *expected, size_t length) {
    unsigned char bytes[64];
#ifdef _WIN32
    DWORD got = 0;
    HANDLE file = CreateFileW(fixture->path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    int valid;
    if (file == INVALID_HANDLE_VALUE) return 0;
    valid = ReadFile(file, bytes, sizeof(bytes), &got, NULL) && got == length && !memcmp(bytes, expected, length);
    CloseHandle(file);
    return valid;
#else
    FILE *file = fopen(fixture->path, "rb");
    size_t got;
    if (!file) return 0;
    got = fread(bytes, 1, sizeof(bytes), file); fclose(file);
    return got == length && !memcmp(bytes, expected, length);
#endif
}

static int create_large_verify_fixture(line_fixture *fixture) {
    unsigned char block[8192];
    unsigned i;
    int valid = 1;
    ULONGLONG end = GetTickCount64() + 10000;
#ifdef _WIN32
    HANDLE file = CreateFileW(fixture->path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
#else
    int file = open(fixture->path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0) return 0;
#endif
    fixture->owned = 1;
    memset(block, 'x', sizeof(block));
    for (i = 0; i < 1024 && GetTickCount64() < end && GetTickCount64() < deadline; ++i) {
#ifdef _WIN32
        DWORD written = 0;
        valid = WriteFile(file, block, sizeof(block), &written, NULL) && written == sizeof(block);
#else
        valid = write(file, block, sizeof(block)) == (ssize_t)sizeof(block);
#endif
        if (!valid) break;
    }
#ifdef _WIN32
    CloseHandle(file);
#else
    close(file);
#endif
    return valid && i == 1024;
}

static int verify_arguments(cdx_json_output *arguments, const char *const *paths, unsigned count,
                             const char *encoding, const char *root, const char *options) {
    unsigned i;
    cdx_json_output_init(arguments); cdx_json_raw(arguments, "{\"paths\":[");
    for (i = 0; i < count && i < 33 && GetTickCount64() < deadline; ++i) {
        if (i) cdx_json_raw(arguments, ",");
        cdx_json_quote(arguments, paths[i], strlen(paths[i]));
    }
    cdx_json_raw(arguments, "]");
    if (encoding) { cdx_json_raw(arguments, ",\"encoding\":"); cdx_json_quote(arguments, encoding, strlen(encoding)); }
    if (root) { cdx_json_raw(arguments, ",\"allowed_root\":"); cdx_json_quote(arguments, root, strlen(root)); }
    cdx_json_raw(arguments, options); cdx_json_raw(arguments, "}");
    return i == count && !arguments->failed;
}

static int call_verify(wire_client *client, const char *const *paths, unsigned count, const char *encoding,
                        const char *root, const char *options, unsigned id, cdx_json *data) {
    cdx_json_output arguments;
    int valid;
    memset(data, 0, sizeof(*data));
    valid = verify_arguments(&arguments, paths, count, encoding, root, options) &&
        tool_call(client, "verify_encoding", arguments.data, id, data);
    cdx_json_output_free(&arguments);
    return valid;
}

static int verification_entry(const cdx_json *json, unsigned index) {
    int array = cdx_json_get(json, 0, "results"), entry;
    unsigned i;
    if (array < 0 || json->nodes[array].type != CDX_JSON_ARRAY) return -1;
    for (entry = json->nodes[array].first, i = 0; entry >= 0 && i < index && i < 32 && GetTickCount64() < deadline; ++i) entry = json->nodes[entry].next;
    return entry;
}

static int verification_summary(const cdx_json *json, const char *status, unsigned files, unsigned checked,
                                 unsigned passed_count, unsigned failed_count, unsigned not_run, const char *aggregate) {
    int entry;
    unsigned count = 0;
    for (entry = verification_entry(json, 0); entry >= 0 && count < 33 && GetTickCount64() < deadline; entry = json->nodes[entry].next) ++count;
    return string_is(json, 0, "status", status) && number_is(json, "files", files) && number_is(json, "checked", checked) &&
        number_is(json, "passed", passed_count) && number_is(json, "failed", failed_count) && number_is(json, "not_run", not_run) &&
        bool_is(json, "written_to_disk", 0) && string_is(json, 0, "strict_decode", aggregate) &&
        string_is(json, 0, "no_nul", aggregate) && string_is(json, 0, "roundtrip", aggregate) && count == files;
}

static int stopped_verification_is(const cdx_json *json, const char *status) {
    const char *keys[] = {"checked", "passed", "failed"};
    unsigned values[3], i;
    int valid;
    for (i = 0; i < 3 && GetTickCount64() < deadline; ++i) {
        int node = cdx_json_get(json, 0, keys[i]);
        if (node < 0 || json->nodes[node].type != CDX_JSON_NUMBER || json->nodes[node].number < 0 ||
            json->nodes[node].number > 32 || floor(json->nodes[node].number) != json->nodes[node].number) return 0;
        values[i] = (unsigned)json->nodes[node].number;
    }
    if (i != 3 || values[0] >= 32 || values[1] + values[2] != values[0]) return 0;
    valid = verification_summary(json, status, 32, values[0], values[1], values[2], 32 - values[0], "UNKNOWN");
    for (i = values[0]; i < 32 && GetTickCount64() < deadline; ++i) {
        int entry = verification_entry(json, i);
        valid = valid && string_is(json, entry, "status", "not_run") && string_is(json, entry, "verification", "NOT_RUN");
    }
    return valid && i == 32;
}

static int initialize_client(wire_client *client, const char *program) {
    static const char request[] = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\"}\n";
    cdx_json response;
    int valid;
    memset(&response, 0, sizeof(response));
    if (!wire_start(client, program)) return 0;
    valid = wire_send(client, request, sizeof(request) - 1u) && wire_read(client, &response);
    cdx_json_free(&response);
    return valid;
}

static void verify_cancellation_case(const char *program, const char *const *paths, int eof) {
    wire_client client;
    cdx_json_output arguments, request;
    cdx_json response, data;
    int valid = initialize_client(&client, program), graceful;
    cdx_json_output_init(&request); cdx_json_output_init(&arguments);
    memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
    if (valid) valid = verify_arguments(&arguments, paths, 32, "utf-8", NULL, ",\"timeout_ms\":60000");
    if (valid) {
        cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"id\":900,\"method\":\"tools/call\",\"params\":{\"name\":\"verify_encoding\",\"arguments\":");
        cdx_json_raw(&request, arguments.data); cdx_json_raw(&request, "}}\n");
        if (!eof) cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":900}}\n");
        valid = !request.failed && wire_send(&client, request.data, request.size);
    }
    if (valid && eof) {
#ifdef _WIN32
        CloseHandle(client.input); client.input = NULL;
#else
        close(client.input); client.input = -1;
#endif
    }
    valid = valid && wire_read(&client, &response) && number_is(&response, "id", 900) && wire_tool_data(&response, &data) &&
        stopped_verification_is(&data, "cancelled");
    graceful = wire_stop(&client);
    record(eof ? "MCP EOF cancels verification with NOT_RUN entries" : "MCP notification cancels verification with NOT_RUN entries", valid && graceful);
    cdx_json_free(&response); cdx_json_free(&data);
    cdx_json_output_free(&arguments); cdx_json_output_free(&request);
}

static int document_loads(wire_client *client, unsigned id, unsigned long long *loads) {
    cdx_json data;
    int valid = tool_call(client, "tool_info", "{}", id, &data);
    int node = valid ? cdx_json_get(&data, 0, "document_loads") : -1;
    valid = node >= 0 && data.nodes[node].type == CDX_JSON_NUMBER;
    if (valid) *loads = (unsigned long long)data.nodes[node].number;
    cdx_json_free(&data);
    return valid;
}

static void verify_encoding_cases(wire_client *client, const char *program) {
    static const unsigned char cp936[] = {0xd6, 0xd0, 0xce, 0xc4, 13, 10, 'A', 13, 10};
    static const unsigned char invalid_cp936[] = {0x81}, nul_text[] = {'A', 0, 'B'};
    static const unsigned char utf8bom[] = {0xef, 0xbb, 0xbf, 'A', 10};
    static const unsigned char utf16le[] = {0xff, 0xfe, 'A', 0, 13, 0, 10, 0};
    static const unsigned char utf16be[] = {0xfe, 0xff, 0, 'A', 0, 13, 0, 10};
    static const char cp936_hash[] = "6985fdf80aa87af783f20ab353fbebbd3f7348e7e78bfc8960daaafc5adf3f9a";
    line_fixture *fixtures = (line_fixture *)calloc(17, sizeof(*fixtures));
    const char *batch[33];
    char name[32];
    unsigned id = 700, i;
    unsigned long long before = 0, after = 0;
    cdx_json data;
    int valid, all, entry;
    if (!fixtures) { record("verify_encoding fixtures allocated", 0); return; }
    if (!filesystem_root(&fixtures[0])) goto fixture_failure;
    for (i = 1; i <= 7 && GetTickCount64() < deadline; ++i) {
        (void)snprintf(name, sizeof(name), "cp936-%u.txt", i);
        if (!filesystem_child(&fixtures[i], &fixtures[0], name) || !write_line_fixture(&fixtures[i], cp936, sizeof(cp936), 1)) goto fixture_failure;
        batch[i - 1u] = fixtures[i].utf8_path;
    }
    if (i != 8 || !filesystem_child(&fixtures[8], &fixtures[0], "invalid.txt") ||
        !filesystem_child(&fixtures[9], &fixtures[0], "nul-data.txt") || !filesystem_child(&fixtures[10], &fixtures[0], "missing.txt") ||
        !filesystem_child(&fixtures[11], &fixtures[0], "utf8-bom.txt") || !filesystem_child(&fixtures[12], &fixtures[0], "utf16le.txt") ||
        !filesystem_child(&fixtures[13], &fixtures[0], "utf16be.txt") || !filesystem_child(&fixtures[14], &fixtures[0], "nested") ||
        !filesystem_child(&fixtures[15], &fixtures[0], "nested/../cp936-1.txt") || !filesystem_child(&fixtures[16], &fixtures[0], "large.txt") ||
        !write_line_fixture(&fixtures[8], invalid_cp936, sizeof(invalid_cp936), 1) ||
        !write_line_fixture(&fixtures[9], nul_text, sizeof(nul_text), 1) || !write_line_fixture(&fixtures[11], utf8bom, sizeof(utf8bom), 1) ||
        !write_line_fixture(&fixtures[12], utf16le, sizeof(utf16le), 1) || !write_line_fixture(&fixtures[13], utf16be, sizeof(utf16be), 1) ||
        !make_fixture_directory(&fixtures[14]) || !create_large_verify_fixture(&fixtures[16])) goto fixture_failure;

    valid = call_verify(client, batch, 7, "cp936", fixtures[0].utf8_path, ",\"expected_count\":7", id++, &data);
    all = valid && verification_summary(&data, "ok", 7, 7, 7, 0, 0, "PASS") && string_is(&data, 0, "encoding", "cp936");
    for (i = 0; i < 7 && GetTickCount64() < deadline; ++i) {
        int bytes;
        entry = verification_entry(&data, i); bytes = cdx_json_get(&data, entry, "bytes");
        all = all && entry >= 0 && string_is(&data, entry, "path", batch[i]) && string_is(&data, entry, "status", "ok") &&
            string_is(&data, entry, "verification", "PASS") && string_is(&data, entry, "encoding", "cp936") &&
            bytes >= 0 && data.nodes[bytes].type == CDX_JSON_NUMBER && data.nodes[bytes].number == sizeof(cp936) &&
            string_is(&data, entry, "sha256", cp936_hash) && fixture_bytes_equal(&fixtures[i + 1u], cp936, sizeof(cp936));
    }
    record("verify_encoding seven CP936 files preserve bytes and hash", all && i == 7); cdx_json_free(&data);
    batch[0] = fixtures[1].utf8_path; batch[1] = fixtures[1].utf8_path;
    valid = call_verify(client, batch, 2, "gbk", NULL, ",\"expected_count\":2", id++, &data);
    record("verify_encoding GBK alias retains duplicate path entries", valid && verification_summary(&data, "ok", 2, 2, 2, 0, 0, "PASS") &&
           string_is(&data, 0, "encoding", "cp936") && string_is(&data, verification_entry(&data, 1), "path", batch[1])); cdx_json_free(&data);
    batch[0] = fixtures[1].utf8_path; batch[1] = fixtures[8].utf8_path; batch[2] = fixtures[9].utf8_path; batch[3] = fixtures[10].utf8_path;
    valid = call_verify(client, batch, 4, "cp936", NULL, "", id++, &data);
    all = valid && verification_summary(&data, "failed", 4, 4, 1, 3, 0, "UNKNOWN") &&
        string_is(&data, verification_entry(&data, 0), "verification", "PASS") &&
        string_is(&data, verification_entry(&data, 1), "status", "encoding_error") &&
        string_is(&data, verification_entry(&data, 2), "status", "encoding_error") &&
        string_is(&data, verification_entry(&data, 3), "status", "not_found");
    for (i = 1; i < 4 && GetTickCount64() < deadline; ++i) {
        entry = verification_entry(&data, i);
        all = all && string_is(&data, entry, "verification", "FAIL") && cdx_json_get(&data, entry, "sha256") < 0 && cdx_json_get(&data, entry, "bytes") < 0;
    }
    record("verify_encoding mixed failures keep aggregate UNKNOWN", all && i == 4 && fixture_bytes_equal(&fixtures[8], invalid_cp936, sizeof(invalid_cp936)) && fixture_bytes_equal(&fixtures[9], nul_text, sizeof(nul_text))); cdx_json_free(&data);
    batch[0] = fixtures[11].utf8_path;
    valid = call_verify(client, batch, 1, "cp936", NULL, "", id++, &data);
    entry = verification_entry(&data, 0);
    record("verify_encoding rejects BOM overriding declared CP936", valid && verification_summary(&data, "failed", 1, 1, 0, 1, 0, "UNKNOWN") &&
           string_is(&data, entry, "status", "encoding_mismatch") && string_is(&data, entry, "verification", "FAIL") &&
           string_is(&data, entry, "encoding", "utf-8-bom") && cdx_json_get(&data, entry, "sha256") >= 0 && cdx_json_get(&data, entry, "bytes") >= 0); cdx_json_free(&data);
    valid = call_verify(client, batch, 1, "utf-8", NULL, "", id++, &data);
    all = valid && verification_summary(&data, "ok", 1, 1, 1, 0, 0, "PASS") && string_is(&data, verification_entry(&data, 0), "encoding", "utf-8-bom"); cdx_json_free(&data);
    valid = call_verify(client, batch, 1, "utf-8-bom", NULL, "", id++, &data);
    record("verify_encoding accepts declared UTF8 BOM compatibility", all && valid && verification_summary(&data, "ok", 1, 1, 1, 0, 0, "PASS") && fixture_bytes_equal(&fixtures[11], utf8bom, sizeof(utf8bom))); cdx_json_free(&data);
    batch[0] = fixtures[12].utf8_path;
    valid = call_verify(client, batch, 1, "utf-16-le", NULL, "", id++, &data);
    all = valid && verification_summary(&data, "ok", 1, 1, 1, 0, 0, "PASS") && string_is(&data, 0, "encoding", "utf-16le"); cdx_json_free(&data);
    batch[0] = fixtures[13].utf8_path;
    valid = call_verify(client, batch, 1, "utf-16-be", NULL, "", id++, &data);
    record("verify_encoding strict UTF16 keeps BOM and EOL", all && valid && verification_summary(&data, "ok", 1, 1, 1, 0, 0, "PASS") &&
           string_is(&data, 0, "encoding", "utf-16be") && fixture_bytes_equal(&fixtures[12], utf16le, sizeof(utf16le)) && fixture_bytes_equal(&fixtures[13], utf16be, sizeof(utf16be))); cdx_json_free(&data);

    all = document_loads(client, id++, &before);
    batch[0] = fixtures[1].utf8_path; batch[1] = fixtures[2].utf8_path;
    valid = call_verify(client, batch, 2, "cp936", NULL, ",\"expected_count\":1", id++, &data);
    all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    valid = call_verify(client, batch, 0, "cp936", NULL, "", id++, &data);
    all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    for (i = 0; i < 33 && GetTickCount64() < deadline; ++i) batch[i] = fixtures[1].utf8_path;
    if (i != 33) goto budget_failure;
    valid = call_verify(client, batch, 33, "cp936", NULL, "", id++, &data);
    all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
    record("verify_encoding count preflight opens zero documents", all && document_loads(client, id++, &after) && before == after);
    {
        line_fixture outside = {0};
        static const char sibling_suffix[] = "-sibling/file.txt";
        size_t root_length = strlen(fixtures[0].utf8_path);
        all = document_loads(client, id++, &before);
        if (root_length + sizeof(sibling_suffix) > sizeof(outside.utf8_path)) goto fixture_failure;
        memcpy(outside.utf8_path, fixtures[0].utf8_path, root_length);
        memcpy(outside.utf8_path + root_length, sibling_suffix, sizeof(sibling_suffix));
        batch[0] = fixtures[1].utf8_path; batch[1] = outside.utf8_path;
        valid = call_verify(client, batch, 2, "cp936", fixtures[0].utf8_path, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = filesystem_child(&outside, &fixtures[0], "../outside.txt");
        valid = valid && call_verify(client, batch, 2, "cp936", fixtures[0].utf8_path, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        record("verify_encoding root boundary preflights whole batch", all && document_loads(client, id++, &after) && before == after);
    }
    {
        cdx_json_output arguments;
        all = document_loads(client, id++, &before);
        cdx_json_output_init(&arguments); cdx_json_raw(&arguments, "{\"encoding\":\"cp936\",\"paths\":[");
        cdx_json_quote(&arguments, fixtures[1].utf8_path, strlen(fixtures[1].utf8_path)); cdx_json_raw(&arguments, ",7]}");
        valid = !arguments.failed && tool_call(client, "verify_encoding", arguments.data, id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data); cdx_json_output_free(&arguments);
        batch[0] = fixtures[1].utf8_path; batch[1] = "relative.txt";
        valid = call_verify(client, batch, 2, "cp936", NULL, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = call_verify(client, batch, 1, "auto", NULL, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = call_verify(client, batch, 1, "invalid-codepage", NULL, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        valid = call_verify(client, batch, 1, NULL, NULL, "", id++, &data);
        all = all && valid && string_is(&data, 0, "status", "validation_error"); cdx_json_free(&data);
        record("verify_encoding typed path and explicit encoding preflight", all && document_loads(client, id++, &after) && before == after);
    }
    batch[0] = fixtures[15].utf8_path;
    valid = filesystem_child(&fixtures[10], &fixtures[0], "nested/..") &&
        call_verify(client, batch, 1, "cp936", fixtures[10].utf8_path, "", id++, &data);
    record("verify_encoding accepts normalized path within root", valid && verification_summary(&data, "ok", 1, 1, 1, 0, 0, "PASS") &&
           string_is(&data, verification_entry(&data, 0), "path", batch[0]) && string_is(&data, verification_entry(&data, 0), "sha256", cp936_hash)); cdx_json_free(&data);
    for (i = 0; i < 32 && GetTickCount64() < deadline; ++i) batch[i] = fixtures[1].utf8_path;
    if (i != 32) goto budget_failure;
    valid = call_verify(client, batch, 32, "cp936", NULL, ",\"expected_count\":32", id++, &data);
    record("verify_encoding full batch releases temporary documents", valid && verification_summary(&data, "ok", 32, 32, 32, 0, 0, "PASS")); cdx_json_free(&data);
    for (i = 0; i < 32 && GetTickCount64() < deadline; ++i) batch[i] = fixtures[16].utf8_path;
    if (i != 32) goto budget_failure;
    valid = call_verify(client, batch, 32, "utf-8", NULL, ",\"timeout_ms\":1", id++, &data);
    record("verify_encoding timeout keeps remaining entries NOT_RUN", valid && stopped_verification_is(&data, "timed_out"));
    cdx_json_free(&data);
    verify_cancellation_case(program, batch, 0);
    verify_cancellation_case(program, batch, 1);
    goto cleanup;

fixture_failure:
    record("verify_encoding fixtures created", 0);
    goto cleanup;
budget_failure:
    record("verify_encoding suite remains within time budget", 0);
cleanup:
    for (i = 1; i < 17; ++i) if (i != 14) remove_line_fixture(&fixtures[i]);
    remove_fixture_directory(&fixtures[14]); remove_fixture_directory(&fixtures[0]);
    free(fixtures);
}

static void cp936_capture_cases(wire_client *client, const char *program) {
    static const struct { const char *options, *status; } pages[] = {
        {"\"stream\":\"stdout\"", "encoding_error"},
        {"\"stream\":\"stdout\",\"output_encoding\":\"cp936\",\"max_records\":2", "output_limit"},
        {"\"stream\":\"stdout\",\"output_encoding\":\"cp936\",\"start_offset\":9", "unknown"},
        {"\"stream\":\"stdout\",\"output_encoding\":\"cp936\",\"start_offset\":8", "validation_error"},
        {"\"stream\":\"stderr\",\"output_encoding\":\"gbk\"", "unknown"},
        {"\"stream\":\"stdout\",\"output_encoding\":\"utf-8-cp936-lines\"", "validation_error"},
        {"\"stream\":\"stdout\",\"output_encoding\":\"utf-8\",\"start_offset\":9", "encoding_error"}
    };
    cdx_json_output args;
    cdx_json data = {0};
    static const char hash[] = "6c1f71fd0d854576123e102965fac658e5cccc141a9137c797724a9889b71e71";
    int valid;
    size_t i;
    line_fixture *paths = (line_fixture *)calloc(2, sizeof(*paths));
    if (!paths || !filesystem_root(paths) || !filesystem_child(paths + 1, paths, "cp936.capture")) {
        record("CP936 capture setup", 0);
        if (paths) remove_fixture_directory(paths);
        free(paths);
        return;
    }
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, program, strlen(program));
    cdx_json_raw(&args, ",\"cwd\":"); cdx_json_quote(&args, paths->utf8_path, strlen(paths->utf8_path));
    cdx_json_raw(&args, ",\"args\":[\"cp936-lines\"],\"timeout_ms\":2500,\"result_mode\":\"summary\",\"capture_log_path\":");
    cdx_json_quote(&args, paths[1].utf8_path, strlen(paths[1].utf8_path)); cdx_json_raw(&args, "}");
    valid = !args.failed && tool_call(client, "execute_program", args.data, 3920, &data);
    cdx_json_output_free(&args);
    paths[1].owned = valid && string_is(&data, 0, "capture_log_status", "ok");
    valid = paths[1].owned && string_is(&data, 0, "status", "encoding_error") &&
            string_is(&data, 0, "process_status", "completed") && string_is(&data, 0, "failure_kind", "output_decoding") &&
            string_is(&data, 0, "stdout_sha256", hash);
    record("summary preserves the original binary capture after decoding failure", valid);
    cdx_json_free(&data);
    for (i = 0; valid && i < sizeof(pages) / sizeof(pages[0]) && GetTickCount64() < deadline; ++i) {
        cdx_json_output_init(&args);
        cdx_json_raw(&args, "{\"capture_log_path\":"); cdx_json_quote(&args, paths[1].utf8_path, strlen(paths[1].utf8_path));
        cdx_json_raw(&args, ","); cdx_json_raw(&args, pages[i].options); cdx_json_raw(&args, "}");
        valid = !args.failed && tool_call(client, "diagnostic_view", args.data, 3921u + (unsigned)i, &data) &&
                string_is(&data, 0, "status", pages[i].status);
        if (valid && (i == 1 || i == 2)) {
            int records = cdx_json_get(&data, 0, "records");
            int first = records >= 0 ? data.nodes[records].first : -1;
            int second = first >= 0 ? data.nodes[first].next : -1;
            int offset = cdx_json_get(&data, i == 1 ? second : first, "source_offset");
            valid = string_is(&data, 0, "stream_sha256", hash) && number_is(&data, "source_bytes", 11) &&
                offset >= 0 && data.nodes[offset].type == CDX_JSON_NUMBER &&
                (i == 1 ? number_is(&data, "next_offset", 9) && data.nodes[offset].number == 4 &&
                           string_is(&data, first, "message", "漏") && string_is(&data, second, "message", "中文") :
                           data.nodes[offset].number == 9 && string_is(&data, first, "message", "ok"));
        }
        if (valid && i == 4) valid = number_is(&data, "source_bytes", 5);
        record(pages[i].options, valid);
        cdx_json_free(&data);
        cdx_json_output_free(&args);
    }
    record("all diagnostic pages read from the same capture", i == sizeof(pages) / sizeof(pages[0]));
    remove_line_fixture(paths + 1);
    remove_fixture_directory(paths);
    free(paths);
}

/* The named child is this test executable. It observes argv after native launch
   without contacting Docker or GitHub, or invoking a compiler. */
static int template_fixture(line_fixture *file, const line_fixture *root, const char *name) {
#ifdef _WIN32
    wchar_t source[32768];
    char filename[32];
    (void)snprintf(filename, sizeof(filename), "%s.exe", name);
    if (!filesystem_child(file, root, filename) || !GetModuleFileNameW(NULL, source, _countof(source))) return 0;
    file->owned = CopyFileW(source, file->path, TRUE) != 0;
#else
    char source[4096];
    ssize_t length = readlink("/proc/self/exe", source, sizeof(source));
    if (length < 0 || (size_t)length >= sizeof(source) || !filesystem_child(file, root, name)) return 0;
    source[length] = 0;
    file->owned = symlink(source, file->path) == 0;
#endif
    return file->owned;
}

static void execution_template_cases(wire_client *client, int pilot) {
#ifdef _WIN32
#define SAMPLE_PROJECT "C:/src/My App,1.csproj"
#else
#define SAMPLE_PROJECT "/src/My App,1.csproj"
#endif
    enum { ROOT, DOCKER, GH, DOTNET, GIT, PATHS };
    static const char *const names[] = {"", "docker", "gh", "dotnet", "git"};
    static const struct { const char *label; unsigned program; const char *input, *expected; } cases[] = {
        {"docker_ps", DOCKER, "{\"kind\":\"docker_ps\",\"all\":true}", "ps|--all"},
        {"docker_logs default tail", DOCKER, "{\"kind\":\"docker_logs\",\"container\":\"demo\"}", "logs|--tail|100|demo"},
        {"docker_logs explicit tail", DOCKER, "{\"kind\":\"docker_logs\",\"container\":\"demo\",\"tail\":7}", "logs|--tail|7|demo"},
        {"gh_pr_view", GH, "{\"kind\":\"gh_pr_view\",\"repo\":\"org/project\",\"number\":17}", "pr|view|17|--repo|org/project"},
        {"gh_issue_view", GH, "{\"kind\":\"gh_issue_view\",\"repo\":\"org/project\",\"number\":82}", "issue|view|82|--repo|org/project"},
        {"dotnet_build", DOTNET, "{\"kind\":\"dotnet_build\",\"project\":\"" SAMPLE_PROJECT "\",\"configuration\":\"Release\",\"no_restore\":true}",
            "build|" SAMPLE_PROJECT "|--configuration|Release|--no-restore"},
        {"dotnet_test", DOTNET, "{\"kind\":\"dotnet_test\",\"project\":\"" SAMPLE_PROJECT "\"}", "test|" SAMPLE_PROJECT},
        {"git_diff literal files", GIT, "{\"kind\":\"git_diff\",\"stat\":true,\"staged\":true,\"files\":[\"--one\",\"a,b [x].c\"]}",
            "--no-pager|--literal-pathspecs|diff|--cached|--stat|--|--one|a,b [x].c"},
        {"git_log default limit", GIT, "{\"kind\":\"git_log\"}", "--no-pager|--literal-pathspecs|log|--oneline|-n|10|--"},
        {"reject missing template kind", GIT, "{}", NULL},
        {"reject mixed args and template", DOCKER, "{\"kind\":\"docker_ps\"},\"args\":[]", NULL},
        {"reject mismatched executable", GH, "{\"kind\":\"docker_ps\"}", NULL},
        {"reject unknown template member", DOCKER, "{\"kind\":\"docker_ps\",\"al\":true}", NULL},
        {"reject wrong option type", DOCKER, "{\"kind\":\"docker_ps\",\"all\":\"true\"}", NULL},
        {"reject excessive tail", DOCKER, "{\"kind\":\"docker_logs\",\"container\":\"demo\",\"tail\":1001}", NULL},
        {"reject missing container", DOCKER, "{\"kind\":\"docker_logs\"}", NULL},
        {"reject invalid GitHub number", GH, "{\"kind\":\"gh_pr_view\",\"repo\":\"org/project\",\"number\":0}", NULL},
        {"reject relative project", DOTNET, "{\"kind\":\"dotnet_test\",\"project\":\"relative.csproj\"}", NULL},
        {"reject invalid literal file", GIT, "{\"kind\":\"git_diff\",\"files\":[\"good.c\",42]}", NULL},
        {"reject zero log count", GIT, "{\"kind\":\"git_log\",\"limit\":0}", NULL}
    };
#undef SAMPLE_PROJECT
    line_fixture *paths = (line_fixture *)calloc(PATHS, sizeof(*paths));
    size_t i, limit = pilot ? 1u : sizeof(cases) / sizeof(cases[0]);
    if (!paths) { record("MCP template fixture allocation", 0); return; }
    if (!filesystem_root(&paths[ROOT])) { record("MCP template fixture root", 0); free(paths); return; }
    for (i = 0; i < limit && GetTickCount64() < deadline; ++i) {
        line_fixture *file = &paths[cases[i].program];
        cdx_json_output args;
        cdx_json data = {0};
        int valid;
        if (!file->owned && !template_fixture(file, &paths[ROOT], names[cases[i].program])) break;
        cdx_json_output_init(&args);
        cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, file->utf8_path, strlen(file->utf8_path));
        cdx_json_raw(&args, ",\"cwd\":"); cdx_json_quote(&args, paths[ROOT].utf8_path, strlen(paths[ROOT].utf8_path));
        cdx_json_raw(&args, ",\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},\"timeout_ms\":2500,\"purpose\":\"核对参数\",\"template\":");
        cdx_json_raw(&args, cases[i].input); cdx_json_raw(&args, "}");
        valid = !args.failed && presentation_call(client, "execute_program", args.data, NULL, 0, "核对参数", 3800u + (unsigned)i, &data);
        if (cases[i].expected)
            valid = valid && string_is(&data, 0, "status", "completed") && bool_is(&data, "cleanup_complete", 1) &&
                string_is(&data, 0, "stdout", cases[i].expected);
        else
            valid = valid && string_is(&data, 0, "status", "validation_error") && bool_is(&data, "started", 0);
        record(cases[i].label, valid);
        cdx_json_free(&data); cdx_json_output_free(&args);
    }
    record("MCP template cases finish within budget", i == limit);
    for (i = 1u; i < PATHS; ++i) remove_line_fixture(&paths[i]);
    remove_fixture_directory(&paths[ROOT]);
    free(paths);
}

/* The MCP server inherits this test process's environment, including git_status
   calls that do not expose an env argument. Keep inherited repositories out. */
static int isolate_git_fixture(void) {
    static const char *const names[] = {
        "GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY",
        "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_CONFIG", "GIT_CONFIG_PARAMETERS", "GIT_CONFIG_COUNT",
        "GIT_NAMESPACE", "GIT_LITERAL_PATHSPECS", "GIT_GLOB_PATHSPECS", "GIT_NOGLOB_PATHSPECS"
    };
    size_t i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]) && GetTickCount64() < deadline; ++i) {
#ifdef _WIN32
        if (GetEnvironmentVariableA(names[i], NULL, 0) && !SetEnvironmentVariableA(names[i], NULL)) return 0;
#else
        if (unsetenv(names[i])) return 0;
#endif
    }
    if (i != sizeof(names) / sizeof(names[0])) return 0;
#ifdef _WIN32
    return SetEnvironmentVariableW(L"GIT_CONFIG_NOSYSTEM", L"1") && SetEnvironmentVariableW(L"GIT_CONFIG_GLOBAL", L"NUL");
#else
    return !setenv("GIT_CONFIG_NOSYSTEM", "1", 1) && !setenv("GIT_CONFIG_GLOBAL", "/dev/null", 1);
#endif
}

/* Only descend from the new, exclusively owned fixture directory. Git object
   filenames depend on the commit and are read-only on Windows. */
static int remove_git_fixture(line_fixture *root, unsigned depth, unsigned *budget, ULONGLONG end) {
    line_fixture *child;
    int ok = 0;
    if (!root->owned || !depth || !*budget || GetTickCount64() >= end) return 0;
    child = (line_fixture *)calloc(1, sizeof(*child));
    if (!child) return 0;
#ifdef _WIN32
    {
        WIN32_FIND_DATAW entry;
        HANDLE scan = INVALID_HANDLE_VALUE;
        DWORD attributes = GetFileAttributesW(root->path);
        if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT) && filesystem_child(child, root, "*"))
            scan = FindFirstFileW(child->path, &entry);
        if (scan != INVALID_HANDLE_VALUE) {
            do {
                char name[1024];
                if (!*budget || GetTickCount64() >= end) break;
                --*budget;
                if (!wcscmp(entry.cFileName, L".") || !wcscmp(entry.cFileName, L"..")) continue;
                if ((entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
                    !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, entry.cFileName, -1, name, sizeof(name), NULL, NULL) ||
                    !filesystem_child(child, root, name)) break;
                if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    child->owned = 1;
                    if (!remove_git_fixture(child, depth - 1, budget, end)) break;
                } else if (!SetFileAttributesW(child->path, FILE_ATTRIBUTE_NORMAL) || !DeleteFileW(child->path)) break;
            } while (FindNextFileW(scan, &entry));
            FindClose(scan);
            ok = RemoveDirectoryW(root->path) != 0;
        }
    }
#else
    {
        struct stat st;
        DIR *scan = !lstat(root->path, &st) && S_ISDIR(st.st_mode) ? opendir(root->path) : NULL;
        struct dirent *entry;
        if (scan) {
            while (*budget && GetTickCount64() < end && (entry = readdir(scan)) != NULL) {
                --*budget;
                if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
                if (!filesystem_child(child, root, entry->d_name) || lstat(child->path, &st)) break;
                if (S_ISDIR(st.st_mode)) {
                    child->owned = 1;
                    if (!remove_git_fixture(child, depth - 1, budget, end)) break;
                } else if (!S_ISREG(st.st_mode) || unlink(child->path)) break;
            }
            closedir(scan);
            ok = !rmdir(root->path);
        }
    }
#endif
    free(child);
    return ok;
}

static void git_assertion_cases(wire_client *client, const char *git, const line_fixture *root);

static void first_call_cases(wire_client *client, const char *git, int pilot) {
    static const char *const files[] = {"-中文, A[1].txt", "-中文, A1.txt"};
    static const struct { const char *name, *options; } steps[] = {
        {"read_file", NULL},
        {"init", "\"args\":[\"init\",\"--quiet\",\"--template=\"]"},
        {"add", "\"args\":[\"add\",\"--\",\".\"]"},
        {"commit", "\"args\":[\"-c\",\"user.name=Cordonix\",\"-c\",\"user.email=test@example.invalid\",\"commit\",\"--quiet\",\"-m\",\"first-call-fixture\"]"},
        {"git_status", NULL},
        {"git_diff", "\"template\":{\"kind\":\"git_diff\",\"files\":[\"-中文, A[1].txt\"]}"},
        {"git_log", "\"template\":{\"kind\":\"git_log\",\"files\":[\"-中文, A[1].txt\"],\"limit\":1}"}
    };
    line_fixture *paths;
    unsigned i, attempted = 0, succeeded = 0, budget = 96, limit = pilot ? 1u : (unsigned)(sizeof(steps) / sizeof(steps[0]));
    if (!git || !*git) { (void)fputs("MCP real Git first-call NOT_RUN (CDX_GIT unset)\n", stderr); return; }
    paths = (line_fixture *)calloc(3, sizeof(*paths));
    if (!paths || !filesystem_root(&paths[0])) { record("MCP first-call root", 0); free(paths); return; }
    if (!filesystem_child(&paths[1], paths, files[0]) || !filesystem_child(&paths[2], paths, files[1]) ||
        !write_line_fixture(&paths[1], "original\n", 9, 1) || !write_line_fixture(&paths[2], "decoy\n", 6, 1)) {
        record("MCP first-call files", 0);
        goto cleanup;
    }
    for (i = 0; i < limit && GetTickCount64() < deadline; ++i) {
        cdx_json data = {0};
        int valid, task = i == 0 || i >= 4;
        if (i == 4 && (!write_line_fixture(&paths[1], "wanted-change\n", 14, 0) ||
                       !write_line_fixture(&paths[2], "unrelated-change\n", 17, 0))) break;
        if (task) ++attempted;
        if (!i) {
            valid = call_file_tool(client, "read_file", &paths[1], ",\"raw\":true", 3900, &data) &&
                string_is(&data, 0, "status", "ok") && string_is(&data, 0, "text", "original\n");
        } else {
            cdx_json_output args;
            cdx_json_output_init(&args);
            cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, git, strlen(git));
            cdx_json_raw(&args, ",\"cwd\":"); cdx_json_quote(&args, paths[0].utf8_path, strlen(paths[0].utf8_path));
            cdx_json_raw(&args, ",\"timeout_ms\":3000");
            if (steps[i].options) {
                cdx_json_raw(&args, ",\"purpose\":\"核对首次调用\",");
                cdx_json_raw(&args, steps[i].options);
            }
            cdx_json_raw(&args, "}");
            valid = !args.failed && (steps[i].options ?
                presentation_call(client, "execute_program", args.data, NULL, 0, "核对首次调用", 3900 + i, &data) :
                tool_call(client, "git_status", args.data, 3900 + i, &data));
            cdx_json_output_free(&args);
            valid = valid && string_is(&data, 0, "status", "completed") &&
                number_is(&data, "exit_code", 0) && bool_is(&data, "cleanup_complete", 1);
            if (valid && i == 4) {
                valid = bool_is(&data, "truncated", 0) && bool_is(&data, "raw", 1) &&
                    cdx_json_get(&data, 0, "stdout_base64") >= 0 && cdx_json_get(&data, 0, "entries") < 0;
            } else if (valid && i >= 5) {
                int node = cdx_json_get(&data, 0, "stdout");
                const char *out = node >= 0 ? data.nodes[node].string : NULL;
                valid = out && bool_is(&data, "output_truncated", 0) &&
                    strstr(out, i == 5 ? "+wanted-change" : "first-call-fixture") && !strstr(out, "unrelated-change");
            }
        }
        cdx_json_free(&data);
        record(steps[i].name, valid);
        if (!valid) break;
        if (task) ++succeeded;
    }
    record("MCP first-call corpus complete within deadline", i == limit);
    if (i == limit && !pilot) git_assertion_cases(client, git, paths);
cleanup:
    printf("{\"first_call\":{\"passed\":%u,\"attempted\":%u},\"retries\":0}\n", succeeded, attempted);
    record("MCP first-call repository removed", remove_git_fixture(paths, 6, &budget, GetTickCount64() + 5000));
    free(paths);
}

static void sftp_validation_cases(wire_client *client, int pilot) {
    static const struct { const char *name, *fields; } cases[] = {
        {"upload needs write consent", "\"action\":\"upload\",\"local_path\":\"C:/sample\""},
        {"download needs write consent", "\"action\":\"download\",\"local_path\":\"C:/sample\",\"allow_write\":false"},
        {"comparison needs a local path", "\"action\":\"compare\""},
        {"local path cannot be empty", "\"action\":\"upload\",\"allow_write\":true,\"local_path\":\"\""},
        {"recursive must be boolean", "\"action\":\"compare\",\"local_path\":\"C:/sample\",\"recursive\":1"},
        {"upload excludes even empty hex", "\"action\":\"upload\",\"local_path\":\"C:/sample\",\"allow_write\":true,\"data_hex\":\"\""},
        {"download excludes offsets", "\"action\":\"download\",\"local_path\":\"C:/sample\",\"allow_write\":true,\"offset\":0"},
        {"comparison excludes partial reads", "\"action\":\"compare\",\"local_path\":\"C:/sample\",\"read_bytes\":1"},
        {"hex write excludes local_path", "\"action\":\"write\",\"local_path\":\"C:/sample\",\"allow_write\":true"},
        {"stat excludes recursive", "\"recursive\":false"},
#ifdef _WIN32
        {"comparison needs an absolute path", "\"action\":\"compare\",\"local_path\":\"relative.bin\""},
        {"comparison rejects multiline paths", "\"action\":\"compare\",\"local_path\":\"C:/sample\\n.bin\""},
        {"download rejects device paths", "\"action\":\"download\",\"local_path\":\"C:/COM¹.bin\",\"allow_write\":true"},
#endif
    };
    size_t i, count = pilot ? 1u : sizeof(cases) / sizeof(cases[0]);
    for (i = 0; i < count && GetTickCount64() < deadline; ++i) {
        char args[384];
        cdx_json data = {0};
        int length = snprintf(args, sizeof(args), "{\"target\":{\"host\":\"127.0.0.1\"},\"proxy\":\"direct\","
            "\"timeout_ms\":500,\"path\":\"/sample\",%s}", cases[i].fields);
        int valid = length > 0 && (size_t)length < sizeof(args) && tool_call(client, "sftp", args, 1940u + (unsigned)i, &data);
        int matches = cdx_json_get(&data, 0, "matches");
        record(cases[i].name, valid && string_is(&data, 0, "status", "validation_error") &&
            string_is(&data, 0, "remote_outcome", "not_run") && bool_is(&data, "cleanup_complete", 1));
        if (!i) record("Rejected SFTP upload leaves comparison inconclusive", matches >= 0 &&
            data.nodes[matches].type == CDX_JSON_NULL && number_is(&data, "verified_bytes", 0));
        cdx_json_free(&data);
    }
    record("SFTP input checks finish within the deadline", i == count);
#ifndef _WIN32
    if (!pilot) {
        cdx_json data = {0};
        int valid = tool_call(client, "sftp", "{\"target\":{\"host\":\"127.0.0.1\"},\"path\":\"/sample\","
            "\"action\":\"compare\",\"local_path\":\"/tmp/sample\",\"recursive\":true}", 1955, &data);
        int matches = cdx_json_get(&data, 0, "matches");
        record("Linux SFTP comparison remains unsupported and inconclusive", valid && string_is(&data, 0, "status", "not_supported") &&
            string_is(&data, 0, "remote_outcome", "not_run") && matches >= 0 && data.nodes[matches].type == CDX_JSON_NULL);
        cdx_json_free(&data);
    }
#endif
}

static void execution_validation_cases(wire_client *client, int pilot) {
    static const struct { const char *args, *detail; } cases[] = {
        {"{\"program\":\"git\",\"cwd\":\"x\",\"args\":[],\"expect_stdout_line\":null}", "expect_stdout_line must be a string without CR or LF"},
        {"{\"program\":\"git\",\"cwd\":\"x\",\"args\":[],\"expect_stdout_line\":\"a\\nb\"}", "expect_stdout_line must be a string without CR or LF"},
        {"{\"program\":\"git\",\"cwd\":\"x\",\"args\":[],\"expect_stdout_line\":\"a\\r\"}", "expect_stdout_line must be a string without CR or LF"},
        {"{\"program\":\"other-git\",\"cwd\":\"x\",\"args\":[],\"expect_stdout_line\":\"\"}", "expect_stdout_line requires git or git.exe"},
        {"{\"args\":[],\"auto_output_budget\":false}", "auto_output_budget requires steps"},
        {"{\"steps\":[{}],\"auto_output_budget\":1}", "auto_output_budget must be a boolean"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"output_limit_bytes\":8388609}", "output_limit_bytes must be an integer in 1..8388608"},
        {"{\"program\":false}", "program must be an absolute executable path string"},
        {"{\"program\":\"x\",\"cwd\":null}", "cwd must be an absolute directory path string"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":\"private\"}", "args must be an array of strings, use [] for no arguments"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[\"private\",4]}", "args[1] must be a string"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"timeout_ms\":0}", "timeout_ms must be an integer in 1..1800000"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"stdin\":false}", "stdin must be a UTF-8 string"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"output_encoding\":\"private\"}", "output_encoding must be utf-8, cp936 or gbk"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"output_encoding\":\"utf-8-cp936-lines\"}", "output_encoding must be utf-8, cp936 or gbk"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"result_mode\":\"private\"}", "result_mode must be full or summary"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"result_mode\":\"summary\"}", "capture_log_path is required for result_mode=summary"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"summary_tail_bytes\":8193}", "summary_tail_bytes must be an integer in 1..8192"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"expected_exit_codes\":[0,-1]}", "expected_exit_codes[1] must be an integer in 0..2147483647"},
        {"{\"program\":\"x\",\"cwd\":\"x\",\"args\":[],\"env\":{\"ok\":\"private\",\"private\":4}}", "env entry at index 1 must have a string or null value"}
    };
    size_t i, limit = pilot ? 1u : sizeof(cases) / sizeof(cases[0]);
    for (i = 0; i < limit && GetTickCount64() < deadline; ++i) {
        cdx_json data;
        int valid = tool_call(client, "execute_program", cases[i].args, 3700u + (unsigned)i, &data);
        record(cases[i].detail, valid && string_is(&data, 0, "status", "validation_error") &&
            bool_is(&data, "started", 0) && string_is(&data, 0, "message", cases[i].detail));
        cdx_json_free(&data);
    }
    record("MCP execution validation cases finish within budget", i == limit);
}

static void gh_failure_cases(wire_client *client) {
    line_fixture paths[2] = {{0}};
    cdx_json data = {0};
    cdx_json_output args;
    int valid;
    if (!filesystem_root(&paths[0]) || !template_fixture(&paths[1], &paths[0], "gh")) {
        record("MCP gh fixture setup", 0);
        remove_line_fixture(&paths[1]);
        remove_fixture_directory(&paths[0]);
        return;
    }
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, paths[1].utf8_path, strlen(paths[1].utf8_path));
    cdx_json_raw(&args, ",\"cwd\":"); cdx_json_quote(&args, paths[0].utf8_path, strlen(paths[0].utf8_path));
    cdx_json_raw(&args, ",\"args\":[\"gh-network-error\"],\"timeout_ms\":3000}");
    valid = !args.failed && tool_call(client, "execute_program", args.data, 2240, &data);
    record("MCP gh network failure is not authentication", valid && string_is(&data, 0, "status", "failed") &&
        string_is(&data, 0, "failure_kind", "network_unavailable"));
    cdx_json_free(&data); cdx_json_output_free(&args);
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"program\":"); cdx_json_quote(&args, paths[1].utf8_path, strlen(paths[1].utf8_path));
    cdx_json_raw(&args, ",\"cwd\":"); cdx_json_quote(&args, paths[0].utf8_path, strlen(paths[0].utf8_path));
    cdx_json_raw(&args, ",\"args\":[\"gh-auth-error\"],\"timeout_ms\":3000}");
    valid = !args.failed && tool_call(client, "execute_program", args.data, 2241, &data);
    record("MCP gh authentication failure remains authentication", valid && string_is(&data, 0, "status", "failed") &&
        string_is(&data, 0, "failure_kind", "authentication_required") && number_is(&data, "exit_code", 4));
    cdx_json_free(&data); cdx_json_output_free(&args);
    remove_line_fixture(&paths[1]);
    remove_fixture_directory(&paths[0]);
}

static void environment_cases(wire_client *client, const char *fixture) {
    static const struct { const char *extra, *status, *value; } cases[] = {
        {"", "completed", "parent"},
        {",\"env\":{\"CDX_MCP_ENV_20261030\":\"中文 $() \\\"\\n\"}", "completed", "中文 $() \"\n"},
        {"", "completed", "parent"},
        {",\"env\":{\"CDX_MCP_ENV_20261030\":null}", "completed", "<absent>"},
        {",\"env\":{\"CDX_MCP_ENV_20261030\":\"\"}", "completed", ""},
        {"", "completed", "parent"},
        {",\"env\":[]", "validation_error", NULL},
        {",\"env\":{\"CDX_MCP_ENV_20261030\":123}", "validation_error", NULL},
        {",\"env\":{\"\":\"bad\"}", "validation_error", NULL},
        {",\"env\":{\"BAD=NAME\":\"bad\"}", "validation_error", NULL}
    };
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]) && GetTickCount64() < deadline; ++i) {
        cdx_json_output request;
        cdx_json response, data;
        int valid;
        char label[100];
        memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
        cdx_json_output_init(&request);
        cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"id\":700,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_program\",\"arguments\":{\"program\":");
        cdx_json_quote(&request, fixture, strlen(fixture));
        cdx_json_raw(&request, ",\"args\":[\"env\",\"CDX_MCP_ENV_20261030\"],\"timeout_ms\":3000,\"cwd\":");
#ifdef _WIN32
        cdx_json_quote(&request, "C:\\Windows", strlen("C:\\Windows"));
#else
        cdx_json_quote(&request, "/", 1);
#endif
        cdx_json_raw(&request, cases[i].extra); cdx_json_raw(&request, "}}}\n");
        valid = !request.failed && wire_send(client, request.data, request.size) &&
            wire_read(client, &response) && wire_tool_data(&response, &data);
        (void)snprintf(label, sizeof(label), "MCP child environment case %u", (unsigned)i + 1u);
        record(label, valid && string_is(&data, 0, "status", cases[i].status) &&
            (cases[i].value ? string_is(&data, 0, "stdout", cases[i].value) && cdx_json_get(&data, 0, "started") < 0 :
                bool_is(&data, "started", 0)));
        cdx_json_output_free(&request); cdx_json_free(&response); cdx_json_free(&data);
    }
    record("MCP environment cases finish within budget", i == sizeof(cases) / sizeof(cases[0]));
}

static void wire_execute(wire_client *client, const char *fixture, const char *mode, int id) {
    cdx_json_output request;
    char number[32];
#ifndef _WIN32
    client->fixture = fixture;
#endif
    cdx_json_output_init(&request);
    cdx_json_raw(&request, "{\"jsonrpc\":\"2.0\",\"id\":");
    (void)snprintf(number, sizeof(number), "%d", id); cdx_json_raw(&request, number);
    cdx_json_raw(&request, ",\"method\":\"tools/call\",\"params\":{\"name\":\"execute_program\",\"arguments\":{\"program\":");
    cdx_json_quote(&request, fixture, strlen(fixture));
    cdx_json_raw(&request, ",\"args\":["); cdx_json_quote(&request, mode, strlen(mode));
#ifdef _WIN32
    cdx_json_raw(&request, "],\"cwd\":\"C:\\\\Windows\",\"timeout_ms\":3000}}}\n");
#else
    cdx_json_raw(&request, "],\"cwd\":\"/\",\"timeout_ms\":3000}}}\n");
#endif
    if (request.failed || !wire_send(client, request.data, request.size)) ExitProcess(3);
    cdx_json_output_free(&request);
}

static int queue_error_is(const cdx_json *response, unsigned id, int code, const char *reason) {
    int error = cdx_json_get(response, 0, "error");
    int number = cdx_json_get(response, error, "code");
    int data = cdx_json_get(response, error, "data");
    int started = cdx_json_get(response, data, "request_started");
    return number_is(response, "id", id) && number >= 0 && response->nodes[number].number == code &&
        string_is(response, data, "reason", reason) && started >= 0 &&
        response->nodes[started].type == CDX_JSON_BOOL && !response->nodes[started].boolean;
}

static int fixture_absent(const line_fixture *fixture) {
#ifdef _WIN32
    return GetFileAttributesW(fixture->path) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
#else
    return access(fixture->path, F_OK) != 0 && errno == ENOENT;
#endif
}

static void execution_step(cdx_json_output *args, const char *program, const char *cwd,
                           const char *options, const line_fixture *capture) {
    cdx_json_raw(args, "{\"program\":"); cdx_json_quote(args, program, strlen(program));
    cdx_json_raw(args, ",\"cwd\":"); cdx_json_quote(args, cwd, strlen(cwd));
    cdx_json_raw(args, ","); cdx_json_raw(args, options);
    if (capture) {
        cdx_json_raw(args, ",\"capture_log_path\":");
        cdx_json_quote(args, capture->utf8_path, strlen(capture->utf8_path));
    }
    cdx_json_raw(args, "}");
}

static void git_assertion_cases(wire_client *client, const char *git, const line_fixture *root) {
    cdx_json_output args;
    cdx_json data = {0};
    line_fixture *capture = (line_fixture *)calloc(1, sizeof(*capture));
    const char *cwd = root->utf8_path;
    int valid, steps, first, second, third, fourth;
    if (!capture || !filesystem_child(capture, root, "guard.capture") || !fixture_absent(capture)) {
        record("MCP Git assertion fixture setup", 0);
        free(capture);
        return;
    }
    cdx_json_output_init(&args);
    cdx_json_raw(&args, "{\"timeout_ms\":5000,\"auto_output_budget\":true,\"steps\":[");
    execution_step(&args, git, cwd, "\"args\":[\"rev-parse\",\"--is-inside-work-tree\"],\"expect_stdout_line\":\"true\"", NULL);
    cdx_json_raw(&args, ",");
    execution_step(&args, git, cwd, "\"template\":{\"kind\":\"git_diff\",\"staged\":true},\"expect_stdout_line\":\"\"", NULL);
    cdx_json_raw(&args, ",");
    execution_step(&args, git, cwd, "\"args\":[\"rev-parse\",\"HEAD\"],\"expect_stdout_line\":\"stale\"", NULL);
    cdx_json_raw(&args, ",");
    execution_step(&args, git, cwd, "\"args\":[\"rev-parse\",\"HEAD\"]", capture);
    cdx_json_raw(&args, "]}");
    valid = !args.failed && tool_call(client, "execute_program", args.data, 3910, &data);
    steps = cdx_json_get(&data, 0, "steps");
    first = steps < 0 ? -1 : data.nodes[steps].first;
    second = first < 0 ? -1 : data.nodes[first].next;
    third = second < 0 ? -1 : data.nodes[second].next;
    fourth = third < 0 ? -1 : data.nodes[third].next;
    record("MCP real Git accepts LF and empty staged diff, stale HEAD prevents capture", valid &&
        string_is(&data, 0, "status", "assertion_failed") && string_is(&data, 0, "failure_kind", "assertion_failed") &&
        number_is(&data, "attempted", 3) && number_is(&data, "not_run", 1) &&
        string_is(&data, first, "status", "completed") && string_is(&data, second, "status", "completed") &&
        string_is(&data, third, "status", "assertion_failed") && string_is(&data, third, "process_status", "completed") &&
        string_is(&data, fourth, "status", "not_run") && fixture_absent(capture));
    cdx_json_free(&data); cdx_json_output_free(&args);

    cdx_json_output_init(&args);
    execution_step(&args, git, cwd,
        "\"args\":[\"log\",\"-1\",\"--format=format:line%x20%x0d%x0a\"],\"timeout_ms\":3000,"
        "\"expect_stdout_line\":\"line \",\"result_mode\":\"summary\",\"summary_tail_bytes\":1", capture);
    valid = !args.failed && tool_call(client, "execute_program", args.data, 3911, &data);
    record("MCP Git compares the complete line before projection and preserves space before CRLF", valid &&
        string_is(&data, 0, "status", "completed") && string_is(&data, 0, "result_mode", "summary") &&
        bool_is(&data, "summary_truncated", 1) && !fixture_absent(capture));
    cdx_json_free(&data); cdx_json_output_free(&args);
    free(capture); /* remove_git_fixture owns the whole directory. */

    cdx_json_output_init(&args);
    execution_step(&args, git, cwd,
        "\"args\":[\"log\",\"-1\",\"--format=format:line%x0a%x0a\"],\"timeout_ms\":3000,\"expect_stdout_line\":\"line\"", NULL);
    valid = !args.failed && tool_call(client, "execute_program", args.data, 3912, &data);
    record("MCP Git does not strip a second line ending", valid && number_is(&data, "exit_code", 0) &&
        string_is(&data, 0, "status", "assertion_failed") && string_is(&data, 0, "failure_kind", "assertion_failed") &&
        string_is(&data, 0, "process_status", "completed") && bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&data); cdx_json_output_free(&args);
}

static int cancel_second_step(wire_client *client, const char *args, const line_fixture *first, cdx_json *data) {
    static const char cancel[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":3999}}\n";
    cdx_json response = {0};
    unsigned i;
    int valid = wire_tool_send(client, "execute_program", args, 3999);
    /* Wait for the first capture before interrupting the sleeping second child. */
    for (i = 0; valid && i < 100 && GetTickCount64() < deadline && fixture_absent(first); ++i) Sleep(10);
    if (valid) Sleep(50);
    valid = valid && wire_send(client, cancel, sizeof(cancel) - 1u) && wire_read(client, &response) &&
        number_is(&response, "id", 3999) && wire_tool_data(&response, data);
    cdx_json_free(&response);
    return valid;
}

static int step_limit_is(const cdx_json *data, int step, unsigned limit) {
    int field = cdx_json_get(data, step, "effective_output_limit_bytes");
    return field >= 0 && data->nodes[field].type == CDX_JSON_NUMBER && data->nodes[field].number == (double)limit;
}

static void execution_batch_cases(wire_client *client, const char *fixture) {
    enum { ROOT, GIT, FIRST, LAST, MISSING, PATHS };
    enum input { NORMAL, TOP_ENCODING, MISSING_EXE, MISSING_CWD, RELATIVE_CWD,
                 AUTO_SHARE, AUTO_REJECT, AUTO_FAIL, AUTO_TRUNCATED };
    static const struct { const char *label, *options, *status; unsigned timeout; enum input input; } cases[] = {
        {"ordered argv, long UTF-8 purpose and template",
         "\"args\":[\"a,b\",\"q\\\"uote\",\"$()\",\"\"],\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},"
         "\"purpose\":\"核对字面参数，检查逗号、空格、引号和空字符串是否完整传给子进程。"
         "这一步需要保留完整输出，并确保长中文用途在摘要截断后仍能作为有效的字符串返回。"
         "调用方应当可以从同一份结果中看到前一步的退出码、当前步骤的执行状态和后一步的模板参数。"
         "如果输出包含中文或其他多字节字符，截断的位置必须落在字符边界。"
         "程序执行一次即可，拿到结果后直接检查响应，不要为恢复原始字节再次运行。\"",
         "completed", 4000, NORMAL},
        {"later argument index", "\"args\":[\"env\",4]", "validation_error", 4000, NORMAL},
        {"no mixed decoder", "\"args\":[],\"output_encoding\":\"utf-8-cp936-lines\"", "validation_error", 4000, NORMAL},
        {"no batch-level mixed decoder", "\"args\":[\"streams\"]", "validation_error", 4000, TOP_ENCODING},
        {"no nested steps", "\"args\":[],\"steps\":[]", "validation_error", 4000, NORMAL},
        {"unknown step field", "\"args\":[],\"output_encodng\":\"utf-8\"", "validation_error", 4000, NORMAL},
        {"step purpose type", "\"args\":[],\"purpose\":42", "validation_error", 4000, NORMAL},
        {"step environment name", "\"args\":[],\"env\":{\"BAD=NAME\":\"value\"}", "validation_error", 4000, NORMAL},
        {"aggregate byte budget", "\"args\":[],\"output_limit_bytes\":262144", "validation_error", 4000, NORMAL},
        {"automatic budget retains explicit limits and shares the odd byte in order",
         "\"args\":[\"a,b\",\"q\\\"uote\",\"$()\",\"\"],\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},"
         "\"expect_stdout_line\":\"a,b|q\\\"uote|$()|\",\"output_limit_bytes\":210001", "completed", 4000, AUTO_SHARE},
        {"automatic budget leaves at least one byte per omitted limit before launch",
         "\"args\":[],\"output_limit_bytes\":262143", "validation_error", 4000, AUTO_REJECT},
        {"Git trailing space mismatch stops later captures and preserves their budgets",
         "\"args\":[\"line \"],\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},\"expect_stdout_line\":\"line\"",
         "assertion_failed", 4000, AUTO_FAIL},
        {"Git matching prefix at output limit cannot satisfy the assertion",
         "\"args\":[\"lineX\"],\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},\"expect_stdout_line\":\"line\",\"output_limit_bytes\":4",
         "output_limit", 4000, AUTO_TRUNCATED},
        {"automatic budget flag is batch-only", "\"args\":[],\"auto_output_budget\":true", "validation_error", 4000, NORMAL},
        {"late non-Git assertion blocks all launches", "\"args\":[],\"expect_stdout_line\":\"x\"", "validation_error", 4000, NORMAL},
        {"invalid working directory", "\"args\":[]", "validation_error", 4000, RELATIVE_CWD},
        {"missing absolute executable", "\"args\":[]", "validation_error", 4000, MISSING_EXE},
        {"missing absolute working directory", "\"args\":[]", "validation_error", 4000, MISSING_CWD},
        {"independent expected exits", "\"args\":[\"exit23\"]", "failed", 4000, NORMAL},
        {"stop on undecodable output", "\"args\":[\"invalid-utf8\"]", "encoding_error", 4000, NORMAL},
        {"child timeout", "\"args\":[\"sleep\"],\"timeout_ms\":100", "timed_out", 4000, NORMAL},
        {"shared timeout with cleanup", "\"args\":[\"sleep\"],\"timeout_ms\":4000", "timed_out", 600, NORMAL},
        {"active cancellation", "\"args\":[\"sleep\"]", "cancelled", 4000, NORMAL}
    };
    size_t i;
    line_fixture *paths = (line_fixture *)calloc(PATHS, sizeof(*paths));
    if (!paths) { record("MCP batch fixture allocation", 0); return; }
    if (!filesystem_root(&paths[ROOT]) || !template_fixture(&paths[GIT], &paths[ROOT], "git") ||
        !filesystem_child(&paths[MISSING], &paths[ROOT], "missing.exe") || !fixture_absent(&paths[MISSING]) ||
        !filesystem_child(&paths[FIRST], &paths[ROOT], "first.capture") ||
        !filesystem_child(&paths[LAST], &paths[ROOT], "last.capture")) {
        record("MCP batch fixture setup", 0);
        goto done;
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]) && GetTickCount64() < deadline; ++i) {
        cdx_json_output args;
        cdx_json data = {0};
        int valid, success = !strcmp(cases[i].status, "completed");
        int automatic = cases[i].input >= AUTO_SHARE;
        const char *cwd = paths[ROOT].utf8_path;
        const char *program = success || automatic ? paths[GIT].utf8_path : fixture;
        const char *step_cwd = cwd;
        if (cases[i].input == MISSING_EXE) program = paths[MISSING].utf8_path;
        if (cases[i].input == MISSING_CWD) step_cwd = paths[MISSING].utf8_path;
        if (cases[i].input == RELATIVE_CWD) step_cwd = "relative";
        cdx_json_output_init(&args);
        cdx_json_raw(&args, "{\"timeout_ms\":"); cdx_json_uint(&args, cases[i].timeout);
        if (cases[i].input == TOP_ENCODING) cdx_json_raw(&args, ",\"output_encoding\":\"utf-8-cp936-lines\"");
        if (automatic) cdx_json_raw(&args, ",\"auto_output_budget\":true");
        cdx_json_raw(&args, ",\"steps\":[");
        execution_step(&args, fixture, cwd, "\"args\":[\"exit23\"],\"expected_exit_codes\":[23],\"purpose\":\"验收退出码\"", &paths[FIRST]);
        cdx_json_raw(&args, ",");
        execution_step(&args, program, step_cwd, cases[i].options, NULL);
        cdx_json_raw(&args, ",");
        execution_step(&args, paths[GIT].utf8_path, cwd,
            "\"env\":{\"CDX_TEST_ARGV_ONLY\":\"1\"},\"template\":{\"kind\":\"git_diff\",\"files\":[\"-a,b [x]\",\"ok.txt\"]}",
            &paths[LAST]);
        cdx_json_raw(&args, "]}");
        valid = !args.failed && (!strcmp(cases[i].status, "cancelled")
            ? cancel_second_step(client, args.data, &paths[FIRST], &data)
            : tool_call(client, "execute_program", args.data, 3950u + (unsigned)i, &data));
        paths[FIRST].owned = !fixture_absent(&paths[FIRST]);
        paths[LAST].owned = !fixture_absent(&paths[LAST]);
        valid = valid && string_is(&data, 0, "status", cases[i].status) && paths[LAST].owned == success;
        if (!strcmp(cases[i].status, "validation_error")) {
            int message = cdx_json_get(&data, 0, "message");
            valid = valid && !paths[FIRST].owned && bool_is(&data, "started", 0) &&
                (i != 1 || (message >= 0 && data.nodes[message].type == CDX_JSON_STRING &&
                    strstr(data.nodes[message].string, "steps[1].args[1]")));
            if (cases[i].input == AUTO_REJECT) valid = valid && message >= 0 &&
                data.nodes[message].type == CDX_JSON_STRING && strstr(data.nodes[message].string, "Reduce explicit limits");
        } else {
            int steps = cdx_json_get(&data, 0, "steps");
            int first = steps < 0 ? -1 : data.nodes[steps].first;
            int second = first < 0 ? -1 : data.nodes[first].next;
            int last = second < 0 ? -1 : data.nodes[second].next;
            int code = cdx_json_get(&data, first, "exit_code");
            int cleaned = cdx_json_get(&data, second, "cleanup_complete");
            valid = valid && number_is(&data, "count", 3) && number_is(&data, "attempted", success ? 3 : 2) &&
                number_is(&data, "not_run", success ? 0 : 1) && paths[FIRST].owned &&
                string_is(&data, first, "status", "completed") && code >= 0 && data.nodes[code].number == 23 &&
                cdx_json_get(&data, first, "call_summary") < 0 &&
                string_is(&data, second, "status", cases[i].status) && cleaned >= 0 && data.nodes[cleaned].boolean &&
                string_is(&data, last, "status", success ? "completed" : "not_run") && data.nodes[last].next < 0;
            if (automatic) valid = valid && bool_is(&data, "auto_output_budget", 1);
            else valid = valid && cdx_json_get(&data, 0, "auto_output_budget") < 0 &&
                cdx_json_get(&data, first, "effective_output_limit_bytes") < 0;
            if (cases[i].input == AUTO_SHARE) valid = valid && step_limit_is(&data, first, 26072) &&
                step_limit_is(&data, second, 210001) && step_limit_is(&data, last, 26071);
            if (cases[i].input == AUTO_FAIL) valid = valid && step_limit_is(&data, first, 87382) &&
                step_limit_is(&data, second, 87381) && step_limit_is(&data, last, 87381) &&
                string_is(&data, second, "failure_kind", "assertion_failed") &&
                string_is(&data, second, "process_status", "completed");
            if (cases[i].input == AUTO_TRUNCATED) valid = valid && step_limit_is(&data, second, 4) &&
                string_is(&data, second, "failure_kind", "output_limit");
            if (success) {
                valid = valid && cdx_json_get(&data, second, "call_summary") < 0 &&
                    string_is(&data, second, "stdout", "a,b|q\"uote|$()|") &&
                    string_is(&data, last, "stdout", "--no-pager|--literal-pathspecs|diff|--|-a,b [x]|ok.txt");
            }
            if (!strcmp(cases[i].status, "timed_out")) {
                int elapsed = cdx_json_get(&data, second, "elapsed_ms");
                valid = valid && elapsed >= 0 && data.nodes[elapsed].type == CDX_JSON_NUMBER && data.nodes[elapsed].number < 3000;
            }
            if (!strcmp(cases[i].status, "encoding_error")) valid = valid &&
                string_is(&data, second, "process_status", "completed") && string_is(&data, second, "stdout_base64", "dmFsaWT/Cg==");
        }
        remove_line_fixture(&paths[FIRST]); remove_line_fixture(&paths[LAST]);
        record(cases[i].label, valid && fixture_absent(&paths[FIRST]) && fixture_absent(&paths[LAST]));
        cdx_json_free(&data); cdx_json_output_free(&args);
    }
    record("MCP execution batches finish within budget", i == sizeof(cases) / sizeof(cases[0]));
done:
    remove_line_fixture(&paths[GIT]);
    remove_fixture_directory(&paths[ROOT]);
    free(paths);
}

static void queue_core_cases(void) {
    static const char request_text[] = "{\"id\":9007199254740993,\"params\":{\"name\":\"tool_info\"}}";
    cdx_mcp_queue queue;
    cdx_mcp_request request, removed;
    cdx_json_output output;
    cdx_json decoded;
    unsigned index;
    int valid = 1;
    memset(&queue, 0, sizeof(queue)); memset(&request, 0, sizeof(request)); memset(&decoded, 0, sizeof(decoded));
    for (index = 0; index < CDX_MCP_QUEUE_CAPACITY && GetTickCount64() < deadline; ++index) {
        if (!cdx_json_parse(&request.json, request_text, sizeof(request_text) - 1u)) { valid = 0; break; }
        request.id = cdx_json_get(&request.json, 0, "id"); request.params = cdx_json_get(&request.json, 0, "params");
        request.memory_bytes = sizeof(request_text) + request.json.capacity * sizeof(cdx_json_node);
        request.enqueued_ms = 1000u;
        if (!cdx_mcp_queue_push(&queue, &request)) { cdx_json_free(&request.json); valid = 0; break; }
    }
    record("MCP pending queue has a fixed request limit", valid && index == CDX_MCP_QUEUE_CAPACITY && !cdx_mcp_queue_push(&queue, &request));
    record("MCP queue deadline expires at its bounded wait limit", cdx_mcp_queue_wait(&queue, 1000u) == CDX_MCP_QUEUE_WAIT_MS &&
        cdx_mcp_queue_wait(&queue, 1000u + CDX_MCP_QUEUE_WAIT_MS - 1u) == 1u && cdx_mcp_queue_wait(&queue, 1000u + CDX_MCP_QUEUE_WAIT_MS) == 0);
    if (queue.count) {
        cdx_mcp_queue_remove(&queue, 0, &removed);
        cdx_mcp_queue_error(&output, &removed, -32001, "queue_timeout", "Queued request timed out before execution", queue.count,
            NULL, -1, -1, 0, 1000u + CDX_MCP_QUEUE_WAIT_MS);
        valid = !output.failed && cdx_json_parse(&decoded, output.data, output.size);
        index = valid ? (unsigned)cdx_json_get(&decoded, 0, "id") : 0;
        record("MCP queue timeout preserves exact large request ids", valid && index < decoded.count && decoded.nodes[index].number_length == 16 &&
            !memcmp(decoded.nodes[index].number_text, "9007199254740993", 16));
        cdx_json_free(&decoded); cdx_json_output_free(&output); cdx_json_free(&removed.json);
    }
    for (index = 0; index < CDX_MCP_QUEUE_CAPACITY && queue.count && GetTickCount64() < deadline; ++index) {
        cdx_mcp_queue_remove(&queue, 0, &removed); cdx_json_free(&removed.json);
    }
    record("MCP pending queue releases parsed storage accounting", queue.count == 0 && queue.memory_bytes == 0);
    memset(&request, 0, sizeof(request));
    request.memory_bytes = CDX_MCP_QUEUE_BYTES + 1u;
    record("MCP pending queue bounds parsed request memory", !cdx_mcp_queue_push(&queue, &request) && queue.count == 0);
}

static void queue_cases(const char *program, const char *fixture) {
    static const char ping[] = "{\"jsonrpc\":\"2.0\",\"id\":3199,\"method\":\"ping\"}\n";
    static const char cancel_queued[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":3101}}\n";
    static const char cancel_active[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":3100}}\n";
    wire_client client;
    line_fixture *files = (line_fixture *)calloc(4, sizeof(*files));
    cdx_json_output read_args, write_args, directory_args, batch_args;
    cdx_json response, data;
    unsigned index;
    int valid, node;
    if (!files) { record("MCP queue fixtures allocated", 0); return; }
    memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
    cdx_json_output_init(&read_args); cdx_json_output_init(&write_args);
    cdx_json_output_init(&directory_args); cdx_json_output_init(&batch_args);
    if (!create_line_fixture(&files[0], 3100, "queued\r\n", 8) || !create_line_fixture(&files[1], 3101, "", 0) ||
        !filesystem_root(&files[2]) || !filesystem_child(&files[3], &files[2], "queued visible.txt") ||
        !write_line_fixture(&files[3], "visible", 7, 1)) {
        record("MCP queue fixtures created", 0); goto cleanup;
    }
    remove_line_fixture(&files[1]);
    cdx_json_raw(&read_args, "{\"path\":"); cdx_json_quote(&read_args, files[0].utf8_path, strlen(files[0].utf8_path));
    cdx_json_raw(&read_args, ",\"encoding\":\"utf-8\"}");
    cdx_json_raw(&write_args, "{\"path\":"); cdx_json_quote(&write_args, files[1].utf8_path, strlen(files[1].utf8_path));
    cdx_json_raw(&write_args, ",\"content\":\"must not run\"}");
    cdx_json_raw(&directory_args, "{\"path\":");
    cdx_json_quote(&directory_args, files[2].utf8_path, strlen(files[2].utf8_path));
    cdx_json_raw(&directory_args, ",\"include_hidden\":true,\"max_entries\":100}");
    cdx_json_raw(&batch_args, "{\"files\":["); cdx_json_raw(&batch_args, read_args.data); cdx_json_raw(&batch_args, "]}");
    valid = initialize_client(&client, program);
    if (!valid) { record("MCP queue server initializes", 0); (void)wire_stop(&client); goto cleanup; }
    wire_execute(&client, fixture, "sleep", 3100);
    valid = wire_tool_send(&client, "create_file", write_args.data, 3101) &&
        wire_tool_send(&client, "read_file", read_args.data, 3102) && wire_tool_send(&client, "tool_info", "{}", 3103) &&
        wire_tool_send(&client, "list_directory", directory_args.data, 3104) &&
        wire_tool_send(&client, "read_files", batch_args.data, 3105) &&
        wire_send(&client, ping, sizeof(ping) - 1u) && wire_read(&client, &response);
    record("MCP queued calls keep ping responsive", valid && number_is(&response, "id", 3199)); cdx_json_free(&response);
    valid = wire_send(&client, cancel_queued, sizeof(cancel_queued) - 1u) && wire_read(&client, &response);
    record("MCP cancels a queued mutation before execution", valid && queue_error_is(&response, 3101, -32800, "cancelled") && fixture_absent(&files[1])); cdx_json_free(&response);
    valid = wire_send(&client, cancel_active, sizeof(cancel_active) - 1u) && wire_read(&client, &response);
    memset(&data, 0, sizeof(data)); valid = valid && number_is(&response, "id", 3100) && wire_tool_data(&response, &data);
    record("MCP active cancellation still cleans its process tree", valid && string_is(&data, 0, "status", "cancelled") && bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&response); cdx_json_free(&data);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3102) && wire_tool_data(&response, &data);
    record("MCP read behind execution completes with original bytes", valid && string_is(&data, 0, "status", "ok") && string_is(&data, 0, "text", "queued\r\n"));
    cdx_json_free(&response); cdx_json_free(&data);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3103) && wire_tool_data(&response, &data);
    record("MCP FIFO and counters exclude the cancelled request", valid && number_is(&data, "calls", 3)); cdx_json_free(&response); cdx_json_free(&data);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3104) && wire_tool_data(&response, &data);
    record("MCP directory listing waits behind an active operation and returns real entries", valid &&
        directory_result(&data, files[2].utf8_path, 1, 0, 1) && directory_entry(&data, "queued visible.txt") >= 0);
    cdx_json_free(&response); cdx_json_free(&data);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3105) && wire_tool_data(&response, &data);
    {
        int results = cdx_json_get(&data, 0, "results");
        int item = results >= 0 ? data.nodes[results].first : -1;
        int result = cdx_json_get(&data, item, "result");
        record("MCP queued batch reads retain worker dispatch and exact file text", valid &&
            string_is(&data, 0, "status", "ok") && number_is(&data, "completed", 1) &&
            string_is(&data, result, "text", "queued\r\n"));
    }
    cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "streams", 3110);
    valid = wire_tool_send(&client, "read_file", read_args.data, 3111) && wire_read(&client, &response);
    record("MCP completes the first overlapping execution", valid && number_is(&response, "id", 3110)); cdx_json_free(&response);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3111) && wire_tool_data(&response, &data);
    record("MCP drains queued reads without another client request", valid && string_is(&data, 0, "text", "queued\r\n")); cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "streams", 3112);
    wire_execute(&client, fixture, "streams", 3113);
    valid = wire_tool_send(&client, "tool_info", "{}", 3114);
    for (index = 0; valid && index < 2 && GetTickCount64() < deadline; ++index) {
        valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
        valid = valid && number_is(&response, "id", 3112u + index) && wire_tool_data(&response, &data) &&
            string_is(&data, 0, "status", "completed") && string_is(&data, 0, "stdout", "stdout\r\n\n") && bool_is(&data, "cleanup_complete", 1);
        cdx_json_free(&response); cdx_json_free(&data);
    }
    record("MCP overlapping external programs finish in order with cleanup", valid && index == 2);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && number_is(&response, "id", 3114) && wire_tool_data(&response, &data);
    record("MCP queued external programs execute once without replay", valid && number_is(&data, "calls", 10));
    cdx_json_free(&response); cdx_json_free(&data);
    record("MCP queued session exits cleanly", wire_stop(&client));
    valid = initialize_client(&client, program);
    if (!valid) { record("MCP overflow server initializes", 0); (void)wire_stop(&client); goto cleanup; }
    wire_execute(&client, fixture, "sleep", 3100);
    for (index = 0; valid && index < CDX_MCP_QUEUE_CAPACITY + 1u && GetTickCount64() < deadline; ++index)
        valid = wire_tool_send(&client, "tool_info", "{}", 3200u + index);
    valid = valid && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, cdx_json_get(&response, 0, "error"), "data") : -1;
    {
        int active_id = cdx_json_get(&response, node, "active_request_id");
        int queued = cdx_json_get(&response, node, "queued_requests");
        record("MCP full queue rejects only the extra request with active identity", valid &&
            queue_error_is(&response, 3200u + CDX_MCP_QUEUE_CAPACITY, -32001, "queue_full") &&
            string_is(&response, node, "active_tool", "execute_program") &&
            active_id >= 0 && response.nodes[active_id].number == 3100 &&
            queued >= 0 && response.nodes[queued].number == CDX_MCP_QUEUE_CAPACITY);
    }
    cdx_json_free(&response);
    valid = wire_send(&client, cancel_active, sizeof(cancel_active) - 1u) && wire_read(&client, &response);
    valid = valid && number_is(&response, "id", 3100); cdx_json_free(&response);
    for (index = 0; valid && index < CDX_MCP_QUEUE_CAPACITY && GetTickCount64() < deadline; ++index) {
        valid = wire_read(&client, &response) && number_is(&response, "id", 3200u + index); cdx_json_free(&response);
    }
    record("MCP accepted concurrent requests drain once in FIFO order", valid && index == CDX_MCP_QUEUE_CAPACITY);
    record("MCP overflow session exits cleanly", wire_stop(&client));
    valid = initialize_client(&client, program);
    if (!valid) { record("MCP EOF queue server initializes", 0); (void)wire_stop(&client); goto cleanup; }
    wire_execute(&client, fixture, "sleep", 3100);
    valid = wire_tool_send(&client, "create_file", write_args.data, 3101) && wire_send(&client, ping, sizeof(ping) - 1u) && wire_read(&client, &response);
    cdx_json_free(&response);
#ifdef _WIN32
    CloseHandle(client.input); client.input = NULL;
#else
    close(client.input); client.input = -1;
#endif
    valid = valid && wire_read(&client, &response);
    record("MCP EOF cancels queued writes before disk changes", valid && queue_error_is(&response, 3101, -32800, "session_closed") && fixture_absent(&files[1]));
    cdx_json_free(&response);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    record("MCP EOF cancels and cleans the active process", valid && string_is(&data, 0, "status", "cancelled") && bool_is(&data, "cleanup_complete", 1));
    cdx_json_free(&response); cdx_json_free(&data);
    record("MCP EOF queue session exits cleanly", wire_stop(&client));
cleanup:
    remove_line_fixture(&files[0]); remove_line_fixture(&files[1]);
    remove_line_fixture(&files[3]); remove_fixture_directory(&files[2]); free(files);
    cdx_json_output_free(&read_args); cdx_json_output_free(&write_args);
    cdx_json_output_free(&directory_args); cdx_json_output_free(&batch_args);
}

#ifndef _WIN32
static int await_fixture(wire_client *client, process_identity *identity) {
    unsigned iteration;
    ULONGLONG end = GetTickCount64() + 1000;
    for (iteration = 0; iteration < 100 && GetTickCount64() < end; ++iteration) {
        process_identity children[16];
        if (fixture_children(client, children)) { *identity = children[0]; return 1; }
        Sleep(10);
    }
    return 0;
}

static int fixture_inactive(const process_identity *identity) {
    process_identity current;
    return !read_identity(identity->pid, &current) || current.started != identity->started ||
        current.state == 'Z' || current.state == 'X';
}

static void blocked_output_case(const char *program, const char *fixture, int terminate) {
    static const char list[] = "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/list\"}\n";
    wire_client client;
    process_identity child;
    char requests[sizeof(list) * 8u];
    size_t used = 0;
    unsigned index;
    int valid, status = 0, exited;
    ULONGLONG started;
    valid = initialize_client(&client, program);
    if (valid) valid = fcntl(client.output, F_SETPIPE_SZ, 4096) == 4096;
    if (valid) { wire_execute(&client, fixture, "sleep", 50); valid = await_fixture(&client, &child); }
    for (index = 0; index < 8; ++index) { memcpy(requests + used, list, sizeof(list) - 1u); used += sizeof(list) - 1u; }
    started = GetTickCount64();
    if (valid) valid = wire_send(&client, requests, used);
    if (valid && terminate) { Sleep(100); valid = kill(client.process, SIGTERM) == 0; }
    exited = valid && wait_child(client.process, &status, 4500);
    if (exited) client.process = 0;
    record(terminate ? "MCP blocked stdout SIGTERM stops dispatch" : "MCP blocked stdout stops buffered dispatch",
           exited && WIFEXITED(status) && WEXITSTATUS(status) != 0 && GetTickCount64() - started < 4500 && fixture_inactive(&child));
    (void)wire_stop(&client);
}

static void stopped_server_case(const char *program, const char *fixture) {
    wire_client client;
    process_identity child, current;
    int valid = initialize_client(&client, program), graceful;
    ULONGLONG started;
    if (valid) { wire_execute(&client, fixture, "sleep", 51); valid = await_fixture(&client, &child); }
    if (valid) valid = matching_identity(&child, &current) && kill(child.pid, SIGSTOP) == 0 && kill(client.process, SIGSTOP) == 0;
    started = GetTickCount64();
    graceful = wire_stop(&client);
    record("MCP forced test cleanup owns fixture group", valid && !graceful && client.process == 0 &&
           client.cleaned_fixtures == 1 && fixture_inactive(&child) && GetTickCount64() - started < 10000);
}

static void stdout_flags_case(const char *program) {
    int pipes[2], status = 0, flags, valid;
    pid_t child;
    char bytes[128];
    static const char expected[] = CDX_VERSION_TEXT "\n";
    ssize_t length;
    if (pipe(pipes)) { record("CLI restores shared stdout flags", 0); return; }
    flags = fcntl(pipes[1], F_GETFL);
    child = fork();
    if (!child) {
        if (dup2(pipes[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipes[0]); close(pipes[1]);
        execl(program, program, "--version", (char *)NULL); _exit(127);
    }
    valid = child > 0 && wait_child(child, &status, 2000);
    if (!valid && child > 0) { (void)kill(child, SIGKILL); (void)wait_child(child, &status, 1000); }
    valid = valid && WIFEXITED(status) && WEXITSTATUS(status) == 0 && fcntl(pipes[1], F_GETFL) == flags;
    close(pipes[1]);
    length = fcntl(pipes[0], F_SETFL, O_NONBLOCK) == 0 ? read(pipes[0], bytes, sizeof(bytes)) : -1;
    close(pipes[0]);
    record("CLI restores shared stdout flags", valid && length == (ssize_t)(sizeof(expected) - 1u) &&
           !memcmp(bytes, expected, sizeof(expected) - 1u));
}
#endif

static int call_two_path_tool(wire_client *client, const char *name, const line_fixture *source,
                              const line_fixture *destination, unsigned id, cdx_json *data) {
    cdx_json_output arguments;
    int valid;
    cdx_json_output_init(&arguments);
    cdx_json_raw(&arguments, "{\"source\":"); cdx_json_quote(&arguments, source->utf8_path, strlen(source->utf8_path));
    cdx_json_raw(&arguments, ",\"destination\":"); cdx_json_quote(&arguments, destination->utf8_path, strlen(destination->utf8_path));
    cdx_json_raw(&arguments, "}");
    valid = !arguments.failed && tool_call(client, name, arguments.data, id, data);
    cdx_json_output_free(&arguments);
    return valid;
}

static int call_stat_tool(wire_client *client, const char *path, unsigned id, cdx_json *data) {
    cdx_json_output arguments;
    int valid;
    cdx_json_output_init(&arguments);
    cdx_json_raw(&arguments, "{\"path\":");
    cdx_json_quote(&arguments, path, strlen(path));
    cdx_json_raw(&arguments, ",\"timeout_ms\":5000}");
    valid = !arguments.failed && tool_call(client, "stat", arguments.data, id, data);
    cdx_json_output_free(&arguments);
    return valid;
}

static int call_find_program_tool(wire_client *client, const char *name, const char *candidate,
                                    int search_path, unsigned id, cdx_json *data) {
    cdx_json_output arguments;
    int valid;
    cdx_json_output_init(&arguments);
    cdx_json_raw(&arguments, "{\"name\":");
    cdx_json_quote(&arguments, name, strlen(name));
    cdx_json_raw(&arguments, ",\"candidates\":[");
    cdx_json_quote(&arguments, candidate, strlen(candidate));
    cdx_json_raw(&arguments, "],\"search_path\":");
    cdx_json_raw(&arguments, search_path ? "true}" : "false}");
    valid = !arguments.failed && tool_call(client, "find_program", arguments.data, id, data);
    cdx_json_output_free(&arguments);
    return valid;
}

static void capability_gap_cases(wire_client *client, const char *program) {
    static const char abc[] = "abc";
    static const char csv[] = "name,n\r\nx,1\r\ny,2\r\n";
    line_fixture *paths = (line_fixture *)calloc(7, sizeof(*paths));
    cdx_json_output arguments, wire;
    cdx_json data, response;
    const char *rg = getenv("CDX_RG");
    unsigned i, id = 2900;
    size_t sent;
    int valid, row, value;
    valid = tool_call(client, "data_query",
        "{\"format\":\"json\",\"text\":\"[{\\\"id\\\":9007199254740993},{\\\"id\\\":9007199254740994}]\",\"select\":[\"/id\"],\"limit\":1}", id++, &data);
    row = valid ? cdx_json_get(&data, 0, "rows") : -1;
    row = row >= 0 ? data.nodes[row].first : -1;
    value = row >= 0 ? cdx_json_get(&data, row, "/id") : -1;
    record("MCP data_query projects exact large integers with complete scan totals", valid &&
        string_is(&data, 0, "status", "ok") && number_is(&data, "matched", 2) &&
        number_is(&data, "next_offset", 1) && bool_is(&data, "scan_complete", 1) &&
        value >= 0 && data.nodes[value].number_length == 16 &&
        !memcmp(data.nodes[value].number_text, "9007199254740993", 16)); cdx_json_free(&data);
    valid = tool_call(client, "data_query",
        "{\"format\":\"jsonl\",\"text\":\"{\\\"v\\\":1}\\ninvalid\\n\",\"operation\":\"count\"}", id++, &data);
    record("MCP data_query retains explicit partial counts on malformed JSONL", valid &&
        string_is(&data, 0, "status", "parse_error") && number_is(&data, "count", 1) &&
        bool_is(&data, "scan_complete", 0)); cdx_json_free(&data);
    if (!paths || !filesystem_root(&paths[0]) ||
        !filesystem_child(&paths[1], &paths[0], "source.bin") ||
        !filesystem_child(&paths[2], &paths[0], "copy.bin") ||
        !filesystem_child(&paths[3], &paths[0], "moved.bin") ||
        !filesystem_child(&paths[4], &paths[0], "records.csv") ||
        !filesystem_child(&paths[5], &paths[0], "missing-stat") ||
        !filesystem_child(&paths[6], &paths[0], "stat-link") ||
        !write_line_fixture(&paths[1], abc, 3, 1) ||
        !write_line_fixture(&paths[4], csv, sizeof(csv) - 1u, 1)) {
        record("MCP capability gap fixtures created", 0); goto cleanup;
    }
    paths[2].owned = paths[3].owned = 1;
    valid = call_stat_tool(client, paths[1].utf8_path, id++, &data);
    record("MCP stat reports regular file metadata", valid && string_is(&data, 0, "status", "ok") &&
        string_is(&data, 0, "type", "file") && bool_is(&data, "size_known", 1) &&
        number_is(&data, "size_bytes", 3)); cdx_json_free(&data);
    valid = call_stat_tool(client, paths[0].utf8_path, id++, &data);
    record("MCP stat reports directory without file size", valid && string_is(&data, 0, "status", "ok") &&
        string_is(&data, 0, "type", "directory") && bool_is(&data, "size_known", 0)); cdx_json_free(&data);
    valid = call_stat_tool(client, paths[5].utf8_path, id++, &data);
    row = valid ? cdx_json_get(&data, 0, "path") : -1;
    record("MCP stat keeps normalized path context for missing files", valid &&
        string_is(&data, 0, "status", "not_found") && row >= 0 &&
        data.nodes[row].type == CDX_JSON_STRING && data.nodes[row].string[0] != 0); cdx_json_free(&data);
#ifndef _WIN32
    if (!symlink(paths[1].utf8_path, paths[6].utf8_path)) {
        paths[6].owned = 1;
        valid = call_stat_tool(client, paths[6].utf8_path, id++, &data);
        record("MCP stat reports POSIX links lexically", valid && string_is(&data, 0, "status", "ok") &&
            string_is(&data, 0, "type", "link") && bool_is(&data, "size_known", 0)); cdx_json_free(&data);
    } else {
        (void)fputs("MCP stat link NOT_RUN: symlink creation unavailable\\n", stderr);
    }
#endif
    valid = call_find_program_tool(client, "cdx", program, 0, id++, &data);
    row = valid ? cdx_json_get(&data, 0, "selected") : -1;
    record("MCP find_program resolves an explicit native candidate", valid && string_is(&data, 0, "status", "ok") &&
        row >= 0 && data.nodes[row].type == CDX_JSON_STRING && data.nodes[row].string[0] != 0 &&
        bool_is(&data, "scan_complete", 1) && bool_is(&data, "truncated", 0)); cdx_json_free(&data);
    valid = call_find_program_tool(client, "missing-cdx", paths[5].utf8_path, 0, id++, &data);
    record("MCP find_program reports a complete not_found scan", valid && string_is(&data, 0, "status", "not_found") &&
        bool_is(&data, "scan_complete", 1) && bool_is(&data, "truncated", 0)); cdx_json_free(&data);
    valid = tool_call(client, "find_program", "{\"name\":\"bad/name\"}", id++, &data);
    record("MCP find_program rejects path-shaped names", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    {
        char cancellation[192];
        unsigned request_id = id++;
        int length = snprintf(cancellation, sizeof(cancellation),
            "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":%u}}\n", request_id);
        cdx_json_output_init(&wire);
        cdx_json_raw(&wire, "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"id\":");
        cdx_json_uint(&wire, request_id);
        cdx_json_raw(&wire, ",\"params\":{\"name\":\"find_program\",\"arguments\":{\"name\":\"cdx-missing-program\",\"path\":\"");
        for (i = 0; i < 8000u; ++i) cdx_json_raw(&wire,
#ifdef _WIN32
            "C:/Windows/System32;"
#else
            "/bin:"
#endif
        );
        cdx_json_raw(&wire, "\"}}}\n");
        if (length > 0 && (size_t)length < sizeof(cancellation)) cdx_json_raw(&wire, cancellation);
        valid = !wire.failed && length > 0 && (size_t)length < sizeof(cancellation);
        for (sent = 0; valid && sent < wire.size && sent < 262144u; ) {
            size_t chunk = wire.size - sent;
            if (chunk > 16384u) chunk = 16384u;
            valid = wire_send(client, wire.data + sent, chunk);
            sent += chunk;
        }
        memset(&response, 0, sizeof(response));
        valid = valid && sent == wire.size && wire_read(client, &response);
        memset(&data, 0, sizeof(data));
        valid = valid && wire_tool_data(&response, &data);
        record("MCP find_program receives asynchronous cancellation", valid &&
            string_is(&data, 0, "status", "cancelled") && bool_is(&data, "scan_complete", 0));
        if (!valid || !string_is(&data, 0, "status", "cancelled"))
            (void)fprintf(stderr, "program cancellation response: %.1200s\n", response.source ? response.source : "no response");
        cdx_json_free(&response); cdx_json_free(&data); cdx_json_output_free(&wire);
    }
    valid = call_file_tool(client, "data_query", &paths[4], ",\"format\":\"csv\",\"operation\":\"count\"", id++, &data);
    record("MCP data_query decodes and counts a real CSV file", valid &&
        string_is(&data, 0, "status", "ok") && number_is(&data, "count", 2) &&
        bool_is(&data, "scan_complete", 1)); cdx_json_free(&data);
    valid = call_file_tool(client, "hash_file", &paths[1], "", id++, &data);
    record("MCP hash_file hashes exact file bytes", valid && string_is(&data, 0, "status", "ok") &&
        string_is(&data, 0, "sha256", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    cdx_json_free(&data);
    valid = call_two_path_tool(client, "copy_file", &paths[1], &paths[2], id++, &data);
    record("MCP copy_file publishes a byte-exact new file", valid && string_is(&data, 0, "status", "ok") &&
        bool_is(&data, "written_to_disk", 1) && fixture_bytes_equal(&paths[1], (const unsigned char *)abc, 3) &&
        fixture_bytes_equal(&paths[2], (const unsigned char *)abc, 3)); cdx_json_free(&data);
    valid = call_two_path_tool(client, "copy_file", &paths[1], &paths[2], id++, &data);
    record("MCP copy_file collision retains both files", valid && string_is(&data, 0, "status", "already_exists") &&
        bool_is(&data, "written_to_disk", 0) && fixture_bytes_equal(&paths[2], (const unsigned char *)abc, 3));
    cdx_json_free(&data);
    valid = call_two_path_tool(client, "move_file", &paths[2], &paths[3], id++, &data);
#ifndef _WIN32
    if (valid && string_is(&data, 0, "status", "not_supported")) {
        record("MCP move_file unsupported filesystem retains source and absent destination",
            bool_is(&data, "written_to_disk", 0) && bool_is(&data, "source_removed", 0) &&
            fixture_bytes_equal(&paths[2], (const unsigned char *)abc, 3) &&
            !fixture_bytes_equal(&paths[3], (const unsigned char *)abc, 3));
    } else
#endif
    record("MCP move_file publishes its destination and removes its source", valid &&
        string_is(&data, 0, "status", "ok") && bool_is(&data, "source_removed", 1) &&
        fixture_bytes_equal(&paths[3], (const unsigned char *)abc, 3) &&
        !fixture_bytes_equal(&paths[2], (const unsigned char *)abc, 3));
    cdx_json_free(&data);
    valid = tool_call(client, "find_files", "{}", id++, &data);
    record("MCP find_files validates its typed request", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    if (rg && *rg) {
        cdx_json_output_init(&arguments);
        cdx_json_raw(&arguments, "{\"program\":"); cdx_json_quote(&arguments, rg, strlen(rg));
        cdx_json_raw(&arguments, ",\"cwd\":"); cdx_json_quote(&arguments, paths[0].utf8_path, strlen(paths[0].utf8_path));
        cdx_json_raw(&arguments, ",\"roots\":["); cdx_json_quote(&arguments, paths[0].utf8_path, strlen(paths[0].utf8_path));
        cdx_json_raw(&arguments, "],\"limit\":1}");
        valid = !arguments.failed && tool_call(client, "find_files", arguments.data, id++, &data);
        record("MCP find_files pages a complete real ripgrep scan", valid &&
            string_is(&data, 0, "status", "completed") && bool_is(&data, "scan_complete", 1) &&
            number_is(&data, "total_files", 3) && number_is(&data, "returned", 1) &&
            number_is(&data, "next_offset", 1));
        cdx_json_free(&data); cdx_json_output_free(&arguments);
    } else (void)fputs("MCP real find_files NOT_RUN: CDX_RG is not set\n", stderr);
    cdx_json_output_init(&wire);
    cdx_json_raw(&wire, "{\"jsonrpc\":\"2.0\",\"id\":2999,\"method\":\"tools/call\",\"params\":{\"name\":\"data_query\",\"arguments\":{\"format\":\"jsonl\",\"operation\":\"count\",\"max_records\":100000,\"text\":\"");
    for (i = 0; i < 50000 && GetTickCount64() < deadline; ++i) cdx_json_raw(&wire, "1\\n");
    cdx_json_raw(&wire, "\"}}}\n{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":2999}}\n");
    memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
    valid = i == 50000 && !wire.failed;
    for (sent = 0; valid && sent < wire.size && sent < 1048576u; ) {
        size_t chunk = wire.size - sent;
        if (chunk > 16384u) chunk = 16384u;
        valid = wire_send(client, wire.data + sent, chunk);
        sent += chunk;
    }
    valid = valid && sent == wire.size && wire_read(client, &response);
    valid = valid && wire_tool_data(&response, &data);
    record("MCP data_query cancellation reaches the asynchronous worker", valid &&
        string_is(&data, 0, "status", "cancelled") && bool_is(&data, "scan_complete", 0));
    if (!valid || !string_is(&data, 0, "status", "cancelled"))
        (void)fprintf(stderr, "data cancellation response: %.1200s\n", response.source ? response.source : "no response");
    cdx_json_free(&response); cdx_json_free(&data); cdx_json_output_free(&wire);
cleanup:
    if (paths) {
        for (i = 1; i < 7; ++i) remove_line_fixture(&paths[i]);
        remove_fixture_directory(&paths[0]); free(paths);
    }
}

#include "metadata_cases.h"

static void combined_read_cases(wire_client *client, int pilot) {
    line_fixture *fixture;
    cdx_json data;
    cdx_json_output args = {0};
    int valid, array, first, second, third;
    char bytes[1800];
    valid = tool_call(client, "batch_read",
        "{\"operations\":[{\"name\":\"clock\",\"operation\":\"current_time\",\"arguments\":{}}]}", 8300, &data);
    record("batch_read accepts one read", valid && number_is(&data, "completed", 1) &&
        number_is(&data, "not_run", 0) && string_is(&data, 0, "status", "ok"));
    cdx_json_free(&data);
    if (pilot) return;
    record("batch_read blocks later writes before dispatch", tool_result_is_error(client, "batch_read",
        "{\"operations\":[{\"operation\":\"current_time\",\"arguments\":{}},"
        "{\"operation\":\"create_file\",\"arguments\":{}}]}", 8301, "validation_error"));
    record("batch_read blocks nested batches", tool_result_is_error(client, "batch_read",
        "{\"operations\":[{\"operation\":\"batch_read\",\"arguments\":{}}]}", 8302, "validation_error"));
    record("batch_read rejects a different program for Git status", tool_result_is_error(client, "batch_read",
        "{\"operations\":[{\"operation\":\"git_status\",\"arguments\":{\"program\":\"/bin/echo\"}}]}", 8303, "validation_error"));
    fixture = (line_fixture *)calloc(1, sizeof(*fixture));
    memset(bytes, 'x', sizeof(bytes));
    memcpy(bytes, "a\n", 2);
    if (!fixture || !create_line_fixture(fixture, 8304, bytes, sizeof(bytes))) {
        record("batch_read fixture", 0);
        if (fixture) { remove_line_fixture(fixture); free(fixture); }
        return;
    }
    cdx_json_raw(&args, "{\"operations\":[{\"operation\":\"read_file\",\"name\":\"line\",\"arguments\":{\"line_count\":1,\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, "}},{\"operation\":\"stat\",\"arguments\":{\"timeout_ms\":3000,\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, "}},{\"operation\":\"hash_file\",\"arguments\":{\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, "}}]}");
    valid = tool_call(client, "batch_read", args.data, 8304, &data);
    array = cdx_json_get(&data, 0, "results");
    first = array < 0 ? -1 : data.nodes[array].first;
    second = first < 0 ? -1 : data.nodes[first].next;
    third = second < 0 ? -1 : data.nodes[second].next;
    record("batch_read preserves labels and heterogeneous results in order",
        valid && number_is(&data, "count", 3) && number_is(&data, "failed", 0) &&
        string_is(&data, first, "name", "line") &&
        string_is(&data, cdx_json_get(&data, first, "result"), "text", "a\n") &&
        string_is(&data, cdx_json_get(&data, second, "result"), "type", "file") &&
        cdx_json_get(&data, cdx_json_get(&data, third, "result"), "sha256") >= 0);
    cdx_json_free(&data); cdx_json_output_free(&args);
    valid = tool_call(client, "batch_read",
        "{\"operations\":[{\"operation\":\"read_file\",\"arguments\":{\"path\":false}},"
        "{\"operation\":\"current_time\",\"arguments\":{}}]}", 8305, &data);
    record("batch_read isolates invalid reader arguments", valid && string_is(&data, 0, "status", "partial") &&
        number_is(&data, "failed", 1) && number_is(&data, "completed", 2) && number_is(&data, "not_run", 0));
    cdx_json_free(&data);
    cdx_json_raw(&args, "{\"max_output_bytes\":1024,\"operations\":[{\"operation\":\"read_file\",\"arguments\":{\"raw\":true,\"path\":");
    cdx_json_quote(&args, fixture->utf8_path, strlen(fixture->utf8_path));
    cdx_json_raw(&args, "}},{\"operation\":\"current_time\",\"arguments\":{}}]}");
    valid = tool_call(client, "batch_read", args.data, 8306, &data);
    array = cdx_json_get(&data, 0, "results");
    first = array < 0 ? -1 : data.nodes[array].first;
    second = first < 0 ? -1 : data.nodes[first].next;
    record("batch_read preserves budget and skipped items", valid && string_is(&data, 0, "status", "output_limit") &&
        string_is(&data, first, "status", "output_limit") && string_is(&data, second, "status", "not_run") &&
        number_is(&data, "completed", 1) && number_is(&data, "not_run", 1));
    cdx_json_free(&data); cdx_json_output_free(&args);
    remove_line_fixture(fixture); free(fixture);
}

enum { FULL_PROFILE_TOOLS = 42 };

static int advertised_tools_match(const cdx_json *info, const cdx_json *list, int tools, int pilot) {
    int names = cdx_json_get(info, 0, "advertised_tools"), item;
    unsigned count = 0, limit = pilot ? 1u : FULL_PROFILE_TOOLS;
    int matched[FULL_PROFILE_TOOLS] = {0};
    if (!string_is(info, 0, "status", "ok") || !string_is(info, 0, "tool_profile", "full") ||
        names < 0 || info->nodes[names].type != CDX_JSON_ARRAY ||
        tools < 0 || list->nodes[tools].type != CDX_JSON_ARRAY) return 0;
    for (item = info->nodes[names].first; item >= 0 && count < limit && GetTickCount64() < deadline;
         item = info->nodes[item].next, ++count) {
        unsigned i = 0;
        int tool;
        if (info->nodes[item].type != CDX_JSON_STRING || !*info->nodes[item].string) return 0;
        for (tool = list->nodes[tools].first; tool >= 0 && i < FULL_PROFILE_TOOLS && GetTickCount64() < deadline;
             tool = list->nodes[tool].next, ++i) {
            if (string_is(list, tool, "name", info->nodes[item].string)) break;
        }
        if (tool < 0 || i >= FULL_PROFILE_TOOLS || GetTickCount64() >= deadline || matched[i]) return 0;
        matched[i] = 1;
    }
    return count == limit && (pilot || item < 0);
}

#ifdef _WIN32
static void ssh_terminal_cases(int pilot) {
    char denied[] = "asset$ \r\n\033[31m[SSO_PERMISSION_DENIED]\033[0m\r\nPassword: ";
    char prompt[] = "asset$ \r\n| [user@192.0.2.1:22] \033[32mPassword:\033[0m ";
    char old[] = "Password: example\r\nConnecting";
    char confirm[] = "continue connecting (yes/no)?\r\nPassword: ";
    char shell[] = "Password:\r\n\033[32masset$ \033[0m";
    char ready[] = "echo\r\nREADY\r\nasset$ ";
    const char *body;
    size_t length;
    int code;
    record("PTY access denial takes precedence over stale prompts",
        cdx_terminal_prompt(denied, "asset$ ", "Password:", 0) == CDX_PROMPT_DENIED);
    if (pilot) return;
    record("PTY answers a live challenge once and ignores banner text",
        cdx_terminal_prompt(prompt, "asset$ ", "Password:", 0) == CDX_PROMPT_RESPOND &&
        cdx_terminal_prompt(prompt, "asset$ ", "Password:", 1) == CDX_PROMPT_REPEATED &&
        cdx_terminal_prompt(old, "asset$ ", "Password:", 0) == CDX_PROMPT_WAIT);
    record("PTY host confirmation blocks a later challenge",
        cdx_terminal_prompt(confirm, "asset$ ", "Password:", 0) == CDX_PROMPT_HOST_KEY);
    record("PTY handles colored prompts and a readiness line followed by the next prompt",
        cdx_terminal_prompt(shell, "asset$ ", "Password:", 1) == CDX_PROMPT_READY &&
        cdx_terminal_prompt(ready, "READY", NULL, 0) == CDX_PROMPT_READY);
    record("PTY result excludes authentication text and preserves the remote exit",
        cdx_terminal_result("Password: \r\nBEGIN\r\nok\r\nDONE:7\r\nasset$ ", "BEGIN", "DONE:", &body, &length, &code) &&
        code == 7 && length == 2u && !memcmp(body, "ok", 2));
    record("PTY empty output requires a complete numeric result line",
        !cdx_terminal_result("BEGIN\n\nDONE:\n", "BEGIN", "DONE:", &body, &length, &code) &&
        !cdx_terminal_result("BEGIN\n\nDONE:0\r", "BEGIN", "DONE:", &body, &length, &code) &&
        !cdx_terminal_result("BEGIN\n\nDONE:256\n", "BEGIN", "DONE:", &body, &length, &code) &&
        !cdx_terminal_result("BEGIN\ninline DONE:0\n", "BEGIN", "DONE:", &body, &length, &code) &&
        cdx_terminal_result("BEGIN\n\nDONE:0\n", "BEGIN", "DONE:", &body, &length, &code) && !code && !length);
}

static void ssh_budget_cases(int pilot) {
    static const struct { const char *host; unsigned int ms, direct, fallback; int local; } cases[] = {
        {"10.5.0.1", 30000, 5000, 1500, 1}, {"172.16.0.1", 3000, 2000, 1500, 1},
        {"172.32.0.1", 3000, 750, 1500, 0}, {"192.168.1.1", 600, 400, 300, 1},
        {"192.0.2.1", 30000, 1000, 8000, 0}, {"fd00::1", 900, 600, 450, 1},
        {"::ffff:10.0.0.1", 30000, 5000, 1500, 1}, {"fe80::1", 900, 600, 450, 1},
        {"::1", 30000, 30000, 0, 1}, {"127.2.3.4", 5000, 5000, 0, 1}
    };
    size_t n = pilot ? 1u : sizeof(cases) / sizeof(cases[0]), i;
    for (i = 0; i < n && GetTickCount64() < deadline; ++i) {
        cdx_proxy_ssh_budget plan = cdx_proxy_plan_ssh(cases[i].host, cases[i].ms);
        if (plan.direct_ms != cases[i].direct || plan.fallback_ms != cases[i].fallback ||
            plan.private_hop != cases[i].local) break;
    }
    record("SSH direct and fallback budgets for private, public and loopback first hops", i == n);
}
#endif

static int wire_suite(const char *program, const char *fixture, int pilot) {
    wire_client client;
    cdx_json response, data;
    int valid, node;
    static const char initialize[] = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"cdx-c-test\",\"version\":\"1\"}}}\n";
    static const char large_id[] = "{\"jsonrpc\":\"2.0\",\"id\":9007199254740993,\"method\":\"ping\"}\n";
    static const char omitted[] = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"tool_info\"}}\n";
    static const char list[] = "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/list\"}\n";
    static const char malformed[] = "{\"jsonrpc\":\"2.0\",\"id\":\n";
    static const char nul_frame[] = "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"ping\"}\0ignored\n";
    static const char cancel[] = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":11}}\n";
    deadline = GetTickCount64() + 60000;
#ifdef _WIN32
    ssh_budget_cases(pilot);
    ssh_terminal_cases(pilot);
#endif
#ifdef _WIN32
    wchar_t git_path[32768];
    char git[32768] = "";
    DWORD git_length = GetEnvironmentVariableW(L"CDX_GIT", git_path, _countof(git_path));
    if (git_length >= _countof(git_path) || (git_length &&
        !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, git_path, -1, git, sizeof(git), NULL, NULL))) return 1;
#else
    const char *git = getenv("CDX_GIT");
    if (!git) git = "";
#endif
    if (*git && !isolate_git_fixture()) return 1;
    memset(&response, 0, sizeof(response)); memset(&data, 0, sizeof(data));
#ifdef _WIN32
    if (!SetEnvironmentVariableW(L"CDX_MCP_ENV_20261030", L"parent")) return 1;
#else
    if (setenv("CDX_MCP_ENV_20261030", "parent", 1)) return 1;
#endif
    if (!wire_start(&client, program)) { record("MCP server starts", 0); wire_stop(&client); return 1; }
    valid = wire_send(&client, initialize, sizeof(initialize) - 1) && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, 0, "result") : -1;
    record("MCP initialize", node >= 0);
    node = cdx_json_get(&response, node, "instructions");
    record("MCP instructions identify file, Git and program tools", node >= 0 &&
        response.nodes[node].type == CDX_JSON_STRING && strstr(response.nodes[node].string, "read_files") &&
        strstr(response.nodes[node].string, "git_status") && strstr(response.nodes[node].string, "execute_program"));
    cdx_json_free(&response);
    valid = wire_send(&client, list, sizeof(list) - 1) && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, cdx_json_get(&response, 0, "result"), "tools") : -1;
    record("MCP tools list", node >= 0 && response.nodes[node].type == CDX_JSON_ARRAY);
    valid = tool_call(&client, "tool_info", "{}", 3, &data);
    record(pilot ? "MCP full profile advertises a listed tool" : "MCP full profile advertises each listed tool exactly once",
        valid && advertised_tools_match(&data, &response, node, pilot));
    cdx_json_free(&data);
    {
        int tool = node >= 0 ? response.nodes[node].first : -1;
        unsigned count = 0;
        unsigned tool_limit = pilot ? 1u : 64u;
        int titles_valid = 1, schemas_valid = 1, execution_title = 0, stat_title = 0, discovery_title = 0, current_time_title = 0;
        int execution_help = 0, read_help = 0, search_help = 0, sftp_fields = 0, ssh_fields = 0;
        for (; tool >= 0 && count < tool_limit && GetTickCount64() < deadline; tool = response.nodes[tool].next, ++count) {
            int title = cdx_json_get(&response, tool, "title");
            int description = cdx_json_get(&response, tool, "description");
            int schema = cdx_json_get(&response, tool, "inputSchema");
            const char *help = description >= 0 && response.nodes[description].type == CDX_JSON_STRING
                ? response.nodes[description].string : "";
            unsigned remaining = 1024;
            if (title < 0 || response.nodes[title].type != CDX_JSON_STRING || !*response.nodes[title].string) titles_valid = 0;
            if (!*help || !schema_documented(&response, schema, 0, &remaining)) schemas_valid = 0;
            if (string_is(&response, tool, "name", "execute_program")) {
                execution_title = string_is(&response, tool, "title", "执行本地程序");
                execution_help = strstr(help, "1..8") && strstr(help, "8388608") && strstr(help, "262144") && strstr(help, "32768") &&
                    strstr(help, "steps") && strstr(help, "timeout_ms");
                record("MCP single and sequential execution expose eight templates and strict output encodings", execution_template_schema(&response, schema));
            }
            if (string_is(&response, tool, "name", "read_files")) read_help = strstr(help, "1..32") && strstr(help, "262144");
            if (string_is(&response, tool, "name", "search_text")) search_help = strstr(help, "stat") != NULL;
            if (string_is(&response, tool, "name", "sftp"))
                sftp_fields = sftp_schema(&response, schema) && strstr(help, "1 GiB per file or tree");
            if (string_is(&response, tool, "name", "ssh")) {
                int properties = cdx_json_get(&response, schema, "properties");
                int backend = cdx_json_get(&response, properties, "backend");
                int choices = cdx_json_get(&response, backend, "enum");
                int first = choices < 0 ? -1 : response.nodes[choices].first;
                int second = first < 0 ? -1 : response.nodes[first].next;
                int third = second < 0 ? -1 : response.nodes[second].next;
                ssh_fields = string_is(&response, backend, "default", "auto") && third >= 0 &&
                    response.nodes[first].type == CDX_JSON_STRING && !strcmp(response.nodes[first].string, "auto") &&
                    response.nodes[second].type == CDX_JSON_STRING && !strcmp(response.nodes[second].string, "native") &&
                    response.nodes[third].type == CDX_JSON_STRING && !strcmp(response.nodes[third].string, "openssh") &&
                    string_is(&response, cdx_json_get(&response, properties, "profile"), "type", "string") &&
                    string_is(&response, cdx_json_get(&response, properties, "reuse_ms"), "type", "integer") &&
                    string_is(&response, cdx_json_get(&response, properties, "tunnel_id"), "type", "string") &&
                    string_is(&response, cdx_json_get(&response, properties, "known_hosts_path"), "type", "string");
            }
            if (string_is(&response, tool, "name", "stat")) stat_title = title >= 0;
            if (string_is(&response, tool, "name", "find_program")) discovery_title = title >= 0;
            if (string_is(&response, tool, "name", "current_time")) current_time_title = string_is(&response, tool, "title", "读取当前时间");
        }
        record(pilot ? "MCP first tool exposes a title" : "MCP forty-two tools expose human-readable titles",
            titles_valid && (pilot ? count == 1 : count == FULL_PROFILE_TOOLS && tool < 0 && execution_title && stat_title && discovery_title && current_time_title));
        record("MCP tool descriptions cover nested fields and declared required names", schemas_valid &&
            (pilot ? count == 1 : count == FULL_PROFILE_TOOLS && tool < 0));
        if (!pilot) {
            record("MCP execute_program description explains batch fields and budgets", execution_help);
            record("MCP read_files description gives item and byte limits", read_help);
            record("MCP search_text description points to stat for path checks", search_help);
            record("MCP SFTP advertises file and directory transfer and comparison alongside inline actions", sftp_fields);
            record("MCP SSH advertises automatic backend selection, profiles and tunnels", ssh_fields);
        }
    }
    cdx_json_free(&response);
    execution_validation_cases(&client, pilot);
    sftp_validation_cases(&client, pilot);
    combined_read_cases(&client, pilot);
    metadata_cases(&client, pilot);
    execution_template_cases(&client, pilot);
    if (!pilot) gh_failure_cases(&client);
    first_call_cases(&client, git, pilot);
    if (pilot) { create_file_cases(&client, 1); record("MCP EOF exits cleanly", wire_stop(&client)); return passed == total ? 0 : 1; }
    execution_batch_cases(&client, fixture);
    queue_core_cases();
    queue_cases(program, fixture);
    process_snapshot_cases(&client);
    current_time_cases(&client);
    screenshot_cases(&client);
    phone_cases(&client);
    valid = wire_send(&client, malformed, sizeof(malformed) - 1) && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, cdx_json_get(&response, 0, "error"), "code") : -1;
    record("MCP malformed JSON reports parse error", node >= 0 && response.nodes[node].number == -32700); cdx_json_free(&response);
    valid = wire_send(&client, large_id, sizeof(large_id) - 1) && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, 0, "id") : -1;
    record("MCP large request id unchanged", node >= 0 && response.nodes[node].number_length == 16 && memcmp(response.nodes[node].number_text, "9007199254740993", 16) == 0); cdx_json_free(&response);
    valid = wire_send(&client, omitted, sizeof(omitted) - 1) && wire_read(&client, &response);
    memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    record("MCP omitted empty arguments", valid && string_is(&data, 0, "status", "ok")); cdx_json_free(&response); cdx_json_free(&data);
    record("MCP unknown tool uses JSON-RPC error", tool_rpc_error(&client, "missing_tool", "{}", 5, -32602));
    record("MCP non-object tool arguments use JSON-RPC error", tool_rpc_error(&client, "tool_info", "[]", 6, -32602));
    record("MCP domain validation preserves inner status and isError", tool_result_is_error(&client, "read_file", "{\"path\":123}", 7, "validation_error"));
    valid = wire_send(&client, nul_frame, sizeof(nul_frame) - 1) && wire_read(&client, &response);
    node = valid ? cdx_json_get(&response, cdx_json_get(&response, 0, "error"), "code") : -1;
    record("MCP rejects raw NUL without truncation", node >= 0 && response.nodes[node].number == -32700); cdx_json_free(&response);
    workspace_cases(&client);
    mixed_edit_cases(&client);
    presentation_cases(&client, fixture);
    cp936_capture_cases(&client, fixture);
    create_file_cases(&client, 0);
    line_read_cases(&client);
    tail_raw_cases(&client);
    batch_read_cases(&client);
    filesystem_cases(&client);
    create_directory_cases(&client);
    capability_gap_cases(&client, program);
    verify_encoding_cases(&client, program);
    environment_cases(&client, fixture);
    process_query_cases(&client);
    ssh_cases(&client);
    {
        static const char *names[] = {"http", "network", "serial", "sftp", "http", "network", "ssh", "sftp"};
        static const char *invalid[] = {
            "{\"url\":\"file:///not-http\",\"timeout_ms\":false}",
            "{\"protocol\":\"tcp\",\"host\":\"127.0.0.1\",\"port\":false}",
            "{\"action\":\"list\",\"timeout_ms\":false}",
            "{\"target\":{\"host\":\"127.0.0.1\",\"password\":\"rejected\"},\"path\":\"/x\"}",
            "{\"url\":\"https://example.com/\",\"proxy\":false}",
            "{\"protocol\":\"tcp\",\"host\":\"127.0.0.1\",\"port\":22,\"proxy\":false}",
            "{\"target\":{\"host\":\"127.0.0.1\"},\"proxy\":false}",
            "{\"target\":{\"host\":\"127.0.0.1\"},\"path\":\"/x\",\"proxy\":false}"
        };
        for (unsigned int i = 0; i < 8u && GetTickCount64() < deadline; ++i) {
            cdx_json result;
            int accepted = tool_call(&client, names[i], invalid[i], 1930 + (int)i, &result);
            record("MCP communication tools reject malformed typed fields before dispatch", accepted && string_is(&result, 0, "status", "validation_error"));
            cdx_json_free(&result);
        }
    }
    wire_execute(&client, fixture, "streams", 10);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    record("MCP process stdout/stderr preserved", valid && string_is(&data, 0, "status", "completed") && string_is(&data, 0, "stdout", "stdout\r\n\n") && string_is(&data, 0, "stderr", "stderr\n"));
    cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "tree", 14);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    node = valid ? cdx_json_get(&data, 0, "active_processes_before_cleanup") : -1;
    record("MCP parent success reports remaining owned processes", valid && string_is(&data, 0, "status", "completed") &&
        number_is(&data, "exit_code", 0) && node >= 0 && data.nodes[node].type == CDX_JSON_NUMBER && data.nodes[node].number >= 1);
    record("MCP parent-exit cleanup reports no active owned processes", valid && bool_is(&data, "cleanup_complete", 1) &&
        number_is(&data, "active_processes_after_cleanup", 0));
    cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "invalid-utf8", 12);
    valid = wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    record("MCP invalid UTF8 preserves process status and original base64", valid && string_is(&data, 0, "status", "encoding_error") &&
        string_is(&data, 0, "process_status", "completed") && number_is(&data, "exit_code", 0) && string_is(&data, 0, "stdout_base64", "dmFsaWT/Cg=="));
    cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "sleep", 11);
    Sleep(150);
    valid = wire_send(&client, cancel, sizeof(cancel) - 1) && wire_read(&client, &response); memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    node = valid ? cdx_json_get(&data, 0, "cleanup_complete") : -1;
    record("MCP asynchronous cancellation cleanup", valid && string_is(&data, 0, "status", "cancelled") && node >= 0 && data.nodes[node].boolean);
    cdx_json_free(&response); cdx_json_free(&data);
    wire_execute(&client, fixture, "sleep", 13);
    Sleep(150);
#ifdef _WIN32
    CloseHandle(client.input); client.input = NULL;
#else
    close(client.input); client.input = -1;
#endif
    valid = wire_read(&client, &response);
    memset(&data, 0, sizeof(data));
    valid = valid && wire_tool_data(&response, &data);
    node = valid ? cdx_json_get(&data, 0, "cleanup_complete") : -1;
    record("MCP EOF cancels the active process", valid && string_is(&data, 0, "status", "cancelled") && node >= 0 && data.nodes[node].boolean);
    cdx_json_free(&response); cdx_json_free(&data);
    record("MCP EOF exits cleanly", wire_stop(&client));
#ifndef _WIN32
    blocked_output_case(program, fixture, 0);
    blocked_output_case(program, fixture, 1);
    stopped_server_case(program, fixture);
    stdout_flags_case(program);
#endif
    printf("{\"status\":\"%s\",\"passed\":%u,\"total\":%u}\n", passed == total ? "PASS" : "FAIL", passed, total);
    return passed == total ? 0 : 1;
}


static void ssh_cases(wire_client *client) {
    static const char *const invalid[] = {
        "\"target\":{\"host\":\"-V\"}", "\"target\":{\"host\":\"host -oOption\"}",
        "\"target\":{\"host\":\"a@b\"}", "\"target\":{\"host\":\"$(hostname)\"}",
        "\"target\":{\"host\":\"alias:2222\"}", "\"target\":{\"host\":\"alias\\n\"}",
        "\"target\":{\"host\":\"alias\",\"port\":0}", "\"target\":{\"host\":\"alias\",\"user\":\"-V\"}",
        "\"target\":{\"host\":\"alias\",\"password\":\"forbidden\"}",
        "\"target\":{\"host\":\"alias\",\"credential\":\"unused\"}",
        "\"target\":{\"host\":\"alias\",\"private_key_path\":\"relative\"}",
        "\"target\":{\"host\":\"alias\",\"host_key_sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}",
        "\"target\":{\"host\":\"alias\"},\"bastion\":{}", "\"target\":{\"host\":\"alias\"},\"interaction\":{}",
        "\"target\":{\"host\":\"alias\"},\"proxy\":\"http://127.0.0.1:7890\"",
        "\"target\":{\"host\":\"alias\"},\"known_hosts_path\":\"relative\""
    };
    cdx_json data;
    int valid;
    memset(&data, 0, sizeof(data));
    valid = tool_call(client, "ssh", "{\"action\":\"execute\",\"target\":{\"host\":\"127.0.0.1\",\"password\":\"rejected\"},\"script\":\"id\\n\"}", 1920, &data);
    record("MCP native SSH rejects plaintext passwords before connecting", valid && string_is(&data, 0, "status", "validation_error") && string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"target\":{\"host\":\"127.0.0.1\",\"port\":0}}", 1921, &data);
    record("MCP native SSH validates port bounds before connecting", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
#ifdef _WIN32
    valid = tool_call(client, "ssh", "{\"backend\":\"native\",\"action\":\"execute\",\"script\":\"id\\n\","
        "\"target\":{\"host\":\"127.0.0.1\",\"user\":\"fixture\",\"credential\":\"alias\",\"agent\":true}}", 1940, &data);
    record("Native agent excludes a second authentication source", valid &&
        string_is(&data, 0, "status", "validation_error") && string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"route\":\"gateshell\",\"action\":\"execute\",\"require_root\":true,"
        "\"script\":\"id\\n\",\"target\":{\"host\":\"127.0.0.1\"},\"bastion\":{\"host\":\"127.0.0.1\"}}", 1941, &data);
    record("GateShell rejects caller-supplied endpoints before opening the vault", valid &&
        string_is(&data, 0, "status", "validation_error") && string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
#endif
    size_t checked = 0;
    for (; checked < sizeof(invalid) / sizeof(invalid[0]) && GetTickCount64() < deadline; ++checked) {
        char args[512];
        int length = snprintf(args, sizeof(args), "{\"backend\":\"openssh\",\"action\":\"execute\",\"script\":\"id\\n\",%s}", invalid[checked]);
        valid = length > 0 && (size_t)length < sizeof(args) && tool_call(client, "ssh", args, 2000u + (unsigned)checked, &data);
        record("OpenSSH rejects invalid values or unsupported trust inputs before spawn", valid &&
            string_is(&data, 0, "status", "validation_error") && string_is(&data, 0, "remote_outcome", "not_run") &&
            bool_is(&data, "target_authenticated", 0) && bool_is(&data, "cleanup_complete", 1));
        cdx_json_free(&data);
    }
    record("OpenSSH input checks finish within the deadline", checked == sizeof(invalid) / sizeof(invalid[0]));
    valid = tool_call(client, "ssh", "{\"backend\":\"openssh\",\"target\":{\"host\":\"alias\"}}", 1923, &data);
    record("OpenSSH never turns a probe into login", valid && string_is(&data, 0, "status", "validation_error") &&
        string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"backend\":\"unknown\",\"target\":{\"host\":\"127.0.0.1\"}}", 1924, &data);
    record("Unknown SSH backend cannot trigger a native connection", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"known_hosts_path\":\"x\",\"target\":{\"host\":\"127.0.0.1\"}}", 1925, &data);
    record("Native SSH never ignores requested OpenSSH trust file", valid && string_is(&data, 0, "backend", "native") &&
        string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "sftp", "{\"target\":{\"host\":\"trusted-alias\"},\"path\":\"/file\",\"known_hosts_path\":\"relative\"}", 1926, &data);
    record("OpenSSH SFTP auto selection validates trust before connecting", valid && string_is(&data, 0, "backend", "openssh") &&
        string_is(&data, 0, "status", "validation_error") && string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"target\":{\"host\":\"trusted-alias\"},\"action\":\"execute\"}", 1927, &data);
    record("Alias chooses OpenSSH before script validation", valid && string_is(&data, 0, "backend_reason", "host_alias") &&
        string_is(&data, 0, "backend", "openssh") && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"target\":{\"host\":\"127.0.0.1\",\"credential\":\"unused\"},"
        "\"action\":\"execute\",\"known_hosts_path\":\"x\",\"script\":\"id\\n\"}", 1928, &data);
    record("Credential identity never falls back to OpenSSH trust", valid && string_is(&data, 0, "backend", "native") &&
        string_is(&data, 0, "backend_reason", "credential_alias") && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"profile\":\"lab\",\"target\":{\"host\":\"127.0.0.1\"}}", 1929, &data);
    record("A profile cannot be redirected to a different target", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"target\":{\"host\":\"127.0.0.1\"},\"reuse_ms\":2000}", 1930, &data);
    record("Probes cannot consume a retained login", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "sftp", "{\"target\":{\"host\":\"alias\"},\"path\":\"/file\",\"reuse_ms\":2000}", 1931, &data);
    record("OpenSSH never accepts native connection reuse", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"action\":\"execute\",\"target\":{\"host\":\"127.0.0.1\"},"
        "\"script\":\"true\\n\",\"reuse_ms\":999}", 1932, &data);
    record("Invalid reuse lifetime fails before dispatch", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
#ifdef _WIN32
    valid = tool_call(client, "ssh", "{\"action\":\"tunnel_list\"}", 1970, &data);
    record("No listener in a new MCP session", valid && string_is(&data, 0, "status", "completed") &&
        cdx_json_get(&data, 0, "tunnels") >= 0 && data.nodes[cdx_json_get(&data, 0, "tunnels")].first < 0);
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"action\":\"tunnel_create\",\"local_host\":\"0.0.0.0\","
        "\"remote_host\":\"127.0.0.1\",\"remote_port\":22,\"target\":{\"host\":\"127.0.0.1\"}}", 1971, &data);
    record("Tunnel never accepts a caller-supplied bind address", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
    valid = tool_call(client, "ssh", "{\"action\":\"tunnel_close\",\"tunnel_id\":\"00000000000000000000000000000000\"}", 1972, &data);
    record("No closing someone else's tunnel", valid && string_is(&data, 0, "status", "not_found"));
    cdx_json_free(&data);
#endif
#ifndef _WIN32
    valid = tool_call(client, "ssh", "{\"target\":{\"host\":\"127.0.0.1\"}}", 1922, &data);
    record("MCP native SSH Linux platform boundary is explicit", valid && string_is(&data, 0, "status", "not_supported") && string_is(&data, 0, "remote_outcome", "not_run"));
    cdx_json_free(&data);
#endif
}

static void current_time_cases(wire_client *client) {
    cdx_json data;
    int valid;
    int value;
    memset(&data, 0, sizeof(data));
    valid = tool_call(client, "current_time", "{}", 1900, &data);
    value = valid ? cdx_json_get(&data, 0, "value") : -1;
    record("MCP native current time replaces the PowerShell offset expression", valid &&
        string_is(&data, 0, "status", "ok") && value >= 0 && data.nodes[value].type == CDX_JSON_STRING &&
        strlen(data.nodes[value].string) == 33 && data.nodes[value].string[19] == '.' &&
        data.nodes[value].string[27] == '+' && !strcmp(data.nodes[value].string + 28, "08:00") &&
        string_is(&data, 0, "source", "native_realtime_clock"));
    cdx_json_free(&data);
    valid = tool_call(client, "current_time", "{\"offset_minutes\":-330}", 1901, &data);
    value = valid ? cdx_json_get(&data, 0, "value") : -1;
    record("MCP current time formats an explicit fixed offset", valid && string_is(&data, 0, "status", "ok") &&
        value >= 0 && data.nodes[value].type == CDX_JSON_STRING && data.nodes[value].string[27] == '-' &&
        !strcmp(data.nodes[value].string + 28, "05:30"));
    cdx_json_free(&data);
    valid = tool_call(client, "current_time", "{\"offset_minutes\":841.5}", 1902, &data);
    record("MCP current time rejects fractional offsets", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
}

static void process_query_cases(wire_client *client) {
    cdx_json data;
    int valid;
#ifdef _WIN32
    char arguments[256];
    int array, entry, command, creation;
    unsigned inspected = 0;
    wchar_t actual[32768];
    FILETIME created, exited, kernel, user;
    ULARGE_INTEGER ticks;
    char exact_ticks[32];
    (void)snprintf(arguments, sizeof(arguments), "{\"name\":\"cdx-stdio-tests.exe\",\"max_entries\":8}");
    valid = tool_call(client, "query_processes", arguments, 1910, &data);
    array = valid ? cdx_json_get(&data, 0, "entries") : -1;
    entry = array >= 0 ? data.nodes[array].first : -1;
    for (; entry >= 0 && inspected < 8; entry = data.nodes[entry].next, ++inspected) {
        int pid = cdx_json_get(&data, entry, "pid");
        if (pid >= 0 && data.nodes[pid].type == CDX_JSON_NUMBER &&
            data.nodes[pid].number == (double)GetCurrentProcessId()) break;
    }
    command = entry >= 0 ? cdx_json_get(&data, entry, "command_line") : -1;
    record("MCP native process query finds the live client", valid &&
        (string_is(&data, 0, "status", "ok") || string_is(&data, 0, "status", "partial")) && entry >= 0);
    record("MCP native process query preserves original command line", command >= 0 &&
        data.nodes[command].type == CDX_JSON_STRING &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data.nodes[command].string, -1, actual, 32768) &&
        !wcscmp(actual, GetCommandLineW()));
    ticks.QuadPart = 0;
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        ticks.LowPart = created.dwLowDateTime; ticks.HighPart = created.dwHighDateTime;
    }
    (void)snprintf(exact_ticks, sizeof(exact_ticks), "%llu", ticks.QuadPart);
    creation = entry >= 0 ? cdx_json_get(&data, entry, "creation_filetime") : -1;
    record("MCP process creation ticks preserve the exact JSON integer", creation >= 0 && ticks.QuadPart &&
        data.nodes[creation].type == CDX_JSON_NUMBER && data.nodes[creation].number_length == strlen(exact_ticks) &&
        !memcmp(data.nodes[creation].number_text, exact_ticks, strlen(exact_ticks)));
    cdx_json_free(&data);
#else
    valid = tool_call(client, "query_processes", "{\"name\":\"cdx\"}", 1910, &data);
    record("MCP Windows process query is explicitly unsupported on Linux", valid && string_is(&data, 0, "status", "not_supported"));
    cdx_json_free(&data);
#endif
    valid = tool_call(client, "query_processes", "{\"max_entries\":0}", 1911, &data);
    record("MCP native process query validates before inspection", valid && string_is(&data, 0, "status", "validation_error"));
    cdx_json_free(&data);
}

#ifdef _WIN32
#include "sftp_loopback.h"
#include "ssh_loopback.h"
#endif

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "gh-network-error")) {
        (void)fputs("failed to connect to api.github.com: proxyconnect tcp: connection refused\n", stderr);
        return 1;
    }
    if (argc >= 2 && !strcmp(argv[1], "gh-auth-error")) {
        (void)fputs("You are not logged in. To log in, run: gh auth login\n", stderr);
        return 4;
    }
#ifndef _WIN32
    (void)signal(SIGPIPE, SIG_IGN);
    if (getenv("CDX_TEST_ARGV_ONLY")) {
#else
    if ((argc == 4 || argc == 5) && !strcmp(argv[1], "--sftp-loopback"))
        return sftp_loopback(argv[2], argv[3], argc == 5 && !strcmp(argv[4], "--pilot"));
    if ((argc == 7 || argc == 8) && !strcmp(argv[1], "--ssh-loopback"))
        return ssh_loopback(argv[2], argv[3], argv[4], argv[5], argv[6], argc == 8 && !strcmp(argv[7], "--pilot"));
    if (GetEnvironmentVariableW(L"CDX_TEST_ARGV_ONLY", NULL, 0)) {
#endif
        int i;
        deadline = GetTickCount64() + 1000;
        for (i = 1; i < argc && i <= 32 && GetTickCount64() < deadline; ++i)
            (void)printf("%s%s", i == 1 ? "" : "|", argv[i]);
        return i == argc ? 0 : 1;
    }
    if (argc != 3 && argc != 4) { fprintf(stderr, "Usage: cdx-stdio-tests cdx.exe fixture.exe [--pilot]\n"); return 2; }
    return wire_suite(argv[1], argv[2], argc == 4 && strcmp(argv[3], "--pilot") == 0);
}
