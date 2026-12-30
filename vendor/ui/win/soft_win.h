// Processor-only renderer for standard windows (soft_win.c). It draws the same instances as the
// Direct3D pipelines, straight from the frame that ui_gpu_render has already partitioned and shaped.
#pragma once
#include "ui_win.h"
#include <windows.h>

typedef struct UiSoftImage {
    const uint8_t *rgba; // Straight-alpha sRGB pixels, rows w * 4 bytes apart
    uint32_t       w, h;
    uint32_t       gen;  // Changes whenever the pixels do
    bool           premul;
} UiSoftImage;

// One instance range of a layer band, in draw order.
typedef enum UiSoftKind { UI_SOFT_QUAD, UI_SOFT_TRI, UI_SOFT_IMAGE, UI_SOFT_STROKE, UI_SOFT_GLYPH } UiSoftKind;
typedef struct UiSoftRange { UiSoftKind kind; uint32_t first, count; } UiSoftRange;

typedef struct UiSoftFrame {
    const QuadInst    *quads;
    const TriInst     *tris;
    const ImageInst   *imgs;
    const StrokeInst  *strokes;
    const GlyphInst   *glyphs;
    const ClipRect    *clips;
    uint32_t           clip_count;
    const UiSoftRange *ranges;
    uint32_t           range_count;
    const uint8_t     *atlas;     // UI_ATLAS_DIM square, one byte per texel
    uint32_t           atlas_gen; // Changes when a glyph may have moved to other texels
    const UiSoftImage *(*image)(void *ctx, uint32_t id);
    void              *image_ctx;
    uint32_t           px_w, px_h;
    float              width_pt, height_pt, scale;
    float              clear[3];  // Linear light
} UiSoftFrame;

typedef struct UiSoft UiSoft;
UiSoft *ui_soft_create(void);
void    ui_soft_destroy(UiSoft *s);
// Draws the tiles whose contents changed since the last frame into the window. False on failure.
bool    ui_soft_draw(UiSoft *s, HWND hwnd, const UiSoftFrame *f);
// Forgets what the window shows, so the next frame draws all of it.
void    ui_soft_invalidate(UiSoft *s);
// Gives the pixel buffer back; the window keeps its picture.
void    ui_soft_rest(UiSoft *s);
// The same, once nothing has changed for a while.
void    ui_soft_rest_when_idle(UiSoft *s);
// Copies part of the picture again after Windows lost it. False when the buffer does not have it.
bool    ui_soft_paint(UiSoft *s, HDC dc, const RECT *area);
uint64_t ui_soft_tiles_drawn(const UiSoft *s);
