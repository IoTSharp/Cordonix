#ifndef CDX_SSH_CLIENT_H
#define CDX_SSH_CLIENT_H

#include "cdx/ssh.h"
#include "cdx/process.h"

void cdx_ssh_native_execute(const cdx_ssh_request *request, cdx_ssh_result *result);
void cdx_openssh_run(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result);
int cdx_openssh_file(const char *path);
int cdx_ssh_literal_ip(const char *host);

#endif
