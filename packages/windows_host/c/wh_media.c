/// Windows system media transport controls (SMTC) through the raw WinRT C ABI, plus media-key
/// fallback hotkeys. Windows 10 compatible: SMTC is obtained with
/// ISystemMediaTransportControlsInterop::GetForWindow for the hidden host window and artwork is
/// encoded in memory as PNG. All WinRT calls here are guarded and failures fall back silently to
/// text-only controls or global media hotkeys.
#include "wh_desktop_internal.h"

#include <objbase.h>
#include <roapi.h>
#include <winstring.h>

#define WH_MEDIA_ART_MAX_DIM 2048u
#define WH_MEDIA_THUMB_MAX_DIM 256u
#define WH_MEDIA_FIELD_MAX_BYTES 4096u

// ---------------------------------------------------------------------------
// GUIDs (defined locally so no uuid.lib symbols are required)
// ---------------------------------------------------------------------------
static const GUID k_iid_unknown = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID k_iid_agile_object = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } };
static const GUID k_iid_activation_factory = { 0x00000035, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID k_iid_async_info = { 0x00000036, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID k_iid_smtc_interop = { 0xDDB0472D, 0xC911, 0x4A1F, { 0x86, 0xD9, 0xDC, 0x3D, 0x71, 0xA9, 0x5F, 0x5A } };
static const GUID k_iid_smtc = { 0x99FA3FF4, 0x1742, 0x42A6, { 0x90, 0x2E, 0x08, 0x7D, 0x41, 0xF9, 0x65, 0xEC } };
static const GUID k_iid_music_properties2 = { 0x00368462, 0x97D3, 0x44B9, { 0xB0, 0x0F, 0x00, 0x8A, 0xFC, 0xEF, 0xAF, 0x18 } };
static const GUID k_iid_datawriter_factory = { 0x338C67C2, 0x8B84, 0x4C2B, { 0x9C, 0x50, 0x7B, 0x87, 0x67, 0x84, 0x7A, 0x1F } };
static const GUID k_iid_output_stream = { 0x905A0FE6, 0xBC53, 0x11DF, { 0x8C, 0x49, 0x00, 0x1E, 0x4F, 0xC6, 0x86, 0xDA } };
static const GUID k_iid_random_access_stream = { 0x905A0FE1, 0xBC53, 0x11DF, { 0x8C, 0x49, 0x00, 0x1E, 0x4F, 0xC6, 0x86, 0xDA } };
static const GUID k_iid_random_access_reference_statics = { 0x857309DC, 0x3FBF, 0x4E7D, { 0x98, 0x6F, 0xEF, 0x3B, 0x1A, 0x07, 0xA9, 0x64 } };

// ---------------------------------------------------------------------------
// Minimal IUnknown / IInspectable helpers
// ---------------------------------------------------------------------------
typedef HRESULT (STDMETHODCALLTYPE *WhQueryInterfaceFn)(void *self, const GUID *riid, void **out);
typedef ULONG (STDMETHODCALLTYPE *WhAddRefFn)(void *self);
typedef ULONG (STDMETHODCALLTYPE *WhReleaseFn)(void *self);

typedef struct WhUnknownVtbl {
    WhQueryInterfaceFn QueryInterface;
    WhAddRefFn AddRef;
    WhReleaseFn Release;
} WhUnknownVtbl;

typedef struct WhUnknown {
    const WhUnknownVtbl *vtbl;
} WhUnknown;

static void wh_rt_release(void *obj) {
    if (obj == NULL) return;
    const WhUnknown *u = (const WhUnknown *)obj;
    if (u->vtbl != NULL && u->vtbl->Release != NULL) (void)u->vtbl->Release(obj);
}

static HRESULT wh_rt_qi(void *obj, const GUID *iid, void **out) {
    if (obj == NULL || out == NULL) return E_POINTER;
    *out = NULL;
    const WhUnknown *u = (const WhUnknown *)obj;
    if (u->vtbl == NULL || u->vtbl->QueryInterface == NULL) return E_NOINTERFACE;
    return u->vtbl->QueryInterface(obj, iid, out);
}

// IActivationFactory: IInspectable + ActivateInstance
typedef struct WhActivationFactoryVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *ActivateInstance)(void *self, void **instance);
} WhActivationFactoryVtbl;
typedef struct WhActivationFactory { const WhActivationFactoryVtbl *vtbl; } WhActivationFactory;

