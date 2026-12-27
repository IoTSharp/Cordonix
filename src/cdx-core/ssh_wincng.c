/* Build the pinned WinCNG backend with the allocator boundary used by Cordonix.
   libssh2 1.11.1 decodes in-memory PEM with the session allocator, but both
   WinCNG consumers zero and release the result with CRT free(). */
#define LIBSSH2_CRYPTO_C
#include "libssh2_priv.h"
#include "mac.h"
#include "wincng.h"
#include "ssh_win32_internal.h"
#include <bcrypt.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static __declspec(thread) ssh_context *cdx_cng_context;

const char *cdx_native_ssh_crypto(void) {
#ifdef CDX_SSH_ED25519
    return "hybrid";
#else
    return "wincng";
#endif
}

static void cdx_cng_hex(char *output, size_t capacity,
                        const unsigned char *bytes, size_t length);

void cdx_wincng_set_context(ssh_context *context) {
    cdx_cng_context = context;
}

void cdx_wincng_clear_context(void) {
    cdx_cng_context = NULL;
}

void cdx_libssh2_session_diagnostic(LIBSSH2_SESSION *session, char *output, size_t capacity) {
    ssh_context *context = session && session->abstract ? (ssh_context *)session->abstract : NULL;
    const char *kex = session && session->kex ? session->kex->name : "-";
    const char *hostkey = session && session->hostkey ? session->hostkey->name : "-";
    const char *crypt_cs = session && session->local.crypt ? session->local.crypt->name : "-";
    const char *crypt_sc = session && session->remote.crypt ? session->remote.crypt->name : "-";
    const char *mac_cs = session && session->local.mac ? session->local.mac->name : "-";
    const char *mac_sc = session && session->remote.mac ? session->remote.mac->name : "-";
    const char *comp_cs = session && session->local.comp ? session->local.comp->name : "-";
    const char *comp_sc = session && session->remote.comp ? session->remote.comp->name : "-";
    unsigned char local_hash[32], remote_hash[32];
    unsigned char blob_hash[32], local_banner_hash[32], remote_banner_hash[32];
    char local_hex[65] = "-", remote_hex[65] = "-";
    char blob_hex[65] = "-", local_banner_hex[65] = "-", remote_banner_hex[65] = "-";
    unsigned long local_length = 0, remote_length = 0;
    if (!output || !capacity) return;
    if (session && session->local.kexinit &&
        _libssh2_wincng_hash(session->local.kexinit, (ULONG)session->local.kexinit_len,
                             _libssh2_wincng.hAlgHashSHA256, local_hash, sizeof(local_hash)) == 0)
        cdx_cng_hex(local_hex, sizeof(local_hex), local_hash, sizeof(local_hash));
    if (session && session->remote.kexinit &&
        _libssh2_wincng_hash(session->remote.kexinit, (ULONG)session->remote.kexinit_len,
                             _libssh2_wincng.hAlgHashSHA256, remote_hash, sizeof(remote_hash)) == 0)
        cdx_cng_hex(remote_hex, sizeof(remote_hex), remote_hash, sizeof(remote_hash));
    if (context) {
        if (!session->local.kexinit && context->local_kex_sha256[0])
            (void)strcpy_s(local_hex, sizeof(local_hex), context->local_kex_sha256);
        if (!session->remote.kexinit && context->remote_kex_sha256[0])
            (void)strcpy_s(remote_hex, sizeof(remote_hex), context->remote_kex_sha256);
        local_length = (unsigned long)(session->local.kexinit ? session->local.kexinit_len : context->local_kex_len);
        remote_length = (unsigned long)(session->remote.kexinit ? session->remote.kexinit_len : context->remote_kex_len);
    }
    if (session && session->server_hostkey &&
        _libssh2_wincng_hash(session->server_hostkey, session->server_hostkey_len,
                             _libssh2_wincng.hAlgHashSHA256, blob_hash, sizeof(blob_hash)) == 0)
        cdx_cng_hex(blob_hex, sizeof(blob_hex), blob_hash, sizeof(blob_hash));
    if (session && session->local.banner &&
        _libssh2_wincng_hash(session->local.banner, (ULONG)strlen((char *)session->local.banner),
                             _libssh2_wincng.hAlgHashSHA256, local_banner_hash,
                             sizeof(local_banner_hash)) == 0)
        cdx_cng_hex(local_banner_hex, sizeof(local_banner_hex), local_banner_hash,
                    sizeof(local_banner_hash));
    if (session && session->remote.banner &&
        _libssh2_wincng_hash(session->remote.banner, (ULONG)strlen((char *)session->remote.banner),
                             _libssh2_wincng.hAlgHashSHA256, remote_banner_hash,
                             sizeof(remote_banner_hash)) == 0)
        cdx_cng_hex(remote_banner_hex, sizeof(remote_banner_hex), remote_banner_hash,
                    sizeof(remote_banner_hash));
    if (session && !session->local.banner &&
        _libssh2_wincng_hash((const unsigned char *)LIBSSH2_SSH_DEFAULT_BANNER,
                             (ULONG)strlen(LIBSSH2_SSH_DEFAULT_BANNER),
                             _libssh2_wincng.hAlgHashSHA256, local_banner_hash,
                             sizeof(local_banner_hash)) == 0)
        cdx_cng_hex(local_banner_hex, sizeof(local_banner_hex), local_banner_hash,
                    sizeof(local_banner_hash));
    (void)snprintf(output, capacity,
                   "kex=%s;hostkey=%s;crypt_cs=%s;crypt_sc=%s;mac_cs=%s;mac_sc=%s;comp_cs=%s;comp_sc=%s;local_kex_len=%lu;remote_kex_len=%lu;local_kex_sha256=%s;remote_kex_sha256=%s;hostkey_sha256=%s;local_banner_sha256=%s;remote_banner_sha256=%s",
                   kex, hostkey, crypt_cs, crypt_sc, mac_cs, mac_sc, comp_cs, comp_sc,
                   local_length, remote_length,
                   local_hex, remote_hex, blob_hex, local_banner_hex, remote_banner_hex);
    output[capacity - 1u] = 0;
}

