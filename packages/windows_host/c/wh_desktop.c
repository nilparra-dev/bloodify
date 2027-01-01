/// Windows desktop integration: https-only URL launch, Unicode clipboard, per-user startup entry,
/// system theme, single-instance mutex and named event, Authenticode verification, the hidden
/// message window, tray icon with menu, and the bounded user-event queue.
#include "wh_desktop_internal.h"

#include <shellapi.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#define WH_EVENT_QUEUE_CAP 256u
#define WH_TRAY_MAX_ITEMS 24u
#define WH_TRAY_ID_MAX 128u
#define WH_TRAY_LABEL_MAX 127u
#define WH_TRAY_TOOLTIP_MAX 127u
#define WH_CLIPBOARD_MAX_UTF8 (1024u * 1024u)

#define WH_WM_TRAY_REFRESH (WM_APP + 11u)
#define WH_WM_TRAY_CALLBACK (WM_APP + 12u)
#define WH_WM_SHOW_REQUESTED (WM_APP + 13u)
#define WH_TRAY_UID 1u

typedef struct WhUiEvent {
    uint32_t kind;
    char id[WH_TRAY_ID_MAX + 1u];
} WhUiEvent;

typedef struct WhTrayItem {
    char id[WH_TRAY_ID_MAX + 1u];
    wchar_t label[WH_TRAY_LABEL_MAX + 1u];
    wchar_t menu[WH_TRAY_LABEL_MAX + 1u]; // name of the submenu that holds the item, or empty
    bool enabled;
    bool checked;
    bool separator;
} WhTrayItem;

typedef struct WhTrayState {
    bool visible;
    wchar_t tooltip[WH_TRAY_TOOLTIP_MAX + 1u];
    WhTrayItem items[WH_TRAY_MAX_ITEMS];
    size_t count;
} WhTrayState;

static SRWLOCK g_event_lock = SRWLOCK_INIT;
static WhUiEvent g_events[WH_EVENT_QUEUE_CAP];
static size_t g_event_head = 0u;
static size_t g_event_count = 0u;

static SRWLOCK g_tray_lock = SRWLOCK_INIT;
static WhTrayState g_tray;

static SRWLOCK g_host_lock = SRWLOCK_INIT;
static HWND g_host_hwnd = NULL;
static INIT_ONCE g_host_once = INIT_ONCE_STATIC_INIT;
static bool g_tray_added = false; // message thread only
static bool g_tray_v4 = false; // message thread only
static UINT g_taskbar_msg = 0u; // message thread only
static HICON g_tray_icon = NULL; // message thread only, kept until the process ends

// Single-instance objects.
static SRWLOCK g_instance_lock = SRWLOCK_INIT;
static HANDLE g_instance_mutex = NULL;
static HANDLE g_show_event = NULL;

// Waking the interface thread

static HWND volatile g_wake_hwnd = NULL; // set and cleared by the thread that owns the window
static LONG volatile g_wake_pending = 0;

/// Ends the wait of the interface thread, from any thread. Calls made before the interface takes
/// the wake post one message.
void wh_desktop_wake(void) {
    if (InterlockedExchange(&g_wake_pending, 1) != 0) return;
    HWND hwnd = g_wake_hwnd;
    if (hwnd != NULL) (void)PostMessageW(hwnd, WM_NULL, 0u, 0u);
}

/// 1 when something asked for a wake since the last call.
uint32_t wh_desktop_take_wake(void) {
    return InterlockedExchange(&g_wake_pending, 0) != 0 ? 1u : 0u;
}

void wh_desktop_push_event(uint32_t kind, const char *id, size_t id_len) {
    WhUiEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = kind;
    if (id != NULL && id_len > 0u) {
        if (id_len > WH_TRAY_ID_MAX) id_len = WH_TRAY_ID_MAX;
        memcpy(ev.id, id, id_len);
        ev.id[id_len] = '\0';
    }
    AcquireSRWLockExclusive(&g_event_lock);
    if (g_event_count < WH_EVENT_QUEUE_CAP) {
        size_t tail = (g_event_head + g_event_count) % WH_EVENT_QUEUE_CAP;
        g_events[tail] = ev;
        g_event_count++;
    } else {
        // Drop the oldest event to make room for the newest.
        g_events[g_event_head] = ev;
        g_event_head = (g_event_head + 1u) % WH_EVENT_QUEUE_CAP;
    }
    ReleaseSRWLockExclusive(&g_event_lock);
    wh_desktop_wake();
}

// Hidden message window and tray

static void tray_remove_icon(HWND hwnd) {
    if (!g_tray_added || hwnd == NULL) return;
    NOTIFYICONDATAW del;
    memset(&del, 0, sizeof(del));
    del.cbSize = (DWORD)sizeof(del);
    del.hWnd = hwnd;
    del.uID = WH_TRAY_UID;
    (void)Shell_NotifyIconW(NIM_DELETE, &del);
    g_tray_added = false;
    g_tray_v4 = false;
}

