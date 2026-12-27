#define WIN32_LEAN_AND_MEAN
#include "ssh_win32_internal.h"
#include "cdx/document.h"
#include "cdx/json.h"
#include "file_ops_internal.h"
#include <wincrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int identity_error(ssh_context *c, const char *status, const char *kind, const char *message) {
    c->result->status = status;
    c->result->error_kind = kind;
    c->result->message = message;
    return 0;
}

static int user_document(const wchar_t *suffix, const char *explicit_path, cdx_document *doc) {
    wchar_t *path = explicit_path ? cdx_ssh_path(explicit_path) : cdx_ssh_profiles_path();
    int ok = 0;
    if (!path) return 0;
    if (!explicit_path) {
        wchar_t *dir = wcsrchr(path, L'\\');
        if (!dir) goto done;
        *dir = 0;
        dir = wcsrchr(path, L'\\');
        if (!dir) goto done;
        *dir = 0;
        if (wcscat_s(path, 32768u, suffix)) goto done;
    }
    ok = cdx_document_open(doc, path, CDX_ENCODING_AUTO) == CDX_STATUS_OK &&
         (doc->encoding == CDX_ENCODING_UTF8 || doc->encoding == CDX_ENCODING_UTF8_BOM) &&
         doc->text_length <= 1024u * 1024u;
done:
    free(path);
    return ok;
}

static const char *field(const cdx_json *json, int object, const char *key) {
    int node = cdx_json_get(json, object, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_STRING ? json->nodes[node].string : NULL;
}

/* Same CurrentUser format and entropy as the existing vault. No plaintext
   crosses the request boundary or enters a profile. */
static int unlock(const char *encoded, ssh_secret *secret) {
    static unsigned char scope[] = "usm-gateshell-ssh:v1";
    DATA_BLOB entropy = {sizeof(scope) - 1u, scope}, cipher = {0}, clear = {0};
    int ok = 0;
    if (!encoded || !*encoded || strlen(encoded) > 32768u ||
        !CryptStringToBinaryA(encoded, 0, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                              NULL, &cipher.cbData, NULL, NULL) || !cipher.cbData) return 0;
    cipher.pbData = malloc(cipher.cbData);
    if (cipher.pbData && CryptStringToBinaryA(encoded, 0, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                                             cipher.pbData, &cipher.cbData, NULL, NULL) &&
        CryptUnprotectData(&cipher, NULL, &entropy, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &clear) &&
        clear.cbData && clear.cbData <= 8192u && !memchr(clear.pbData, 0, clear.cbData) &&
        !memchr(clear.pbData, '\r', clear.cbData) && !memchr(clear.pbData, '\n', clear.cbData) &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)clear.pbData, (int)clear.cbData, NULL, 0)) {
        secret->password = calloc((size_t)clear.cbData + 1u, 1);
        if (secret->password) { memcpy(secret->password, clear.pbData, clear.cbData); ok = 1; }
    }
    if (clear.pbData) { SecureZeroMemory(clear.pbData, clear.cbData); LocalFree(clear.pbData); }
    free(cipher.pbData);
    return ok;
}

