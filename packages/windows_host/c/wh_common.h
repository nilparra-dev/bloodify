/// Shared helpers for the Bloodify Windows host C sources: UTF-8/UTF-16 conversion, small
/// bounds-checked readers and ASCII helpers. No mutable global state lives here.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/// Converts UTF-8 bytes to a newly allocated NUL-terminated UTF-16 string. Returns false on
/// invalid UTF-8, an embedded NUL, an oversized input or allocation failure. `out_len` excludes
/// the terminator and may be NULL.
static inline bool wh_utf8_to_wide(const uint8_t *src, size_t len, wchar_t **out, size_t *out_len) {
    if (out != NULL) *out = NULL;
    if (out_len != NULL) *out_len = 0u;
    if (out == NULL) return false;
    if (len > 0x7fffffffu) return false;
    if (len > 0u && src == NULL) return false;
    for (size_t i = 0u; i < len; i++) {
        if (src[i] == 0u) return false;
    }
    if (len == 0u) {
        wchar_t *empty = (wchar_t *)calloc(1u, sizeof(wchar_t));
        if (empty == NULL) return false;
        *out = empty;
        return true;
    }
    int need = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)src, (int)len, NULL, 0);
    if (need <= 0) return false;
    wchar_t *wide = (wchar_t *)malloc(((size_t)need + 1u) * sizeof(wchar_t));
    if (wide == NULL) return false;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)src, (int)len, wide, need) != need) {
        free(wide);
        return false;
    }
    wide[need] = L'\0';
    *out = wide;
    if (out_len != NULL) *out_len = (size_t)need;
    return true;
}

/// Converts UTF-16 units to a newly allocated UTF-8 string (not NUL-terminated beyond `out_len`;
/// one extra zero byte is reserved). Invalid surrogates become U+FFFD. Returns false on allocation
/// failure. `out` may be NULL to discard. `out_len` receives the byte count excluding the extra
/// terminator byte.
static inline bool wh_wide_to_utf8(const wchar_t *src, size_t len, char **out, size_t *out_len) {
    if (out != NULL) *out = NULL;
    if (out_len != NULL) *out_len = 0u;
    if (len == 0u) {
        if (out != NULL) {
            char *empty = (char *)calloc(1u, 1u);
            if (empty == NULL) return false;
            *out = empty;
        }
        return true;
    }
    if (src == NULL || len > 0x7fffffffu) return false;
    int need = WideCharToMultiByte(CP_UTF8, 0u, src, (int)len, NULL, 0, NULL, NULL);
    if (need <= 0) return false;
    char *bytes = (char *)malloc((size_t)need + 1u);
    if (bytes == NULL) return false;
    if (WideCharToMultiByte(CP_UTF8, 0u, src, (int)len, bytes, need, NULL, NULL) != need) {
        free(bytes);
        return false;
    }
    bytes[need] = '\0';
    if (out != NULL) *out = bytes; else free(bytes);
    if (out_len != NULL) *out_len = (size_t)need;
    return true;
}

static inline wchar_t *wh_wcsdup_n(const wchar_t *src, size_t len) {
    if (src == NULL) return NULL;
    wchar_t *copy = (wchar_t *)malloc((len + 1u) * sizeof(wchar_t));
    if (copy == NULL) return NULL;
    if (len > 0u) memcpy(copy, src, len * sizeof(wchar_t));
    copy[len] = L'\0';
    return copy;
}

static inline bool wh_ascii_ieq(const char *a, const char *b) {
    if (a == NULL || b == NULL) return false;
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

static inline bool wh_ascii_prefix_ci(const char *s, size_t len, const char *prefix) {
    size_t n = strlen(prefix);
    if (len < n) return false;
    for (size_t i = 0u; i < n; i++) {
        char ca = s[i];
        char cb = prefix[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

/// A simple growable byte buffer used while assembling response bodies and headers. Callers free
/// with wh_buf_free. All lengths are bounded by the callers.
typedef struct WhBuf {
    uint8_t *data;
    size_t len;
    size_t cap;
} WhBuf;

static inline void wh_buf_free(WhBuf *b) {
    if (b == NULL) return;
    if (b->data != NULL) {
        if (b->len > 0u) SecureZeroMemory(b->data, b->len);
        free(b->data);
    }
    b->data = NULL;
    b->len = 0u;
    b->cap = 0u;
}

static inline bool wh_buf_reserve(WhBuf *b, size_t extra) {
    if (extra > SIZE_MAX - b->len) return false;
    size_t need = b->len + extra;
    if (need <= b->cap) return true;
    size_t next = b->cap == 0u ? 1024u : b->cap;
    while (next < need) {
        if (next > SIZE_MAX / 2u) { next = need; break; }
        next *= 2u;
    }
    uint8_t *grown = (uint8_t *)realloc(b->data, next);
    if (grown == NULL) return false;
    b->data = grown;
    b->cap = next;
    return true;
}

static inline bool wh_buf_append(WhBuf *b, const void *src, size_t len) {
    if (len == 0u) return true;
    if (!wh_buf_reserve(b, len)) return false;
    memcpy(b->data + b->len, src, len);
    b->len += len;
    return true;
}
