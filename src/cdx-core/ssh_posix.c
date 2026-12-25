#include "ssh_client.h"
#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int cdx_ssh_literal_ip(const char *host) {
    struct in6_addr address;
    return inet_pton(AF_INET, host, &address) == 1 || inet_pton(AF_INET6, host, &address) == 1;
}

int cdx_openssh_file(const char *path) {
    struct stat info;
    return path[0] == '/' && stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

void cdx_openssh_run(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result) {
    process->program = "/usr/bin/ssh";
    process->cwd = "/";
    process->args = args;
    process->arg_count = count;
    if (cdx_can_execute(process)) (void)cdx_execute(process, result);
    else result->status = CDX_SPAWN_ERROR;
}

void cdx_ssh_native_execute(const cdx_ssh_request *request, cdx_ssh_result *result) {
    (void)request;
    memset(result, 0, sizeof(*result));
    result->status = "not_supported";
    result->stage = "platform";
    result->message = "Native SSH currently uses the Windows CNG backend";
    result->cleanup_complete = 1;
}
void cdx_ssh_result_free(cdx_ssh_result *result) {
    free(result->stdout_data);
    free(result->stderr_data);
    memset(result, 0, sizeof(*result));
}
