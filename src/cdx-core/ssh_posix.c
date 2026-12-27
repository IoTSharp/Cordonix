#include "ssh_client.h"
#include "sftp_local.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

const char *cdx_sftp_local_open(cdx_sftp_local *local, const char *path, int download, uint64_t *size) {
    if (download) {
        static const char suffix[] = ".cdx-sftp-XXXXXX";
        const char *leaf = strrchr(path, '/');
        struct stat existing;
        size_t prefix;
        if (!leaf) return "validation_error";
        if (!lstat(path, &existing)) return "already_exists";
        if (errno != ENOENT) return "io_error";
        prefix = (size_t)(leaf + 1 - path);
        local->temporary = malloc(prefix + sizeof(suffix));
        if (!local->temporary) return "io_error";
        memcpy(local->temporary, path, prefix);
        memcpy(local->temporary + prefix, suffix, sizeof(suffix));
        local->file = mkstemp(local->temporary);
        if (local->file < 0) {
            free(local->temporary);
            local->temporary = NULL;
            return "io_error";
        }
    } else {
        local->file = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (local->file < 0) return errno == ENOENT ? "not_found" : "io_error";
        if (fstat(local->file, &local->before) || !S_ISREG(local->before.st_mode) || local->before.st_size < 0) {
            close(local->file);
            return "validation_error";
        }
        *size = (uint64_t)local->before.st_size;
    }
    local->path = path;
    local->download = download;
    return NULL;
}

int cdx_sftp_local_read(cdx_sftp_local *local, unsigned char *bytes, size_t n) {
    return read(local->file, bytes, n) == (ssize_t)n;
}

int cdx_sftp_local_write(cdx_sftp_local *local, const unsigned char *bytes, size_t n) {
    return write(local->file, bytes, n) == (ssize_t)n;
}

int cdx_sftp_local_rewind(cdx_sftp_local *local, uint64_t size) {
    struct stat actual;
    return (!local->download || !fsync(local->file)) && !fstat(local->file, &actual) &&
        (uint64_t)actual.st_size == size && lseek(local->file, 0, SEEK_SET) == 0;
}

const char *cdx_sftp_local_close(cdx_sftp_local *local, int publish, int *clean) {
    struct stat current, named;
    const char *error = NULL;
    if (!local->path) return NULL;
    if (local->download) {
        if (fstat(local->file, &current) || lstat(local->temporary, &named) ||
            current.st_dev != named.st_dev || current.st_ino != named.st_ino) {
            *clean = 0;
            error = "file_changed";
        } else {
            if (publish && link(local->temporary, local->path)) error = errno == EEXIST ? "already_exists" : "io_error";
            if (unlink(local->temporary)) *clean = 0;
        }
        free(local->temporary);
        local->temporary = NULL;
    } else if (publish) {
        const struct stat *before = &local->before;
        if (lstat(local->path, &named) || named.st_dev != before->st_dev || named.st_ino != before->st_ino ||
            named.st_size != before->st_size || named.st_mtim.tv_sec != before->st_mtim.tv_sec ||
            named.st_mtim.tv_nsec != before->st_mtim.tv_nsec || named.st_ctim.tv_sec != before->st_ctim.tv_sec ||
            named.st_ctim.tv_nsec != before->st_ctim.tv_nsec) error = "file_changed";
    }
    if (close(local->file)) { *clean = 0; error = "io_error"; }
    local->path = NULL;
    return error;
}
