#include "ssh_client.h"
#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char *cdx_ssh_path(const char *path) { return strdup(path); }

int cdx_ssh_literal_ip(const char *host) {
    struct in6_addr address;
    return inet_pton(AF_INET, host, &address) == 1 || inet_pton(AF_INET6, host, &address) == 1;
}

char *cdx_ssh_profiles_path(void) {
    static const char suffix[] = "/.cordonix/ssh-profiles.json";
    const char *home = getenv("HOME");
    size_t length = home ? strlen(home) : 0;
    char *path;
    if (!length || length > 4096u - sizeof(suffix) || *home != '/') return NULL;
    path = malloc(length + sizeof(suffix));
    if (path) { memcpy(path, home, length); memcpy(path + length, suffix, sizeof(suffix)); }
    return path;
}

int cdx_openssh_file(const char *path) {
    struct stat info;
    return path[0] == '/' && stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

void cdx_openssh_run(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result, cdx_exchange *exchange) {
    process->program = "/usr/bin/ssh";
    process->cwd = "/";
    process->args = args;
    process->arg_count = count;
    if (cdx_can_execute(process)) (void)cdx_execute_exchange(process, result, exchange);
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