static BOOL CALLBACK first_icon_cb(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR out) {
    (void)type;
    *(HICON *)out = (HICON)LoadImageW(module, name, IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    return FALSE;
}

// The program's own icon at the taskbar's size, or the Windows default when it carries none.
static HICON tray_icon(void) {
    HICON icon = NULL;
    (void)EnumResourceNamesW(GetModuleHandleW(NULL), (LPCWSTR)RT_GROUP_ICON, first_icon_cb, (LONG_PTR)&icon);
    return icon != NULL ? icon : LoadIconW(NULL, IDI_APPLICATION);
}

static void tray_apply(HWND hwnd) {
    if (hwnd == NULL) return;
    WhTrayState snapshot;
    AcquireSRWLockShared(&g_tray_lock);
    snapshot = g_tray;
    ReleaseSRWLockShared(&g_tray_lock);

    if (g_tray_icon == NULL) {
        g_tray_icon = tray_icon();
    }
    if (!snapshot.visible) {
        tray_remove_icon(hwnd);
        return;
    }

    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = (DWORD)sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = WH_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP | NIF_ICON;
    if (g_tray_icon != NULL) nid.hIcon = g_tray_icon;
    nid.uCallbackMessage = WH_WM_TRAY_CALLBACK;
    nid.szTip[WH_TRAY_TOOLTIP_MAX] = L'\0';
    memcpy(nid.szTip, snapshot.tooltip, sizeof(nid.szTip));
    nid.szTip[WH_TRAY_TOOLTIP_MAX] = L'\0';

    if (!g_tray_added) {
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            g_tray_added = true;
            NOTIFYICONDATAW ver;
            memset(&ver, 0, sizeof(ver));
            ver.cbSize = (DWORD)sizeof(ver);
            ver.hWnd = hwnd;
            ver.uID = WH_TRAY_UID;
            ver.uVersion = NOTIFYICON_VERSION_4;
            g_tray_v4 = Shell_NotifyIconW(NIM_SETVERSION, &ver) != FALSE;
        }
    } else {
        (void)Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

static void tray_show_menu(HWND hwnd) {
    WhTrayState snapshot;
    AcquireSRWLockShared(&g_tray_lock);
    snapshot = g_tray;
    ReleaseSRWLockShared(&g_tray_lock);
    if (snapshot.count == 0u) return;
    HMENU menu = CreatePopupMenu();
    if (menu == NULL) return;
    HMENU sub = NULL; // destroyed with `menu`, which owns it
    const wchar_t *sub_name = L"";
    for (size_t i = 0u; i < snapshot.count; i++) {
        const WhTrayItem *item = &snapshot.items[i];
        if (wcscmp(item->menu, sub_name) != 0) {
            sub_name = item->menu;
            sub = sub_name[0] != L'\0' ? CreatePopupMenu() : NULL;
            if (sub != NULL) (void)AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, sub_name);
        }
        UINT flags = item->separator ? (UINT)MF_SEPARATOR : (UINT)MF_STRING;
        if (!item->enabled) flags |= MF_GRAYED;
        if (item->checked) flags |= MF_CHECKED;
        (void)AppendMenuW(sub != NULL ? sub : menu, flags, (UINT_PTR)(i + 1u), item->label);
    }
    POINT pt;
    if (!GetCursorPos(&pt)) { pt.x = 0; pt.y = 0; }
    (void)SetForegroundWindow(hwnd);
    int chosen = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    (void)DestroyMenu(menu);
    (void)PostMessageW(hwnd, WM_NULL, 0u, 0u);
    if (chosen >= 1 && (size_t)chosen <= snapshot.count) {
        const char *id = snapshot.items[(size_t)chosen - 1u].id;
        wh_desktop_push_event(WH_EVENT_TRAY_COMMAND, id, strlen(id));
    }
}

static void tray_emit_default(void) {
    WhTrayState snapshot;
    AcquireSRWLockShared(&g_tray_lock);
    snapshot = g_tray;
    ReleaseSRWLockShared(&g_tray_lock);
    if (snapshot.count > 0u) {
        // Left click or double click on the icon selects the first menu item.
        const char *id = snapshot.items[0].id;
        wh_desktop_push_event(WH_EVENT_TRAY_COMMAND, id, strlen(id));
    }
}

static LRESULT CALLBACK host_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WH_WM_TRAY_REFRESH:
        tray_apply(hwnd);
        return 0;
    case WH_WM_TRAY_CALLBACK: {
        UINT ev = g_tray_v4 ? LOWORD(lp) : (UINT)lp;
        if (g_tray_v4) {
            if (ev == WM_MBUTTONUP) {
                (void)wh_taskbar_take_command("play_pause", 10u);
            } else if (ev == NIN_SELECT || ev == NIN_KEYSELECT) {
                tray_emit_default();
            } else if (ev == WM_CONTEXTMENU) {
                tray_show_menu(hwnd);
            }
        } else if (ev == WM_LBUTTONUP) {
            tray_emit_default();
        } else if (ev == WM_RBUTTONUP) {
            tray_show_menu(hwnd);
        }
        return 0;
    }
    case WM_COPYDATA: {
        const COPYDATASTRUCT *data = (const COPYDATASTRUCT *)lp;
        if (data == NULL || data->dwData != WH_COPY_COMMAND || data->lpData == NULL) return 0;
        return wh_taskbar_take_command((const char *)data->lpData, (size_t)data->cbData) ? 1 : 0;
    }
    case WH_WM_SHOW_REQUESTED:
        wh_desktop_wake();
        return 0;
    case WM_HOTKEY:
        (void)wh_media_handle_hotkey(wp);
        return 0;
    case WM_DESTROY:
        tray_remove_icon(hwnd);
        (void)PostQuitMessage(0);
        return 0;
    default:
        if (g_taskbar_msg != 0u && msg == g_taskbar_msg) {
            // Explorer restarted: re-add the tray icon if it should be visible.
            g_tray_added = false;
            g_tray_v4 = false;
            tray_apply(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static DWORD WINAPI host_thread_proc(LPVOID param) {
    HANDLE ready = (HANDLE)param;
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = (DWORD)sizeof(wc);
    wc.lpfnWndProc = host_wndproc;
    wc.hInstance = inst;
    wc.lpszClassName = WH_HOST_WINDOW_CLASS;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        if (ready != NULL) (void)SetEvent(ready);
        return 0u;
    }
    HWND hwnd = CreateWindowExW(0u, WH_HOST_WINDOW_CLASS, L"Bloodify", WS_POPUP, 0, 0, 0, 0, NULL, NULL,
                                inst, NULL);
    if (hwnd == NULL) {
        if (ready != NULL) (void)SetEvent(ready);
        return 0u;
    }
    g_taskbar_msg = RegisterWindowMessageW(L"TaskbarCreated");
    AcquireSRWLockExclusive(&g_host_lock);
    g_host_hwnd = hwnd;
    ReleaseSRWLockExclusive(&g_host_lock);
    wh_media_thread_init(hwnd);
    if (ready != NULL) (void)SetEvent(ready);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0u, 0u) > 0) {
        (void)TranslateMessage(&msg);
        (void)DispatchMessageW(&msg);
    }
    AcquireSRWLockExclusive(&g_host_lock);
    g_host_hwnd = NULL;
    ReleaseSRWLockExclusive(&g_host_lock);
    return 0u;
}

