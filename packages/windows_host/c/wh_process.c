/// Child process lifecycle for the Bloodify Windows host: process creation in a kill-on-close job
/// object, bounded stdin/stdout/stderr pipes, graceful-then-kill stop, and bounded event delivery.
/// `wh_proc_start` and `wh_proc_next_event` run on a Blood worker thread; `wh_proc_write`,
/// `wh_proc_close_stdin`, `wh_proc_stop`, `wh_proc_kill` and `wh_proc_release` may be called from
/// other threads and only touch shared state under a lock.
#include "wh_common.h"

#include <processthreadsapi.h>
#include <jobapi2.h>

#define WH_PROC_MAX 16u
#define WH_PROC_QUEUE_MAX_EVENTS 128u
#define WH_PROC_QUEUE_MAX_BYTES (512u * 1024u)
#define WH_PROC_STDIN_MAX_BYTES (1024u * 1024u)
#define WH_PROC_OUT_CHUNK 8192u
#define WH_PROC_ARGS_MAX 128u
#define WH_PROC_ARG_MAX_BYTES 32768u
#define WH_PROC_PROGRAM_MAX_BYTES 32768u
#define WH_PROC_CWD_MAX_BYTES 32768u
#define WH_PROC_CMDLINE_MAX_CHARS 32767u
#define WH_PROC_STOP_GRACE_MS 1500u

enum {
    WH_PROC_EV_STARTED = 1,
    WH_PROC_EV_STDOUT = 2,
    WH_PROC_EV_STDERR = 3,
    WH_PROC_EV_EXITED = 4,
    WH_PROC_EV_FAILED = 5,
};

typedef struct WhProcEvent {
    struct WhProcEvent *next;
    uint32_t kind;
    int32_t code;
    uint32_t pid;
    size_t len;
    uint8_t *data;
} WhProcEvent;

typedef struct WhProc {
    bool used;
    uint64_t id;

    // Process handles (owned by the record; closed by wh_proc_release or start failure cleanup).
    HANDLE job;
    HANDLE process;
    HANDLE thread; // closed right after resume
    HANDLE wake;   // auto-reset, set when a stop, kill or shutdown needs the worker thread
    DWORD pid;
    bool started;
    bool piped;
    bool terminal; // Failed or Exited has been queued to the event list
    bool release_requested;
    bool exited_observed;
    bool exit_code_known;
    int32_t exit_code;

    // Pipe endpoints kept in the parent process.
    HANDLE stdin_write;
    HANDLE stdout_read;
    HANDLE stderr_read;
    HANDLE writer_thread;

    // Shared flags guarded by g_proc_lock.
    bool kill_requested;
    bool stop_requested;
    bool stop_acted;
    uint64_t stop_deadline;
    bool stdin_eof;
    bool stdin_broken;
    bool shutdown_abort;

    // Pending stdin bytes guarded by g_proc_lock.
    uint8_t *stdin_buf;
    size_t stdin_len;
    size_t stdin_cap;

    // Private to the worker thread between start and release.
    WhProcEvent *ev_head;
    WhProcEvent *ev_tail;
    size_t ev_count;
    size_t ev_bytes;
} WhProc;

static SRWLOCK g_proc_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_proc_cv = CONDITION_VARIABLE_INIT;
static WhProc g_procs[WH_PROC_MAX];
static uint64_t g_proc_seq = 0u;
static bool g_proc_shutdown = false;

static WhProc *proc_find_locked(uint64_t id) {
    if (id == 0u) return NULL;
    for (size_t i = 0u; i < WH_PROC_MAX; i++) {
        if (g_procs[i].used && g_procs[i].id == id) return &g_procs[i];
    }
    return NULL;
}

static void proc_push_event(WhProc *p, uint32_t kind, int32_t code, uint32_t pid,
                            const uint8_t *data, size_t len) {
    WhProcEvent *ev = (WhProcEvent *)calloc(1u, sizeof(WhProcEvent));
    if (ev == NULL) return;
    if (len > 0u && data != NULL) {
        ev->data = (uint8_t *)malloc(len);
        if (ev->data == NULL) {
            free(ev);
            return;
        }
        memcpy(ev->data, data, len);
    }
    ev->kind = kind;
    ev->code = code;
    ev->pid = pid;
    ev->len = len;
    if (p->ev_tail != NULL) p->ev_tail->next = ev; else p->ev_head = ev;
    p->ev_tail = ev;
    p->ev_count++;
    p->ev_bytes += len;
    if (kind == WH_PROC_EV_EXITED || kind == WH_PROC_EV_FAILED) p->terminal = true;
}

static WhProcEvent *proc_pop_event(WhProc *p) {
    WhProcEvent *ev = p->ev_head;
    if (ev != NULL) {
        p->ev_head = ev->next;
        if (p->ev_head == NULL) p->ev_tail = NULL;
        if (p->ev_count > 0u) p->ev_count--;
        if (p->ev_bytes >= ev->len) p->ev_bytes -= ev->len; else p->ev_bytes = 0u;
    }
    return ev;
}

static void proc_free_events(WhProc *p) {
    while (p->ev_head != NULL) {
        WhProcEvent *ev = proc_pop_event(p);
        free(ev->data);
        free(ev);
    }
}

