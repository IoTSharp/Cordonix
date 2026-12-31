#ifndef CDX_SSH_WIN32_INTERNAL_H
#define CDX_SSH_WIN32_INTERNAL_H

#include <winsock2.h>
#include "cdx/ssh.h"
#include <libssh2.h>
#include <libssh2_sftp.h>

#define SSH_POLLS 60000u

typedef struct ssh_secret {
    char user[256];
    FILETIME last_written;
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
    char identity[65];
    uint64_t expires;
    const char *script_override;
    int force_password;
    int force_key;
    char cng_api[64];
    int32_t cng_status;
    char local_kex_sha256[65], remote_kex_sha256[65];
    size_t local_kex_len, remote_kex_len;
    ssh_secret bastion_secret, target_secret, su_secret;
} ssh_context;

int cdx_gate_secrets(ssh_context *context);
void cdx_agent_context(ssh_context *context);
int cdx_known_hosts(ssh_context *context, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint, int prepare);
int cdx_agent_auth(ssh_context *context, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint);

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
void cdx_wincng_set_context(ssh_context *context);
void cdx_wincng_clear_context(void);
void cdx_libssh2_session_diagnostic(LIBSSH2_SESSION *session, char *output, size_t capacity);
void cdx_libssh2_session_snapshot(LIBSSH2_SESSION *session);
void cdx_libssh2_session_hash(LIBSSH2_SESSION *session, char *output, size_t capacity);
void cdx_ssh_cleanup(ssh_context *context);
int cdx_sftp_validate_paths(const cdx_sftp_options *options);
int cdx_sftp_transfer(ssh_context *context);

#endif