// IAsyncInfo: IInspectable + get_Id, get_Status, get_ErrorCode, Cancel, Close
typedef struct WhAsyncInfoVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *get_Id)(void *self, UINT32 *id);
    HRESULT (STDMETHODCALLTYPE *get_Status)(void *self, INT32 *status);
    HRESULT (STDMETHODCALLTYPE *get_ErrorCode)(void *self, HRESULT *error);
    HRESULT (STDMETHODCALLTYPE *Cancel)(void *self);
    HRESULT (STDMETHODCALLTYPE *Close)(void *self);
} WhAsyncInfoVtbl;
typedef struct WhAsyncInfo { const WhAsyncInfoVtbl *vtbl; } WhAsyncInfo;

// IAsyncOperation<T>: IInspectable + put_Completed, get_Completed, GetResults
typedef struct WhAsyncOpVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *put_Completed;
    void *get_Completed;
    HRESULT (STDMETHODCALLTYPE *GetResults)(void *self, void *result);
} WhAsyncOpVtbl;
typedef struct WhAsyncOp { const WhAsyncOpVtbl *vtbl; } WhAsyncOp;

// IDataWriter
typedef struct WhDataWriterVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *m_get_unstored;
    void *m_get_unicode;
    void *m_put_unicode;
    void *m_get_byte_order;
    void *m_put_byte_order;
    void *m_write_byte;
    HRESULT (STDMETHODCALLTYPE *WriteBytes)(void *self, UINT32 size, BYTE *value);
    void *m_write_buffer;
    void *m_write_buffer_range;
    void *m_write_boolean;
    void *m_write_guid;
    void *m_write_i16;
    void *m_write_i32;
    void *m_write_i64;
    void *m_write_u16;
    void *m_write_u32;
    void *m_write_u64;
    void *m_write_single;
    void *m_write_double;
    void *m_write_datetime;
    void *m_write_timespan;
    void *m_write_string;
    void *m_measure_string;
    HRESULT (STDMETHODCALLTYPE *StoreAsync)(void *self, void **operation);
    void *FlushAsync;
    void *DetachBuffer;
    void *DetachStream;
} WhDataWriterVtbl;
typedef struct WhDataWriter { const WhDataWriterVtbl *vtbl; } WhDataWriter;

// IDataWriterFactory
typedef struct WhDataWriterFactoryVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *CreateDataWriter)(void *self, void *output_stream, void **writer);
} WhDataWriterFactoryVtbl;
typedef struct WhDataWriterFactory { const WhDataWriterFactoryVtbl *vtbl; } WhDataWriterFactory;

// IRandomAccessStream
typedef struct WhRandomAccessStreamVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *get_Size;
    void *put_Size;
    void *GetInputStreamAt;
    void *GetOutputStreamAt;
    void *get_Position;
    HRESULT (STDMETHODCALLTYPE *Seek)(void *self, UINT64 position);
    void *CloneStream;
    void *get_CanRead;
    void *get_CanWrite;
} WhRandomAccessStreamVtbl;
typedef struct WhRandomAccessStream { const WhRandomAccessStreamVtbl *vtbl; } WhRandomAccessStream;

// IRandomAccessStreamReferenceStatics
typedef struct WhRasRefStaticsVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *CreateFromFile;
    void *CreateFromUri;
    HRESULT (STDMETHODCALLTYPE *CreateFromStream)(void *self, void *stream, void **reference);
} WhRasRefStaticsVtbl;
typedef struct WhRasRefStatics { const WhRasRefStaticsVtbl *vtbl; } WhRasRefStatics;

// ISystemMediaTransportControlsInterop
typedef struct WhSmtcInteropVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *GetForWindow)(void *self, HWND hwnd, const GUID *riid, void **out);
} WhSmtcInteropVtbl;
typedef struct WhSmtcInterop { const WhSmtcInteropVtbl *vtbl; } WhSmtcInterop;

