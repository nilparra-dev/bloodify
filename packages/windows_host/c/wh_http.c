/// Asynchronous input side of the WinHTTP transport: one Blood worker thread calls
/// `wh_http_execute` while another thread may call `wh_http_cancel`. A small fixed table of
/// request slots is keyed by the caller's request id, so cancellation works before, during and
/// after the exchange. All request and response bytes are bounded; URLs and headers never appear
/// in errors.
#include "wh_common.h"

#include <winhttp.h>

#define WH_HTTP_MAX_SLOTS 16u
#define WH_HTTP_MAX_URL 8192u
#define WH_HTTP_MAX_METHOD 16u
#define WH_HTTP_MAX_REQ_HEADERS 64u
#define WH_HTTP_MAX_HDR_NAME 256u
#define WH_HTTP_MAX_HDR_VALUE 8192u
#define WH_HTTP_MAX_REQ_HEADER_BYTES (64u * 1024u)
#define WH_HTTP_MAX_RESP_HEADER_BYTES (64u * 1024u)
#define WH_HTTP_MAX_BODY_CAP (16u * 1024u * 1024u)
#define WH_HTTP_MAX_REDIRECTS 5u
#define WH_HTTP_CHUNK 65536u
#define WH_HTTP_DEFAULT_TIMEOUT_MS 15000u
#define WH_HTTP_MAX_TIMEOUT_MS 300000u

/// Outcome codes returned to Blood.
enum {
    WH_HTTP_OK = 0,
    WH_HTTP_CANCELLED = 1,
    WH_HTTP_TIMEOUT = 2,
    WH_HTTP_NETWORK = 3,
    WH_HTTP_BAD_URL = 4,
    WH_HTTP_INVALID_REQUEST = 5,
    WH_HTTP_TOO_MANY_REDIRECTS = 6,
    WH_HTTP_DOWNGRADE = 7,
    WH_HTTP_HEADERS_TOO_LARGE = 8,
    WH_HTTP_INTERNAL = 9,
    WH_HTTP_BUSY = 10,
    WH_HTTP_REDIRECT_BODY = 11,
};

typedef struct WhHttpSlot {
    bool used;
    uint64_t req_id;
    bool cancelled;
    bool timed_out;
    bool finished;
    HINTERNET hreq;
    uint32_t status;
    bool truncated;
    uint8_t *headers;
    size_t headers_len;
    uint8_t *body;
    size_t body_len;
} WhHttpSlot;

static SRWLOCK g_http_lock = SRWLOCK_INIT;
static WhHttpSlot g_http_slots[WH_HTTP_MAX_SLOTS];

static WhHttpSlot *http_find_locked(uint64_t req_id) {
    for (size_t i = 0u; i < WH_HTTP_MAX_SLOTS; i++) {
        if (g_http_slots[i].used && g_http_slots[i].req_id == req_id) return &g_http_slots[i];
    }
    return NULL;
}

static void http_free_result_locked(WhHttpSlot *s) {
    if (s->headers != NULL) {
        free(s->headers);
        s->headers = NULL;
    }
    s->headers_len = 0u;
    if (s->body != NULL) {
        if (s->body_len > 0u) SecureZeroMemory(s->body, s->body_len);
        free(s->body);
        s->body = NULL;
    }
    s->body_len = 0u;
}

static HINTERNET http_slot_take_req_locked(WhHttpSlot *s) {
    HINTERNET h = s->hreq;
    s->hreq = NULL;
    return h;
}

/// Reserves a slot for `req_id`. Returns 1 on success, 0 when the table is full or the id is
/// already active. No network work starts until `wh_http_execute`.
uint32_t wh_http_reserve(uint64_t req_id) {
    uint32_t ok = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    if (http_find_locked(req_id) == NULL) {
        for (size_t i = 0u; i < WH_HTTP_MAX_SLOTS; i++) {
            if (!g_http_slots[i].used) {
                WhHttpSlot *s = &g_http_slots[i];
                memset(s, 0, sizeof(*s));
                s->used = true;
                s->req_id = req_id;
                ok = 1u;
                break;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    return ok;
}

/// Marks the request cancelled and aborts any active WinHTTP request handle. The waiter still
/// owns the slot and releases it through `wh_http_done` or `wh_http_release`.
uint32_t wh_http_cancel(uint64_t req_id) {
    HINTERNET h = NULL;
    uint32_t hit = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL) {
        s->cancelled = true;
        h = http_slot_take_req_locked(s);
        hit = 1u;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    if (h != NULL) (void)WinHttpCloseHandle(h);
    return hit;
}

/// Requests that hold a slot: waiting, running or not copied out yet.
uint32_t wh_http_active(void) {
    uint32_t count = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    for (size_t i = 0u; i < WH_HTTP_MAX_SLOTS; i++) if (g_http_slots[i].used) count++;
    ReleaseSRWLockExclusive(&g_http_lock);
    return count;
}

/// Cancels every active slot. Used when the layer shuts down.
void wh_http_cancel_all(void) {
    HINTERNET handles[WH_HTTP_MAX_SLOTS];
    size_t count = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    for (size_t i = 0u; i < WH_HTTP_MAX_SLOTS; i++) {
        if (g_http_slots[i].used) {
            g_http_slots[i].cancelled = true;
            HINTERNET h = http_slot_take_req_locked(&g_http_slots[i]);
            if (h != NULL) handles[count++] = h;
        }
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    for (size_t i = 0u; i < count; i++) (void)WinHttpCloseHandle(handles[i]);
}

/// True when the slot exists and cancel was requested.
uint32_t wh_http_is_cancelled(uint64_t req_id) {
    uint32_t c = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL && s->cancelled) c = 1u;
    ReleaseSRWLockExclusive(&g_http_lock);
    return c;
}

/// Releases a slot that never started executing (failed job or dropped queue item).
void wh_http_release(uint64_t req_id) {
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL) {
        http_free_result_locked(s);
        s->used = false;
        s->req_id = 0u;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
}

/// Frees a finished slot after the waiter copied the response out.
void wh_http_done(uint64_t req_id) {
    wh_http_release(req_id);
}

uint32_t wh_http_status(uint64_t req_id) {
    uint32_t status = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL) status = s->status;
    ReleaseSRWLockExclusive(&g_http_lock);
    return status;
}

uint32_t wh_http_truncated(uint64_t req_id) {
    uint32_t t = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL && s->truncated) t = 1u;
    ReleaseSRWLockExclusive(&g_http_lock);
    return t;
}

uint64_t wh_http_headers_len(uint64_t req_id) {
    uint64_t len = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL) len = (uint64_t)s->headers_len;
    ReleaseSRWLockExclusive(&g_http_lock);
    return len;
}