static bool proc_queue_room(const WhProc *p, size_t want) {
    return p->ev_count < WH_PROC_QUEUE_MAX_EVENTS && p->ev_bytes + want <= WH_PROC_QUEUE_MAX_BYTES;
}

/// Resets the per-layer shutdown flag when a new Processes layer starts.
void wh_proc_startup(void) {
    AcquireSRWLockExclusive(&g_proc_lock);
    g_proc_shutdown = false;
    ReleaseSRWLockExclusive(&g_proc_lock);
}

/// Aborts every active process record and refuses new starts. Used when the layer shuts down.
void wh_proc_shutdown(void) {
    AcquireSRWLockExclusive(&g_proc_lock);
    g_proc_shutdown = true;
    for (size_t i = 0u; i < WH_PROC_MAX; i++) {
        WhProc *p = &g_procs[i];
        if (!p->used) continue;
        p->shutdown_abort = true;
        p->kill_requested = true;
        if (p->wake != NULL) (void)SetEvent(p->wake);
        if (p->job != NULL) (void)TerminateJobObject(p->job, 1u);
        else if (p->process != NULL) (void)TerminateProcess(p->process, 1u);
    }
    WakeAllConditionVariable(&g_proc_cv);
    ReleaseSRWLockExclusive(&g_proc_lock);
}