// ISystemMediaTransportControls
typedef struct WhSmtcVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *get_PlaybackStatus)(void *self, INT32 *value);
    HRESULT (STDMETHODCALLTYPE *put_PlaybackStatus)(void *self, INT32 value);
    HRESULT (STDMETHODCALLTYPE *get_DisplayUpdater)(void *self, void **value);
    void *get_SoundLevel;
    void *get_IsEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsEnabled)(void *self, BOOL value);
    void *get_IsPlayEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsPlayEnabled)(void *self, BOOL value);
    void *get_IsStopEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsStopEnabled)(void *self, BOOL value);
    void *get_IsPauseEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsPauseEnabled)(void *self, BOOL value);
    void *get_IsRecordEnabled;
    void *put_IsRecordEnabled;
    void *get_IsFastForwardEnabled;
    void *put_IsFastForwardEnabled;
    void *get_IsRewindEnabled;
    void *put_IsRewindEnabled;
    void *get_IsPreviousEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsPreviousEnabled)(void *self, BOOL value);
    void *get_IsNextEnabled;
    HRESULT (STDMETHODCALLTYPE *put_IsNextEnabled)(void *self, BOOL value);
    void *get_IsChannelUpEnabled;
    void *put_IsChannelUpEnabled;
    void *get_IsChannelDownEnabled;
    void *put_IsChannelDownEnabled;
    HRESULT (STDMETHODCALLTYPE *add_ButtonPressed)(void *self, void *handler, INT64 *token);
    HRESULT (STDMETHODCALLTYPE *remove_ButtonPressed)(void *self, INT64 token);
    void *add_PropertyChanged;
    void *remove_PropertyChanged;
} WhSmtcVtbl;
typedef struct WhSmtc { const WhSmtcVtbl *vtbl; } WhSmtc;

// ISystemMediaTransportControlsDisplayUpdater
typedef struct WhUpdaterVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *get_Type;
    HRESULT (STDMETHODCALLTYPE *put_Type)(void *self, INT32 value);
    void *get_AppMediaId;
    void *put_AppMediaId;
    void *get_Thumbnail;
    HRESULT (STDMETHODCALLTYPE *put_Thumbnail)(void *self, void *value);
    HRESULT (STDMETHODCALLTYPE *get_MusicProperties)(void *self, void **value);
    void *get_VideoProperties;
    void *get_ImageProperties;
    void *CopyFromFileAsync;
    HRESULT (STDMETHODCALLTYPE *ClearAll)(void *self);
    HRESULT (STDMETHODCALLTYPE *Update)(void *self);
} WhUpdaterVtbl;
typedef struct WhUpdater { const WhUpdaterVtbl *vtbl; } WhUpdater;

// IMusicDisplayProperties
typedef struct WhMusicPropsVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *get_Title;
    HRESULT (STDMETHODCALLTYPE *put_Title)(void *self, HSTRING value);
    void *get_AlbumArtist;
    void *put_AlbumArtist;
    void *get_Artist;
    HRESULT (STDMETHODCALLTYPE *put_Artist)(void *self, HSTRING value);
} WhMusicPropsVtbl;
typedef struct WhMusicProps { const WhMusicPropsVtbl *vtbl; } WhMusicProps;

// IMusicDisplayProperties2
typedef struct WhMusicProps2Vtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    void *get_AlbumTitle;
    HRESULT (STDMETHODCALLTYPE *put_AlbumTitle)(void *self, HSTRING value);
    void *get_TrackNumber;
    void *put_TrackNumber;
    void *get_Genres;
} WhMusicProps2Vtbl;
typedef struct WhMusicProps2 { const WhMusicProps2Vtbl *vtbl; } WhMusicProps2;

// IButtonPressedEventArgs
typedef struct WhButtonArgsVtbl {
    void *QueryInterface;
    void *AddRef;
    void *Release;
    void *GetIids;
    void *GetRuntimeClassName;
    void *GetTrustLevel;
    HRESULT (STDMETHODCALLTYPE *get_Button)(void *self, INT32 *button);
} WhButtonArgsVtbl;
typedef struct WhButtonArgs { const WhButtonArgsVtbl *vtbl; } WhButtonArgs;

// ---------------------------------------------------------------------------
// Media state
// ---------------------------------------------------------------------------
static SRWLOCK g_media_lock = SRWLOCK_INIT;
static void *g_smtc = NULL;
static bool g_smtc_tried = false;
static bool g_smtc_ok = false;
static uint32_t g_hotkey_mask = 0u;

// Typed event handler: IUnknown + Invoke. Static singleton, never released.
typedef struct WhHandlerVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const GUID *riid, void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    HRESULT (STDMETHODCALLTYPE *Invoke)(void *self, void *sender, void *args);
} WhHandlerVtbl;
typedef struct WhHandler { const WhHandlerVtbl *vtbl; } WhHandler;