uint64_t wh_http_copy_headers(uint64_t req_id, uint8_t *out, uint64_t cap) {
    uint64_t copied = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL && s->headers != NULL && s->headers_len > 0u && out != NULL && cap > 0u) {
        size_t n = s->headers_len < (size_t)cap ? s->headers_len : (size_t)cap;
        memcpy(out, s->headers, n);
        copied = (uint64_t)n;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    return copied;
}

uint64_t wh_http_body_len(uint64_t req_id) {
    uint64_t len = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL) len = (uint64_t)s->body_len;
    ReleaseSRWLockExclusive(&g_http_lock);
    return len;
}

uint64_t wh_http_copy_body(uint64_t req_id, uint8_t *out, uint64_t cap) {
    uint64_t copied = 0u;
    AcquireSRWLockExclusive(&g_http_lock);
    WhHttpSlot *s = http_find_locked(req_id);
    if (s != NULL && s->body != NULL && s->body_len > 0u && out != NULL && cap > 0u) {
        size_t n = s->body_len < (size_t)cap ? s->body_len : (size_t)cap;
        memcpy(out, s->body, n);
        copied = (uint64_t)n;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    return copied;
}

// Request helpers

typedef struct WhReqHeader {
    const char *name;
    size_t name_len;
    const char *value;
    size_t value_len;
} WhReqHeader;

static bool http_header_name_char(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

/// Parses the encoded header blob: one `name: value\n` line per header.
static bool http_parse_headers(const uint8_t *blob, size_t len, WhReqHeader *out, size_t max,
                               size_t *count_out) {
    *count_out = 0u;
    if (len == 0u) return true;
    if (blob == NULL || len > WH_HTTP_MAX_REQ_HEADER_BYTES) return false;
    size_t pos = 0u;
    while (pos < len) {
        size_t line_end = pos;
        while (line_end < len && blob[line_end] != '\n') line_end++;
        if (line_end >= len) return false; // every line must end with '\n'
        size_t line_len = line_end - pos;
        if (line_len == 0u) return false;
        if (*count_out >= max) return false;
        size_t colon = pos;
        while (colon < line_end && blob[colon] != ':') colon++;
        if (colon >= line_end) return false;
        size_t name_len = colon - pos;
        if (name_len == 0u || name_len > WH_HTTP_MAX_HDR_NAME) return false;
        for (size_t i = 0u; i < name_len; i++) {
            if (!http_header_name_char(blob[pos + i])) return false;
        }
        size_t value_at = colon + 1u;
        while (value_at < line_end && (blob[value_at] == ' ' || blob[value_at] == '\t')) value_at++;
        size_t value_len = line_end - value_at;
        if (value_len > WH_HTTP_MAX_HDR_VALUE) return false;
        for (size_t i = 0u; i < value_len; i++) {
            unsigned char c = blob[value_at + i];
            if (c < 0x20u || c == 0x7Fu) return false;
        }
        out[*count_out].name = (const char *)(blob + pos);
        out[*count_out].name_len = name_len;
        out[*count_out].value = (const char *)(blob + value_at);
        out[*count_out].value_len = value_len;
        (*count_out)++;
        pos = line_end + 1u;
    }
    return true;
}

static bool http_hdr_is(const WhReqHeader *h, const char *name) {
    size_t n = strlen(name);
    if (h->name_len != n) return false;
    for (size_t i = 0u; i < n; i++) {
        char a = h->name[i];
        char b = name[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

static bool http_hdr_sensitive(const WhReqHeader *h) {
    return http_hdr_is(h, "authorization") || http_hdr_is(h, "proxy-authorization") ||
           http_hdr_is(h, "cookie");
}

static bool http_hdr_body(const WhReqHeader *h) {
    return http_hdr_is(h, "content-length") || http_hdr_is(h, "content-type") ||
           http_hdr_is(h, "transfer-encoding");
}

static bool http_url_bytes_valid(const char *url, size_t len) {
    if (url == NULL || len < 8u || len > WH_HTTP_MAX_URL) return false;
    for (size_t i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20u || c == 0x7Fu) return false;
    }
    return wh_ascii_prefix_ci(url, len, "http://") || wh_ascii_prefix_ci(url, len, "https://");
}

static bool http_method_allowed(const char *m, size_t len) {
    static const char *const allowed[] = { "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS" };
    if (len == 0u || len >= WH_HTTP_MAX_METHOD) return false;
    for (size_t i = 0u; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        if (strlen(allowed[i]) == len && memcmp(allowed[i], m, len) == 0) return true;
    }
    return false;
}

/// Resolves a Location value against the current absolute http(s) URL. Rejects anything outside
/// http/https or longer than WH_HTTP_MAX_URL.
static bool http_resolve_redirect(const char *base, const char *loc, size_t loc_len, char *out,
                                  size_t cap) {
    if (loc == NULL || loc_len == 0u || loc_len > WH_HTTP_MAX_URL) return false;
    for (size_t i = 0u; i < loc_len; i++) {
        unsigned char c = (unsigned char)loc[i];
        if (c <= 0x20u || c == 0x7Fu) return false;
    }
    // Copy Location to a temporary NUL-terminated buffer.
    char locz[WH_HTTP_MAX_URL + 1u];
    memcpy(locz, loc, loc_len);
    locz[loc_len] = '\0';
    if (wh_ascii_prefix_ci(locz, loc_len, "http://") || wh_ascii_prefix_ci(locz, loc_len, "https://")) {
        size_t n = strlen(locz);
        if (n >= cap) return false;
        memcpy(out, locz, n + 1u);
        return true;
    }
    const char *scheme_end = strstr(base, "://");
    if (scheme_end == NULL) return false;
    size_t scheme_len = (size_t)(scheme_end - base);
    if (scheme_len != 4u && scheme_len != 5u) return false;
    int n = 0;
    if (locz[0] == '/' && locz[1] == '/') {
        n = snprintf(out, cap, "%.*s:%s", (int)scheme_len, base, locz);
    } else {
        const char *auth = scheme_end + 3;
        const char *path = strpbrk(auth, "/?#");
        size_t origin_len = path != NULL ? (size_t)(path - base) : strlen(base);
        if (locz[0] == '/') {
            n = snprintf(out, cap, "%.*s%s", (int)origin_len, base, locz);
        } else if (locz[0] == '?') {
            const char *q = path != NULL ? strpbrk(path, "?#") : NULL;
            size_t base_len = q != NULL ? (size_t)(q - base) : strlen(base);
            n = snprintf(out, cap, "%.*s%s", (int)base_len, base, locz);
        } else {
            const char *q = path != NULL ? strpbrk(path, "?#") : NULL;
            size_t base_len = q != NULL ? (size_t)(q - base) : strlen(base);
            while (base_len > origin_len && base[base_len - 1u] != '/') base_len--;
            n = snprintf(out, cap, "%.*s%s%s", (int)base_len, base, base_len == origin_len ? "/" : "", locz);
        }
    }
    if (n <= 0 || (size_t)n >= cap) return false;
    return http_url_bytes_valid(out, (size_t)n);
}

// WinHTTP exchange

static uint32_t http_outcome_for(const WhHttpSlot *s) {
    AcquireSRWLockExclusive(&g_http_lock);
    uint32_t out = WH_HTTP_NETWORK;
    if (s->cancelled) out = WH_HTTP_CANCELLED;
    else if (s->timed_out) out = WH_HTTP_TIMEOUT;
    ReleaseSRWLockExclusive(&g_http_lock);
    return out;
}

static bool http_abort_reason(const WhHttpSlot *s, uint32_t *reason) {
    bool abort = false;
    AcquireSRWLockExclusive(&g_http_lock);
    if (s->cancelled) {
        *reason = WH_HTTP_CANCELLED;
        abort = true;
    } else if (s->timed_out) {
        *reason = WH_HTTP_TIMEOUT;
        abort = true;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    return abort;
}

static bool http_slot_attach(WhHttpSlot *s, HINTERNET hreq) {
    bool ok = false;
    AcquireSRWLockExclusive(&g_http_lock);
    if (!s->cancelled && !s->timed_out && s->used) {
        s->hreq = hreq;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    return ok;
}

static void http_slot_close_req(WhHttpSlot *s, HINTERNET hreq) {
    HINTERNET close_me = NULL;
    AcquireSRWLockExclusive(&g_http_lock);
    if (s->hreq == hreq) {
        s->hreq = NULL;
        close_me = hreq;
    }
    ReleaseSRWLockExclusive(&g_http_lock);
    if (close_me != NULL) (void)WinHttpCloseHandle(close_me);
}

typedef struct WhHttpWatch {
    WhHttpSlot *slot;
    uint64_t req_id;
    HANDLE done;
    uint32_t timeout_ms;
} WhHttpWatch;

static DWORD WINAPI http_watch_thread(LPVOID param) {
    WhHttpWatch *w = (WhHttpWatch *)param;
    DWORD woke = WaitForSingleObject(w->done, w->timeout_ms);
    if (woke == WAIT_TIMEOUT) {
        HINTERNET h = NULL;
        AcquireSRWLockExclusive(&g_http_lock);
        if (w->slot->used && w->slot->req_id == w->req_id && !w->slot->finished) {
            w->slot->timed_out = true;
            h = http_slot_take_req_locked(w->slot);
        }
        ReleaseSRWLockExclusive(&g_http_lock);
        if (h != NULL) (void)WinHttpCloseHandle(h);
    }
    return 0u;
}

typedef struct WhHttpRun {
    WhHttpSlot *slot;
    char method[WH_HTTP_MAX_METHOD];
    char url[WH_HTTP_MAX_URL + 1u];
    const uint8_t *body;
    size_t body_len;
    const WhReqHeader *headers;
    size_t header_count;
    bool drop_sensitive;
    bool drop_body_headers;
    bool allow_redirects;
    uint32_t timeout_ms;
    size_t max_bytes;
} WhHttpRun;

static INIT_ONCE g_session_once = INIT_ONCE_STATIC_INIT;
static HINTERNET g_session = NULL;

static BOOL CALLBACK http_open_session(PINIT_ONCE once, PVOID param, PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    HINTERNET session = WinHttpOpen(L"Bloodify/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0u);
    if (session == NULL) {
        session = WinHttpOpen(L"Bloodify/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0u);
    }
    if (session == NULL) return FALSE;
    DWORD http2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
    (void)WinHttpSetOption(session, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http2, (DWORD)sizeof(http2));
    g_session = session;
    return TRUE;
}

/// The one session of the process. WinHTTP keeps open connections per session, so a request to a
/// host that answered before skips the TCP and TLS handshakes. It is closed when the process ends.
static HINTERNET http_session(void) {
    return InitOnceExecuteOnce(&g_session_once, http_open_session, NULL, NULL) ? g_session : NULL;
}

static uint32_t http_run(WhHttpRun *run) {
    uint32_t reason = 0u;
    if (http_abort_reason(run->slot, &reason)) return reason;

    HINTERNET hsess = http_session();
    if (hsess == NULL) return http_outcome_for(run->slot) == WH_HTTP_CANCELLED ? WH_HTTP_CANCELLED : WH_HTTP_NETWORK;

    int tmo = (int)run->timeout_ms;
    bool retried = false;

    uint32_t outcome = WH_HTTP_OK;
    char prev_host[256] = {0};
    INTERNET_PORT prev_port = 0u;
    bool prev_https = false;
    bool have_prev = false;

    for (uint32_t hop = 0u; hop <= WH_HTTP_MAX_REDIRECTS; hop++) {
        if (http_abort_reason(run->slot, &reason)) {
            outcome = reason;
            break;
        }
        size_t url_len = strlen(run->url);
        if (!http_url_bytes_valid(run->url, url_len)) {
            outcome = WH_HTTP_BAD_URL;
            break;
        }
        wchar_t *wurl = NULL;
        size_t wurl_len = 0u;
        if (!wh_utf8_to_wide((const uint8_t *)run->url, url_len, &wurl, &wurl_len) || wurl_len > WH_HTTP_MAX_URL) {
            free(wurl);
            outcome = WH_HTTP_BAD_URL;
            break;
        }
        wchar_t host[256] = {0};
        wchar_t wuser[64] = {0};
        wchar_t wpass[64] = {0};
        wchar_t *wpath = (wchar_t *)calloc(wurl_len + 2u, sizeof(wchar_t));
        wchar_t *wextra = (wchar_t *)calloc(wurl_len + 2u, sizeof(wchar_t));
        if (wpath == NULL || wextra == NULL) {
            free(wurl);
            free(wpath);
            free(wextra);
            outcome = WH_HTTP_INTERNAL;
            break;
        }
        URL_COMPONENTS uc;
        memset(&uc, 0, sizeof(uc));
        uc.dwStructSize = (DWORD)sizeof(uc);
        uc.lpszHostName = host;
        uc.dwHostNameLength = 255u;
        uc.lpszUserName = wuser;
        uc.dwUserNameLength = 63u;
        uc.lpszPassword = wpass;
        uc.dwPasswordLength = 63u;
        uc.lpszUrlPath = wpath;
        uc.dwUrlPathLength = (DWORD)(wurl_len + 1u);
        uc.lpszExtraInfo = wextra;
        uc.dwExtraInfoLength = (DWORD)(wurl_len + 1u);
        BOOL cracked = WinHttpCrackUrl(wurl, (DWORD)wurl_len, 0u, &uc);
        SecureZeroMemory(wuser, sizeof(wuser));
        SecureZeroMemory(wpass, sizeof(wpass));
        if (!cracked || uc.dwHostNameLength == 0u || uc.dwHostNameLength >= 256u ||
            (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) ||
            uc.dwUserNameLength > 0u || uc.dwPasswordLength > 0u) {
            free(wurl);
            free(wpath);
            free(wextra);
            outcome = WH_HTTP_BAD_URL;
            break;
        }
        bool is_https = uc.nScheme == INTERNET_SCHEME_HTTPS;
        INTERNET_PORT port = uc.nPort;
        if (have_prev && prev_https && !is_https) {
            free(wurl);
            free(wpath);
            free(wextra);
            outcome = WH_HTTP_DOWNGRADE;
            break;
        }
        // Wide host to UTF-8 for origin comparison.
        char current_host[256] = {0};
        {
            int hn = WideCharToMultiByte(CP_UTF8, 0u, host, (int)uc.dwHostNameLength, current_host,
                                         (int)sizeof(current_host), NULL, NULL);
            if (hn <= 0 || (size_t)hn >= sizeof(current_host)) {
                free(wurl);
                free(wpath);
                free(wextra);
                outcome = WH_HTTP_BAD_URL;
                break;
            }
            current_host[hn] = '\0';
        }
        if (have_prev) {
            bool same_origin = (prev_https == is_https) && (prev_port == port) &&
                               wh_ascii_ieq(prev_host, current_host);
            if (!same_origin) {
                bool carries_body = run->body_len > 0u ||
                    (strcmp(run->method, "GET") != 0 && strcmp(run->method, "HEAD") != 0);
                if (carries_body) {
                    free(wurl);
                    free(wpath);
                    free(wextra);
                    outcome = WH_HTTP_REDIRECT_BODY;
                    break;
                }
                run->drop_sensitive = true;
            }
        }
        snprintf(prev_host, sizeof(prev_host), "%s", current_host);
        prev_port = port;
        prev_https = is_https;
        have_prev = true;

        size_t plen = wcslen(wpath);
        size_t elen = wcslen(wextra);
        // Strip a fragment from the request target.
        for (size_t i = 0u; i < elen; i++) {
            if (wextra[i] == L'#') {
                elen = i;
                break;
            }
        }
        size_t obj_len = (plen == 0u ? 1u : plen) + elen;
        wchar_t *wobj = (wchar_t *)malloc((obj_len + 1u) * sizeof(wchar_t));
        if (wobj == NULL) {
            free(wurl);
            free(wpath);
            free(wextra);
            outcome = WH_HTTP_INTERNAL;
            break;
        }
        size_t at = 0u;
        if (plen == 0u) {
            wobj[at++] = L'/';
        } else {
            memcpy(wobj, wpath, plen * sizeof(wchar_t));
            at = plen;
        }
        if (elen > 0u) memcpy(wobj + at, wextra, elen * sizeof(wchar_t));
        at += elen;
        wobj[at] = L'\0';
        free(wurl);
        free(wpath);
        free(wextra);

        HINTERNET hconn = WinHttpConnect(hsess, host, port, 0u);
        wchar_t *wmeth = NULL;
        if (!wh_utf8_to_wide((const uint8_t *)run->method, strlen(run->method), &wmeth, NULL)) {
            if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
            free(wobj);
            outcome = WH_HTTP_INVALID_REQUEST;
            break;
        }
        HINTERNET hreq = NULL;
        if (hconn != NULL) {
            hreq = WinHttpOpenRequest(hconn, wmeth, wobj, NULL, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, is_https ? WINHTTP_FLAG_SECURE : 0u);
        }
        free(wmeth);
        free(wobj);
        if (hreq == NULL) {
            if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
            outcome = http_outcome_for(run->slot) == WH_HTTP_CANCELLED ? WH_HTTP_CANCELLED : WH_HTTP_NETWORK;
            break;
        }

        (void)WinHttpSetTimeouts(hreq, tmo, tmo, tmo, tmo);
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        (void)WinHttpSetOption(hreq, WINHTTP_OPTION_DISABLE_FEATURE, &disable, (DWORD)sizeof(disable));
        DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        (void)WinHttpSetOption(hreq, WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, (DWORD)sizeof(autologon));
        DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
        (void)WinHttpSetOption(hreq, WINHTTP_OPTION_DECOMPRESSION, &decomp, (DWORD)sizeof(decomp));

        for (size_t i = 0u; i < run->header_count; i++) {
            const WhReqHeader *h = &run->headers[i];
            if (run->drop_sensitive && http_hdr_sensitive(h)) continue;
            if (run->drop_body_headers && http_hdr_body(h)) continue;
            size_t line_len = h->name_len + 2u + h->value_len;
            char *line = (char *)malloc(line_len + 1u);
            if (line == NULL) continue;
            memcpy(line, h->name, h->name_len);
            line[h->name_len] = ':';
            line[h->name_len + 1u] = ' ';
            if (h->value_len > 0u) memcpy(line + h->name_len + 2u, h->value, h->value_len);
            line[line_len] = '\0';
            wchar_t *wline = NULL;
            if (wh_utf8_to_wide((const uint8_t *)line, line_len, &wline, NULL)) {
                (void)WinHttpAddRequestHeaders(hreq, wline, (DWORD)-1L,
                                               WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
                free(wline);
            }
            free(line);
        }

        if (!http_slot_attach(run->slot, hreq)) {
            (void)WinHttpCloseHandle(hreq);
            (void)WinHttpCloseHandle(hconn);
            outcome = http_outcome_for(run->slot);
            break;
        }

        DWORD req_body_len = (DWORD)(run->body_len > 0xffffffffu ? 0xffffffffu : run->body_len);
        LPVOID body_ptr = req_body_len > 0u ? (LPVOID)run->body : WINHTTP_NO_REQUEST_DATA;
        BOOL sent = WinHttpSendRequest(hreq, WINHTTP_NO_ADDITIONAL_HEADERS, 0u, body_ptr, req_body_len, req_body_len, 0u);
        if (sent) {
            if (http_abort_reason(run->slot, &reason)) {
                http_slot_close_req(run->slot, hreq);
                if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
                outcome = reason;
                break;
            }
            sent = WinHttpReceiveResponse(hreq, NULL);
        }
        if (!sent) {
            DWORD err = GetLastError();
            http_slot_close_req(run->slot, hreq);
            if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
            if (http_abort_reason(run->slot, &reason)) {
                outcome = reason;
            } else if (err == ERROR_WINHTTP_TIMEOUT) {
                outcome = WH_HTTP_TIMEOUT;
            } else if (!retried && strcmp(run->method, "GET") == 0 &&
                       (err == ERROR_WINHTTP_CONNECTION_ERROR || err == ERROR_WINHTTP_RESEND_REQUEST)) {
                // A kept connection can be dead, for example after the PC slept. Ask once more on
                // a new one, without counting it as a redirect.
                retried = true;
                hop--;
                continue;
            } else {
                outcome = WH_HTTP_NETWORK;
            }
            break;
        }

        DWORD status = 0u;
        DWORD status_size = (DWORD)sizeof(status);
        if (!WinHttpQueryHeaders(hreq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
            http_slot_close_req(run->slot, hreq);
            if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
            outcome = http_abort_reason(run->slot, &reason) ? reason : WH_HTTP_NETWORK;
            break;
        }

        // Read a possible Location header.
        char location[WH_HTTP_MAX_URL + 1u];
        size_t location_len = 0u;
        {
            DWORD bytes = 0u;
            if (!WinHttpQueryHeaders(hreq, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, NULL, &bytes,
                                     WINHTTP_NO_HEADER_INDEX) &&
                GetLastError() == ERROR_INSUFFICIENT_BUFFER && bytes > 0u && bytes <= 32768u) {
                wchar_t *wloc = (wchar_t *)calloc(((size_t)bytes / sizeof(wchar_t)) + 2u, sizeof(wchar_t));
                if (wloc != NULL) {
                    if (WinHttpQueryHeaders(hreq, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, wloc, &bytes,
                                            WINHTTP_NO_HEADER_INDEX)) {
                        size_t wlen = wcslen(wloc);
                        char *uloc = NULL;
                        size_t ulen = 0u;
                        if (wh_wide_to_utf8(wloc, wlen, &uloc, &ulen)) {
                            size_t s = 0u;
                            size_t e = ulen;
                            while (s < e && (uloc[s] == ' ' || uloc[s] == '\t')) s++;
                            while (e > s && (uloc[e - 1u] == ' ' || uloc[e - 1u] == '\t')) e--;
                            if (e - s <= WH_HTTP_MAX_URL) {
                                memcpy(location, uloc + s, e - s);
                                location[e - s] = '\0';
                                location_len = e - s;
                            }
                        }
                        free(uloc);
                    }
                    free(wloc);
                }
            }
        }

        bool is_redirect = (status == 301u || status == 302u || status == 303u || status == 307u || status == 308u);
        if (is_redirect && location_len > 0u && run->allow_redirects) {
            http_slot_close_req(run->slot, hreq);
            if (hconn != NULL) (void)WinHttpCloseHandle(hconn);
            if (hop == WH_HTTP_MAX_REDIRECTS) {
                outcome = WH_HTTP_TOO_MANY_REDIRECTS;
                break;
            }
            char next[WH_HTTP_MAX_URL + 1u];
            if (!http_resolve_redirect(run->url, location, location_len, next, sizeof(next))) {
                outcome = WH_HTTP_BAD_URL;
                break;
            }
            if (prev_https && !wh_ascii_prefix_ci(next, strlen(next), "https://")) {
                outcome = WH_HTTP_DOWNGRADE;
                break;
            }
            memcpy(run->url, next, strlen(next) + 1u);
            if ((status == 301u || status == 302u || status == 303u) && strcmp(run->method, "HEAD") != 0) {
                snprintf(run->method, sizeof(run->method), "%s", "GET");
                run->body = NULL;
                run->body_len = 0u;
                run->drop_body_headers = true;
            }
            continue;
        }

        // Final response: status, headers, then body.
        run->slot->status = (uint32_t)status;

        // Raw headers (CRLF-delimited, UTF-16).
        uint8_t *header_blob = NULL;
        size_t header_blob_len = 0u;
        {
            DWORD bytes = 0u;
            if (!WinHttpQueryHeaders(hreq, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, NULL,
                                     &bytes, WINHTTP_NO_HEADER_INDEX) &&
                GetLastError() == ERROR_INSUFFICIENT_BUFFER && bytes > 0u) {
                if (bytes > WH_HTTP_MAX_RESP_HEADER_BYTES * sizeof(wchar_t)) {
                    outcome = WH_HTTP_HEADERS_TOO_LARGE;
                } else {
                    wchar_t *wraw = (wchar_t *)calloc(((size_t)bytes / sizeof(wchar_t)) + 2u, sizeof(wchar_t));
                    if (wraw == NULL) {
                        outcome = WH_HTTP_INTERNAL;
                    } else if (WinHttpQueryHeaders(hreq, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                                   WINHTTP_HEADER_NAME_BY_INDEX, wraw, &bytes,
                                                   WINHTTP_NO_HEADER_INDEX)) {
                        size_t wlen = wcslen(wraw);
                        char *raw = NULL;
                        size_t raw_len = 0u;
                        if (!wh_wide_to_utf8(wraw, wlen, &raw, &raw_len)) {
                            outcome = WH_HTTP_INTERNAL;
                        } else if (raw_len > WH_HTTP_MAX_RESP_HEADER_BYTES) {
                            outcome = WH_HTTP_HEADERS_TOO_LARGE;
                        } else {
                            WhBuf norm;
                            memset(&norm, 0, sizeof(norm));
                            size_t pos = 0u;
                            bool first = true;
                            while (pos <= raw_len) {
                                size_t end = pos;
                                while (end < raw_len && raw[end] != '\n') end++;
                                size_t line_len = end - pos;
                                if (line_len > 0u && raw[pos + line_len - 1u] == '\r') line_len--;
                                if (first) {
                                    first = false;
                                } else if (line_len == 0u) {
                                    break;
                                } else {
                                    size_t colon = pos;
                                    while (colon < pos + line_len && raw[colon] != ':') colon++;
                                    if (colon < pos + line_len) {
                                        size_t name_at = pos;
                                        size_t name_len = colon - pos;
                                        while (name_len > 0u &&
                                               (raw[name_at + name_len - 1u] == ' ' || raw[name_at + name_len - 1u] == '\t'))
                                            name_len--;
                                        while (name_len > 0u && (raw[name_at] == ' ' || raw[name_at] == '\t')) {
                                            name_at++;
                                            name_len--;
                                        }
                                        size_t val_at = colon + 1u;
                                        size_t val_end = pos + line_len;
                                        while (val_at < val_end && (raw[val_at] == ' ' || raw[val_at] == '\t')) val_at++;
                                        while (val_end > val_at &&
                                               (raw[val_end - 1u] == ' ' || raw[val_end - 1u] == '\t'))
                                            val_end--;
                                        bool name_ok = name_len > 0u && name_len <= WH_HTTP_MAX_HDR_NAME;
                                        for (size_t i = 0u; name_ok && i < name_len; i++) {
                                            if (!http_header_name_char((unsigned char)raw[name_at + i])) name_ok = false;
                                        }
                                        if (name_ok && val_end - val_at <= WH_HTTP_MAX_HDR_VALUE) {
                                            if (!wh_buf_append(&norm, raw + name_at, name_len) ||
                                                !wh_buf_append(&norm, ": ", 2u) ||
                                                !wh_buf_append(&norm, raw + val_at, val_end - val_at) ||
                                                !wh_buf_append(&norm, "\n", 1u)) {
                                                outcome = WH_HTTP_INTERNAL;
                                                break;
                                            }
                                            if (norm.len > WH_HTTP_MAX_RESP_HEADER_BYTES) {
                                                outcome = WH_HTTP_HEADERS_TOO_LARGE;
                                                break;
                                            }
                                        }
                                    }
                                }
                                if (end >= raw_len) break;
                                pos = end + 1u;
                            }
                            if (outcome == WH_HTTP_OK) {
                                header_blob = norm.data;
                                header_blob_len = norm.len;
                                norm.data = NULL;
                                norm.len = 0u;
                            }
                            wh_buf_free(&norm);
                        }
                        free(raw);
                    } else {
                        outcome = WH_HTTP_INTERNAL;
                    }
                    free(wraw);
                }
            } else {
                outcome = WH_HTTP_INTERNAL;
            }
        }

        uint8_t *body = NULL;
        size_t body_len = 0u;
        bool truncated = false;
        if (outcome == WH_HTTP_OK) {
            WhBuf acc;
            memset(&acc, 0, sizeof(acc));
            uint8_t chunk[WH_HTTP_CHUNK];
            for (;;) {
                if (http_abort_reason(run->slot, &reason)) {
                    outcome = reason;
                    break;
                }
                DWORD avail = 0u;
                if (!WinHttpQueryDataAvailable(hreq, &avail)) {
                    DWORD err = GetLastError();
                    if (http_abort_reason(run->slot, &reason)) outcome = reason;
                    else outcome = err == ERROR_WINHTTP_TIMEOUT ? WH_HTTP_TIMEOUT : WH_HTTP_NETWORK;
                    break;
                }
                if (avail == 0u) break;
                if (acc.len >= run->max_bytes) {
                    truncated = true;
                    break;
                }
                DWORD want = avail > WH_HTTP_CHUNK ? (DWORD)WH_HTTP_CHUNK : avail;
                DWORD got = 0u;
                if (!WinHttpReadData(hreq, chunk, want, &got)) {
                    DWORD err = GetLastError();
                    if (http_abort_reason(run->slot, &reason)) outcome = reason;
                    else outcome = err == ERROR_WINHTTP_TIMEOUT ? WH_HTTP_TIMEOUT : WH_HTTP_NETWORK;
                    break;
                }
                if (got == 0u) break;
                size_t remain = run->max_bytes - acc.len;
                size_t take = (size_t)got;
                if (take > remain) {
                    take = remain;
                    truncated = true;
                }
                if (take > 0u && !wh_buf_append(&acc, chunk, take)) {
                    outcome = WH_HTTP_INTERNAL;
                    break;
                }
                if (truncated) break;
            }
            if (outcome == WH_HTTP_OK) {
                body = acc.data;
                body_len = acc.len;
                acc.data = NULL;
                acc.len = 0u;
            }
            wh_buf_free(&acc);
        }

        http_slot_close_req(run->slot, hreq);
        if (hconn != NULL) (void)WinHttpCloseHandle(hconn);

        if (outcome == WH_HTTP_OK) {
            AcquireSRWLockExclusive(&g_http_lock);
            run->slot->headers = header_blob;
            run->slot->headers_len = header_blob_len;
            run->slot->body = body;
            run->slot->body_len = body_len;
            run->slot->truncated = truncated;
            ReleaseSRWLockExclusive(&g_http_lock);
            header_blob = NULL;
            body = NULL;
        }
        free(header_blob);
        if (body != NULL) {
            if (body_len > 0u) SecureZeroMemory(body, body_len);
            free(body);
        }
        break;
    }

    if (outcome == WH_HTTP_OK) {
        if (http_abort_reason(run->slot, &reason)) outcome = reason;
    }
    return outcome;
}

/// Runs one HTTP exchange on the calling worker thread. Returns one of the WH_HTTP_* codes; the
/// response is available through the getter functions until `wh_http_done`.
uint32_t wh_http_execute(uint64_t req_id, const uint8_t *method, uint64_t method_len,
                         const uint8_t *url, uint64_t url_len, const uint8_t *headers_blob,
                         uint64_t headers_len, const uint8_t *body, uint64_t body_len,
                         uint64_t timeout_ms, uint64_t max_bytes, uint32_t allow_redirects) {
    WhHttpSlot *slot = NULL;
    AcquireSRWLockExclusive(&g_http_lock);
    slot = http_find_locked(req_id);
    if (slot != NULL) slot->finished = false;
    ReleaseSRWLockExclusive(&g_http_lock);
    if (slot == NULL) return WH_HTTP_INTERNAL;

    uint32_t reason = 0u;
    if (http_abort_reason(slot, &reason)) return reason;

    if (method == NULL || method_len == 0u || method_len >= WH_HTTP_MAX_METHOD ||
        !http_method_allowed((const char *)method, (size_t)method_len)) {
        return WH_HTTP_INVALID_REQUEST;
    }
    if (url == NULL || url_len == 0u || url_len > WH_HTTP_MAX_URL) return WH_HTTP_BAD_URL;
    if (!http_url_bytes_valid((const char *)url, (size_t)url_len)) return WH_HTTP_BAD_URL;
    if (headers_len > WH_HTTP_MAX_REQ_HEADER_BYTES) return WH_HTTP_INVALID_REQUEST;
    if (body_len > WH_HTTP_MAX_BODY_CAP) return WH_HTTP_INVALID_REQUEST;
    if (body_len > 0u && body == NULL) return WH_HTTP_INVALID_REQUEST;

    WhReqHeader headers[WH_HTTP_MAX_REQ_HEADERS];
    size_t header_count = 0u;
    if (!http_parse_headers(headers_blob, (size_t)headers_len, headers, WH_HTTP_MAX_REQ_HEADERS, &header_count)) {
        return WH_HTTP_INVALID_REQUEST;
    }

    uint64_t tmo = timeout_ms == 0u ? WH_HTTP_DEFAULT_TIMEOUT_MS : timeout_ms;
    if (tmo > WH_HTTP_MAX_TIMEOUT_MS) tmo = WH_HTTP_MAX_TIMEOUT_MS;
    uint64_t cap = max_bytes == 0u ? (1024u * 1024u) : max_bytes;
    if (cap > WH_HTTP_MAX_BODY_CAP) cap = WH_HTTP_MAX_BODY_CAP;

    WhHttpRun run;
    memset(&run, 0, sizeof(run));
    run.slot = slot;
    memcpy(run.method, method, (size_t)method_len);
    run.method[method_len] = '\0';
    memcpy(run.url, url, (size_t)url_len);
    run.url[url_len] = '\0';
    run.body = body;
    run.body_len = (size_t)body_len;
    run.headers = headers;
    run.header_count = header_count;
    run.allow_redirects = allow_redirects != 0u;
    run.timeout_ms = (uint32_t)tmo;
    run.max_bytes = (size_t)cap;

    WhHttpWatch watch;
    memset(&watch, 0, sizeof(watch));
    watch.slot = slot;
    watch.req_id = req_id;
    watch.timeout_ms = (uint32_t)tmo;
    watch.done = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE watch_thread = NULL;
    if (watch.done != NULL) {
        watch_thread = CreateThread(NULL, 0u, http_watch_thread, &watch, 0u, NULL);
    }

    uint32_t outcome = http_run(&run);

    AcquireSRWLockExclusive(&g_http_lock);
    slot->finished = true;
    ReleaseSRWLockExclusive(&g_http_lock);
    if (watch.done != NULL) (void)SetEvent(watch.done);
    if (watch_thread != NULL) {
        (void)WaitForSingleObject(watch_thread, INFINITE);
        (void)CloseHandle(watch_thread);
    }
    if (watch.done != NULL) (void)CloseHandle(watch.done);

    if (http_abort_reason(slot, &reason)) {
        if (reason == WH_HTTP_CANCELLED) outcome = WH_HTTP_CANCELLED;
        else outcome = WH_HTTP_TIMEOUT;
    }
    return outcome;
}
