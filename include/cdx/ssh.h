#ifndef CDX_SSH_H
#define CDX_SSH_H

#include "cdx/platform.h"
#include "cdx/proxy.h"
#include <stddef.h>
#include <stdint.h>

#define CDX_SSH_MAX_SCRIPT 65536u
#define CDX_SSH_MAX_OUTPUT (8u * 1024u * 1024u)
#define CDX_SSH_INLINE_MAX_OUTPUT 262144u
#define CDX_SFTP_MAX_BYTES UINT64_C(1073741824)

typedef struct cdx_ssh_endpoint {
    const char *host;
    unsigned int port;
    const char *user;
    const char *credential;
    const char *private_key_path;
    const char *host_key_sha256;
    int agent;
    const char *agent_key_sha256;
    const char *password; /* Internal session material. Never populated from public JSON. */
} cdx_ssh_endpoint;

typedef struct cdx_ssh_interaction {
    const char *ready_prompt;
    const char *selection;
    const char *selection_prefix;
    const char *password_prompt;
    const char *shell_prompt;
    const char *su_credential;
    const char *su_password_prompt;
    const char *root_prompt;
    const char *asset_index;
} cdx_ssh_interaction;

typedef struct cdx_sftp_options {
    const char *operation;
    const char *path;
    const unsigned char *data;
    size_t data_size;
    uint64_t offset;
    size_t read_bytes;
    int allow_write;
    const char *local_path;
    int recursive;
} cdx_sftp_options;

#define CDX_SSH_MAX_TUNNELS 4u
typedef struct cdx_ssh_forward {
    const char *remote_host;
    unsigned int remote_port, local_port;
    uint32_t ttl_ms;
} cdx_ssh_forward;

typedef struct cdx_ssh_tunnel cdx_ssh_tunnel;
typedef struct cdx_ssh_session {
    cdx_ssh_tunnel *slots[CDX_SSH_MAX_TUNNELS];
    struct ssh_context *idle;
} cdx_ssh_session;

typedef struct cdx_ssh_tunnel_info {
    char id[33], remote_host[254];
    unsigned int local_port, remote_port, connections, failures, active_connections;
    int openssh, count_known;
    uint64_t remaining_ms;
    int active, forwarding, cleanup_complete;
} cdx_ssh_tunnel_info;

#ifdef _WIN32
const char *cdx_native_ssh_crypto(void);
void cdx_ssh_tunnel_inspect(cdx_ssh_tunnel *tunnel, cdx_ssh_tunnel_info *info);
int cdx_ssh_tunnel_close(cdx_ssh_tunnel **slot);
int cdx_ssh_session_expire(cdx_ssh_session *session, int force);
int cdx_ssh_session_clear(cdx_ssh_session *session);
#endif

typedef struct cdx_ssh_request {
    const char *action;
    const char *route;
    cdx_ssh_endpoint target;
    cdx_ssh_endpoint bastion;
    cdx_ssh_interaction interaction;
    const char *script;
    const char *public_key_path;
    uint32_t timeout_ms;
    size_t output_limit_bytes;
    int require_root;
    cdx_cancel_handle cancellation;
    const cdx_sftp_options *sftp;
    const char *proxy;
    const char *backend; /* NULL or auto selects once, before any connection. */
    const char *known_hosts_path;
    const cdx_ssh_forward *forward;
    cdx_ssh_session *session;
    uint32_t reuse_ms;
} cdx_ssh_request;

typedef struct cdx_ssh_result {
    const char *status;
    const char *stage;
    const char *message;
    const char *backend;
    const char *backend_reason;
    const char *error_kind;
    int libssh2_error;
    char libssh2_message[256];
    char libssh2_negotiation[1024];
    char libssh2_exchange_hash[129];
    char cng_api[64];
    int32_t cng_status;
    uint64_t handshake_ms;
    unsigned int handshake_calls;
    char kex_method[128], host_key_method[128];
    unsigned int direct_budget_ms;
    unsigned int proxy_budget_ms;
    int private_first_hop;
    char host_key_sha256[65];
    char bastion_host_key_sha256[65];
    const char *host_key_type;
    const char *bastion_host_key_type;
    int target_authenticated;
    int bastion_authenticated;
    int asset_selected, root_verified;
    int connection_reused, connection_retained;
    int key_installed, key_auth_verified;
    int dispatch_uncertain;
    int client_exit_known;
    uint32_t client_exit_code;
    unsigned char *stdout_data;
    size_t stdout_size;
    unsigned char *stderr_data;
    size_t stderr_size;
    uint64_t elapsed_ms;
    int exit_code;
    int exit_code_known;
    int remote_command_started;
    int target_host_key_verified;
    int bastion_host_key_verified;
    int cleanup_complete;
    int remote_result_known;
    uint64_t file_size;
    unsigned long file_attribute_flags;
    unsigned long file_permissions;
    unsigned long sftp_error;
    size_t transferred_bytes;
    size_t files_verified;
    size_t directories_verified;
    size_t verified_bytes;
    int comparison_complete;
    int matches;
    const char *difference;
    char difference_path[4097];
    size_t session_allocations_remaining;
    cdx_proxy_result proxy;
    cdx_ssh_tunnel *tunnel; /* Successful creation transfers ownership to the session. */
} cdx_ssh_result;

cdx_path_char *cdx_ssh_path(const char *path);
cdx_path_char *cdx_ssh_profiles_path(void);
int cdx_openssh_file(const char *path);
const char *cdx_ssh_select_backend(const cdx_ssh_request *request, const char **reason);
void cdx_ssh_execute(const cdx_ssh_request *request, cdx_ssh_result *result);
void cdx_ssh_result_free(cdx_ssh_result *result);
#endif