/// Hands back to Windows the pages that the running child processes are not using. Each job holds a
/// child and everything it started.
void wh_proc_release_memory(void) {
    HANDLE jobs[WH_PROC_MAX];
    size_t count = 0u;
    AcquireSRWLockExclusive(&g_proc_lock);
    for (size_t i = 0u; i < WH_PROC_MAX; i++) {
        HANDLE copy = NULL;
        if (g_procs[i].used && g_procs[i].started && g_procs[i].job != NULL &&
            DuplicateHandle(GetCurrentProcess(), g_procs[i].job, GetCurrentProcess(), &copy, 0u, FALSE, DUPLICATE_SAME_ACCESS)) {
            jobs[count++] = copy;
        }
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
    for (size_t i = 0u; i < count; i++) {
        struct { JOBOBJECT_BASIC_PROCESS_ID_LIST list; ULONG_PTR more[15]; } ids;
        memset(&ids, 0, sizeof(ids));
        if (QueryInformationJobObject(jobs[i], JobObjectBasicProcessIdList, &ids, (DWORD)sizeof(ids), NULL)) {
            for (DWORD k = 0u; k < ids.list.NumberOfProcessIdsInList && k < 16u; k++) {
                HANDLE child = OpenProcess(PROCESS_SET_QUOTA, FALSE, (DWORD)ids.list.ProcessIdList[k]);
                if (child == NULL) continue;
                (void)SetProcessWorkingSetSize(child, (SIZE_T)-1, (SIZE_T)-1);
                (void)CloseHandle(child);
            }
        }
        (void)CloseHandle(jobs[i]);
    }
}

/// Allocates a record for a new process. Returns its id, or 0 when the table is full or shutting
/// down.
uint64_t wh_proc_create(void) {
    uint64_t id = 0u;
    AcquireSRWLockExclusive(&g_proc_lock);
    if (!g_proc_shutdown) {
        for (size_t i = 0u; i < WH_PROC_MAX; i++) {
            if (!g_procs[i].used) {
                WhProc *p = &g_procs[i];
                memset(p, 0, sizeof(*p));
                g_proc_seq++;
                if (g_proc_seq == 0u) g_proc_seq = 1u;
                p->used = true;
                p->id = g_proc_seq;
                // Without it the worker thread falls back to short waits.
                p->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
                id = p->id;
                break;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
    return id;
}

// ---------------------------------------------------------------------------
// Command line and argument decoding
// ---------------------------------------------------------------------------

typedef struct WhWStr {
    wchar_t *p;
    size_t len;
    size_t cap;
    bool oom;
} WhWStr;

static void wstr_reserve(WhWStr *s, size_t add) {
    if (s->oom) return;
    size_t need = s->len + add + 1u;
    if (need <= s->cap) return;
    size_t next = s->cap == 0u ? 128u : s->cap;
    while (next < need) {
        if (next > (size_t)WH_PROC_CMDLINE_MAX_CHARS * 2u) { s->oom = true; return; }
        next *= 2u;
    }
    wchar_t *grown = (wchar_t *)realloc(s->p, next * sizeof(wchar_t));
    if (grown == NULL) { s->oom = true; return; }
    s->p = grown;
    s->cap = next;
}

static void wstr_putc(WhWStr *s, wchar_t c) {
    wstr_reserve(s, 1u);
    if (s->oom) return;
    s->p[s->len++] = c;
    s->p[s->len] = L'\0';
}

/// MSVCRT argv quoting: wrap in quotes, double backslashes before quotes and at the end.
static void wstr_quoted(WhWStr *s, const wchar_t *arg) {
    wstr_putc(s, L'"');
    size_t backslashes = 0u;
    for (const wchar_t *p = arg; *p != L'\0'; p++) {
        if (*p == L'\\') {
            backslashes++;
        } else if (*p == L'"') {
            for (size_t i = 0u; i < backslashes * 2u + 1u; i++) wstr_putc(s, L'\\');
            wstr_putc(s, L'"');
            backslashes = 0u;
        } else {
            for (size_t i = 0u; i < backslashes; i++) wstr_putc(s, L'\\');
            backslashes = 0u;
            wstr_putc(s, *p);
        }
    }
    for (size_t i = 0u; i < backslashes * 2u; i++) wstr_putc(s, L'\\');
    wstr_putc(s, L'"');
}

static bool wstr_arg_needs_quote(const wchar_t *arg) {
    if (arg == NULL || arg[0] == L'\0') return true;
    for (const wchar_t *p = arg; *p != L'\0'; p++) {
        wchar_t c = *p;
        if (c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'"' || c == L'&' ||
            c == L'|' || c == L'<' || c == L'>' || c == L'^' || c == L'(' || c == L')') {
            return true;
        }
    }
    return false;
}

static void wstr_arg(WhWStr *s, const wchar_t *arg) {
    if (!wstr_arg_needs_quote(arg)) {
        size_t n = wcslen(arg);
        wstr_reserve(s, n);
        if (s->oom) return;
        memcpy(s->p + s->len, arg, (n + 1u) * sizeof(wchar_t));
        s->len += n;
    } else {
        wstr_quoted(s, arg);
    }
}

static bool decode_args(const uint8_t *blob, size_t len, wchar_t ***out_args, size_t *out_count) {
    *out_args = NULL;
    *out_count = 0u;
    if (len == 0u) return true;
    if (blob == NULL || len < 4u) return false;
    uint32_t count = (uint32_t)blob[0] | ((uint32_t)blob[1] << 8u) | ((uint32_t)blob[2] << 16u) | ((uint32_t)blob[3] << 24u);
    if (count > WH_PROC_ARGS_MAX) return false;
    size_t pos = 4u;
    wchar_t **args = NULL;
    if (count > 0u) {
        args = (wchar_t **)calloc((size_t)count, sizeof(wchar_t *));
        if (args == NULL) return false;
    }
    for (uint32_t i = 0u; i < count; i++) {
        if (pos + 4u > len) goto fail;
        uint32_t alen = (uint32_t)blob[pos] | ((uint32_t)blob[pos + 1u] << 8u) |
                        ((uint32_t)blob[pos + 2u] << 16u) | ((uint32_t)blob[pos + 3u] << 24u);
        pos += 4u;
        if ((uint64_t)alen > WH_PROC_ARG_MAX_BYTES || (size_t)alen > len - pos) goto fail;
        if (!wh_utf8_to_wide(blob + pos, (size_t)alen, &args[i], NULL)) goto fail;
        pos += (size_t)alen;
    }
    if (pos != len) goto fail;
    *out_args = args;
    *out_count = (size_t)count;
    return true;

fail:
    if (args != NULL) {
        for (uint32_t i = 0u; i < count; i++) free(args[i]);
        free(args);
    }
    return false;
}

static void free_args(wchar_t **args, size_t count) {
    if (args == NULL) return;
    for (size_t i = 0u; i < count; i++) free(args[i]);
    free(args);
}

// ---------------------------------------------------------------------------
// Stdin writer thread
// ---------------------------------------------------------------------------

static DWORD WINAPI proc_writer_thread(LPVOID param) {
    uint64_t id = (uint64_t)(uintptr_t)param;
    for (;;) {
        uint8_t chunk[4096];
        size_t n = 0u;
        HANDLE handle = NULL;
        bool close_handle = false;

        AcquireSRWLockExclusive(&g_proc_lock);
        WhProc *p = proc_find_locked(id);
        if (p == NULL) {
            ReleaseSRWLockExclusive(&g_proc_lock);
            return 0u;
        }
        if (p->stdin_broken || p->shutdown_abort || p->kill_requested) {
            p->stdin_broken = true;
            p->stdin_len = 0u;
            if (p->stdin_write != NULL) {
                handle = p->stdin_write;
                p->stdin_write = NULL;
                close_handle = true;
            }
            ReleaseSRWLockExclusive(&g_proc_lock);
            if (close_handle) (void)CloseHandle(handle);
            return 0u;
        }
        if (p->stdin_len > 0u && p->stdin_write != NULL) {
            n = p->stdin_len > sizeof(chunk) ? sizeof(chunk) : p->stdin_len;
            memcpy(chunk, p->stdin_buf, n);
            if (n < p->stdin_len) memmove(p->stdin_buf, p->stdin_buf + n, p->stdin_len - n);
            p->stdin_len -= n;
            handle = p->stdin_write;
            ReleaseSRWLockExclusive(&g_proc_lock);
        } else if (p->stdin_eof || p->stdin_write == NULL) {
            if (p->stdin_write != NULL) {
                handle = p->stdin_write;
                p->stdin_write = NULL;
                close_handle = true;
            }
            ReleaseSRWLockExclusive(&g_proc_lock);
            if (close_handle) (void)CloseHandle(handle);
            return 0u;
        } else {
            (void)SleepConditionVariableSRW(&g_proc_cv, &g_proc_lock, 100u, 0u);
            ReleaseSRWLockExclusive(&g_proc_lock);
            continue;
        }

        // Write outside the lock. A failed write (child closed stdin) discards pending bytes.
        DWORD written = 0u;
        BOOL ok = WriteFile(handle, chunk, (DWORD)n, &written, NULL);
        if (!ok || written != (DWORD)n) {
            AcquireSRWLockExclusive(&g_proc_lock);
            p = proc_find_locked(id);
            if (p != NULL) {
                p->stdin_broken = true;
                p->stdin_len = 0u;
                p->stdin_eof = true;
            }
            WakeAllConditionVariable(&g_proc_cv);
            ReleaseSRWLockExclusive(&g_proc_lock);
        }
    }
}

// ---------------------------------------------------------------------------
// Start
// ---------------------------------------------------------------------------

static bool handle_list_attr(LPPROC_THREAD_ATTRIBUTE_LIST *out_list, HANDLE *inherit, DWORD count) {
    *out_list = NULL;
    SIZE_T size = 0u;
    (void)InitializeProcThreadAttributeList(NULL, 1u, 0u, &size);
    if (size == 0u) return false;
    LPPROC_THREAD_ATTRIBUTE_LIST list = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(size);
    if (list == NULL) return false;
    if (!InitializeProcThreadAttributeList(list, 1u, 0u, &size)) {
        free(list);
        return false;
    }
    if (!UpdateProcThreadAttribute(list, 0u, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                   (SIZE_T)count * sizeof(HANDLE), NULL, NULL)) {
        DeleteProcThreadAttributeList(list);
        free(list);
        return false;
    }
    *out_list = list;
    return true;
}

static void free_attr_list(LPPROC_THREAD_ATTRIBUTE_LIST list) {
    if (list != NULL) {
        DeleteProcThreadAttributeList(list);
        free(list);
    }
}

/// Starts the process for record `id`. Runs on a worker thread. Returns 0 when the process was
/// created (a Started event is queued), or a Win32 error code (a Failed event is queued for
/// creation errors; caller-side validation errors return the code without queueing).
uint32_t wh_proc_start(uint64_t id, const uint8_t *program, uint64_t program_len,
                       const uint8_t *args_blob, uint64_t args_len,
                       const uint8_t *cwd, uint64_t cwd_len, uint32_t piped) {
    if (program == NULL || program_len == 0u || program_len > WH_PROC_PROGRAM_MAX_BYTES) return ERROR_INVALID_PARAMETER;
    if (args_len > 1024u * 1024u || cwd_len > WH_PROC_CWD_MAX_BYTES) return ERROR_INVALID_PARAMETER;

    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p == NULL) {
        ReleaseSRWLockExclusive(&g_proc_lock);
        return ERROR_NOT_FOUND;
    }
    if (g_proc_shutdown || p->shutdown_abort || p->kill_requested) {
        proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)ERROR_OPERATION_ABORTED, 0u, NULL, 0u);
        ReleaseSRWLockExclusive(&g_proc_lock);
        WakeAllConditionVariable(&g_proc_cv);
        return 0u;
    }
    ReleaseSRWLockExclusive(&g_proc_lock);

    wchar_t *wprogram = NULL;
    if (!wh_utf8_to_wide(program, (size_t)program_len, &wprogram, NULL)) {
        AcquireSRWLockExclusive(&g_proc_lock);
        proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)ERROR_NO_UNICODE_TRANSLATION, 0u, NULL, 0u);
        ReleaseSRWLockExclusive(&g_proc_lock);
        return 0u;
    }
    wchar_t *wcwd = NULL;
    if (cwd_len > 0u) {
        if (cwd == NULL || !wh_utf8_to_wide(cwd, (size_t)cwd_len, &wcwd, NULL)) {
            free(wprogram);
            AcquireSRWLockExclusive(&g_proc_lock);
            proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)ERROR_NO_UNICODE_TRANSLATION, 0u, NULL, 0u);
            ReleaseSRWLockExclusive(&g_proc_lock);
            return 0u;
        }
    }

    wchar_t **args = NULL;
    size_t arg_count = 0u;
    if (!decode_args(args_blob, (size_t)args_len, &args, &arg_count)) {
        free(wprogram);
        free(wcwd);
        AcquireSRWLockExclusive(&g_proc_lock);
        proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)ERROR_INVALID_PARAMETER, 0u, NULL, 0u);
        ReleaseSRWLockExclusive(&g_proc_lock);
        return 0u;
    }

    WhWStr cmd;
    memset(&cmd, 0, sizeof(cmd));
    wstr_arg(&cmd, wprogram);
    for (size_t i = 0u; i < arg_count && !cmd.oom; i++) {
        wstr_putc(&cmd, L' ');
        wstr_arg(&cmd, args[i]);
    }
    free_args(args, arg_count);
    if (cmd.oom || cmd.p == NULL || cmd.len > WH_PROC_CMDLINE_MAX_CHARS) {
        if (cmd.p != NULL) free(cmd.p);
        free(wprogram);
        free(wcwd);
        AcquireSRWLockExclusive(&g_proc_lock);
        proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)ERROR_FILENAME_EXCED_RANGE, 0u, NULL, 0u);
        ReleaseSRWLockExclusive(&g_proc_lock);
        return 0u;
    }

    HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL;
    HANDLE nul_handle = NULL;
    HANDLE job = NULL, process = NULL, thread = NULL;
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = NULL;
    DWORD err = 0u;
    bool ok = false;

    if (piped != 0u) {
        SECURITY_ATTRIBUTES sa;
        memset(&sa, 0, sizeof(sa));
        sa.nLength = (DWORD)sizeof(sa);
        sa.bInheritHandle = TRUE;
        if (!CreatePipe(&in_r, &in_w, &sa, 0u) ||
            !CreatePipe(&out_r, &out_w, &sa, 0u) ||
            !CreatePipe(&err_r, &err_w, &sa, 0u)) {
            err = GetLastError();
            goto cleanup;
        }
        (void)SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0u);
        (void)SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0u);
        (void)SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0u);
    } else {
        nul_handle = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    job = CreateJobObjectW(NULL, NULL);
    if (job == NULL) {
        err = GetLastError();
        goto cleanup;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
    memset(&jeli, 0, sizeof(jeli));
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, (DWORD)sizeof(jeli))) {
        err = GetLastError();
        goto cleanup;
    }

    STARTUPINFOEXW si;
    memset(&si, 0, sizeof(si));
    si.StartupInfo.cb = (DWORD)sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    if (piped != 0u) {
        HANDLE inherit[3];
        DWORD ninherit = 0u;
        inherit[ninherit++] = in_r;
        inherit[ninherit++] = out_w;
        inherit[ninherit++] = err_w;
        if (!handle_list_attr(&attrs, inherit, ninherit)) {
            err = ERROR_NOT_ENOUGH_MEMORY;
            goto cleanup;
        }
        si.StartupInfo.hStdInput = in_r;
        si.StartupInfo.hStdOutput = out_w;
        si.StartupInfo.hStdError = err_w;
        si.lpAttributeList = attrs;
    } else {
        si.StartupInfo.hStdInput = nul_handle;
        si.StartupInfo.hStdOutput = nul_handle;
        si.StartupInfo.hStdError = nul_handle;
    }

    // A hidden console is a process of its own that stays for as long as the child does. Without pipes
    // the child has nobody to talk to, so it goes without; a short piped command may still ask for one.
    DWORD flags = (piped != 0u ? CREATE_NO_WINDOW : DETACHED_PROCESS) | CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP;
    if (piped != 0u) flags |= EXTENDED_STARTUPINFO_PRESENT;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    BOOL created = CreateProcessW(NULL, cmd.p, NULL, NULL, piped != 0u ? TRUE : FALSE, flags,
                                  NULL, wcwd, (LPSTARTUPINFOW)&si, &pi);
    if (!created) {
        err = GetLastError();
        goto cleanup;
    }
    process = pi.hProcess;
    thread = pi.hThread;

    if (!AssignProcessToJobObject(job, process)) {
        err = GetLastError();
        (void)TerminateProcess(process, 1u);
        goto cleanup;
    }
    if (ResumeThread(thread) == (DWORD)-1) {
        err = GetLastError();
        (void)TerminateJobObject(job, 1u);
        goto cleanup;
    }
    (void)CloseHandle(thread);
    thread = NULL;

    // Child ends are no longer needed in the parent after CreateProcess.
    if (in_r != NULL) { CloseHandle(in_r); in_r = NULL; }
    if (out_w != NULL) { CloseHandle(out_w); out_w = NULL; }
    if (err_w != NULL) { CloseHandle(err_w); err_w = NULL; }
    if (nul_handle != NULL) { CloseHandle(nul_handle); nul_handle = NULL; }

    // Install the record before starting the stdin writer so its thread always finds it.
    HANDLE writer = NULL;
    AcquireSRWLockExclusive(&g_proc_lock);
    p = proc_find_locked(id);
    if (p == NULL || p->shutdown_abort) {
        ReleaseSRWLockExclusive(&g_proc_lock);
        err = ERROR_OPERATION_ABORTED;
        (void)TerminateJobObject(job, 1u);
        goto cleanup;
    }
    p->job = job;
    p->process = process;
    p->thread = NULL;
    p->pid = pi.dwProcessId;
    p->started = true;
    p->piped = piped != 0u;
    p->stdin_write = in_w;
    p->stdout_read = out_r;
    p->stderr_read = err_r;
    p->writer_thread = NULL;
    p->exit_code = 0;
    p->exit_code_known = false;
    p->exited_observed = false;
    ReleaseSRWLockExclusive(&g_proc_lock);

    if (piped != 0u && in_w != NULL) {
        writer = CreateThread(NULL, 0u, proc_writer_thread, (LPVOID)(uintptr_t)id, 0u, NULL);
        if (writer == NULL) {
            err = GetLastError();
            // Roll back the record handles before cleanup closes them.
            AcquireSRWLockExclusive(&g_proc_lock);
            p = proc_find_locked(id);
            if (p != NULL) {
                p->started = false;
                p->job = NULL;
                p->process = NULL;
                p->stdin_write = NULL;
                p->stdout_read = NULL;
                p->stderr_read = NULL;
            }
            ReleaseSRWLockExclusive(&g_proc_lock);
            (void)TerminateJobObject(job, 1u);
            goto cleanup;
        }
        AcquireSRWLockExclusive(&g_proc_lock);
        p = proc_find_locked(id);
        if (p != NULL) p->writer_thread = writer;
        ReleaseSRWLockExclusive(&g_proc_lock);
        in_w = NULL;
    }

    AcquireSRWLockExclusive(&g_proc_lock);
    p = proc_find_locked(id);
    if (p != NULL) {
        proc_push_event(p, WH_PROC_EV_STARTED, 0, (uint32_t)pi.dwProcessId, NULL, 0u);
        if (p->stop_requested) {
            p->stop_deadline = GetTickCount64() + WH_PROC_STOP_GRACE_MS;
        }
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
    WakeAllConditionVariable(&g_proc_cv);

    // Ownership moved into the record.
    job = NULL;
    process = NULL;
    out_r = NULL;
    err_r = NULL;
    in_w = NULL;
    writer = NULL;
    ok = true;

    if (ok) {
        free(cmd.p);
        free(wprogram);
        free(wcwd);
        free_attr_list(attrs);
        return 0u;
    }

cleanup:
    if (attrs != NULL) free_attr_list(attrs);
    if (thread != NULL) CloseHandle(thread);
    if (process != NULL) CloseHandle(process);
    if (job != NULL) CloseHandle(job);
    if (in_r != NULL) CloseHandle(in_r);
    if (in_w != NULL) CloseHandle(in_w);
    if (out_r != NULL) CloseHandle(out_r);
    if (out_w != NULL) CloseHandle(out_w);
    if (err_r != NULL) CloseHandle(err_r);
    if (err_w != NULL) CloseHandle(err_w);
    if (nul_handle != NULL) CloseHandle(nul_handle);
    free(cmd.p);
    free(wprogram);
    free(wcwd);
    if (err == 0u) err = ERROR_GEN_FAILURE;
    AcquireSRWLockExclusive(&g_proc_lock);
    p = proc_find_locked(id);
    if (p != NULL) {
        proc_push_event(p, WH_PROC_EV_FAILED, (int32_t)err, 0u, NULL, 0u);
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
    WakeAllConditionVariable(&g_proc_cv);
    return 0u;
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

static void proc_read_stream(WhProc *p, HANDLE read_handle, uint32_t kind, bool *stream_dead) {
    if (read_handle == NULL || *stream_dead) return;
    if (!proc_queue_room(p, WH_PROC_OUT_CHUNK)) return;
    DWORD avail = 0u;
    if (!PeekNamedPipe(read_handle, NULL, 0u, NULL, &avail, NULL)) {
        *stream_dead = true;
        return;
    }
    if (avail == 0u) return;
    uint8_t buf[WH_PROC_OUT_CHUNK];
    DWORD want = avail > WH_PROC_OUT_CHUNK ? (DWORD)WH_PROC_OUT_CHUNK : avail;
    if (!proc_queue_room(p, (size_t)want)) return;
    DWORD got = 0u;
    if (!ReadFile(read_handle, buf, want, &got, NULL)) {
        *stream_dead = true;
        return;
    }
    if (got > 0u) {
        proc_push_event(p, kind, 0, p->pid, buf, (size_t)got);
    }
}

/// Waits up to `timeout_ms` for one process event. Returns 1 with the event copied into the output
/// parameters, 0 on timeout, 2 once the terminal event has been delivered and the record is done.
uint32_t wh_proc_next_event(uint64_t id, uint32_t timeout_ms, uint32_t *kind_out, int32_t *code_out,
                            uint32_t *pid_out, uint32_t *data_len_out, uint8_t *data_out,
                            uint64_t data_cap) {
    if (kind_out != NULL) *kind_out = 0u;
    if (code_out != NULL) *code_out = 0;
    if (pid_out != NULL) *pid_out = 0u;
    if (data_len_out != NULL) *data_len_out = 0u;
    if (timeout_ms > 60000u) timeout_ms = 60000u;

    WhProc *p = NULL;
    {
        AcquireSRWLockExclusive(&g_proc_lock);
        p = proc_find_locked(id);
        ReleaseSRWLockExclusive(&g_proc_lock);
    }
    if (p == NULL) return 2u;

    uint64_t deadline = GetTickCount64() + (uint64_t)timeout_ms;
    bool stdout_dead = false;
    bool stderr_dead = false;

    for (;;) {
        // Deliver a queued event first.
        if (p->ev_head != NULL) {
            WhProcEvent *ev = proc_pop_event(p);
            if (ev != NULL) {
                uint32_t k = ev->kind;
                if (kind_out != NULL) *kind_out = k;
                if (code_out != NULL) *code_out = ev->code;
                if (pid_out != NULL) *pid_out = ev->pid;
                size_t n = 0u;
                if (ev->len > 0u && data_out != NULL && data_cap > 0u) {
                    n = ev->len < (size_t)data_cap ? ev->len : (size_t)data_cap;
                    memcpy(data_out, ev->data, n);
                }
                if (data_len_out != NULL) *data_len_out = (uint32_t)n;
                bool terminal_ev = (ev->kind == WH_PROC_EV_EXITED || ev->kind == WH_PROC_EV_FAILED);
                free(ev->data);
                free(ev);
                if (terminal_ev) {
                    // Keep the record until release; mark it so further calls answer done.
                    p->ev_count = p->ev_count; // no-op; terminal flag already set
                }
                return 1u;
            }
        }
        if (p->terminal) {
            // No events left and a terminal event was already delivered.
            return 2u;
        }

        // Pump available stdout/stderr bytes and deliver them before anything else.
        if (p->stdout_read != NULL && !stdout_dead) {
            proc_read_stream(p, p->stdout_read, WH_PROC_EV_STDOUT, &stdout_dead);
            if (p->ev_head != NULL) continue;
        }
        if (p->stderr_read != NULL && !stderr_dead) {
            proc_read_stream(p, p->stderr_read, WH_PROC_EV_STDERR, &stderr_dead);
            if (p->ev_head != NULL) continue;
        }

        // Apply kill/stop requests and check for process exit.
        HANDLE proc_handle = NULL;
        HANDLE job_handle = NULL;
        DWORD pid = 0u;
        bool started = false;
        bool exited = false;
        bool do_terminate = false;
        bool do_graceful = false;
        uint64_t now = GetTickCount64();
        AcquireSRWLockExclusive(&g_proc_lock);
        if (p->kill_requested || p->shutdown_abort) do_terminate = true;
        if (p->stop_requested && !p->stop_acted) {
            p->stop_acted = true;
            p->stop_deadline = now + WH_PROC_STOP_GRACE_MS;
            p->stdin_eof = true;
            do_graceful = true;
            WakeAllConditionVariable(&g_proc_cv);
        } else if (p->stop_requested && p->stop_deadline != 0u && now >= p->stop_deadline) {
            do_terminate = true;
        }
        proc_handle = p->process;
        job_handle = p->job;
        pid = (DWORD)p->pid;
        uint64_t stop_deadline = p->stop_requested ? p->stop_deadline : 0u;
        started = p->started;
        exited = p->exited_observed;
        ReleaseSRWLockExclusive(&g_proc_lock);

        if (do_graceful && started) {
            // Close stdin by letting the writer see eof; then ask the child to stop.
            (void)GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid);
        }
        if (do_terminate && started) {
            if (job_handle != NULL) {
                if (!TerminateJobObject(job_handle, 1u) && proc_handle != NULL) (void)TerminateProcess(proc_handle, 1u);
            } else if (proc_handle != NULL) {
                (void)TerminateProcess(proc_handle, 1u);
            }
        }

        if (started && !exited && proc_handle != NULL) {
            DWORD wait = WaitForSingleObject(proc_handle, 0u);
            if (wait == WAIT_OBJECT_0) {
                exited = true;
                DWORD code = 0u;
                if (GetExitCodeProcess(proc_handle, &code)) {
                    AcquireSRWLockExclusive(&g_proc_lock);
                    p->exit_code = (int32_t)code;
                    p->exit_code_known = true;
                    p->exited_observed = true;
                    ReleaseSRWLockExclusive(&g_proc_lock);
                }
            }
        }
        if (started && exited) {
            // Drain whatever remains in the pipes before delivering Exited.
            if (p->stdout_read != NULL && !stdout_dead) {
                proc_read_stream(p, p->stdout_read, WH_PROC_EV_STDOUT, &stdout_dead);
                if (p->ev_head != NULL) continue;
                DWORD left = 0u;
                if (!PeekNamedPipe(p->stdout_read, NULL, 0u, NULL, &left, NULL) || left == 0u) stdout_dead = true;
            }
            if (p->stderr_read != NULL && !stderr_dead) {
                proc_read_stream(p, p->stderr_read, WH_PROC_EV_STDERR, &stderr_dead);
                if (p->ev_head != NULL) continue;
                DWORD left = 0u;
                if (!PeekNamedPipe(p->stderr_read, NULL, 0u, NULL, &left, NULL) || left == 0u) stderr_dead = true;
            }
            bool stdout_done = stdout_dead || p->stdout_read == NULL;
            bool stderr_done = stderr_dead || p->stderr_read == NULL;
            if (stdout_done && stderr_done) {
                AcquireSRWLockExclusive(&g_proc_lock);
                int32_t code = p->exit_code;
                p->stdin_eof = true;
                p->stdin_broken = true;
                p->stdin_len = 0u;
                ReleaseSRWLockExclusive(&g_proc_lock);
                WakeAllConditionVariable(&g_proc_cv);
                proc_push_event(p, WH_PROC_EV_EXITED, code, (uint32_t)pid, NULL, 0u);
                continue;
            }
            // The queue is full; waiting for the caller to drain it.
        }

        if (GetTickCount64() >= deadline) return 0u;
        uint64_t remain = deadline - GetTickCount64();
        if (started && !exited && proc_handle != NULL && p->wake != NULL &&
            p->stdout_read == NULL && p->stderr_read == NULL) {
            // Without pipes to read, Windows says when the process ends or a request arrives.
            if (stop_deadline > now && stop_deadline - now < remain) remain = stop_deadline - now;
            HANDLE ends[2] = { proc_handle, p->wake };
            (void)WaitForMultipleObjects(2u, ends, FALSE, (DWORD)remain);
            continue;
        }
        DWORD slice = remain > 20u ? 20u : (DWORD)remain;
        if (slice > 0u) {
            AcquireSRWLockExclusive(&g_proc_lock);
            (void)SleepConditionVariableSRW(&g_proc_cv, &g_proc_lock, slice, 0u);
            ReleaseSRWLockExclusive(&g_proc_lock);
        }
    }
}

// ---------------------------------------------------------------------------
// Calls from any thread
// ---------------------------------------------------------------------------

uint32_t wh_proc_write(uint64_t id, const uint8_t *data, uint64_t len) {
    if (len > 0u && data == NULL) return ERROR_INVALID_PARAMETER;
    if (len == 0u) return 0u;
    uint32_t rc = 0u;
    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p == NULL || p->terminal) {
        rc = ERROR_NOT_FOUND;
    } else if (p->stdin_eof || p->stdin_broken || (p->started && p->stdin_write == NULL)) {
        rc = ERROR_BROKEN_PIPE;
    } else if (len > WH_PROC_STDIN_MAX_BYTES - p->stdin_len) {
        rc = ERROR_BUFFER_OVERFLOW;
    } else {
        size_t need = p->stdin_len + (size_t)len;
        if (need > p->stdin_cap) {
            size_t next = p->stdin_cap == 0u ? 4096u : p->stdin_cap;
            while (next < need) next *= 2u;
            if (next > WH_PROC_STDIN_MAX_BYTES) next = WH_PROC_STDIN_MAX_BYTES;
            uint8_t *grown = (uint8_t *)realloc(p->stdin_buf, next);
            if (grown == NULL) {
                rc = ERROR_NOT_ENOUGH_MEMORY;
            } else {
                p->stdin_buf = grown;
                p->stdin_cap = next;
            }
        }
        if (rc == 0u) {
            memcpy(p->stdin_buf + p->stdin_len, data, (size_t)len);
            p->stdin_len += (size_t)len;
            WakeAllConditionVariable(&g_proc_cv);
        }
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
    return rc;
}

void wh_proc_close_stdin(uint64_t id) {
    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p != NULL) {
        p->stdin_eof = true;
        WakeAllConditionVariable(&g_proc_cv);
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
}

void wh_proc_stop(uint64_t id) {
    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p != NULL) {
        p->stop_requested = true;
        if (p->stop_deadline == 0u) p->stop_deadline = GetTickCount64() + WH_PROC_STOP_GRACE_MS;
        if (p->wake != NULL) (void)SetEvent(p->wake);
        WakeAllConditionVariable(&g_proc_cv);
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
}

void wh_proc_kill(uint64_t id) {
    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p != NULL) {
        p->kill_requested = true;
        if (p->wake != NULL) (void)SetEvent(p->wake);
        WakeAllConditionVariable(&g_proc_cv);
    }
    ReleaseSRWLockExclusive(&g_proc_lock);
}