static BOOL CALLBACK host_init_once(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once;
    (void)param;
    (void)ctx;
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (ready == NULL) return FALSE;
    HANDLE thread = CreateThread(NULL, 0u, host_thread_proc, ready, 0u, NULL);
    if (thread == NULL) {
        (void)CloseHandle(ready);
        return FALSE;
    }
    (void)WaitForSingleObject(ready, 5000u);
    (void)CloseHandle(ready);
    (void)CloseHandle(thread);
    AcquireSRWLockShared(&g_host_lock);
    bool ok = g_host_hwnd != NULL;
    ReleaseSRWLockShared(&g_host_lock);
    return ok ? TRUE : FALSE;
}

static HWND ensure_host(void) {
    if (!InitOnceExecuteOnce(&g_host_once, host_init_once, NULL, NULL)) return NULL;
    AcquireSRWLockShared(&g_host_lock);
    HWND h = g_host_hwnd;
    ReleaseSRWLockShared(&g_host_lock);
    return h;
}

// Monitors and window geometry

typedef struct WhMonitorEnumCtx {
    int64_t *out;
    uint64_t cap;
    uint64_t count;
} WhMonitorEnumCtx;

typedef HRESULT (WINAPI *WhGetDpiForMonitorFn)(HMONITOR monitor, int dpi_type, UINT *dpi_x, UINT *dpi_y);

static float monitor_dpi_scale(HMONITOR monitor) {
    HMODULE shcore = GetModuleHandleW(L"shcore.dll");
    if (shcore == NULL) shcore = LoadLibraryW(L"shcore.dll");
    if (shcore != NULL) {
        WhGetDpiForMonitorFn get_dpi = (WhGetDpiForMonitorFn)(void *)GetProcAddress(shcore, "GetDpiForMonitor");
        if (get_dpi != NULL) {
            UINT dx = 96u;
            UINT dy = 96u;
            if (SUCCEEDED(get_dpi(monitor, 0u, &dx, &dy)) && dx >= 48u) {
                return (float)dx / 96.0f;
            }
        }
    }
    return 1.0f;
}

static BOOL CALLBACK monitor_enum_cb(HMONITOR monitor, HDC hdc, LPRECT rc, LPARAM lp) {
    (void)hdc;
    (void)rc;
    WhMonitorEnumCtx *ctx = (WhMonitorEnumCtx *)lp;
    if (ctx == NULL || ctx->out == NULL || ctx->count >= ctx->cap) return FALSE;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = (DWORD)sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) return TRUE;
    float scale = monitor_dpi_scale(monitor);
    if (!(scale > 0.0f)) scale = 1.0f;
    int64_t *slot = ctx->out + ctx->count * 10u;
    slot[0] = (int64_t)mi.rcMonitor.left;
    slot[1] = (int64_t)mi.rcMonitor.top;
    slot[2] = (int64_t)mi.rcMonitor.right;
    slot[3] = (int64_t)mi.rcMonitor.bottom;
    slot[4] = (int64_t)mi.rcWork.left;
    slot[5] = (int64_t)mi.rcWork.top;
    slot[6] = (int64_t)mi.rcWork.right;
    slot[7] = (int64_t)mi.rcWork.bottom;
    slot[8] = (int64_t)(scale * 1000.0f + 0.5f);
    slot[9] = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0u ? 1 : 0;
    ctx->count++;
    return TRUE;
}

/// Writes 10 int64 fields per monitor (frame left/top/right/bottom, work left/top/right/bottom,
/// DPI scale in thousandths, primary flag) and returns how many monitors were written.
uint64_t wh_desktop_monitor_work_areas(int64_t *out, uint64_t max_monitors) {
    if (out == NULL || max_monitors == 0u) return 0u;
    WhMonitorEnumCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.out = out;
    ctx.cap = max_monitors;
    (void)EnumDisplayMonitors(NULL, NULL, monitor_enum_cb, (LPARAM)&ctx);
    return ctx.count;
}

