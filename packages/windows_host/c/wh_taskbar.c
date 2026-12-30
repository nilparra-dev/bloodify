/// The app's button in the Windows taskbar: the playback buttons under its preview, the song in the
/// preview's tooltip, and the tasks of its right-click menu. Everything here runs on the thread that
/// owns the window. A failure leaves the plain taskbar button.
#define COBJMACROS
#include "wh_desktop_internal.h"

#include <objbase.h>
#include <shobjidl.h>

#define WH_THUMB_COUNT 4u
#define WH_THUMB_FIRST_ID 0x5101u
#define WH_TIP_MAX 259u
#define WH_JUMP_MAX 8u

/// Bits of `flags` in wh_taskbar_update. Matches the Blood side.
enum {
    WH_BAR_PLAYING = 1u,
    WH_BAR_CAN_TOGGLE = 2u,
    WH_BAR_CAN_PREVIOUS = 4u,
    WH_BAR_CAN_NEXT = 8u,
    WH_BAR_HAS_SONG = 16u,
    WH_BAR_SAVED = 32u,
};

enum { GLYPH_PREVIOUS, GLYPH_PLAY, GLYPH_PAUSE, GLYPH_NEXT, GLYPH_HEART, GLYPH_HEART_FILLED, GLYPH_COUNT };

static const char *const k_commands[WH_THUMB_COUNT] = { "previous", "play_pause", "next", "like" };
static const PROPERTYKEY k_key_title = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 2 };

static ITaskbarList3 *g_bar = NULL;
static bool g_bar_failed = false;
static bool g_buttons_added = false;
static UINT g_created_msg = 0u;
static HICON g_glyphs[GLYPH_COUNT];
static uint32_t g_flags = 0u;
static wchar_t g_texts[WH_THUMB_COUNT + 1u][WH_TIP_MAX + 1u];

// ---------------------------------------------------------------------------
// Button pictures, drawn on the 24-unit grid of the app's own icons
// ---------------------------------------------------------------------------

static bool in_rect(float x, float y, float l, float t, float r, float b) {
    return x >= l && x <= r && y >= t && y <= b;
}

// A triangle with a vertical side at `base` between y 5.5 and 18.5 and its tip at `tip`.
static bool in_triangle(float x, float y, float base, float tip) {
    float along = (x - base) / (tip - base);
    if (along < 0.0f || along > 1.0f) return false;
    float half = 6.5f * (1.0f - along);
    return y >= 12.0f - half && y <= 12.0f + half;
}

static bool in_heart(float x, float y, float size) {
    float u = (x - 12.0f) / size;
    float v = (11.4f - y) / size;
    float a = u * u + v * v - 1.0f;
    return a * a * a - u * u * v * v * v <= 0.0f;
}

static bool in_glyph(int glyph, float x, float y) {
    switch (glyph) {
    case GLYPH_PLAY: return in_triangle(x, y, 7.5f, 19.0f);
    case GLYPH_PAUSE: return in_rect(x, y, 7.0f, 5.5f, 10.4f, 18.5f) || in_rect(x, y, 13.6f, 5.5f, 17.0f, 18.5f);
    case GLYPH_NEXT: return in_triangle(x, y, 5.0f, 15.5f) || in_rect(x, y, 16.4f, 5.5f, 19.0f, 18.5f);
    case GLYPH_PREVIOUS: return in_triangle(x, y, 19.0f, 8.5f) || in_rect(x, y, 5.0f, 5.5f, 7.6f, 18.5f);
    case GLYPH_HEART_FILLED: return in_heart(x, y, 7.4f);
    case GLYPH_HEART: return in_heart(x, y, 7.4f) && !in_heart(x, y, 5.5f);
    default: return false;
    }
}

// Dark symbols on a light taskbar, white ones otherwise.
static uint8_t glyph_ink(void) {
    DWORD light = 0u;
    DWORD size = (DWORD)sizeof(light);
    LSTATUS rc = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                              L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    return rc == ERROR_SUCCESS && light != 0u ? 0x20u : 0xffu;
}