/// Frees the record and all its handles. Called by the worker thread after the terminal event.
void wh_proc_release(uint64_t id) {
    HANDLE writer_thread = NULL, stdin_write = NULL, stdout_read = NULL, stderr_read = NULL;
    HANDLE process = NULL, job = NULL, thread = NULL, wake = NULL;
    uint8_t *stdin_buf = NULL;
    size_t stdin_cap = 0u;

    AcquireSRWLockExclusive(&g_proc_lock);
    WhProc *p = proc_find_locked(id);
    if (p == NULL) {
        ReleaseSRWLockExclusive(&g_proc_lock);
        return;
    }
    // Mark the record unreachable and take ownership of its handles before releasing the lock.
    p->used = false;
    p->id = 0u;
    p->release_requested = true;
    p->stdin_eof = true;
    p->stdin_broken = true;
    p->stdin_len = 0u;
    writer_thread = p->writer_thread;
    stdin_write = p->stdin_write;
    stdout_read = p->stdout_read;
    stderr_read = p->stderr_read;
    process = p->process;
    job = p->job;
    thread = p->thread;
    wake = p->wake;
    stdin_buf = p->stdin_buf;
    stdin_cap = p->stdin_cap;
    p->writer_thread = NULL;
    p->stdin_write = NULL;
    p->stdout_read = NULL;
    p->stderr_read = NULL;
    p->process = NULL;
    p->job = NULL;
    p->thread = NULL;
    p->wake = NULL;
    p->stdin_buf = NULL;
    p->stdin_cap = 0u;
    WakeAllConditionVariable(&g_proc_cv);
    ReleaseSRWLockExclusive(&g_proc_lock);

    // Wake the writer and let it leave before closing the stdin pipe it may be writing to.
    if (writer_thread != NULL) {
        (void)WaitForSingleObject(writer_thread, 2000u);
        (void)CloseHandle(writer_thread);
    }
    if (stdin_write != NULL) (void)CloseHandle(stdin_write);
    if (stdout_read != NULL) (void)CloseHandle(stdout_read);
    if (stderr_read != NULL) (void)CloseHandle(stderr_read);
    if (process != NULL) (void)CloseHandle(process);
    if (job != NULL) (void)CloseHandle(job);
    if (thread != NULL) (void)CloseHandle(thread);
    if (wake != NULL) (void)CloseHandle(wake);

    proc_free_events(p);
    if (stdin_buf != NULL) {
        if (stdin_cap > 0u) SecureZeroMemory(stdin_buf, stdin_cap);
        free(stdin_buf);
    }
}
