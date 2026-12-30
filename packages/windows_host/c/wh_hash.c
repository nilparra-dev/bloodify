/// SHA-256 and system-preferred random bytes through Windows CNG (BCrypt). No key material or
/// input is logged, and no state is shared between calls.
#include "wh_common.h"

#include <bcrypt.h>

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#endif

#define WH_RANDOM_MAX_BYTES (1024u * 1024u)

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