int cdx_gate_secrets(ssh_context *c) {
    const cdx_ssh_request *q = c->request;
    const char *aliases[] = {q->bastion.credential, q->target.credential, q->interaction.su_credential};
    const char *users[] = {q->bastion.user, q->target.user, "root"};
    ssh_secret *dest[] = {&c->bastion_secret, &c->target_secret, &c->su_secret};
    const char *values[3] = {NULL};
    cdx_document doc = {0};
    cdx_json vault = {0};
    int ok = 0;
    c->result->stage = "credential_lookup";
    if (!user_document(L"\\.codex\\secrets\\usm-gateshell-ssh\\credentials.json", NULL, &doc) ||
        !cdx_json_parse(&vault, doc.text_utf8, doc.text_length) || !vault.nodes ||
        !vault.count || vault.nodes[0].type != CDX_JSON_ARRAY) goto done;
    for (int i = vault.nodes[0].first; i >= 0; i = vault.nodes[i].next) {
        const char *name = field(&vault, i, "Name");
        if (stopped(c, 0) || !name) goto done;
        for (size_t j = 0; j < 3u; ++j) {
            const char *user;
            if (_stricmp(name, aliases[j])) continue;
            user = field(&vault, i, "UserName");
            if (values[j] || !user || !*user || strlen(user) >= sizeof(dest[j]->user) ||
                strpbrk(user, "\r\n") || (*users[j] && strcmp(user, users[j])) ||
                !(values[j] = field(&vault, i, "ProtectedPassword"))) goto done;
            (void)strcpy_s(dest[j]->user, sizeof(dest[j]->user), user);
        }
    }
    for (size_t j = 0; j < 3u; ++j)
        if (stopped(c, 0) || !unlock(values[j], dest[j])) goto done;
    ok = 1;
done:
    cdx_json_free(&vault);
    cdx_document_free(&doc);
    if (!ok && !strcmp(c->result->status, "connection_error"))
        return identity_error(c, "credential_error", "vault_credential_unavailable",
                              "Check the GateShell CurrentUser vault, unique aliases and assigned users");
    return ok;
}

/* Use libssh2 for both literal and OpenSSH hashed names. Always pass the
   fully qualified token so that a nonstandard port cannot match port 22. */
static int host_line(LIBSSH2_SESSION *session, char *line, const char *name, const char *key, size_t length) {
    LIBSSH2_KNOWNHOSTS *set = libssh2_knownhost_init(session);
    int match = LIBSSH2_KNOWNHOST_CHECK_FAILURE;
    if (set) {
        if (!libssh2_knownhost_readline(set, line, strlen(line), LIBSSH2_KNOWNHOST_FILE_OPENSSH))
            match = libssh2_knownhost_check(set, name, key, length,
                LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW, NULL);
        libssh2_knownhost_free(set);
    }
    return match;
}

int cdx_known_hosts(ssh_context *c, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint, int prepare) {
    static const char *const types[] = {"ssh-ed25519", "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp384",
        "ecdsa-sha2-nistp521", "ssh-rsa"};
    char address[96], methods[200] = "";
    const char *key = "x";
    size_t length = 1;
    cdx_document doc = {0};
    int allowed[5] = {0}, found = 0, revoked = 0, bad = 0;
    if (endpoint->port == 22u) (void)strcpy_s(address, sizeof(address), endpoint->host);
    else (void)snprintf(address, sizeof(address), "[%s]:%u", endpoint->host, endpoint->port);
    if (!prepare) key = libssh2_session_hostkey(session, &length, NULL);
    if (!key || !user_document(L"\\.ssh\\known_hosts", c->request->known_hosts_path, &doc)) {
        cdx_document_free(&doc);
        return identity_error(c, "host_key_required", "known_hosts_unavailable", "Cannot read trusted known_hosts");
    }
    char *next = doc.text_utf8;
    for (unsigned int i = 0; next && *next && i < 16384u; ++i) {
        char *line = next, *type;
        int match, deny;
        if (stopped(c, 0)) { cdx_document_free(&doc); return 0; }
        next = strpbrk(line, "\r\n");
        if (next) { *next++ = 0; next += strspn(next, "\r\n"); }
        line += strspn(line, " \t");
        if (!*line || *line == '#') continue;
        deny = !strncmp(line, "@revoked", 8u) && (line[8] == ' ' || line[8] == '\t');
        if (deny) line += 8u + strspn(line + 8u, " \t");
        else if (*line == '@') continue;
        type = line + strcspn(line, " \t");
        if (!*type || strlen(line) > 16384u) { bad = 1; break; }
        type += strspn(type, " \t");
        if (deny && strpbrk(line, "*?!") && strpbrk(line, "*?!") < type) {
            /* Wildcard revocations apply conservatively to this key on any host. */
            size_t n = strlen(address) + strlen(type) + 2u;
            char *replacement = malloc(n);
            if (!replacement) { bad = 1; break; }
            (void)snprintf(replacement, n, "%s %s", address, type);
            match = host_line(session, replacement, address, key, length);
            free(replacement);
        } else match = host_line(session, line, address, key, length);
        if (match == LIBSSH2_KNOWNHOST_CHECK_FAILURE) { bad = 1; break; }
        if (match == LIBSSH2_KNOWNHOST_CHECK_NOTFOUND) continue;
        if (deny) { if (match == LIBSSH2_KNOWNHOST_CHECK_MATCH) revoked = 1; continue; }
        for (size_t k = 0; k < sizeof(types) / sizeof(types[0]); ++k) {
            size_t n = strlen(types[k]);
            if (!strncmp(type, types[k], n) && (type[n] == ' ' || type[n] == '\t')) {
                allowed[k] = 1;
                if (match == LIBSSH2_KNOWNHOST_CHECK_MATCH) found = 1;
            }
        }
    }
    if (next && *next) bad = 1;
    cdx_document_free(&doc);
    if (bad) return identity_error(c, "host_key_required", "known_hosts_invalid", "Invalid or oversized known_hosts");
    if (revoked) return identity_error(c, "host_key_mismatch", "host_key_revoked", "Revoked server key");
    if (!prepare) return found || identity_error(c, "host_key_mismatch", "host_key_untrusted",
                                                 "Server key does not match this host and port");
    for (size_t k = 0; k < sizeof(types) / sizeof(types[0]); ++k) {
        if (!allowed[k]) continue;
        if (*methods) (void)strcat_s(methods, sizeof(methods), ",");
        (void)strcat_s(methods, sizeof(methods), k == 4u ? "rsa-sha2-512,rsa-sha2-256,ssh-rsa" : types[k]);
    }
    if (!*methods) return identity_error(c, "host_key_required", "host_key_untrusted",
                                         "No matching supported key for this host and port");
    if (libssh2_session_method_pref(session, LIBSSH2_METHOD_HOSTKEY, methods))
        return identity_error(c, "handshake_failed", "host_key_algorithm", "Registered key type unavailable in this build");
    return 1;
}