static HRESULT STDMETHODCALLTYPE wh_handler_qi(void *self, const GUID *riid, void **out) {
    if (out == NULL) return E_POINTER;
    *out = NULL;
    if (riid == NULL) return E_INVALIDARG;
    bool ok = IsEqualGUID(riid, &k_iid_unknown) || IsEqualGUID(riid, &k_iid_agile_object);
    if (!ok) return E_NOINTERFACE;
    *out = self;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE wh_handler_addref(void *self) {
    (void)self;
    return 2u;
}
static ULONG STDMETHODCALLTYPE wh_handler_release(void *self) {
    (void)self;
    return 1u;
}
static HRESULT STDMETHODCALLTYPE wh_handler_invoke(void *self, void *sender, void *args) {
    (void)self;
    (void)sender;
    if (args == NULL) return S_OK;
    const WhButtonArgs *ba = (const WhButtonArgs *)args;
    if (ba->vtbl == NULL || ba->vtbl->get_Button == NULL) return S_OK;
    INT32 button = -1;
    if (FAILED(ba->vtbl->get_Button(args, &button))) return S_OK;
    switch (button) {
    case 0: // Play
    case 1: // Pause
        wh_desktop_push_event(WH_EVENT_MEDIA_PLAY_PAUSE, NULL, 0u);
        break;
    case 2: // Stop
        wh_desktop_push_event(WH_EVENT_MEDIA_STOP, NULL, 0u);
        break;
    case 6: // Next
        wh_desktop_push_event(WH_EVENT_MEDIA_NEXT, NULL, 0u);
        break;
    case 7: // Previous
        wh_desktop_push_event(WH_EVENT_MEDIA_PREVIOUS, NULL, 0u);
        break;
    default:
        break;
    }
    return S_OK;
}

static const WhHandlerVtbl g_handler_vtbl = {
    wh_handler_qi, wh_handler_addref, wh_handler_release, wh_handler_invoke
};
static WhHandler g_handler = { &g_handler_vtbl };

static void free_hstring(HSTRING h) {
    if (h != NULL) (void)WindowsDeleteString(h);
}

static bool make_hstring(const uint8_t *bytes, uint64_t len, HSTRING *out) {
    *out = NULL;
    if (len == 0u) return true;
    if (bytes == NULL || len > WH_MEDIA_FIELD_MAX_BYTES) return false;
    wchar_t *w = NULL;
    size_t wlen = 0u;
    if (!wh_utf8_to_wide(bytes, (size_t)len, &w, &wlen)) return false;
    HRESULT hr = WindowsCreateString(w, (UINT32)wlen, out);
    free(w);
    return SUCCEEDED(hr);
}

static bool ro_enter(bool *uninit) {
    *uninit = false;
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (hr == S_OK || hr == S_FALSE) {
        *uninit = true;
        return true;
    }
    return hr == RPC_E_CHANGED_MODE;
}

static void ro_leave(bool uninit) {
    if (uninit) RoUninitialize();
}

static void *activate_instance(const wchar_t *class_name) {
    HSTRING cls = NULL;
    if (FAILED(WindowsCreateString(class_name, (UINT32)wcslen(class_name), &cls)) || cls == NULL) return NULL;
    void *factory_raw = NULL;
    HRESULT hr = RoGetActivationFactory(cls, &k_iid_activation_factory, &factory_raw);
    WindowsDeleteString(cls);
    if (FAILED(hr) || factory_raw == NULL) return NULL;
    const WhActivationFactory *fac = (const WhActivationFactory *)factory_raw;
    void *instance = NULL;
    hr = fac->vtbl->ActivateInstance(factory_raw, &instance);
    wh_rt_release(factory_raw);
    if (FAILED(hr)) return NULL;
    return instance;
}

static void *get_statics(const wchar_t *class_name, const GUID *iid) {
    HSTRING cls = NULL;
    if (FAILED(WindowsCreateString(class_name, (UINT32)wcslen(class_name), &cls)) || cls == NULL) return NULL;
    void *factory = NULL;
    HRESULT hr = RoGetActivationFactory(cls, iid, &factory);
    WindowsDeleteString(cls);
    if (FAILED(hr)) return NULL;
    return factory;
}

static bool wait_async_op(void *op_raw, uint32_t timeout_ms) {
    if (op_raw == NULL) return false;
    void *info_raw = NULL;
    if (FAILED(wh_rt_qi(op_raw, &k_iid_async_info, &info_raw)) || info_raw == NULL) return false;
    const WhAsyncInfo *info = (const WhAsyncInfo *)info_raw;
    bool done = false;
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        INT32 status = 0;
        if (FAILED(info->vtbl->get_Status(info_raw, &status))) break;
        if (status == 1) { // Completed
            UINT32 results = 0u;
            (void)((const WhAsyncOp *)op_raw)->vtbl->GetResults(op_raw, &results);
            done = true;
            break;
        }
        if (status != 0) break; // Canceled or Error
        if (GetTickCount64() >= deadline) {
            (void)info->vtbl->Cancel(info_raw);
            break;
        }
        Sleep(2u);
    }
    wh_rt_release(info_raw);
    return done;
}

