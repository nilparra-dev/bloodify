/// SHA-256, system-preferred random bytes and ECDSA P-256 signature verification through Windows
/// CNG (BCrypt). No key material, signature or input is logged, and no state is shared between
/// calls.
#include "wh_common.h"

#include <bcrypt.h>

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#endif

#define WH_RANDOM_MAX_BYTES (1024u * 1024u)

#define WH_STATUS_INVALID_PARAMETER 0xC000000Du
#define WH_STATUS_INVALID_SIGNATURE 0xC000A000u

/// Result codes for wh_verify_p256_sha256.
#define WH_VERIFY_VALID 0u
#define WH_VERIFY_INVALID 1u
#define WH_VERIFY_PROVIDER_ERROR 2u
#define WH_VERIFY_BAD_INPUT 3u

/// Computes SHA-256 of `data` (length `len`) into `out` (length 32). Returns 0 on success or the
/// failing NTSTATUS cast to a positive u32.
uint32_t wh_sha256(const uint8_t *data, uint64_t len, uint8_t *out) {
    if (out == NULL) return 0xC000000Du; // STATUS_INVALID_PARAMETER
    if (len > 0u && data == NULL) return 0xC000000Du;
    if (len > 0x7fffffffu) return 0xC000000Du;

    BCRYPT_ALG_HANDLE alg = NULL;
    NTSTATUS st = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0u);
    if (st != STATUS_SUCCESS) return (uint32_t)st;

    DWORD hash_len = 0u;
    DWORD got = 0u;
    st = BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&hash_len, (ULONG)sizeof(hash_len), &got, 0u);
    if (st != STATUS_SUCCESS || hash_len != 32u) {
        (void)BCryptCloseAlgorithmProvider(alg, 0u);
        return st != STATUS_SUCCESS ? (uint32_t)st : 0xC000000Du;
    }

    st = BCryptHash(alg, NULL, 0u, (PUCHAR)data, (ULONG)len, out, hash_len);
    (void)BCryptCloseAlgorithmProvider(alg, 0u);
    return st == STATUS_SUCCESS ? 0u : (uint32_t)st;
}

/// Fills `out` (length `len`, at most 1 MiB) with cryptographically random bytes from the
/// system-preferred RNG. Returns 0 on success or the failing NTSTATUS cast to a positive u32.
uint32_t wh_random_bytes(uint8_t *out, uint64_t len) {
    if (len > WH_RANDOM_MAX_BYTES) return 0xC0000023u; // STATUS_BUFFER_TOO_SMALL
    if (len > 0xffffffffu) return 0xC000000Du;
    if (len == 0u) return 0u;
    if (out == NULL) return 0xC000000Du;
    NTSTATUS st = BCryptGenRandom(NULL, out, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return st == STATUS_SUCCESS ? 0u : (uint32_t)st;
}

/// Verifies an ECDSA P-256 SHA-256 signature. `public_key` is an uncompressed SEC1 point
/// (65 bytes: 0x04 || X || Y, each 32 bytes big-endian), `signature` is the raw IEEE P1363 form
/// r || s (64 bytes) and `message` is hashed with SHA-256. Returns WH_VERIFY_VALID (0),
/// WH_VERIFY_INVALID (1), WH_VERIFY_PROVIDER_ERROR (2) or WH_VERIFY_BAD_INPUT (3). The inputs are
/// never logged.
uint32_t wh_verify_p256_sha256(const uint8_t *public_key, uint64_t public_key_len,
                               const uint8_t *message, uint64_t message_len,
                               const uint8_t *signature, uint64_t signature_len) {
    if (public_key_len != 65u || signature_len != 64u) return WH_VERIFY_BAD_INPUT;
    if (public_key == NULL || signature == NULL) return WH_VERIFY_BAD_INPUT;
    if (message_len > 0x7fffffffu) return WH_VERIFY_BAD_INPUT;
    if (message_len > 0u && message == NULL) return WH_VERIFY_BAD_INPUT;
    if (public_key[0] != 0x04u) return WH_VERIFY_BAD_INPUT;

    // BCRYPT_ECCPUBLIC_BLOB: BCRYPT_ECCKEY_BLOB header followed by X and Y, big-endian.
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64u];
    BCRYPT_ECCKEY_BLOB header;
    header.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    header.cbKey = 32u;
    memcpy(blob, &header, sizeof(header));
    memcpy(blob + sizeof(header), public_key + 1u, 64u);

    BCRYPT_ALG_HANDLE hash_alg = NULL;
    NTSTATUS st = BCryptOpenAlgorithmProvider(&hash_alg, BCRYPT_SHA256_ALGORITHM, NULL, 0u);
    if (st != STATUS_SUCCESS) return WH_VERIFY_PROVIDER_ERROR;

    uint8_t digest[32];
    st = BCryptHash(hash_alg, NULL, 0u, (PUCHAR)message, (ULONG)message_len, digest, (ULONG)sizeof(digest));
    (void)BCryptCloseAlgorithmProvider(hash_alg, 0u);
    if (st != STATUS_SUCCESS) return WH_VERIFY_PROVIDER_ERROR;

    BCRYPT_ALG_HANDLE ecdsa_alg = NULL;
    st = BCryptOpenAlgorithmProvider(&ecdsa_alg, BCRYPT_ECDSA_P256_ALGORITHM, NULL, 0u);
    if (st != STATUS_SUCCESS) return WH_VERIFY_PROVIDER_ERROR;

    BCRYPT_KEY_HANDLE key = NULL;
    st = BCryptImportKeyPair(ecdsa_alg, NULL, BCRYPT_ECCPUBLIC_BLOB, &key, blob, (ULONG)sizeof(blob), 0u);
    if (st != STATUS_SUCCESS) {
        (void)BCryptCloseAlgorithmProvider(ecdsa_alg, 0u);
        return (uint32_t)st == WH_STATUS_INVALID_PARAMETER ? WH_VERIFY_INVALID : WH_VERIFY_PROVIDER_ERROR;
    }

    st = BCryptVerifySignature(key, NULL, digest, (ULONG)sizeof(digest), (PUCHAR)signature, (ULONG)signature_len, 0u);
    (void)BCryptDestroyKey(key);
    (void)BCryptCloseAlgorithmProvider(ecdsa_alg, 0u);

    if (st == STATUS_SUCCESS) return WH_VERIFY_VALID;
    if ((uint32_t)st == WH_STATUS_INVALID_SIGNATURE || (uint32_t)st == WH_STATUS_INVALID_PARAMETER) return WH_VERIFY_INVALID;
    return WH_VERIFY_PROVIDER_ERROR;
}