void cdx_libssh2_session_snapshot(LIBSSH2_SESSION *session) {
    ssh_context *context = session && session->abstract ? (ssh_context *)session->abstract : NULL;
    unsigned char digest[32];
    if (!context) return;
    if (session->local.kexinit &&
        _libssh2_wincng_hash(session->local.kexinit, (ULONG)session->local.kexinit_len,
                             _libssh2_wincng.hAlgHashSHA256, digest, sizeof(digest)) == 0) {
        cdx_cng_hex(context->local_kex_sha256, sizeof(context->local_kex_sha256),
                    digest, sizeof(digest));
        context->local_kex_len = session->local.kexinit_len;
    }
    if (session->remote.kexinit &&
        _libssh2_wincng_hash(session->remote.kexinit, (ULONG)session->remote.kexinit_len,
                             _libssh2_wincng.hAlgHashSHA256, digest, sizeof(digest)) == 0) {
        cdx_cng_hex(context->remote_kex_sha256, sizeof(context->remote_kex_sha256),
                    digest, sizeof(digest));
        context->remote_kex_len = session->remote.kexinit_len;
    }
}

void cdx_libssh2_session_hash(LIBSSH2_SESSION *session, char *output, size_t capacity) {
    static const char digits[] = "0123456789abcdef";
    size_t length;
    if (!output || capacity < 3u) return;
    output[0] = 0;
    if (!session || !session->session_id) return;
    length = session->session_id_len;
    if (length > (capacity - 1u) / 2u) length = (capacity - 1u) / 2u;
    for (size_t i = 0; i < length; ++i) {
        output[2u * i] = digits[session->session_id[i] >> 4];
        output[2u * i + 1u] = digits[session->session_id[i] & 15u];
    }
    output[2u * length] = 0;
}

static void cdx_cng_record(const char *api, NTSTATUS status) {
    if (!BCRYPT_SUCCESS(status) && cdx_cng_context && !cdx_cng_context->cng_api[0]) {
        (void)strcpy_s(cdx_cng_context->cng_api, sizeof(cdx_cng_context->cng_api), api);
        cdx_cng_context->cng_status = (int32_t)status;
    }
}

