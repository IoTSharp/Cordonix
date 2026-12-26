#ifndef CDX_SSH_CLIENT_H
#define CDX_SSH_CLIENT_H

#include "cdx/ssh.h"
#include "process_exchange.h"

void cdx_ssh_native_execute(const cdx_ssh_request *request, cdx_ssh_result *result);
void cdx_openssh_run(const char *const *args, size_t count, cdx_exec_request *process, cdx_exec_result *result, cdx_exchange *exchange);
#ifdef _WIN32
void cdx_openssh_watch(const char *const *, size_t, cdx_exec_request *, cdx_exec_result *, cdx_process_watch *);
void cdx_openssh_tunnel(const cdx_ssh_request *, const char **, size_t, cdx_ssh_result *);
#endif
const char *cdx_openssh_diagnostic(const unsigned char *bytes);
void cdx_openssh_sftp(const cdx_ssh_request *, const char *const *, size_t, cdx_exec_request *, cdx_ssh_result *);
int cdx_ssh_literal_ip(const char *host);

#endif