/// Writes the outer window rectangle (left, top, width, height) in physical pixels. Returns 1
/// for a live window, 0 for an invalid handle or a minimized window, which Windows parks at -32000.
uint64_t wh_desktop_window_geometry(uint64_t window, int64_t *out) {
    if (out == NULL || window == 0u) return 0u;
    HWND hwnd = (HWND)(uintptr_t)window;
    if (!IsWindow(hwnd) || IsIconic(hwnd)) return 0u;
    RECT rc;
    if (!GetWindowRect(hwnd, &rc)) return 0u;
    out[0] = (int64_t)rc.left;
    out[1] = (int64_t)rc.top;
    out[2] = (int64_t)(rc.right - rc.left);
    out[3] = (int64_t)(rc.bottom - rc.top);
    return 1u;
}

/// Moves the window and gives its content `width` x `height` physical pixels. Returns 0 for an
/// invalid handle, an empty size or a maximized or minimized window, which keeps its place.
///
/// The toolkit's own resize ignores the WM_SIZE it causes, so the interface keeps drawing at the
/// old size. This one arrives like a resize by hand.
uint64_t wh_desktop_place_window(uint64_t window, int64_t x, int64_t y, int64_t width, int64_t height) {
    if (window == 0u || width <= 0 || height <= 0) return 0u;
    HWND hwnd = (HWND)(uintptr_t)window;
    if (!IsWindow(hwnd) || IsZoomed(hwnd) || IsIconic(hwnd)) return 0u;
    // Move first: another monitor can change the scale and, with it, the frame around the content.
    const UINT keep = SWP_NOZORDER | SWP_NOACTIVATE;
    if (!SetWindowPos(hwnd, NULL, (int)x, (int)y, 0, 0, keep | SWP_NOSIZE)) return 0u;
    RECT outer, client;
    if (!GetWindowRect(hwnd, &outer) || !GetClientRect(hwnd, &client)) return 0u;
    int frame_w = (outer.right - outer.left) - client.right;
    int frame_h = (outer.bottom - outer.top) - client.bottom;
    return SetWindowPos(hwnd, NULL, (int)x, (int)y, (int)width + frame_w, (int)height + frame_h, keep) ? 1u : 0u;
}

// The rectangle waiting for the window to open. Used only on the thread that opens it.
static HHOOK g_open_hook = NULL;
static int64_t g_open_rect[4];

static LRESULT CALLBACK open_hook_proc(int code, WPARAM wp, LPARAM lp) {
    const CWPSTRUCT *m = (const CWPSTRUCT *)lp;
    if (code == HC_ACTION && m->message == WM_SHOWWINDOW && m->wParam != 0u && g_open_hook != NULL &&
        GetWindow(m->hwnd, GW_OWNER) == NULL && (GetWindowLongPtrW(m->hwnd, GWL_STYLE) & WS_THICKFRAME) != 0) {
        (void)UnhookWindowsHookEx(g_open_hook);
        g_open_hook = NULL;
        (void)wh_desktop_place_window((uint64_t)(uintptr_t)m->hwnd, g_open_rect[0], g_open_rect[1], g_open_rect[2], g_open_rect[3]);
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

/// Places the next resizable window this thread opens, just before it is seen. The toolkit always
/// opens it in the middle of the screen, so moving it afterwards shows a jump.
void wh_desktop_place_on_open(int64_t x, int64_t y, int64_t width, int64_t height) {
    g_open_rect[0] = x;
    g_open_rect[1] = y;
    g_open_rect[2] = width;
    g_open_rect[3] = height;
    if (g_open_hook == NULL) g_open_hook = SetWindowsHookExW(WH_CALLWNDPROC, open_hook_proc, NULL, GetCurrentThreadId());
}

static BOOL CALLBACK app_window_cb(HWND hwnd, LPARAM lp) {
    if (GetWindow(hwnd, GW_OWNER) != NULL) return TRUE;
    if ((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME) == 0) return TRUE;
    *(HWND *)lp = hwnd;
    return FALSE;
}

/// The resizable top-level window of the calling thread, or 0 when there is none.
uint64_t wh_desktop_app_window(void) {
    HWND found = NULL;
    EnumThreadWindows(GetCurrentThreadId(), app_window_cb, (LPARAM)&found);
    return (uint64_t)(uintptr_t)found;
}

// Title bar controls

// Written and read only on the thread that owns the window.
static HWND g_titlebar_hwnd = NULL;
static WNDPROC g_titlebar_next = NULL;
static float g_titlebar_rect[4];
static bool g_pointer_down = false;
static bool g_keyboard_nav = false;
static uint32_t g_pointer_presses = 0u;

static LRESULT CALLBACK titlebar_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC next = g_titlebar_next;
    if (wh_taskbar_message(hwnd, msg, wp)) return 0;
    if (msg == WM_NCHITTEST) {
        POINT pt = { (LONG)(short)LOWORD(lp), (LONG)(short)HIWORD(lp) };
        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi != 0u && ScreenToClient(hwnd, &pt)) {
            float x = (float)pt.x * 96.0f / (float)dpi;
            float y = (float)pt.y * 96.0f / (float)dpi;
            const float *r = g_titlebar_rect;
            if (x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]) return HTCLIENT;
        }
    } else if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        g_pointer_down = true;
        g_pointer_presses++;
        g_keyboard_nav = false;
    } else if (msg == WM_LBUTTONUP || msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        g_pointer_down = false;
    } else if (msg == WM_RBUTTONDOWN) {
        g_keyboard_nav = false;
    } else if (msg == WM_KEYDOWN && wp == VK_TAB) {
        g_keyboard_nav = true;
    } else if (msg == WM_NCDESTROY) {
        g_pointer_down = false;
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)next);
        g_titlebar_hwnd = NULL;
        g_titlebar_next = NULL;
        g_wake_hwnd = NULL;
    }
    return CallWindowProcW(next, hwnd, msg, wp, lp);
}