static void cdx_cng_hex(char *output, size_t capacity,
                        const unsigned char *bytes, size_t length) {
    static const char digits[] = "0123456789abcdef";
    size_t limit = (capacity - 1u) / 2u;
    if (length > limit) length = limit;
    for (size_t i = 0; i < length; ++i) {
        output[2u * i] = digits[bytes[i] >> 4];
        output[2u * i + 1u] = digits[bytes[i] & 15u];
    }
    output[2u * length] = 0;
}

static NTSTATUS cdx_BCryptGenerateKeyPair(BCRYPT_ALG_HANDLE algorithm, BCRYPT_KEY_HANDLE *key,
                                          ULONG length, ULONG flags) {
    NTSTATUS status = BCryptGenerateKeyPair(algorithm, key, length, flags);
    cdx_cng_record("BCryptGenerateKeyPair", status);
    return status;
}

static NTSTATUS cdx_BCryptFinalizeKeyPair(BCRYPT_KEY_HANDLE key, ULONG flags) {
    NTSTATUS status = BCryptFinalizeKeyPair(key, flags);
    cdx_cng_record("BCryptFinalizeKeyPair", status);
    return status;
}

static NTSTATUS cdx_BCryptSecretAgreement(BCRYPT_KEY_HANDLE private_key, BCRYPT_KEY_HANDLE public_key,
                                          BCRYPT_SECRET_HANDLE *agreement, ULONG flags) {
    NTSTATUS status = BCryptSecretAgreement(private_key, public_key, agreement, flags);
    cdx_cng_record("BCryptSecretAgreement", status);
    return status;
}

static NTSTATUS cdx_BCryptDeriveKey(BCRYPT_SECRET_HANDLE agreement, LPCWSTR kdf,
                                    BCryptBufferDesc *parameters, PUCHAR derived,
                                    ULONG derived_length, ULONG *result_length, ULONG flags) {
    NTSTATUS status = BCryptDeriveKey(agreement, kdf, parameters, derived,
                                      derived_length, result_length, flags);
    cdx_cng_record("BCryptDeriveKey", status);
    return status;
}

static NTSTATUS cdx_BCryptExportKey(BCRYPT_KEY_HANDLE key, BCRYPT_KEY_HANDLE export_key,
                                    LPCWSTR blob_type, PUCHAR output, ULONG output_length,
                                    ULONG *result_length, ULONG flags) {
    NTSTATUS status = BCryptExportKey(key, export_key, blob_type, output, output_length,
                                      result_length, flags);
    cdx_cng_record("BCryptExportKey", status);
    return status;
}

static NTSTATUS cdx_BCryptImportKeyPair(BCRYPT_ALG_HANDLE algorithm, BCRYPT_KEY_HANDLE import_key,
                                        LPCWSTR blob_type, BCRYPT_KEY_HANDLE *key, PUCHAR input,
                                        ULONG input_length, ULONG flags) {
    NTSTATUS status = BCryptImportKeyPair(algorithm, import_key, blob_type, key, input,
                                          input_length, flags);
    cdx_cng_record("BCryptImportKeyPair", status);
    return status;
}

static NTSTATUS cdx_BCryptGetProperty(BCRYPT_HANDLE object, LPCWSTR property, PUCHAR output,
                                      ULONG output_length, ULONG *result_length, ULONG flags) {
    NTSTATUS status = BCryptGetProperty(object, property, output, output_length,
                                        result_length, flags);
    cdx_cng_record("BCryptGetProperty", status);
    return status;
}

static NTSTATUS cdx_BCryptVerifySignature(BCRYPT_KEY_HANDLE key, PVOID padding,
                                          PUCHAR hash, ULONG hash_length, PUCHAR signature,
                                          ULONG signature_length, ULONG flags) {
    NTSTATUS status = BCryptVerifySignature(key, padding, hash, hash_length,
                                            signature, signature_length, flags);
    cdx_cng_record("BCryptVerifySignature", status);
    return status;
}

static NTSTATUS cdx_BCryptGenRandom(BCRYPT_ALG_HANDLE algorithm, PUCHAR buffer,
                                    ULONG length, ULONG flags) {
    NTSTATUS status = BCryptGenRandom(algorithm, buffer, length, flags);
    cdx_cng_record("BCryptGenRandom", status);
    return status;
}