// ---------------------------------------------------------------------------
// PNG encoder with stored DEFLATE blocks (no external libraries)
// ---------------------------------------------------------------------------
static uint32_t png_crc32(const uint8_t *data, size_t len, uint32_t crc) {
    crc = ~crc;
    for (size_t i = 0u; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc & 1u) != 0u ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return ~crc;
}

static uint32_t png_adler32(const uint8_t *data, size_t len) {
    uint32_t a = 1u, b = 0u;
    for (size_t i = 0u; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static bool png_chunk(WhBuf *out, const char type[4], const uint8_t *data, size_t len) {
    uint8_t len_bytes[4];
    put_be32(len_bytes, (uint32_t)len);
    if (!wh_buf_append(out, len_bytes, 4u)) return false;
    size_t start = out->len;
    if (!wh_buf_append(out, type, 4u)) return false;
    if (len > 0u && !wh_buf_append(out, data, len)) return false;
    uint32_t crc = png_crc32(out->data + start, 4u + len, 0u);
    uint8_t crc_bytes[4];
    put_be32(crc_bytes, crc);
    return wh_buf_append(out, crc_bytes, 4u);
}

/// Encodes RGBA8 pixels as a PNG scaled to at most 256 px on each side. Returns a malloc'd buffer.
static bool encode_thumbnail_png(const uint8_t *rgba, uint32_t w, uint32_t h, uint8_t **out, size_t *out_len) {
    *out = NULL;
    *out_len = 0u;
    if (rgba == NULL || w == 0u || h == 0u || w > WH_MEDIA_ART_MAX_DIM || h > WH_MEDIA_ART_MAX_DIM) return false;
    uint32_t tw = w, th = h;
    if (w > WH_MEDIA_THUMB_MAX_DIM || h > WH_MEDIA_THUMB_MAX_DIM) {
        if (w >= h) {
            tw = WH_MEDIA_THUMB_MAX_DIM;
            uint64_t v = ((uint64_t)h * (uint64_t)tw) / (uint64_t)w;
            th = v == 0u ? 1u : (uint32_t)v;
        } else {
            th = WH_MEDIA_THUMB_MAX_DIM;
            uint64_t v = ((uint64_t)w * (uint64_t)th) / (uint64_t)h;
            tw = v == 0u ? 1u : (uint32_t)v;
        }
    }
    size_t row_bytes = 1u + (size_t)tw * 4u;
    size_t raw_len = row_bytes * (size_t)th;
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    if (raw == NULL) return false;
    for (uint32_t y = 0u; y < th; y++) {
        uint8_t *row = raw + (size_t)y * row_bytes;
        row[0] = 0u; // filter: None
        uint32_t sy = (uint32_t)(((uint64_t)y * (uint64_t)h) / (uint64_t)th);
        for (uint32_t x = 0u; x < tw; x++) {
            uint32_t sx = (uint32_t)(((uint64_t)x * (uint64_t)w) / (uint64_t)tw);
            const uint8_t *src = rgba + (((size_t)sy * (size_t)w) + (size_t)sx) * 4u;
            uint8_t *dst = row + 1u + (size_t)x * 4u;
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = src[3];
        }
    }

    WhBuf z;
    memset(&z, 0, sizeof(z));
    bool ok = false;
    uint8_t *idat = NULL;
    size_t idat_len = 0u;
    WhBuf png;
    memset(&png, 0, sizeof(png));

    uint8_t zhdr[2] = { 0x78u, 0x01u };
    if (!wh_buf_append(&z, zhdr, 2u)) goto done;
    size_t off = 0u;
    while (off < raw_len) {
        size_t chunk = raw_len - off;
        if (chunk > 65535u) chunk = 65535u;
        bool final_block = off + chunk >= raw_len;
        uint8_t hdr[5];
        hdr[0] = final_block ? 0x01u : 0x00u;
        hdr[1] = (uint8_t)(chunk & 0xFFu);
        hdr[2] = (uint8_t)((chunk >> 8) & 0xFFu);
        uint16_t len16 = (uint16_t)chunk;
        uint16_t nlen16 = (uint16_t)~len16;
        hdr[3] = (uint8_t)(nlen16 & 0xFFu);
        hdr[4] = (uint8_t)((nlen16 >> 8) & 0xFFu);
        if (!wh_buf_append(&z, hdr, 5u)) goto done;
        if (!wh_buf_append(&z, raw + off, chunk)) goto done;
        off += chunk;
    }
    uint8_t adler[4];
    put_be32(adler, png_adler32(raw, raw_len));
    if (!wh_buf_append(&z, adler, 4u)) goto done;
    idat = z.data;
    idat_len = z.len;
    z.data = NULL;
    z.len = 0u;

    static const uint8_t sig[8] = { 0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    if (!wh_buf_append(&png, sig, 8u)) goto done;
    uint8_t ihdr[13];
    put_be32(ihdr, tw);
    put_be32(ihdr + 4, th);
    ihdr[8] = 8u;  // bit depth
    ihdr[9] = 6u;  // RGBA
    ihdr[10] = 0u; // compression
    ihdr[11] = 0u; // filter
    ihdr[12] = 0u; // interlace
    if (!png_chunk(&png, "IHDR", ihdr, sizeof(ihdr))) goto done;
    if (!png_chunk(&png, "IDAT", idat, idat_len)) goto done;
    if (!png_chunk(&png, "IEND", NULL, 0u)) goto done;
    *out = png.data;
    *out_len = png.len;
    png.data = NULL;
    ok = true;
done:
    free(raw);
    free(idat);
    wh_buf_free(&z);
    wh_buf_free(&png);
    return ok;
}

/// Builds a RandomAccessStreamReference holding a PNG thumbnail in memory. The caller releases
/// the returned reference. Returns NULL on any failure.
static void *make_thumbnail_reference(const uint8_t *rgba, uint32_t w, uint32_t h) {
    uint8_t *png = NULL;
    size_t png_len = 0u;
    if (!encode_thumbnail_png(rgba, w, h, &png, &png_len)) return NULL;
    void *activated = activate_instance(L"Windows.Storage.Streams.InMemoryRandomAccessStream");
    if (activated == NULL) {
        free(png);
        return NULL;
    }
    void *stream_raw = NULL;
    if (FAILED(wh_rt_qi(activated, &k_iid_random_access_stream, &stream_raw)) || stream_raw == NULL) {
        wh_rt_release(activated);
        free(png);
        return NULL;
    }
    wh_rt_release(activated);
    void *out_stream_raw = NULL;
    if (FAILED(wh_rt_qi(stream_raw, &k_iid_output_stream, &out_stream_raw)) || out_stream_raw == NULL) {
        wh_rt_release(stream_raw);
        free(png);
        return NULL;
    }
    void *factory_raw = get_statics(L"Windows.Storage.Streams.DataWriter", &k_iid_datawriter_factory);
    void *writer_raw = NULL;
    if (factory_raw != NULL) {
        const WhDataWriterFactory *fac = (const WhDataWriterFactory *)factory_raw;
        if (FAILED(fac->vtbl->CreateDataWriter(factory_raw, out_stream_raw, &writer_raw))) writer_raw = NULL;
        wh_rt_release(factory_raw);
    }
    wh_rt_release(out_stream_raw);
    if (writer_raw == NULL) {
        wh_rt_release(stream_raw);
        free(png);
        return NULL;
    }
    const WhDataWriter *writer = (const WhDataWriter *)writer_raw;
    bool written = false;
    if (SUCCEEDED(writer->vtbl->WriteBytes(writer_raw, (UINT32)png_len, png))) {
        void *op_raw = NULL;
        if (SUCCEEDED(writer->vtbl->StoreAsync(writer_raw, &op_raw)) && op_raw != NULL) {
            written = wait_async_op(op_raw, 2000u);
            wh_rt_release(op_raw);
        }
    }
    wh_rt_release(writer_raw);
    free(png);
    if (!written) {
        wh_rt_release(stream_raw);
        return NULL;
    }
    const WhRandomAccessStream *stream = (const WhRandomAccessStream *)stream_raw;
    (void)stream->vtbl->Seek(stream_raw, 0u);

    void *statics_raw = get_statics(L"Windows.Storage.Streams.RandomAccessStreamReference",
                                    &k_iid_random_access_reference_statics);
    void *ref_raw = NULL;
    if (statics_raw != NULL) {
        const WhRasRefStatics *statics = (const WhRasRefStatics *)statics_raw;
        if (FAILED(statics->vtbl->CreateFromStream(statics_raw, stream_raw, &ref_raw))) ref_raw = NULL;
        wh_rt_release(statics_raw);
    }
    wh_rt_release(stream_raw);
    return ref_raw;
}

// ---------------------------------------------------------------------------
// Initialisation and updates
// ---------------------------------------------------------------------------

void wh_media_thread_init(HWND hwnd) {
    AcquireSRWLockExclusive(&g_media_lock);
    if (g_smtc_tried) {
        ReleaseSRWLockExclusive(&g_media_lock);
        return;
    }
    g_smtc_tried = true;
    bool ro_uninit = false;
    (void)ro_enter(&ro_uninit); // Keep the host thread in the MTA for its lifetime.

    void *interop_raw = get_statics(L"Windows.Media.SystemMediaTransportControls", &k_iid_smtc_interop);
    void *smtc_raw = NULL;
    if (interop_raw != NULL) {
        const WhSmtcInterop *interop = (const WhSmtcInterop *)interop_raw;
        if (FAILED(interop->vtbl->GetForWindow(interop_raw, hwnd, &k_iid_smtc, &smtc_raw))) smtc_raw = NULL;
        wh_rt_release(interop_raw);
    }
    if (smtc_raw != NULL) {
        const WhSmtc *smtc = (const WhSmtc *)smtc_raw;
        INT64 token = 0;
        if (SUCCEEDED(smtc->vtbl->add_ButtonPressed(smtc_raw, (void *)&g_handler, &token))) {
            g_smtc = smtc_raw;
            g_smtc_ok = true;
            (void)smtc->vtbl->put_IsEnabled(smtc_raw, TRUE);
        } else {
            wh_rt_release(smtc_raw);
        }
    }
    if (!g_smtc_ok && hwnd != NULL) {
        // SMTC unavailable: capture media keys directly on the hidden window.
        if (RegisterHotKey(hwnd, 1, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE)) g_hotkey_mask |= 1u << 0u;
        if (RegisterHotKey(hwnd, 2, MOD_NOREPEAT, VK_MEDIA_NEXT_TRACK)) g_hotkey_mask |= 1u << 1u;
        if (RegisterHotKey(hwnd, 3, MOD_NOREPEAT, VK_MEDIA_PREV_TRACK)) g_hotkey_mask |= 1u << 2u;
        if (RegisterHotKey(hwnd, 4, MOD_NOREPEAT, VK_MEDIA_STOP)) g_hotkey_mask |= 1u << 3u;
    }
    ReleaseSRWLockExclusive(&g_media_lock);
}

bool wh_media_handle_hotkey(WPARAM wp) {
    uint32_t bit = 0u;
    uint32_t kind = 0u;
    switch (wp) {
    case 1: bit = 1u << 0u; kind = WH_EVENT_MEDIA_PLAY_PAUSE; break;
    case 2: bit = 1u << 1u; kind = WH_EVENT_MEDIA_NEXT; break;
    case 3: bit = 1u << 2u; kind = WH_EVENT_MEDIA_PREVIOUS; break;
    case 4: bit = 1u << 3u; kind = WH_EVENT_MEDIA_STOP; break;
    default: return false;
    }
    bool ours = false;
    AcquireSRWLockShared(&g_media_lock);
    ours = (g_hotkey_mask & bit) != 0u;
    ReleaseSRWLockShared(&g_media_lock);
    if (ours) wh_desktop_push_event(kind, NULL, 0u);
    return ours;
}

static void media_clear_locked(const WhSmtc *smtc) {
    if (smtc == NULL) return;
    const WhSmtcVtbl *v = smtc->vtbl;
    void *updater_raw = NULL;
    if (SUCCEEDED(v->get_DisplayUpdater((void *)smtc, &updater_raw)) && updater_raw != NULL) {
        const WhUpdater *updater = (const WhUpdater *)updater_raw;
        (void)updater->vtbl->ClearAll(updater_raw);
        (void)updater->vtbl->Update(updater_raw);
        wh_rt_release(updater_raw);
    }
    (void)v->put_PlaybackStatus((void *)smtc, 0); // Closed
    (void)v->put_IsEnabled((void *)smtc, FALSE);
}

void wh_media_clear(void) {
    AcquireSRWLockExclusive(&g_media_lock);
    if (g_smtc_ok && g_smtc != NULL) media_clear_locked((const WhSmtc *)g_smtc);
    ReleaseSRWLockExclusive(&g_media_lock);
}

uint32_t wh_media_update(const uint8_t *title, uint64_t title_len,
                         const uint8_t *artist, uint64_t artist_len,
                         const uint8_t *album, uint64_t album_len,
                         uint32_t playing, uint32_t can_next, uint32_t can_previous,
                         uint32_t has_art, uint32_t art_w, uint32_t art_h,
                         const uint8_t *art, uint64_t art_len) {
    if (title_len > WH_MEDIA_FIELD_MAX_BYTES || artist_len > WH_MEDIA_FIELD_MAX_BYTES ||
        album_len > WH_MEDIA_FIELD_MAX_BYTES) return 1u;
    if (has_art != 0u) {
        if (art_w == 0u || art_h == 0u || art_w > WH_MEDIA_ART_MAX_DIM || art_h > WH_MEDIA_ART_MAX_DIM) return 2u;
        if (art == NULL || art_len != (uint64_t)art_w * (uint64_t)art_h * 4u) return 2u;
    }

    bool ro_uninit = false;
    if (!ro_enter(&ro_uninit)) return 3u;
    uint32_t rc = 0u;

    AcquireSRWLockExclusive(&g_media_lock);
    if (!g_smtc_ok || g_smtc == NULL) {
        ReleaseSRWLockExclusive(&g_media_lock);
        ro_leave(ro_uninit);
        return 4u;
    }
    const WhSmtc *smtc = (const WhSmtc *)g_smtc;
    const WhSmtcVtbl *v = smtc->vtbl;

    if (title_len == 0u) {
        media_clear_locked(smtc);
        ReleaseSRWLockExclusive(&g_media_lock);
        ro_leave(ro_uninit);
        return 0u;
    }

    HSTRING h_title = NULL, h_artist = NULL, h_album = NULL;
    bool strings_ok = make_hstring(title, title_len, &h_title) &&
                      make_hstring(artist, artist_len, &h_artist) &&
                      make_hstring(album, album_len, &h_album);
    if (!strings_ok) {
        free_hstring(h_title);
        free_hstring(h_artist);
        free_hstring(h_album);
        ReleaseSRWLockExclusive(&g_media_lock);
        ro_leave(ro_uninit);
        return 1u;
    }

    void *thumbnail = NULL;
    if (has_art != 0u) thumbnail = make_thumbnail_reference(art, art_w, art_h);

    void *updater_raw = NULL;
    if (SUCCEEDED(v->get_DisplayUpdater((void *)smtc, &updater_raw)) && updater_raw != NULL) {
        const WhUpdater *updater = (const WhUpdater *)updater_raw;
        (void)updater->vtbl->ClearAll(updater_raw);
        (void)updater->vtbl->put_Type(updater_raw, 1); // Music
        void *music_raw = NULL;
        if (SUCCEEDED(updater->vtbl->get_MusicProperties(updater_raw, &music_raw)) && music_raw != NULL) {
            const WhMusicProps *music = (const WhMusicProps *)music_raw;
            (void)music->vtbl->put_Title(music_raw, h_title);
            (void)music->vtbl->put_Artist(music_raw, h_artist);
            void *music2_raw = NULL;
            if (album_len > 0u &&
                SUCCEEDED(wh_rt_qi(music_raw, &k_iid_music_properties2, &music2_raw)) && music2_raw != NULL) {
                const WhMusicProps2 *music2 = (const WhMusicProps2 *)music2_raw;
                (void)music2->vtbl->put_AlbumTitle(music2_raw, h_album);
                wh_rt_release(music2_raw);
            }
            wh_rt_release(music_raw);
        }
        if (thumbnail != NULL) (void)updater->vtbl->put_Thumbnail(updater_raw, thumbnail);
        (void)updater->vtbl->Update(updater_raw);
        wh_rt_release(updater_raw);
    } else {
        rc = 5u;
    }

    if (rc == 0u) {
        (void)v->put_PlaybackStatus((void *)smtc, playing != 0u ? 3 : 4); // Playing / Paused
        (void)v->put_IsEnabled((void *)smtc, TRUE);
        (void)v->put_IsPlayEnabled((void *)smtc, TRUE);
        (void)v->put_IsPauseEnabled((void *)smtc, TRUE);
        (void)v->put_IsStopEnabled((void *)smtc, TRUE);
        (void)v->put_IsNextEnabled((void *)smtc, can_next != 0u ? TRUE : FALSE);
        (void)v->put_IsPreviousEnabled((void *)smtc, can_previous != 0u ? TRUE : FALSE);
    }
    if (thumbnail != NULL) wh_rt_release(thumbnail);
    free_hstring(h_title);
    free_hstring(h_artist);
    free_hstring(h_album);
    ReleaseSRWLockExclusive(&g_media_lock);
    ro_leave(ro_uninit);
    return rc;
}