/// Makes one rectangle, in logical points from the client's top-left corner, answer as client
/// area so controls drawn in the title bar get their clicks. Returns 1 on success, 0 for a window
/// of another thread or when a different window already uses it.
uint32_t wh_desktop_set_titlebar_controls(uint64_t window, float x, float y, float w, float h) {
    HWND hwnd = (HWND)(uintptr_t)window;
    if (hwnd == NULL || !IsWindow(hwnd)) return 0u;
    if (GetWindowThreadProcessId(hwnd, NULL) != GetCurrentThreadId()) return 0u;
    if (g_titlebar_hwnd != NULL && g_titlebar_hwnd != hwnd) return 0u;
    g_titlebar_rect[0] = x;
    g_titlebar_rect[1] = y;
    g_titlebar_rect[2] = w;
    g_titlebar_rect[3] = h;
    if (g_titlebar_hwnd == hwnd) return 1u;
    g_titlebar_next = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (g_titlebar_next == NULL) return 0u;
    if (SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)titlebar_wndproc) == 0) {
        g_titlebar_next = NULL;
        return 0u;
    }
    g_titlebar_hwnd = hwnd;
    g_wake_hwnd = hwnd;
    return 1u;
}

/// Bit 0: the primary button is down. Bit 1: Tab was used after the last mouse press. `presses`
/// counts primary presses. Call it from the thread that owns the window.
uint32_t wh_desktop_input_state(uint32_t *presses) {
    if (presses != NULL) *presses = g_pointer_presses;
    return (g_pointer_down ? 1u : 0u) | (g_keyboard_nav ? 2u : 0u);
}

// Simple desktop actions

/// 1 while the window is minimized, hidden or gone, so nobody can see it.
uint32_t wh_desktop_window_out_of_sight(uint64_t window) {
    HWND hwnd = (HWND)(uintptr_t)window;
    return hwnd == NULL || !IsWindowVisible(hwnd) || IsIconic(hwnd) ? 1u : 0u;
}

/// Hands every page of the process back to Windows. Pages still in use return at the next touch
/// without a disk read while memory is free; the rest stay out.
void wh_desktop_release_memory(void) {
    (void)SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

/// Turns off ClearType in the ui toolkit, which reads this variable when it opens a window and
/// when Windows' settings change. A value set by the user stays, so BLOOD_UI_CLEARTYPE=1 brings it
/// back for a comparison.
void wh_desktop_use_plain_text(void) {
    if (GetEnvironmentVariableW(L"BLOOD_UI_CLEARTYPE", NULL, 0u) != 0u) return;
    (void)SetEnvironmentVariableW(L"BLOOD_UI_CLEARTYPE", L"0");
}

/// 1 when Windows apps use the dark theme, 0 for light or when the value is absent.
uint32_t wh_desktop_system_prefers_dark(void) {
    DWORD value = 1u;
    DWORD size = (DWORD)sizeof(value);
    LSTATUS st = RegGetValueW(HKEY_CURRENT_USER,
                              L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                              L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &value, &size);
    if (st != ERROR_SUCCESS) return 0u;
    return value == 0u ? 1u : 0u;
}

/// 1 when Windows shows its own interface in Spanish, from any country.
uint32_t wh_desktop_system_is_spanish(void) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH ? 1u : 0u;
}

/// Opens an https URL in the default browser. Returns 0 on success, 2 for a refused URL, 1 when
/// ShellExecute failed.
uint32_t wh_desktop_open_url(const uint8_t *url, uint64_t len) {
    if (url == NULL || len <= 8u || len > 4096u) return 2u;
    if (!wh_ascii_prefix_ci((const char *)url, (size_t)len, "https://")) return 2u;
    for (uint64_t i = 0u; i < len; i++) {
        unsigned char c = url[i];
        if (c <= 0x20u || c == 0x7Fu) return 2u;
    }
    wchar_t *wurl = NULL;
    if (!wh_utf8_to_wide(url, (size_t)len, &wurl, NULL)) return 2u;
    HINSTANCE rc = ShellExecuteW(NULL, L"open", wurl, NULL, NULL, SW_SHOWNORMAL);
    free(wurl);
    return ((INT_PTR)rc > 32) ? 0u : 1u;
}

/// 1 when an app on this PC registered the `spotify:` link type, 0 otherwise.
uint32_t wh_desktop_spotify_installed(void) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, L"spotify", 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return 0u;
    LSTATUS found = RegQueryValueExW(key, L"URL Protocol", NULL, NULL, NULL, NULL);
    (void)RegCloseKey(key);
    return found == ERROR_SUCCESS ? 1u : 0u;
}