static HICON draw_glyph(int glyph, int side, uint8_t ink) {
    BITMAPV5HEADER head;
    memset(&head, 0, sizeof(head));
    head.bV5Size = (DWORD)sizeof(head);
    head.bV5Width = side;
    head.bV5Height = -side;
    head.bV5Planes = 1u;
    head.bV5BitCount = 32u;
    head.bV5Compression = BI_BITFIELDS;
    head.bV5RedMask = 0x00ff0000u;
    head.bV5GreenMask = 0x0000ff00u;
    head.bV5BlueMask = 0x000000ffu;
    head.bV5AlphaMask = 0xff000000u;
    uint32_t *px = NULL;
    HDC screen = GetDC(NULL);
    HBITMAP color = CreateDIBSection(screen, (const BITMAPINFO *)&head, DIB_RGB_COLORS, (void **)&px, NULL, 0u);
    (void)ReleaseDC(NULL, screen);
    HBITMAP mask = CreateBitmap(side, side, 1u, 1u, NULL);
    HICON icon = NULL;
    if (color != NULL && mask != NULL && px != NULL) {
        const int fine = 6; // samples per side of a pixel
        for (int y = 0; y < side; y++) {
            for (int x = 0; x < side; x++) {
                uint32_t hits = 0u;
                for (int s = 0; s < fine * fine; s++) {
                    float gx = ((float)x + ((float)(s % fine) + 0.5f) / (float)fine) * 24.0f / (float)side;
                    float gy = ((float)y + ((float)(s / fine) + 0.5f) / (float)fine) * 24.0f / (float)side;
                    if (in_glyph(glyph, gx, gy)) hits++;
                }
                uint32_t alpha = hits * 255u / (uint32_t)(fine * fine);
                px[y * side + x] = (alpha << 24u) | ((uint32_t)ink << 16u) | ((uint32_t)ink << 8u) | (uint32_t)ink;
            }
        }
        ICONINFO info = { .fIcon = TRUE, .hbmMask = mask, .hbmColor = color };
        icon = CreateIconIndirect(&info);
    }
    if (color != NULL) (void)DeleteObject(color);
    if (mask != NULL) (void)DeleteObject(mask);
    return icon;
}

static void ensure_glyphs(HWND hwnd) {
    if (g_glyphs[0] != NULL) return;
    UINT dpi = GetDpiForWindow(hwnd);
    int side = GetSystemMetricsForDpi(SM_CXSMICON, dpi != 0u ? dpi : 96u);
    uint8_t ink = glyph_ink();
    for (int i = 0; i < GLYPH_COUNT; i++) g_glyphs[i] = draw_glyph(i, side, ink);
}

// ---------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------

static ITaskbarList3 *taskbar(void) {
    if (g_bar != NULL || g_bar_failed) return g_bar;
    HRESULT hr = CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3, (void **)&g_bar);
    if (hr == CO_E_NOTINITIALIZED && SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        hr = CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3, (void **)&g_bar);
    }
    if (SUCCEEDED(hr) && g_bar != NULL && FAILED(ITaskbarList3_HrInit(g_bar))) {
        (void)ITaskbarList3_Release(g_bar);
        g_bar = NULL;
    }
    g_bar_failed = g_bar == NULL;
    return g_bar;
}

static bool apply_buttons(HWND hwnd) {
    ITaskbarList3 *bar = taskbar();
    if (bar == NULL) return false;
    ensure_glyphs(hwnd);
    bool playing = (g_flags & WH_BAR_PLAYING) != 0u;
    bool saved = (g_flags & WH_BAR_SAVED) != 0u;
    const int glyphs[WH_THUMB_COUNT] = { GLYPH_PREVIOUS, playing ? GLYPH_PAUSE : GLYPH_PLAY, GLYPH_NEXT, saved ? GLYPH_HEART_FILLED : GLYPH_HEART };
    const uint32_t needs[WH_THUMB_COUNT] = { WH_BAR_CAN_PREVIOUS, WH_BAR_CAN_TOGGLE, WH_BAR_CAN_NEXT, WH_BAR_HAS_SONG };
    THUMBBUTTON buttons[WH_THUMB_COUNT];
    memset(buttons, 0, sizeof(buttons));
    for (uint32_t i = 0u; i < WH_THUMB_COUNT; i++) {
        buttons[i].dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
        buttons[i].iId = WH_THUMB_FIRST_ID + i;
        buttons[i].hIcon = g_glyphs[glyphs[i]];
        buttons[i].dwFlags = (g_flags & needs[i]) != 0u ? THBF_ENABLED : THBF_DISABLED;
        memcpy(buttons[i].szTip, g_texts[i + 1u], sizeof(buttons[i].szTip));
    }
    HRESULT hr = E_FAIL;
    if (!g_buttons_added) hr = ITaskbarList3_ThumbBarAddButtons(bar, hwnd, WH_THUMB_COUNT, buttons);
    // Windows takes the buttons once for each taskbar button and only changes after that.
    if (FAILED(hr)) hr = ITaskbarList3_ThumbBarUpdateButtons(bar, hwnd, WH_THUMB_COUNT, buttons);
    if (SUCCEEDED(hr)) g_buttons_added = true;
    (void)ITaskbarList3_SetThumbnailTooltip(bar, hwnd, g_texts[0][0] != L'\0' ? g_texts[0] : NULL);
    return SUCCEEDED(hr);
}