int cdx_agent_auth(ssh_context *c, LIBSSH2_SESSION *session, const cdx_ssh_endpoint *endpoint) {
    LIBSSH2_AGENT *agent = libssh2_agent_init(session);
    struct libssh2_agent_publickey *previous = NULL, *chosen = NULL;
    const char *wanted = endpoint->agent_key_sha256;
    const char *kind = "agent_unavailable";
    int rc = -1, matches = 0, listed = 0;
    if (!agent) goto done;
    cdx_agent_context(c);
    if (stopped(c, 0) || libssh2_agent_connect(agent) || libssh2_agent_list_identities(agent)) goto done;
    kind = "agent_identity_missing";
    for (unsigned int i = 0; i <= 64u && !stopped(c, 0); ++i) {
        struct libssh2_agent_publickey *key = NULL;
        int next = libssh2_agent_get_identity(agent, &key, previous);
        if (next == 1) { listed = 1; break; }
        if (next || !key || i == 64u) break;
        previous = key;
        if (wanted && *wanted) {
            cdx_file_sha256 hash;
            char hex[65];
            cdx_file_sha256_init(&hash);
            cdx_file_sha256_update(&hash, key->blob, key->blob_len);
            cdx_file_sha256_finish(&hash, hex);
            if (_stricmp(hex, wanted)) continue;
        }
        chosen = key;
        ++matches;
    }
    if (!listed || matches > 1) { kind = "agent_identity_ambiguous"; goto done; }
    if (!chosen) goto done;
    kind = "agent_authentication_failed";
    for (unsigned int i = 0; i < SSH_POLLS && !stopped(c, 0); ++i) {
        rc = libssh2_agent_userauth(agent, endpoint->user, chosen);
        if (rc != LIBSSH2_ERROR_EAGAIN || stopped(c, 1)) break;
    }
done:
    if (agent) libssh2_agent_free(agent);
    cdx_agent_context(NULL);
    if (!rc) return 1;
    if (stopped(c, 0)) return 0;
    return identity_error(c, chosen && matches == 1 && listed ? "authentication_failed" : "credential_error", kind,
        "Use one available Windows OpenSSH agent identity or select its public key SHA-256");
}