/// Opens the installed Spotify app through its `spotify:` link type. Returns 0 on success, 1 when
/// no app registered it and 2 when it could not start. The registry is read first because Windows
/// offers to search its store for an unknown link type instead of failing.
uint32_t wh_desktop_open_spotify(void) {
    if (wh_desktop_spotify_installed() == 0u) return 1u;
    HINSTANCE rc = ShellExecuteW(NULL, L"open", L"spotify:", NULL, NULL, SW_SHOWNORMAL);
    return ((INT_PTR)rc > 32) ? 0u : 2u;
}

/// Copies plain Unicode text to the clipboard. Returns 0 on success, 1 for invalid input, 2 when
/// the clipboard could not be opened or filled.
uint32_t wh_desktop_set_clipboard(const uint8_t *text, uint64_t len) {
    if (len > WH_CLIPBOARD_MAX_UTF8) return 1u;
    if (len > 0u && text == NULL) return 1u;
    wchar_t *wtext = NULL;
    size_t wlen = 0u;
    if (!wh_utf8_to_wide(text, (size_t)len, &wtext, &wlen)) return 1u;
    size_t bytes = (wlen + 1u) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem == NULL) {
        free(wtext);
        return 2u;
    }
    void *dst = GlobalLock(mem);
    if (dst == NULL) {
        GlobalFree(mem);
        free(wtext);
        return 2u;
    }
    memcpy(dst, wtext, bytes);
    GlobalUnlock(mem);
    free(wtext);
    if (!OpenClipboard(NULL)) {
        GlobalFree(mem);
        return 2u;
    }
    (void)EmptyClipboard();
    if (SetClipboardData(CF_UNICODETEXT, mem) == NULL) {
        (void)CloseClipboard();
        GlobalFree(mem);
        return 2u;
    }
    (void)CloseClipboard();
    return 0u;
}

/// Adds or removes the current executable from HKCU Run under `name`. Returns 0 on success or a
/// Win32 error code.
uint32_t wh_desktop_set_startup(const uint8_t *name, uint64_t name_len, uint32_t enabled) {
    if (name == NULL || name_len == 0u || name_len > 256u) return ERROR_INVALID_PARAMETER;
    wchar_t *wname = NULL;
    if (!wh_utf8_to_wide(name, (size_t)name_len, &wname, NULL)) return ERROR_NO_UNICODE_TRANSLATION;

    HKEY key = NULL;
    LSTATUS st = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0u,
                                 NULL, 0u, KEY_SET_VALUE, NULL, &key, NULL);
    if (st != ERROR_SUCCESS) {
        free(wname);
        return (uint32_t)st;
    }
    uint32_t rc = 0u;
    if (enabled == 0u) {
        st = RegDeleteValueW(key, wname);
        if (st != ERROR_SUCCESS && st != ERROR_FILE_NOT_FOUND) rc = (uint32_t)st;
    } else {
        wchar_t exe[32768];
        DWORD got = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0])));
        if (got == 0u || got >= (DWORD)(sizeof(exe) / sizeof(exe[0]))) {
            rc = GetLastError() != 0u ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
        } else {
            // Store the executable path quoted so paths with spaces stay one argument.
            wchar_t command[32772];
            int n = swprintf(command, sizeof(command) / sizeof(command[0]), L"\"%ls\"", exe);
            if (n <= 0 || (size_t)n >= sizeof(command) / sizeof(command[0])) {
                rc = ERROR_BUFFER_OVERFLOW;
            } else {
                DWORD bytes = (DWORD)(((size_t)n + 1u) * sizeof(wchar_t));
                st = RegSetValueExW(key, wname, 0u, REG_SZ, (const BYTE *)command, bytes);
                if (st != ERROR_SUCCESS) rc = (uint32_t)st;
            }
        }
    }
    (void)RegCloseKey(key);
    free(wname);
    return rc;
}

/// One of: 1 claimed, 0 another instance already holds it (asked to show), 2 error.
uint32_t wh_desktop_claim_instance(const uint8_t *app_id, uint64_t len) {
    if (app_id == NULL || len == 0u || len > 128u) return 2u;
    wchar_t *wid = NULL;
    if (!wh_utf8_to_wide(app_id, (size_t)len, &wid, NULL)) return 2u;
    wchar_t mutex_name[256];
    wchar_t event_name[256];
    int n1 = swprintf(mutex_name, sizeof(mutex_name) / sizeof(mutex_name[0]),
                      L"Local\\Bloodify.SingleInstance.%ls", wid);
    int n2 = swprintf(event_name, sizeof(event_name) / sizeof(event_name[0]),
                      L"Local\\Bloodify.ShowWindow.%ls", wid);
    free(wid);
    if (n1 <= 0 || (size_t)n1 >= sizeof(mutex_name) / sizeof(mutex_name[0]) || n2 <= 0 ||
        (size_t)n2 >= sizeof(event_name) / sizeof(event_name[0])) {
        return 2u;
    }

    AcquireSRWLockExclusive(&g_instance_lock);
    if (g_instance_mutex == NULL) {
        HANDLE mutex = CreateMutexW(NULL, TRUE, mutex_name);
        if (mutex == NULL) {
            ReleaseSRWLockExclusive(&g_instance_lock);
            return 2u;
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            (void)CloseHandle(mutex);
            HANDLE show = OpenEventW(EVENT_MODIFY_STATE, FALSE, event_name);
            if (show != NULL) {
                (void)SetEvent(show);
                (void)CloseHandle(show);
                HWND running = FindWindowW(WH_HOST_WINDOW_CLASS, NULL);
                if (running != NULL) (void)PostMessageW(running, WH_WM_SHOW_REQUESTED, 0u, 0u);
            }
            ReleaseSRWLockExclusive(&g_instance_lock);
            return 0u;
        }
        HANDLE show = CreateEventW(NULL, FALSE, FALSE, event_name);
        if (show == NULL) {
            (void)ReleaseMutex(mutex);
            (void)CloseHandle(mutex);
            ReleaseSRWLockExclusive(&g_instance_lock);
            return 2u;
        }
        g_instance_mutex = mutex;
        g_show_event = show;
        ReleaseSRWLockExclusive(&g_instance_lock);
        return 1u;
    }
    ReleaseSRWLockExclusive(&g_instance_lock);
    return 1u;
}

