/// Windows Credential Manager access for generic credentials. Targets and secrets cross as UTF-8;
/// secrets are stored as UTF-8 bytes in the credential blob and never leave this file except
/// through `wh_secret_read`. Missing credentials are reported with ERROR_NOT_FOUND (1168).
#include "wh_common.h"

#include <wincred.h>

#define WH_SECRET_TARGET_MAX_BYTES 512u
#define WH_SECRET_BLOB_MAX_BYTES 2560u

static uint32_t wh_cred_error(DWORD err) {
    return err == 0u ? 0u : (uint32_t)err;
}

/// Stores or replaces `secret` under `target`. Returns 0 on success, or a Win32 error code.
uint32_t wh_secret_save(const uint8_t *target, uint64_t target_len,
                        const uint8_t *secret, uint64_t secret_len) {
    if (target == NULL || target_len == 0u || target_len > WH_SECRET_TARGET_MAX_BYTES) return ERROR_INVALID_PARAMETER;
    if (secret_len > WH_SECRET_BLOB_MAX_BYTES) return ERROR_INVALID_PARAMETER;
    if (secret_len > 0u && secret == NULL) return ERROR_INVALID_PARAMETER;

    wchar_t *wtarget = NULL;
    if (!wh_utf8_to_wide(target, (size_t)target_len, &wtarget, NULL)) return ERROR_NO_UNICODE_TRANSLATION;

    CREDENTIALW cred;
    SecureZeroMemory(&cred, sizeof(cred));
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = wtarget;
    cred.UserName = wtarget;
    cred.CredentialBlobSize = (DWORD)secret_len;
    cred.CredentialBlob = secret_len > 0u ? (LPBYTE)secret : NULL;
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;

    BOOL ok = CredWriteW(&cred, 0u);
    DWORD err = ok ? 0u : GetLastError();
    free(wtarget);
    return wh_cred_error(err);
}

/// Reads the credential stored under `target`. `out` receives up to `out_cap` UTF-8 blob bytes and
/// `out_len` the full byte length. Returns 0 when found, ERROR_NOT_FOUND (1168) when absent,
/// ERROR_MORE_DATA when the stored blob exceeds `out_cap`, or another Win32 error code.
uint32_t wh_secret_read(const uint8_t *target, uint64_t target_len,
                        uint8_t *out, uint64_t out_cap, uint64_t *out_len) {
    if (out_len != NULL) *out_len = 0u;
    if (target == NULL || target_len == 0u || target_len > WH_SECRET_TARGET_MAX_BYTES) return ERROR_INVALID_PARAMETER;
    if (out_cap > 0u && out == NULL) return ERROR_INVALID_PARAMETER;

    wchar_t *wtarget = NULL;
    if (!wh_utf8_to_wide(target, (size_t)target_len, &wtarget, NULL)) return ERROR_NO_UNICODE_TRANSLATION;

    PCREDENTIALW cred = NULL;
    BOOL ok = CredReadW(wtarget, CRED_TYPE_GENERIC, 0u, &cred);
    DWORD err = ok ? 0u : GetLastError();
    free(wtarget);
    if (!ok) return wh_cred_error(err);
    if (cred == NULL) return ERROR_NOT_FOUND;

    uint32_t rc = 0u;
    DWORD blob_len = cred->CredentialBlobSize;
    if ((uint64_t)blob_len > WH_SECRET_BLOB_MAX_BYTES) {
        rc = ERROR_INVALID_DATA;
    } else if ((uint64_t)blob_len > out_cap) {
        rc = ERROR_MORE_DATA;
    } else if (blob_len > 0u) {
        if (cred->CredentialBlob == NULL) {
            rc = ERROR_INVALID_DATA;
        } else {
            memcpy(out, cred->CredentialBlob, blob_len);
        }
    }
    if (out_len != NULL) *out_len = (uint64_t)blob_len;
    CredFree(cred);
    return rc;
}

/// Deletes the credential under `target`. A missing credential succeeds. Returns 0 on success or
/// a Win32 error code.
uint32_t wh_secret_delete(const uint8_t *target, uint64_t target_len) {
    if (target == NULL || target_len == 0u || target_len > WH_SECRET_TARGET_MAX_BYTES) return ERROR_INVALID_PARAMETER;
    wchar_t *wtarget = NULL;
    if (!wh_utf8_to_wide(target, (size_t)target_len, &wtarget, NULL)) return ERROR_NO_UNICODE_TRANSLATION;
    BOOL ok = CredDeleteW(wtarget, CRED_TYPE_GENERIC, 0u);
    DWORD err = ok ? 0u : GetLastError();
    free(wtarget);
    if (!ok && err == ERROR_NOT_FOUND) return 0u;
    return ok ? 0u : wh_cred_error(err);
}
