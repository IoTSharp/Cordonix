#ifndef CDX_SSH_WIN32_INTERNAL_H
#define CDX_SSH_WIN32_INTERNAL_H

#include <winsock2.h>
#include "cdx/ssh.h"
#include <libssh2.h>
#include <libssh2_sftp.h>

#define SSH_POLLS 60000u

typedef struct ssh_secret {
    char user[256];
    char *password;
    char *key;
    size_t key_size;
} ssh_secret;

typedef struct ssh_context {
    const cdx_ssh_request *request;
    cdx_ssh_result *result;
    uint64_t deadline;
    unsigned int polls;
    SOCKET socket;
    LIBSSH2_SESSION *bastion, *target;
    LIBSSH2_CHANNEL *forward, *channel;
    LIBSSH2_SFTP *sftp;
    LIBSSH2_SFTP_HANDLE *sftp_handle;
    size_t allocations;
    ssh_secret bastion_secret, target_secret, su_secret;
} ssh_context;

static inline int stopped(ssh_context *context, int pause) {
    if (context->request->cancellation && WaitForSingleObject(context->request->cancellation, 0) == WAIT_OBJECT_0) {
        context->result->status = "cancelled"; context->result->message = "SSH operation cancelled"; return 1;
    }
    if (++context->polls > (context->request->sftp && context->request->sftp->local_path ? 262144u : SSH_POLLS) || GetTickCount64() >= context->deadline) {
        context->result->status = "timed_out"; context->result->message = "SSH deadline or operation budget reached"; return 1;
    }
    if (pause) Sleep(10);
    return 0;
}

int cdx_tunnel_start(ssh_context *context);
void cdx_ssh_cleanup(ssh_context *context);
int cdx_sftp_validate_paths(const cdx_sftp_options *options);
int cdx_sftp_transfer(ssh_context *context);

#endif