void wh_desktop_release_instance(void) {
    AcquireSRWLockExclusive(&g_instance_lock);
    HANDLE mutex = g_instance_mutex;
    HANDLE show = g_show_event;
    g_instance_mutex = NULL;
    g_show_event = NULL;
    ReleaseSRWLockExclusive(&g_instance_lock);
    if (mutex != NULL) {
        (void)ReleaseMutex(mutex);
        (void)CloseHandle(mutex);
    }
    if (show != NULL) (void)CloseHandle(show);
}

/// 0 Valid, 1 Unsigned, 2 Invalid, 3 NotFound. Never executes the file.
uint32_t wh_desktop_verify_authenticode(const uint8_t *path, uint64_t len) {
    if (path == NULL || len == 0u || len > 32768u) return 3u;
    wchar_t *wpath = NULL;
    if (!wh_utf8_to_wide(path, (size_t)len, &wpath, NULL)) return 3u;
    DWORD attrs = GetFileAttributesW(wpath);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        free(wpath);
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return 3u;
        return 2u;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
        free(wpath);
        return 2u;
    }

    WINTRUST_FILE_INFO file_info;
    memset(&file_info, 0, sizeof(file_info));
    file_info.cbStruct = (DWORD)sizeof(file_info);
    file_info.pcwszFilePath = wpath;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA wtd;
    memset(&wtd, 0, sizeof(wtd));
    wtd.cbStruct = (DWORD)sizeof(wtd);
    wtd.dwUIChoice = WTD_UI_NONE;
    wtd.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    wtd.dwUnionChoice = WTD_CHOICE_FILE;
    wtd.pFile = &file_info;
    wtd.dwStateAction = WTD_STATEACTION_VERIFY;
    wtd.dwProvFlags = WTD_SAFER_FLAG | WTD_DISABLE_MD2_MD4;

    LONG status = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wtd);
    if (wtd.hWVTStateData != NULL) {
        wtd.dwStateAction = WTD_STATEACTION_CLOSE;
        (void)WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wtd);
    }
    free(wpath);
    if (status == ERROR_SUCCESS) return 0u;
    if (status == (LONG)TRUST_E_NOSIGNATURE || status == (LONG)TRUST_E_SUBJECT_FORM_UNKNOWN ||
        status == (LONG)TRUST_E_PROVIDER_UNKNOWN) {
        return 1u;
    }
    return 2u;
}

// Tray API

/// Parses the encoded menu blob and shows or updates the tray icon. Returns 0 on success, 1 for
/// an invalid menu or tooltip, 2 when the tray host could not start.
uint32_t wh_desktop_show_tray(const uint8_t *tooltip, uint64_t tooltip_len,
                              const uint8_t *menu_blob, uint64_t menu_len) {
    if (tooltip_len > 4096u || menu_len > 65536u) return 1u;
    wchar_t *wtip = NULL;
    size_t wtiplen = 0u;
    if (!wh_utf8_to_wide(tooltip, (size_t)tooltip_len, &wtip, &wtiplen)) return 1u;

    WhTrayState parsed;
    memset(&parsed, 0, sizeof(parsed));
    size_t tiplen = wtiplen > WH_TRAY_TOOLTIP_MAX ? WH_TRAY_TOOLTIP_MAX : wtiplen;
    if (tiplen > 0u) memcpy(parsed.tooltip, wtip, tiplen * sizeof(wchar_t));
    parsed.tooltip[tiplen] = L'\0';
    free(wtip);

    if (menu_len > 0u) {
        if (menu_blob == NULL || menu_len < 4u) return 1u;
        uint32_t count = (uint32_t)menu_blob[0] | ((uint32_t)menu_blob[1] << 8u) |
                         ((uint32_t)menu_blob[2] << 16u) | ((uint32_t)menu_blob[3] << 24u);
        if (count > WH_TRAY_MAX_ITEMS) return 1u;
        size_t pos = 4u;
        for (uint32_t i = 0u; i < count; i++) {
            if (pos + 4u > menu_len) return 1u;
            uint32_t id_len = (uint32_t)menu_blob[pos] | ((uint32_t)menu_blob[pos + 1u] << 8u) |
                              ((uint32_t)menu_blob[pos + 2u] << 16u) | ((uint32_t)menu_blob[pos + 3u] << 24u);
            pos += 4u;
            if (id_len == 0u || id_len > WH_TRAY_ID_MAX || (size_t)id_len > menu_len - pos) return 1u;
            for (uint32_t j = 0u; j < id_len; j++) {
                if (menu_blob[pos + j] == 0u) return 1u;
            }
            memcpy(parsed.items[i].id, menu_blob + pos, id_len);
            parsed.items[i].id[id_len] = '\0';
            pos += (size_t)id_len;
            if (pos + 4u > menu_len) return 1u;
            uint32_t label_len = (uint32_t)menu_blob[pos] | ((uint32_t)menu_blob[pos + 1u] << 8u) |
                                 ((uint32_t)menu_blob[pos + 2u] << 16u) | ((uint32_t)menu_blob[pos + 3u] << 24u);
            pos += 4u;
            if ((size_t)label_len > menu_len - pos) return 1u;
            wchar_t *wlabel = NULL;
            size_t wlabellen = 0u;
            if (!wh_utf8_to_wide(menu_blob + pos, (size_t)label_len, &wlabel, &wlabellen)) return 1u;
            size_t n = wlabellen > WH_TRAY_LABEL_MAX ? WH_TRAY_LABEL_MAX : wlabellen;
            if (n > 0u) memcpy(parsed.items[i].label, wlabel, n * sizeof(wchar_t));
            parsed.items[i].label[n] = L'\0';
            free(wlabel);
            pos += (size_t)label_len;
            if (pos >= menu_len) return 1u;
            uint8_t bits = menu_blob[pos++];
            parsed.items[i].enabled = (bits & 1u) != 0u;
            parsed.items[i].checked = (bits & 2u) != 0u;
            parsed.items[i].separator = (bits & 4u) != 0u;
            if (pos >= menu_len) return 1u;
            size_t name_len = menu_blob[pos++];
            if (name_len > menu_len - pos) return 1u;
            wchar_t *wname = NULL;
            size_t wname_len = 0u;
            if (!wh_utf8_to_wide(menu_blob + pos, name_len, &wname, &wname_len)) return 1u;
            size_t m = wname_len > WH_TRAY_LABEL_MAX ? WH_TRAY_LABEL_MAX : wname_len;
            if (m > 0u) memcpy(parsed.items[i].menu, wname, m * sizeof(wchar_t));
            free(wname);
            pos += name_len;
        }
        if (pos != menu_len) return 1u;
        parsed.count = (size_t)count;
    }

    parsed.visible = true;
    AcquireSRWLockExclusive(&g_tray_lock);
    g_tray = parsed;
    ReleaseSRWLockExclusive(&g_tray_lock);

    HWND hwnd = ensure_host();
    if (hwnd == NULL) return 2u;
    (void)PostMessageW(hwnd, WH_WM_TRAY_REFRESH, 0u, 0u);
    return 0u;
}