/// Shows the state of the player on the taskbar button of `window`. `texts` holds five lines: the
/// song, then the names of the previous, play or pause, next and like buttons. Returns 1 when
/// Windows took the buttons.
uint32_t wh_taskbar_update(uint64_t window, uint32_t flags, const uint8_t *texts, uint64_t texts_len) {
    HWND hwnd = (HWND)(uintptr_t)window;
    if (hwnd == NULL || !IsWindow(hwnd) || texts_len > 8192u) return 0u;
    if (GetWindowThreadProcessId(hwnd, NULL) != GetCurrentThreadId()) return 0u;
    wchar_t *wide = NULL;
    size_t len = 0u;
    if (!wh_utf8_to_wide(texts, (size_t)texts_len, &wide, &len)) return 0u;
    memset(g_texts, 0, sizeof(g_texts));
    size_t line = 0u, at = 0u;
    for (size_t i = 0u; i < len && line <= WH_THUMB_COUNT; i++) {
        if (wide[i] == L'\n') {
            line++;
            at = 0u;
        } else if (at < WH_TIP_MAX) {
            g_texts[line][at++] = wide[i];
        }
    }
    free(wide);
    g_flags = flags;
    if (g_created_msg == 0u) g_created_msg = RegisterWindowMessageW(L"TaskbarButtonCreated");
    return apply_buttons(hwnd) ? 1u : 0u;
}

/// Handles the window messages of the taskbar button. Returns true when `msg` was one of them.
bool wh_taskbar_message(HWND hwnd, UINT msg, WPARAM wp) {
    if (g_created_msg != 0u && msg == g_created_msg) {
        // A new taskbar button, for example after the window was hidden, starts without buttons.
        g_buttons_added = false;
        (void)apply_buttons(hwnd);
        return true;
    }
    if (msg == WM_COMMAND && HIWORD(wp) == THBN_CLICKED) {
        uint32_t index = (uint32_t)LOWORD(wp) - WH_THUMB_FIRST_ID;
        if (index >= WH_THUMB_COUNT) return false;
        wh_desktop_push_event(WH_EVENT_TRAY_COMMAND, k_commands[index], strlen(k_commands[index]));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Right-click tasks
// ---------------------------------------------------------------------------

static IShellLinkW *make_task(const wchar_t *exe, const wchar_t *id, const wchar_t *title) {
    IShellLinkW *link = NULL;
    IPropertyStore *store = NULL;
    wchar_t args[96];
    if (_snwprintf_s(args, 96u, _TRUNCATE, L"--command=%ls", id) < 0) return NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link))) return NULL;
    bool ok = SUCCEEDED(IShellLinkW_SetPath(link, exe)) && SUCCEEDED(IShellLinkW_SetArguments(link, args)) &&
              SUCCEEDED(IShellLinkW_SetIconLocation(link, exe, 0)) &&
              SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPropertyStore, (void **)&store));
    if (ok) {
        // The store copies the text.
        PROPVARIANT value;
        memset(&value, 0, sizeof(value));
        value.vt = VT_LPWSTR;
        value.pwszVal = (LPWSTR)(uintptr_t)title;
        ok = SUCCEEDED(IPropertyStore_SetValue(store, &k_key_title, &value)) && SUCCEEDED(IPropertyStore_Commit(store));
        (void)IPropertyStore_Release(store);
    }
    if (ok) return link;
    (void)IShellLinkW_Release(link);
    return NULL;
}

