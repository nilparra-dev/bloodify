/// Starts the two slowest parts of opening a window, the graphics driver and the font system, on
/// threads of their own while the program is still getting ready. Windows keeps one Direct3D 12
/// device per adapter and one shared DirectWrite factory per process, so the ui toolkit finds
/// both already made. Nothing here is required: a failure only means the toolkit does the work.
#include "wh_common.h"

#define COBJMACROS
#include <initguid.h>
#include <d3d12.h>
#include <dxgi1_6.h>

static ID3D12Device *volatile g_device = NULL;
static HANDLE g_graphics_thread = NULL;

typedef HRESULT(WINAPI *WhDWriteCreateFactory)(int type, REFIID iid, IUnknown **factory);

/// IDWriteFactory, whose C++ header cannot be read from C.
static const GUID k_dwrite_factory = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };

static DWORD WINAPI prewarm_graphics(LPVOID param) {
    (void)param;
    IDXGIFactory6 *factory = NULL;
    if (FAILED(CreateDXGIFactory2(0u, &IID_IDXGIFactory6, (void **)&factory))) return 0u;
    // The toolkit draws on the adapter that uses the least power; waking another would cost more.
    IDXGIAdapter1 *adapter = NULL;
    if (SUCCEEDED(IDXGIFactory6_EnumAdapterByGpuPreference(factory, 0u, DXGI_GPU_PREFERENCE_MINIMUM_POWER,
                                                           &IID_IDXGIAdapter1, (void **)&adapter))) {
        DXGI_ADAPTER_DESC1 desc;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0u) {
            // Kept until `wh_prewarm_done`, so the device outlives the gap before the toolkit asks.
            ID3D12Device *device = NULL;
            (void)D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device);
            g_device = device;
        }
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory6_Release(factory);
    return 0u;
}

static DWORD WINAPI prewarm_fonts(LPVOID param) {
    (void)param;
    HMODULE lib = LoadLibraryExW(L"dwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (lib == NULL) return 0u;
    WhDWriteCreateFactory create = (WhDWriteCreateFactory)(void (*)(void))GetProcAddress(lib, "DWriteCreateFactory");
    static IUnknown *factory = NULL;
    if (create != NULL) (void)create(0, &k_dwrite_factory, &factory);
    return 0u;
}

void wh_prewarm(void) {
    char renderer[8];
    DWORD named = GetEnvironmentVariableA("BLOOD_UI_RENDERER", renderer, (DWORD)sizeof(renderer));
    if (named == 3u && memcmp(renderer, "gpu", 3u) == 0) g_graphics_thread = CreateThread(NULL, 0u, prewarm_graphics, NULL, 0u, NULL);
    HANDLE fonts = CreateThread(NULL, 0u, prewarm_fonts, NULL, 0u, NULL);
    if (fonts != NULL) (void)CloseHandle(fonts);
}

/// Lets the device go once the window has its own reference, so a window out of sight can give the
/// graphics memory back. Call it from the thread that called `wh_prewarm`.
void wh_prewarm_done(void) {
    if (g_graphics_thread == NULL) return;
    (void)WaitForSingleObject(g_graphics_thread, INFINITE);
    (void)CloseHandle(g_graphics_thread);
    g_graphics_thread = NULL;
    if (g_device != NULL) ID3D12Device_Release(g_device);
    g_device = NULL;
}