#define BCryptGenerateKeyPair cdx_BCryptGenerateKeyPair
#define BCryptFinalizeKeyPair cdx_BCryptFinalizeKeyPair
#define BCryptSecretAgreement cdx_BCryptSecretAgreement
#define BCryptDeriveKey cdx_BCryptDeriveKey
#define BCryptExportKey cdx_BCryptExportKey
#define BCryptImportKeyPair cdx_BCryptImportKeyPair
#define BCryptGetProperty cdx_BCryptGetProperty
#define BCryptGenRandom cdx_BCryptGenRandom
#define BCryptVerifySignature cdx_BCryptVerifySignature

/* The bundled PEM line reader does not stop at the end of memory when
   looking for a missing marker. load_secret appends a NUL to its bounded input. */
static const char *pem_line(const char *key, const char *marker) {
    const char *line = strstr(key, marker);
    if (!line || (line != key && line[-1] != '\n' && line[-1] != '\r')) return NULL;
    line += strlen(marker);
    return !*line || *line == '\r' || *line == '\n' ? line : NULL;
}

static int cdx_pem_for_wincng(LIBSSH2_SESSION *session, const char *begin, const char *end,
                              const char *key, size_t size, unsigned char **data, size_t *length) {
    unsigned char *decoded = NULL;
    const char *body = pem_line(key, begin);
    if (!body || !pem_line(body, end)) return -1;
    int rc = _libssh2_pem_parse_memory(session, begin, end, key, size, &decoded, length);
    if (rc) return rc;
    *data = malloc(*length);
    if (*data) memcpy(*data, decoded, *length);
    _libssh2_explicit_zero(decoded, *length);
    LIBSSH2_FREE(session, decoded);
    return *data ? 0 : -1;
}

#define _libssh2_pem_parse_memory cdx_pem_for_wincng
#ifdef CDX_SSH_ED25519
#define _libssh2_wincng_pub_priv_keyfilememory cdx_cng_keyfilememory
#endif
#define _libssh2_wincng_ecdh_gen_k cdx_libssh2_wincng_ecdh_gen_k
#include "wincng.c"
#undef _libssh2_wincng_ecdh_gen_k

#ifdef CDX_SSH_ED25519
#undef _libssh2_wincng_pub_priv_keyfilememory
int cdx_ed25519_public_memory(LIBSSH2_SESSION *, unsigned char **, size_t *,
                              unsigned char **, size_t *, const char *, size_t);

int _libssh2_wincng_pub_priv_keyfilememory(LIBSSH2_SESSION *session, unsigned char **method,
                                            size_t *method_len, unsigned char **blob, size_t *blob_len,
                                            const char *data, size_t size, const char *passphrase) {
    if (pem_line(data, "-----BEGIN OPENSSH PRIVATE KEY-----"))
        return cdx_ed25519_public_memory(session, method, method_len, blob, blob_len, data, size);
    return cdx_cng_keyfilememory(session, method, method_len, blob, blob_len, data, size, passphrase);
}
#endif

/*
 * BCryptDeriveKey returns a fixed-width raw ECDH secret. The upstream
 * WinCNG bignum keeps that width while its bit count trims leading zeros.
 * SSH mpint encoding needs the significant width, so normalize it before
 * libssh2 constructs K for the exchange hash.
 */
int _libssh2_wincng_ecdh_gen_k(OUT _libssh2_bn **secret,
                               IN _libssh2_wincng_ecdsa_key *privatekey,
                               IN const unsigned char *server_publickey_encoded,
                               IN size_t server_publickey_encoded_len) {
    int result = cdx_libssh2_wincng_ecdh_gen_k(secret, privatekey,
                                              server_publickey_encoded,
                                              server_publickey_encoded_len);
    if (!result && secret && *secret && (*secret)->bignum && (*secret)->length > 1u) {
        ULONG removed = 0;
        while (removed + 1u < (*secret)->length && (*secret)->bignum[removed] == 0)
            ++removed;
        if (removed) {
            ULONG length = (*secret)->length - removed;
            memmove((*secret)->bignum, (*secret)->bignum + removed, length);
            _libssh2_explicit_zero((*secret)->bignum + length, removed);
            (*secret)->length = length;
        }
    }
    return result;
}