void wh_desktop_hide_tray(void) {
    AcquireSRWLockExclusive(&g_tray_lock);
    g_tray.visible = false;
    ReleaseSRWLockExclusive(&g_tray_lock);
    AcquireSRWLockShared(&g_host_lock);
    HWND hwnd = g_host_hwnd;
    ReleaseSRWLockShared(&g_host_lock);
    if (hwnd != NULL) (void)PostMessageW(hwnd, WH_WM_TRAY_REFRESH, 0u, 0u);
}

/// Pops the next queued user event. Returns 1 with kind/id, or 0 when the queue is empty.
uint32_t wh_desktop_next_event(uint32_t *kind_out, uint8_t *id_out, uint64_t id_cap, uint64_t *id_len_out) {
    if (kind_out != NULL) *kind_out = 0u;
    if (id_len_out != NULL) *id_len_out = 0u;

    if (id_out != NULL && id_cap > 0u) id_out[0] = 0u;

    AcquireSRWLockShared(&g_instance_lock);
    HANDLE show = g_show_event;
    bool second = (show != NULL && WaitForSingleObject(show, 0u) == WAIT_OBJECT_0);
    ReleaseSRWLockShared(&g_instance_lock);
    if (second) {
        if (kind_out != NULL) *kind_out = WH_EVENT_SECOND_INSTANCE;
        return 1u;
    }

    WhUiEvent ev;
    bool have = false;
    AcquireSRWLockExclusive(&g_event_lock);
    if (g_event_count > 0u) {
        ev = g_events[g_event_head];
        g_event_head = (g_event_head + 1u) % WH_EVENT_QUEUE_CAP;
        g_event_count--;
        have = true;
    }
    ReleaseSRWLockExclusive(&g_event_lock);
    if (!have) return 0u;

    if (kind_out != NULL) *kind_out = ev.kind;
    if (ev.kind == WH_EVENT_TRAY_COMMAND) {
        size_t len = strlen(ev.id);
        size_t n = 0u;
        if (id_out != NULL && id_cap > 0u) {
            n = len < (size_t)id_cap ? len : (size_t)id_cap;
            memcpy(id_out, ev.id, n);
            if (n < (size_t)id_cap) id_out[n] = 0u;
        }
        if (id_len_out != NULL) *id_len_out = (uint64_t)len;
    }
    return 1u;
}

// Media API entry points forwarded to the media module after making sure a window exists.

uint32_t wh_desktop_update_media(const uint8_t *title, uint64_t title_len,
                                 const uint8_t *artist, uint64_t artist_len,
                                 const uint8_t *album, uint64_t album_len,
                                 uint32_t playing, uint32_t can_next, uint32_t can_previous,
                                 uint32_t has_art, uint32_t art_w, uint32_t art_h,
                                 const uint8_t *art, uint64_t art_len) {
    if (ensure_host() == NULL) return 4u;
    return wh_media_update(title, title_len, artist, artist_len, album, album_len, playing, can_next,
                           can_previous, has_art, art_w, art_h, art, art_len);
}

void wh_desktop_clear_media(void) {
    (void)ensure_host();
    wh_media_clear();
}
