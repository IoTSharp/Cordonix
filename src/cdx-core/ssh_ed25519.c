/* Extend only the bundled host-key method table. The session ABI, exchange,
   symmetric ciphers, RSA and ECDSA stay on libssh2's Windows CNG backend. */
#include "libssh2_priv.h"
#include <openssl/evp.h>

#undef LIBSSH2_ED25519
#define LIBSSH2_ED25519 1
typedef EVP_PKEY libssh2_ed25519_ctx;
#define _libssh2_ed25519_free EVP_PKEY_free

static int _libssh2_ed25519_new_public(EVP_PKEY **out, LIBSSH2_SESSION *session,
                                       const unsigned char *raw, size_t size) {
    (void)session;
    if (size != LIBSSH2_ED25519_KEY_LEN) return -1;
    *out = EVP_PKEY_new_raw_public_key_ex(NULL, "ED25519", NULL, raw, size);
    return *out ? 0 : -1;
}

static int _libssh2_ed25519_verify(EVP_PKEY *key, const unsigned char *signature,
                                   size_t length, const unsigned char *data, size_t size) {
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    int ok = md && EVP_DigestVerifyInit(md, NULL, NULL, NULL, key) == 1 &&
             EVP_DigestVerify(md, signature, length, data, size) == 1;
    EVP_MD_CTX_free(md);
    return ok ? 0 : -1;
}

static int _libssh2_ed25519_sign(EVP_PKEY *key, LIBSSH2_SESSION *session,
                                 unsigned char **signature, size_t *length,
                                 const unsigned char *data, size_t size) {
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    size_t n = LIBSSH2_ED25519_SIG_LEN;
    unsigned char *bytes = LIBSSH2_ALLOC(session, n);
    int ok = md && bytes && EVP_DigestSignInit(md, NULL, NULL, NULL, key) == 1 &&
             EVP_DigestSign(md, bytes, &n, data, size) == 1 && n == LIBSSH2_ED25519_SIG_LEN;
    EVP_MD_CTX_free(md);
    if (!ok) {
        if (bytes) LIBSSH2_FREE(session, bytes);
        return -1;
    }
    *signature = bytes;
    *length = n;
    return 0;
}

/* File reads belong to the UTF-16, size-bounded loader in ssh_win32.c. */
static int _libssh2_ed25519_new_private(EVP_PKEY **out, LIBSSH2_SESSION *session,
                                        const char *path, const unsigned char *passphrase) {
    (void)out; (void)session; (void)path; (void)passphrase;
    return LIBSSH2_ERROR_METHOD_NOT_SUPPORTED;
}

static int _libssh2_ed25519_new_private_frommemory(EVP_PKEY **out, LIBSSH2_SESSION *session,
                                                   const char *data, size_t size,
                                                   const unsigned char *passphrase) {
    struct string_buf *decoded = NULL;
    unsigned char *public_key, *private_key, *comment;
    size_t public_size, private_size, comment_size, derived_size = LIBSSH2_ED25519_KEY_LEN;
    unsigned char derived[LIBSSH2_ED25519_KEY_LEN];
    EVP_PKEY *key = NULL;
    int status = LIBSSH2_ERROR_FILE;
    if (!size || size > 65536u || memchr(data, 0, size) || !strstr(data, "-----END OPENSSH PRIVATE KEY-----") ||
        (passphrase && *passphrase)) return status;
    if (_libssh2_openssh_pem_parse_memory(session, NULL, data, size, &decoded)) return status;
    if (!decoded || _libssh2_match_string(decoded, "ssh-ed25519") ||
        _libssh2_get_string(decoded, &public_key, &public_size) || public_size != sizeof(derived) ||
        _libssh2_get_string(decoded, &private_key, &private_size) || private_size != LIBSSH2_ED25519_PRIVATE_KEY_LEN ||
        _libssh2_get_string(decoded, &comment, &comment_size)) goto done;
    for (unsigned int i = 1; i <= 8u && !_libssh2_eob(decoded); ++i)
        if (*decoded->dataptr++ != i) goto done;
    if (!_libssh2_eob(decoded)) goto done;
    key = EVP_PKEY_new_raw_private_key_ex(NULL, "ED25519", NULL, private_key, sizeof(derived));
    if (!key || EVP_PKEY_get_raw_public_key(key, derived, &derived_size) != 1 ||
        derived_size != sizeof(derived) || memcmp(derived, public_key, derived_size) ||
        memcmp(derived, private_key + derived_size, derived_size)) goto done;
    *out = key;
    key = NULL;
    status = 0;
done:
    EVP_PKEY_free(key);
    if (decoded) {
        _libssh2_explicit_zero(decoded->data, decoded->len);
        _libssh2_string_buf_free(session, decoded);
    }
    return status;
}

int cdx_ed25519_public_memory(LIBSSH2_SESSION *session, unsigned char **method, size_t *method_len,
                              unsigned char **blob, size_t *blob_len, const char *data, size_t size) {
    static const char name[] = "ssh-ed25519";
    unsigned char raw[LIBSSH2_ED25519_KEY_LEN], *cursor, *type, *key;
    size_t n = sizeof(raw);
    EVP_PKEY *pkey = NULL;
    int rc = _libssh2_ed25519_new_private_frommemory(&pkey, session, data, size, NULL);
    if (rc) return rc;
    rc = EVP_PKEY_get_raw_public_key(pkey, raw, &n);
    EVP_PKEY_free(pkey);
    if (rc != 1 || n != sizeof(raw)) return LIBSSH2_ERROR_FILE;
    type = LIBSSH2_ALLOC(session, sizeof(name));
    key = LIBSSH2_ALLOC(session, 8u + sizeof(name) - 1u + sizeof(raw));
    if (!type || !key) {
        if (type) LIBSSH2_FREE(session, type);
        if (key) LIBSSH2_FREE(session, key);
        return LIBSSH2_ERROR_ALLOC;
    }
    memcpy(type, name, sizeof(name));
    cursor = key;
    _libssh2_store_str(&cursor, name, sizeof(name) - 1u);
    _libssh2_store_str(&cursor, (const char *)raw, sizeof(raw));
    *method = type;
    *method_len = sizeof(name) - 1u;
    *blob = key;
    *blob_len = (size_t)(cursor - key);
    return 0;
}

#include "hostkey.c"