/// Replaces the tasks in the right-click menu of the taskbar icon. `tasks` holds one line for each,
/// `id<tab>title`. A task starts this program with `--command=id`. Returns 1 on success.
uint32_t wh_taskbar_set_tasks(const uint8_t *tasks, uint64_t tasks_len) {
    if (tasks_len > 8192u || taskbar() == NULL) return 0u; // taskbar() also sets COM up
    wchar_t exe[MAX_PATH];
    DWORD exe_len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (exe_len == 0u || exe_len >= MAX_PATH) return 0u;
    wchar_t *text = NULL;
    if (!wh_utf8_to_wide(tasks, (size_t)tasks_len, &text, NULL)) return 0u;

    ICustomDestinationList *list = NULL;
    IObjectCollection *items = NULL;
    IObjectArray *removed = NULL;
    IObjectArray *array = NULL;
    UINT slots = 0u;
    bool ok = SUCCEEDED(CoCreateInstance(&CLSID_DestinationList, NULL, CLSCTX_INPROC_SERVER, &IID_ICustomDestinationList, (void **)&list)) &&
              SUCCEEDED(ICustomDestinationList_BeginList(list, &slots, &IID_IObjectArray, (void **)&removed)) &&
              SUCCEEDED(CoCreateInstance(&CLSID_EnumerableObjectCollection, NULL, CLSCTX_INPROC_SERVER, &IID_IObjectCollection, (void **)&items));
    uint32_t count = 0u;
    wchar_t *line = text;
    while (ok && line != NULL && *line != L'\0' && count < WH_JUMP_MAX) {
        wchar_t *next = wcschr(line, L'\n');
        if (next != NULL) *next++ = L'\0';
        wchar_t *title = wcschr(line, L'\t');
        if (title != NULL) {
            *title++ = L'\0';
            IShellLinkW *task = make_task(exe, line, title);
            if (task != NULL) {
                if (SUCCEEDED(IObjectCollection_AddObject(items, (IUnknown *)task))) count++;
                (void)IShellLinkW_Release(task);
            }
        }
        line = next;
    }
    ok = ok && count > 0u && SUCCEEDED(IObjectCollection_QueryInterface(items, &IID_IObjectArray, (void **)&array)) &&
         SUCCEEDED(ICustomDestinationList_AddUserTasks(list, array)) && SUCCEEDED(ICustomDestinationList_CommitList(list));
    if (array != NULL) (void)IObjectArray_Release(array);
    if (items != NULL) (void)IObjectCollection_Release(items);
    if (removed != NULL) (void)IObjectArray_Release(removed);
    if (list != NULL) (void)ICustomDestinationList_Release(list);
    free(text);
    return ok ? 1u : 0u;
}

// ---------------------------------------------------------------------------
// Commands from another launch
// ---------------------------------------------------------------------------

/// Queues a playback command another launch sent. Any program can send one, so only the four
/// playback commands are taken.
bool wh_taskbar_take_command(const char *id, size_t len) {
    for (uint32_t i = 0u; i < WH_THUMB_COUNT; i++) {
        if (len == strlen(k_commands[i]) && memcmp(id, k_commands[i], len) == 0) {
            wh_desktop_push_event(WH_EVENT_TRAY_COMMAND, k_commands[i], len);
            return true;
        }
    }
    return false;
}

/// Hands a command to the running copy of the app. Returns 1 when one took it.
uint32_t wh_taskbar_send_command(const uint8_t *id, uint64_t len) {
    if (id == NULL || len == 0u || len > 32u) return 0u;
    HWND target = FindWindowW(WH_HOST_WINDOW_CLASS, NULL);
    if (target == NULL) return 0u;
    COPYDATASTRUCT data = { .dwData = WH_COPY_COMMAND, .cbData = (DWORD)len, .lpData = (void *)(uintptr_t)id };
    DWORD_PTR taken = 0u;
    if (SendMessageTimeoutW(target, WM_COPYDATA, 0u, (LPARAM)&data, SMTO_ABORTIFHUNG, 2000u, &taken) == 0) return 0u;
    return taken == 1u ? 1u : 0u;
}
