// Processor-only renderer for standard windows. See soft_win.h.
//
// The window is cut into square tiles. Each tile combines the hashes of the instances that touch it,
// in draw order, with everything their pixels depend on: size, colours, clip, image, glyph atlas and
// the place inside the tile, never the place in the window. A tile whose hash did not change shows
// the same pixels, so it is neither drawn nor copied. When most of the instances moved by the same
// whole pixels, as they do in a scrolled list, the tiles that hash the same as the old picture seen
// through that shift are copied from it, and only the strip that came into view is drawn. An opaque
// rectangle that covers a tile starts its hash and its drawing over, so nothing hidden is drawn.
//
// Windows keeps the picture of the window, so the pixel buffer is only needed while something moves
// and goes away when the window rests.
//
// The pixel functions follow shaders.hlsl line by line; change both together. Colours are blended
// in linear light in float and turned into 8-bit sRGB once per tile.
#include "soft_win.h"
#include <immintrin.h>
#include <stdlib.h>

// Blood builds for x86-64-v3, which has these.
#pragma clang attribute push(__attribute__((target("avx2,fma"))), apply_to = function)

#define TILE        64
#define TILE_PX     (TILE * TILE)
#define MAX_WORKERS 6u
#define REST_AFTER_MS 1000u

typedef struct V2 { float x, y; } V2;
typedef struct V4 { float x, y, z, w; } V4;

typedef struct Op {
    uint32_t kind, index;
    int32_t  x0, y0, x1, y1; // Pixels it may touch, already cut to its hard clip
    int32_t  qx, qy;         // Place of its geometry in 1/256 pixel
    uint64_t hash;           // Everything it draws except the place
    int32_t  in[4], wide[4]; // Boxes a plain rectangle fills with one colour
    bool     solid, opaque;  // Those boxes exist, and hide what is below
    uint64_t colour;         // Their fill
    int32_t  clip_box[4];    // Pixels where a rounded clip changes nothing
    int32_t  clip_qx, clip_qy;
    uint64_t clip_hash;      // 0 without a rounded clip
} Op;

struct UiSoft {
    uint32_t  px_w, px_h, cols, rows;
    uint64_t *seen, *now;           // Per tile: hash on the screen and hash of this frame
    uint64_t *moved;                // Per tile: hash of the old picture seen through the shift
    uint32_t *start, *fill;         // Per tile: where its list of instances starts
    uint32_t *first;                // Per tile: first instance that is not hidden
    uint8_t  *valid;                // Per tile: the pixel buffer holds what the window shows
    uint8_t  *mark;                 // Per tile: what this frame does with it
    uint32_t *list;
    size_t    list_cap;
    uint32_t *dirty;
    uint32_t  dirty_n;
    Op       *ops, *old;
    uint32_t  ops_n, ops_cap, old_n, old_cap;
    HDC       dc;
    HBITMAP   dib;
    HGDIOBJ   dib_old;
    uint32_t *bits;
    uint64_t  tiles_drawn;
    ULONGLONG drawn_ms; // When a tile last changed
    const UiSoftFrame *frame;
    float     to_pt_x, to_pt_y;
    volatile LONG next;
};

static float   g_dec[256];
static int32_t g_enc[4097]; // sRGB byte of (i / 4096)^2 in linear light
#define FALL_STEPS 512
static float   g_fall[12 * FALL_STEPS + 2]; // Shadow left at -6..6 widths from its edge
static INIT_ONCE g_tables_once = INIT_ONCE_STATIC_INIT;

static float srgb_decode(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static float srgb_encode(float l) { return l <= 0.0031308f ? l * 12.92f : 1.055f * powf(l, 1.0f / 2.4f) - 0.055f; }

static float poly_erf(float x);

static BOOL CALLBACK make_tables(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    for (int i = 0; i < 256; i++) g_dec[i] = srgb_decode((float)i / 255.0f);
    for (int i = 0; i <= 4096; i++) {
        float r = (float)i / 4096.0f;
        g_enc[i] = (int32_t)lroundf(fminf(srgb_encode(r * r), 1.0f) * 255.0f);
    }
    for (int i = 0; i < 12 * FALL_STEPS + 2; i++) g_fall[i] = 0.5f * (1.0f - poly_erf((float)i / (float)FALL_STEPS - 6.0f));
    return TRUE;
}

static inline float half_to_float(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16, exp = (h >> 10) & 31u, man = h & 1023u, bits;
    if (exp == 0u) {
        float v = (float)man * 5.9604644775390625e-8f;
        return sign ? -v : v;
    }
    bits = sign | (exp == 31u ? 0x7F800000u | (man << 13) : ((exp + 112u) << 23) | (man << 13));
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
static inline V4 h4(const void *p) {
    uint16_t h[4];
    memcpy(h, p, 8);
    return (V4){ half_to_float(h[0]), half_to_float(h[1]), half_to_float(h[2]), half_to_float(h[3]) };
}
static inline V2 h2(const void *p) {
    uint16_t h[2];
    memcpy(h, p, 4);
    return (V2){ half_to_float(h[0]), half_to_float(h[1]) };
}
static inline V4 f4(const void *p) { V4 v; memcpy(&v, p, 16); return v; }
static inline V2 f2(const void *p) { V2 v; memcpy(&v, p, 8); return v; }

static inline float sat(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static inline float mn(float a, float b) { return a < b ? a : b; }
static inline float mx(float a, float b) { return a > b ? a : b; }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float sstep(float a, float b, float x) { float t = sat((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
static inline float len2(float x, float y) { return sqrtf(x * x + y * y); }
static inline float cross2(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
static inline V2 sub(V2 a, V2 b) { return (V2){ a.x - b.x, a.y - b.y }; }
static inline float dot2(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }

static float clip_coverage(const ClipRect *cr, float px, float py, float aa) {
    V4 c = f4(&cr->rect), r = f4(&cr->radii);
    if (c.x == 0.0f && c.y == 0.0f && c.z == 0.0f && c.w == 0.0f) return 1.0f;
    float x0 = c.x, y0 = c.y, x1 = c.x + c.z, y1 = c.y + c.w;
    if (!(c.z > 0.0f && c.w > 0.0f && c.z < 1e9f && c.w < 1e9f) || !(px >= x0 && px <= x1 && py >= y0 && py <= y1)) return 0.0f;
    float tl = (r.x > 0.01f && r.x < 1e9f) ? r.x : 0.0f, tr = (r.y > 0.01f && r.y < 1e9f) ? r.y : 0.0f;
    float br = (r.z > 0.01f && r.z < 1e9f) ? r.z : 0.0f, bl = (r.w > 0.01f && r.w < 1e9f) ? r.w : 0.0f;
    if (mx(mx(tl, tr), mx(br, bl)) <= 0.01f) return 1.0f;
    float qx = mx(x0 - px, px - x1), qy = mx(y0 - py, py - y1);
    float d = len2(mx(qx, 0.0f), mx(qy, 0.0f)) + mn(mx(qx, qy), 0.0f);
    if (tl > 0.0f && px < x0 + tl && py < y0 + tl) d = mx(d, len2(px - (x0 + tl), py - (y0 + tl)) - tl);
    if (tr > 0.0f && px > x1 - tr && py < y0 + tr) d = mx(d, len2(px - (x1 - tr), py - (y0 + tr)) - tr);
    if (br > 0.0f && px > x1 - br && py > y1 - br) d = mx(d, len2(px - (x1 - br), py - (y1 - br)) - br);
    if (bl > 0.0f && px < x0 + bl && py > y1 - bl) d = mx(d, len2(px - (x0 + bl), py - (y1 - bl)) - bl);
    return sat(0.5f - d / (2.0f * aa));
}

static float poly_erf(float x) {
    float a = fabsf(x), t = 1.0f / (1.0f + 0.3275911f * a);
    float y = 1.0f - (((((1.061405429f * t - 1.453152027f) * t) + 1.421413741f) * t - 0.284496736f) * t + 0.254829592f) * t * expf(-a * a);
    return x < 0.0f ? -y : (x > 0.0f ? y : 0.0f);
}

static float shadow_box(float px, float py, float hx, float hy, float r, float sigma, bool sharp) {
    float s = mx(sigma * 0.5f, 0.5f), inv_s = 1.0f / (1.41421356f * s), qx = fabsf(px), qy = fabsf(py);
    if (sharp) {
        float gx = 0.5f * (poly_erf((hx - qx) * inv_s) + poly_erf((hx + qx) * inv_s));
        float gy = 0.5f * (poly_erf((hy - qy) * inv_s) + poly_erf((hy + qy) * inv_s));
        return sat(gx * gy);
    }
    float rad = mn(mx(r, 0.0f), mn(hx, hy)), ax = qx - (hx - rad), ay = qy - (hy - rad);
    float d = len2(mx(ax, 0.0f), mx(ay, 0.0f)) + mn(mx(ax, ay), 0.0f) - rad;
    float base = 0.5f * (1.0f - poly_erf(d * inv_s));
    float delta = 3.0f * s * s / (2.0f * mx(rad, 1e-3f));
    float w = 0.0f;
    if (ax > 0.0f && ay > 0.0f) w = 1.0f;
    else if (ay > 0.0f) w = sat(0.5f + ax * (0.5f / s));
    else if (ax > 0.0f) w = sat(0.5f + ay * (0.5f / s));
    if (w <= 0.0f) return sat(base);
    float arc = 0.6666667f * base + 0.3333333f * (0.5f * (1.0f - poly_erf((d + delta) * inv_s)));
    return sat(mixf(base, arc, w));
}

static float sdf_rrect(float px, float py, float hx, float hy, float r, bool squircle) {
    float mh = mn(hx, hy), rad = mn(r, mh), qx = fabsf(px) - (hx - rad), qy = fabsf(py) - (hy - rad);
    float ox = mx(qx, 0.0f), oy = mx(qy, 0.0f), outer;
    if (squircle && rad > 1.5f && rad < mh * 0.95f && ox > 0.0f && oy > 0.0f) {
        float e = mixf(2.7f, 2.0f, sstep(0.55f, 0.95f, rad / mx(mh, 1e-4f)));
        outer = powf(powf(ox / rad, e) + powf(oy / rad, e), 1.0f / e) * rad;
    } else {
        outer = len2(ox, oy);
    }
    return outer + mn(mx(qx, qy), 0.0f) - rad;
}

static float corner_radius(float px, float py, V4 r) {
    float a = px > 0.0f ? r.y : r.x, b = px > 0.0f ? r.z : r.w;
    return mx(py > 0.0f ? b : a, 0.0f);
}

static float shadow_radius(float px, float py, V4 r, float sigma) {
    float s = mx(sigma * 0.5f, 0.5f), tx = sstep(-s, s, px), ty = sstep(-s, s, py);
    return mixf(mixf(mx(r.x, 0.0f), mx(r.y, 0.0f), tx), mixf(mx(r.w, 0.0f), mx(r.z, 0.0f), tx), ty);
}

// How far the noise moves a channel, from its colour before it was multiplied by its opacity.
static inline float dither_step(float v) { return mn(2.27488f * powf(mx(v, 0.0031308f), 7.0f / 12.0f), 1.0f); }

static V4 dither(int x, int y, V4 c) {
    float fx = (float)x + 0.5f, fy = (float)y + 0.5f, a = fx * 0.06711056f + fy * 0.00583715f;
    a -= floorf(a);
    a *= 52.9829189f;
    a -= floorf(a);
    float d = (a - 0.5f) / 255.0f, ia = 1.0f / mx(c.w, 1e-6f);
#define DITHER(v) mx(v + d * dither_step(v * ia) * c.w, 0.0f)
    return (V4){ DITHER(c.x), DITHER(c.y), DITHER(c.z), c.w };
#undef DITHER
}

// A quad with its packed fields opened once.
typedef struct Quad {
    V4 rect, r4, fill, border, ink, shadow;
    float hx, hy, cx, cy, max_rad, aa;
    uint32_t kind, flags;
    const ClipRect *clip;
} Quad;

static const V4 k_none = { 0.0f, 0.0f, 0.0f, 0.0f };

// quad_fs without the hard clip, which the instance's pixel box already applies.
static V4 quad_px(const Quad *q, int ix, int iy, float x, float y) {
    float cc = q->clip ? clip_coverage(q->clip, x, y, q->aa) : 1.0f;
    if (cc <= 0.0005f) return k_none;
    float px = x - q->cx, py = y - q->cy, aa2 = 2.0f * q->aa;
    float d = sdf_rrect(px, py, q->hx, q->hy, corner_radius(px, py, q->r4), (q->flags & 1u) != 0u);
    float cov = sat(0.5f - d / aa2);
    if (q->max_rad <= 0.01f) cov = (fabsf(px) <= q->hx && fabsf(py) <= q->hy) ? 1.0f : 0.0f;
    V4 fill = q->fill;
    if (q->kind == 1u) return (V4){ 0.0f, 0.0f, 0.0f, cov * cc };
    if (q->kind == 4u) {
        float ux = px / mx(q->hx, 1e-4f), uy = py / mx(q->hy, 1e-4f), d2 = ux * ux + uy * uy;
        if (d2 >= 1.0f) return k_none;
        float sigma = q->shadow.x > 0.01f ? q->shadow.x : 0.45f, k = 0.5f / (sigma * sigma), edge = expf(-k);
        float f = sat((expf(-k * d2) - edge) / mx(1.0f - edge, 1e-5f)) * (1.0f - d2) * cc;
        V4 o = { fill.x * f, fill.y * f, fill.z * f, fill.w * f };
        return o.w <= 0.0005f ? k_none : dither(ix, iy, o);
    }
    if (q->kind == 2u || q->kind == 3u) {
        if (cov <= 0.0005f) return k_none;
        V4 rim = q->border, lit = q->shadow, ri = q->ink;
        bool pill = q->kind == 3u;
        float kk = mx(q->max_rad * 1.25f, 12.0f), kx = mn(kk, mx(q->hx * 0.85f, 2.0f)), ky = mn(kk, mx(q->hy * 0.85f, 2.0f));
        float nx = expf(-mx(q->hx - px, 0.0f) / kx) - expf(-mx(q->hx + px, 0.0f) / kx);
        float ny = expf(-mx(q->hy - py, 0.0f) / ky) - expf(-mx(q->hy + py, 0.0f) / ky);
        float inv = 1.0f / sqrtf(nx * nx + ny * ny + 0.015f);
        nx *= inv;
        ny *= inv;
        float top = sat(-ny), bot = sat(ny), dn = 1.0f / sqrtf(0.65f * 0.65f + 0.76f * 0.76f);
        float tl = powf(sat((nx * -0.65f + ny * -0.76f) * dn), 2.1f), br = powf(sat((nx * 0.65f + ny * 0.76f) * dn), 2.4f);
        float hr = 1.0f, hg = 1.0f, hb = 1.0f;
        if (ri.w > 0.0005f) {
            float ur = sat(ri.x / ri.w), ug = sat(ri.y / ri.w), ub = sat(ri.z / ri.w), m = mx(mx(ur, ug), mx(ub, 0.001f));
            hr = ur / m;
            hg = ug / m;
            hb = ub / m;
        }
        V4 col = { fill.x * cov, fill.y * cov, fill.z * cov, fill.w * cov };
        if (lit.z > 0.0005f) {
            float span = mn(mx(q->rect.w, 1.0f) / 5.2f, 6.0f), sheen = expf(-mx(y - q->rect.y, 0.0f) / span) * lit.z * cov;
            col = (V4){ col.x + hr * sheen, col.y + hg * sheen, col.z + hb * sheen, sat(col.w + sheen * 0.4f) };
        }
        if (rim.z > 0.0005f) {
            float fres = expf(-mx(-d, 0.0f) / (mx(rim.y, 1.0f) * 0.36f)) * cov;
            float dir = pill ? (0.45f + 0.65f * top) : (0.72f + 0.28f * top + 0.14f * bot + lit.y * (0.25f * tl + 0.18f * br));
            float g = fres * rim.z * dir, ga = mn(mx(g * 0.82f, 0.0f), 0.88f), k = 1.0f - ga;
            col = (V4){ hr * g + col.x * k, hg * g + col.y * k, hb * g + col.z * k, ga + col.w * k };
        }
        float ring = sat(cov - sat(0.5f - (d + mx(rim.x, 0.5f)) / aa2));
        if (ring > 0.0005f && ri.w > 0.0005f) {
            float w = pill ? (0.30f + 0.85f * top) : (0.45f + 0.55f * top + 0.25f * bot + lit.x * (0.35f * tl + 0.22f * br));
            V4 bc = { ri.x * ring * w, ri.y * ring * w, ri.z * ring * w, ri.w * ring * w };
            if ((q->flags & 16u) == 0u && rim.w > 0.0005f) {
                float prism = rim.w * ring * (0.35f + 0.65f * (tl + br)) * 0.35f;
                bc.x += sat(-nx) * prism;
                bc.y += sat(fabsf(ny)) * 0.5f * prism;
                bc.z += sat(nx) * prism;
            }
            float k = 1.0f - sat(bc.w);
            col = (V4){ bc.x + col.x * k, bc.y + col.y * k, bc.z + col.z * k, bc.w + col.w * k };
        }
        col = (V4){ col.x * cc, col.y * cc, col.z * cc, col.w * cc };
        return col.w <= 0.0005f ? k_none : dither(ix, iy, col);
    }
    if (q->kind == 5u) {
        if (cov <= 0.0005f) return k_none;
        float t = q->shadow.x > 0.5f ? sat((y - q->rect.y) / mx(q->rect.w, 1.0f)) : sat((x - q->rect.x) / mx(q->rect.z, 1.0f));
        float ra = 0.0f;
        if (q->border.x > 0.01f && q->shadow.y > 0.001f) ra = sat(q->shadow.y * sat(cov - sat(0.5f - (d + q->border.x) / aa2)));
        float k = mx(cov - ra, 0.0f);
        V4 o = { (ra + mixf(fill.x, q->ink.x, t) * k) * cc, (ra + mixf(fill.y, q->ink.y, t) * k) * cc,
                 (ra + mixf(fill.z, q->ink.z, t) * k) * cc, (ra + mixf(fill.w, q->ink.w, t) * k) * cc };
        return o.w <= 0.0005f ? k_none : dither(ix, iy, o);
    }
    if (q->kind != 0u) return k_none;
    float sh = 0.0f;
    bool has_shadow = q->shadow.x > 0.01f && q->shadow.w > 0.001f && cov < 1.0f;
    if (has_shadow) {
        float sy = py - q->shadow.y;
        sh = shadow_box(px, sy, q->hx, q->hy, shadow_radius(px, sy, q->r4, q->shadow.x), q->shadow.x, q->max_rad <= 0.01f) * q->shadow.w;
    }
    V4 bc = k_none;
    if (q->border.x > 0.01f && q->ink.w > 0.001f) {
        float b = sat(cov - sat(0.5f - (d + q->border.x) / aa2));
        bc = (V4){ q->ink.x * b, q->ink.y * b, q->ink.z * b, q->ink.w * b };
    }
    float k = mx(cov - bc.w, 0.0f);
    V4 o = { (bc.x + fill.x * k) * cc, (bc.y + fill.y * k) * cc, (bc.z + fill.z * k) * cc, (bc.w + fill.w * k + sh * (1.0f - cov)) * cc };
    if (o.w <= 0.0005f) return k_none;
    return has_shadow ? dither(ix, iy, o) : o;
}

static float tri_edge(float d, V2 e, float sgn, float aa, bool sharp) {
    if (!sharp) return sat(0.5f + d / (2.0f * aa));
    float dx = e.x * sgn, dy = e.y * sgn;
    bool tl = dy < 0.0f || (dy == 0.0f && dx > 0.0f);
    return (d > 0.0f || (d == 0.0f && tl)) ? 1.0f : 0.0f;
}

static V4 tri_px(const TriInst *t, const ClipRect *clip, float aa, int ix, int iy, float x, float y) {
    float cc = clip ? clip_coverage(clip, x, y, aa) : 1.0f;
    if (cc <= 0.0005f) return k_none;
    V2 a = f2(&t->a), b = f2(&t->b), c = f2(&t->c), p = { x, y }, e0 = sub(b, a), e1 = sub(c, b), e2 = sub(a, c);
    float area2 = cross2(e0, sub(c, a));
    if (fabsf(area2) < 1e-5f) return k_none;
    float sgn = area2 >= 0.0f ? 1.0f : -1.0f;
    uint32_t fl = t->meta[1];
    float c0 = tri_edge(sgn * cross2(e0, sub(p, a)) / mx(len2(e0.x, e0.y), 1e-5f), e0, sgn, aa, (fl & 8u) != 0u);
    float c1 = tri_edge(sgn * cross2(e1, sub(p, b)) / mx(len2(e1.x, e1.y), 1e-5f), e1, sgn, aa, (fl & 16u) != 0u);
    float c2 = tri_edge(sgn * cross2(e2, sub(p, c)) / mx(len2(e2.x, e2.y), 1e-5f), e2, sgn, aa, (fl & 32u) != 0u);
    float cov = mn(c0, mn(c1, c2)) * cc;
    if (cov <= 0.0005f) return k_none;
    float wa = cross2(e1, sub(p, b)) / area2, wc = cross2(e0, sub(p, a)) / area2, wb = 1.0f - wa - wc;
    wa = mx(wa, 0.0f);
    wb = mx(wb, 0.0f);
    wc = mx(wc, 0.0f);
    float k = cov / mx(wa + wb + wc, 1e-6f);
    V4 ia = h4(&t->ink_a), ib = h4(&t->ink_b), ic = h4(&t->ink_c);
    V4 o = { (ia.x * wa + ib.x * wb + ic.x * wc) * k, (ia.y * wa + ib.y * wb + ic.y * wc) * k,
             (ia.z * wa + ib.z * wb + ic.z * wc) * k, (ia.w * wa + ib.w * wb + ic.w * wc) * k };
    if (o.w <= 0.0005f) return k_none;
    bool flat = memcmp(&t->ink_a, &t->ink_b, 8) == 0 && memcmp(&t->ink_a, &t->ink_c, 8) == 0;
    return flat ? o : dither(ix, iy, o);
}

static V2 bez(V2 a, V2 b, V2 c, float t) {
    float m = 1.0f - t;
    return (V2){ m * m * a.x + 2.0f * m * t * b.x + t * t * c.x, m * m * a.y + 2.0f * m * t * b.y + t * t * c.y };
}
static float bez_t(V2 p, V2 a, V2 b, V2 c) {
    float t = 0.5f;
    for (int i = 0; i < 5; i++) {
        float m = 1.0f - t;
        V2 db = { 2.0f * m * (b.x - a.x) + 2.0f * t * (c.x - b.x), 2.0f * m * (b.y - a.y) + 2.0f * t * (c.y - b.y) };
        t = sat(t - dot2(sub(bez(a, b, c, t), p), db) / (dot2(db, db) + 1e-5f));
    }
    return t;
}
static float bez_speed(float x, float d2, float eps) {
    float r = sqrtf(x * x + d2), sg = x < 0.0f ? -1.0f : (x > 0.0f ? 1.0f : 0.0f);
    float lt = d2 > eps ? d2 * sg * logf(mx((fabsf(x) + r) / sqrtf(d2), 1.0f)) : 0.0f;
    return 0.5f * (x * r + lt);
}
static float bez_len(V2 a, V2 b, float t) {
    float c2 = dot2(a, a), a2 = dot2(b, b);
    if (a2 <= 1e-4f * c2) return t * len2(a.x + 0.5f * t * b.x, a.y + 0.5f * t * b.y);
    float sa = sqrtf(a2), u0 = dot2(a, b) / sa, u1 = u0 + sa * t, d2 = mx(c2 - u0 * u0, 0.0f), eps = 1e-10f * mx(c2, a2);
    return mx((bez_speed(u1, d2, eps) - bez_speed(u0, d2, eps)) / sa, 0.0f);
}
static float bez_t_for(V2 a, V2 b, float total, float target) {
    if (target <= 0.0f || target >= 1.0f || total <= 1e-6f) return target;
    float goal = target * total, lo = 0.0f, hi = 1.0f, t = target;
    for (int i = 0; i < 6; i++) {
        float err = bez_len(a, b, t) - goal;
        if (fabsf(err) <= 1e-5f * total) return t;
        if (err < 0.0f) lo = t; else hi = t;
        float spd = len2(a.x + t * b.x, a.y + t * b.y), mid = 0.5f * (lo + hi), cand = spd > 1e-5f ? t - err / spd : mid;
        t = (cand > lo && cand < hi) ? cand : mid;
    }
    return t;
}

// What stroke_fs works out per pixel but is the same for the whole stroke.
typedef struct Stroke {
    V4 ctrl, end_w, arc, ink;
    V2 p0, p1, p2, ba, bb, e0, e1;
    float aa, clip_aa, total, period;
    uint32_t flags, duty;
    bool is_arc, dashed, arc_len;
    const ClipRect *clip;
    float scale;
} Stroke;

static Stroke stroke_open(const StrokeInst *s, const ClipRect *clip, float scale) {
    Stroke o = { .ctrl = f4(&s->ctrl), .end_w = f4(&s->end_w), .arc = h4(&s->arc), .ink = h4(&s->ink), .clip = clip, .scale = scale };
    o.aa = 0.75f / mx(scale, 1.0f);
    o.clip_aa = 0.5f / mx(scale, 1.0f);
    o.flags = s->meta[2];
    o.duty = s->meta[1];
    o.period = o.arc.w;
    o.dashed = (o.flags & 16u) != 0u && o.period > 0.01f;
    o.is_arc = s->meta[3] == 2u;
    o.p0 = (V2){ o.ctrl.x, o.ctrl.y };
    o.p1 = (V2){ o.ctrl.z, o.ctrl.w };
    o.p2 = (V2){ o.end_w.x, o.end_w.y };
    float s0 = o.arc.x, s1 = o.arc.y;
    if (!o.is_arc && (s0 > 0.0f || s1 < 1.0f || o.arc.z > 0.01f || o.dashed)) {
        o.ba = sub(o.p1, o.p0);
        o.bb = (V2){ o.p0.x - 2.0f * o.p1.x + o.p2.x, o.p0.y - 2.0f * o.p1.y + o.p2.y };
        if (dot2(o.bb, o.bb) > 1e-4f * dot2(o.ba, o.ba)) {
            o.total = bez_len(o.ba, o.bb, 1.0f);
            o.arc_len = o.total > 1e-6f;
        }
    }
    if ((o.flags & 1u) != 0u) {
        if (o.is_arc) {
            float r = o.end_w.x, a0 = o.ctrl.z, sw = o.ctrl.w - a0;
            o.e0 = (V2){ o.p0.x + r * cosf(a0 + sw * s0), o.p0.y + r * sinf(a0 + sw * s0) };
            o.e1 = (V2){ o.p0.x + r * cosf(a0 + sw * s1), o.p0.y + r * sinf(a0 + sw * s1) };
        } else {
            o.e0 = bez(o.p0, o.p1, o.p2, o.arc_len ? bez_t_for(o.ba, o.bb, o.total, s0) : s0);
            o.e1 = bez(o.p0, o.p1, o.p2, o.arc_len ? bez_t_for(o.ba, o.bb, o.total, s1) : s1);
        }
    }
    return o;
}

static V4 stroke_px(const Stroke *s, int ix, int iy, float x, float y) {
    float cc = s->clip ? clip_coverage(s->clip, x, y, s->clip_aa) : 1.0f;
    if (cc <= 0.0005f) return k_none;
    V2 p = { x, y };
    float hw = s->end_w.z, len = s->end_w.w, s0 = s->arc.x, s1 = s->arc.y, feather = s->arc.z, aa = s->aa, d, t;
    if (s->is_arc) {
        V2 v = sub(p, s->p0);
        float a0 = s->ctrl.z, sweep = s->ctrl.w - a0, l = len2(v.x, v.y);
        d = fabsf(l - s->end_w.x);
        if (d > hw + aa) return k_none;
        float rel = fmodf((l * l >= 1e-12f ? atan2f(v.y, v.x) : a0) - a0, 6.2831853f);
        if (sweep >= 0.0f) { if (rel < 0.0f) rel += 6.2831853f; } else if (rel > 0.0f) rel -= 6.2831853f;
        t = sweep == 0.0f ? 0.0f : rel / sweep;
    } else {
        t = bez_t(p, s->p0, s->p1, s->p2);
        V2 q = sub(p, bez(s->p0, s->p1, s->p2, t));
        d = len2(q.x, q.y);
    }
    float raw = t;
    if (s->arc_len) t = raw <= 0.0f ? 0.0f : (raw >= 1.0f ? 1.0f : sat(bez_len(s->ba, s->bb, raw) / s->total));
    if ((s->flags & 1u) != 0u) {
        float d0 = len2(p.x - s->e0.x, p.y - s->e0.y), d1 = len2(p.x - s->e1.x, p.y - s->e1.y), cap = mn(d0, d1);
        if (t < s0 || t > s1) {
            if (cap > hw + aa) return k_none;
            d = cap;
            t = d0 <= d1 ? s0 : s1;
        } else {
            d = mn(d, cap);
        }
    } else {
        if (t < s0 || t > s1) return k_none;
        if (!s->is_arc) {
            if (s0 <= 0.0f && raw <= 0.0f) {
                V2 g = sub(s->p1, s->p0);
                if (dot2(g, g) < 1e-8f) g = sub(s->p2, s->p0);
                if (dot2(sub(p, s->p0), g) < 0.0f) return k_none;
            }
            if (s1 >= 1.0f && raw >= 1.0f) {
                V2 g = sub(s->p2, s->p1);
                if (dot2(g, g) < 1e-8f) g = sub(s->p2, s->p0);
                if (dot2(sub(p, s->p2), g) > 0.0f) return k_none;
            }
        }
    }
    float cov = sat((hw + 0.5f * aa - d) / mx(aa, 1e-4f)) * cc;
    if (cov <= 0.002f) return k_none;
    if (feather > 0.01f) {
        float f = sat((t - s0) * mx(len * s->scale, 1e-3f) / feather);
        cov *= f * f;
    }
    if (s->dashed) {
        float v = t * len / s->period;
        if (v - floorf(v) > (float)s->duty / 255.0f) return k_none;
    }
    V4 o = { s->ink.x * cov, s->ink.y * cov, s->ink.z * cov, s->ink.w * cov };
    if (o.w <= 0.0005f) return k_none;
    return feather > 0.01f ? dither(ix, iy, o) : o;
}

static float text_cov(float a, float ink_lin, float ink_srgb, float bg_srgb) {
    float bg = srgb_decode(bg_srgb), den = ink_lin - bg;
    if (fabsf(den) < 0.02f) return a;
    return sat((srgb_decode(mixf(bg_srgb, ink_srgb, a)) - bg) / den);
}

// Coverage a text colour ends up with for each atlas value.
typedef struct TextRamp { uint32_t key, pol; float v[257]; } TextRamp;

static const float *text_ramp(TextRamp *cache, uint32_t *next, float lum, uint32_t pol) {
    uint32_t key;
    memcpy(&key, &lum, 4);
    for (uint32_t i = 0u; i < 8u; i++) if (cache[i].pol == pol + 1u && cache[i].key == key) return cache[i].v;
    TextRamp *r = &cache[(*next)++ & 7u];
    r->key = key;
    r->pol = pol + 1u;
    float ink = srgb_encode(lum), t = sstep(0.35f, 0.65f, ink);
    for (int i = 0; i < 256; i++) {
        float a = (float)i / 255.0f;
        r->v[i] = pol == 1u ? text_cov(a, lum, ink, 0.94f) : pol == 2u ? text_cov(a, lum, ink, 0.06f)
                : mixf(text_cov(a, lum, ink, 0.94f), text_cov(a, lum, ink, 0.06f), t);
    }
    r->v[256] = r->v[255];
    return r->v;
}

// The tile being drawn: linear light, one plane per colour, rows TILE apart.
typedef struct Tile {
    _Alignas(32) float r[TILE_PX + 8], g[TILE_PX + 8], b[TILE_PX + 8];
    TextRamp ramps[8];
    uint32_t ramp_next;
} Tile;

static inline void put(Tile *t, int at, V4 c) {
    float k = 1.0f - c.w;
    t->r[at] = c.x + t->r[at] * k;
    t->g[at] = c.y + t->g[at] * k;
    t->b[at] = c.z + t->b[at] * k;
}

// Blends one colour over n pixels from `at`.
static void put_run(Tile *t, int at, int n, V4 c) {
    float k = 1.0f - c.w;
    if (k <= 0.0f) {
        for (int i = 0; i < n; i++) { t->r[at + i] = c.x; t->g[at + i] = c.y; t->b[at + i] = c.z; }
        return;
    }
    for (int i = 0; i < n; i++) {
        t->r[at + i] = c.x + t->r[at + i] * k;
        t->g[at + i] = c.y + t->g[at + i] * k;
        t->b[at + i] = c.z + t->b[at + i] * k;
    }
}

// Largest pixel box inside which a rounded clip or rectangle covers everything.
static void inner_box(V4 rect, float inset, float to_x, float to_y, int out[4]) {
    out[0] = (int)ceilf((rect.x + inset) * to_x);
    out[1] = (int)ceilf((rect.y + inset) * to_y);
    out[2] = (int)floorf((rect.x + rect.z - inset) * to_x);
    out[3] = (int)floorf((rect.y + rect.w - inset) * to_y);
}

static Quad quad_open(const UiSoftFrame *f, const QuadInst *i) {
    Quad q = { .rect = f4(&i->rect), .r4 = h4(&i->radii), .fill = h4(&i->fill), .border = h4(&i->border), .ink = h4(&i->second_ink), .shadow = h4(&i->shadow) };
    q.hx = q.rect.z * 0.5f;
    q.hy = q.rect.w * 0.5f;
    q.cx = q.rect.x + q.hx;
    q.cy = q.rect.y + q.hy;
    q.max_rad = mx(mx(q.r4.x, q.r4.y), mx(q.r4.z, q.r4.w));
    q.aa = 0.5f / mx(f->scale, 1.0f);
    q.kind = i->kind;
    q.flags = i->flags;
    q.clip = (i->flags & 32u) != 0u ? &f->clips[i->flags >> 16u] : NULL;
    return q;
}

// Cuts `span` to the pixels of a row that lie at least `inset` points inside a rounded rectangle.
static void row_span(V4 rect, float radius, float inset, float py, float to_x, int span[2]) {
    float deep = mn(py - rect.y, rect.y + rect.w - py), in = inset;
    if (deep < inset) { span[1] = span[0]; return; }
    if (deep < radius) {
        float r = radius - inset, k = radius - deep;
        if (k >= r) { span[1] = span[0]; return; }
        in = radius - sqrtf(r * r - k * k);
    }
    int a = (int)ceilf((rect.x + in) * to_x - 0.5f), b = (int)floorf((rect.x + rect.z - in) * to_x - 0.5f) + 1;
    if (span[0] < a) span[0] = a;
    if (span[1] > b) span[1] = b;
    if (span[1] < span[0]) span[1] = span[0];
}

// The same for a clip, which leaves every pixel alone when it is empty.
static void clip_span(const ClipRect *clip, float py, float to_x, int span[2]) {
    if (!clip) return;
    V4 c = f4(&clip->rect), r = f4(&clip->radii);
    if (c.x == 0.0f && c.y == 0.0f && c.z == 0.0f && c.w == 0.0f) return;
    float round = mx(mx(r.x, r.y), mx(r.z, r.w));
    row_span(c, round > 0.01f ? round : 0.0f, round > 0.01f ? 1.0f : 0.0f, py, to_x, span);
}

// The noise of `dither` for eight pixels of a row, from -0.5 to 0.5.
static inline __m256 noise8(__m256 x, float y) {
    __m256 a = _mm256_fmadd_ps(x, _mm256_set1_ps(0.06711056f), _mm256_set1_ps(y * 0.00583715f));
    a = _mm256_mul_ps(_mm256_sub_ps(a, _mm256_floor_ps(a)), _mm256_set1_ps(52.9829189f));
    return _mm256_sub_ps(_mm256_sub_ps(a, _mm256_floor_ps(a)), _mm256_set1_ps(0.5f));
}

// Lays eight pixels, or the first `n`, over a row. The planes are padded, so reading past it is fine.
static inline void put8(Tile *t, int at, int n, __m256 r, __m256 g, __m256 b, __m256 alpha) {
    const __m256 lane = _mm256_setr_ps(0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f), zero = _mm256_setzero_ps();
    const __m256i in = _mm256_castps_si256(_mm256_cmp_ps(lane, _mm256_set1_ps((float)n), _CMP_LT_OQ));
    const __m256 keep = _mm256_sub_ps(_mm256_set1_ps(1.0f), alpha);
    _mm256_maskstore_ps(&t->r[at], in, _mm256_fmadd_ps(_mm256_loadu_ps(&t->r[at]), keep, _mm256_max_ps(r, zero)));
    _mm256_maskstore_ps(&t->g[at], in, _mm256_fmadd_ps(_mm256_loadu_ps(&t->g[at]), keep, _mm256_max_ps(g, zero)));
    _mm256_maskstore_ps(&t->b[at], in, _mm256_fmadd_ps(_mm256_loadu_ps(&t->b[at]), keep, _mm256_max_ps(b, zero)));
}

static inline __m256 pixels8(int x) {
    return _mm256_add_ps(_mm256_set1_ps((float)x + 0.5f), _mm256_setr_ps(0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f));
}

// One colour with noise over part of a row: what a vertical gradient is.
static void put_noise(Tile *t, int at, int a, int b, int y, V4 c) {
    if (c.w <= 0.0005f) return;
    const float ia = 1.0f / mx(c.w, 1e-6f), unit = c.w / 255.0f;
    const __m256 r = _mm256_set1_ps(c.x), g = _mm256_set1_ps(c.y), l = _mm256_set1_ps(c.z), alpha = _mm256_set1_ps(c.w);
    const __m256 sr = _mm256_set1_ps(dither_step(c.x * ia) * unit), sg = _mm256_set1_ps(dither_step(c.y * ia) * unit), sl = _mm256_set1_ps(dither_step(c.z * ia) * unit);
    for (int x = a; x < b; x += 8) {
        __m256 d = noise8(pixels8(x), (float)y + 0.5f);
        put8(t, at + x, b - x, _mm256_fmadd_ps(d, sr, r), _mm256_fmadd_ps(d, sg, g), _mm256_fmadd_ps(d, sl, l), alpha);
    }
}

static inline __m256 fall8(__m256 widths) {
    const __m256 top = _mm256_set1_ps(12.0f * FALL_STEPS);
    __m256 at = _mm256_mul_ps(_mm256_add_ps(widths, _mm256_set1_ps(6.0f)), _mm256_set1_ps((float)FALL_STEPS));
    at = _mm256_min_ps(_mm256_max_ps(at, _mm256_setzero_ps()), top);
    __m256 fl = _mm256_floor_ps(at);
    __m256i i = _mm256_cvtps_epi32(fl);
    __m256 lo = _mm256_i32gather_ps(g_fall, i, 4), hi = _mm256_i32gather_ps(g_fall + 1, i, 4);
    return _mm256_fmadd_ps(_mm256_sub_ps(hi, lo), _mm256_sub_ps(at, fl), lo);
}

// shadow_box over part of a row outside a rectangle whose corners are all alike.
static void put_shadow(const UiSoft *s, Tile *t, const Quad *q, int at, int a, int b, int y, float py) {
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), half = _mm256_set1_ps(0.5f), sign = _mm256_set1_ps(-0.0f);
    const float sigma = mx(q->shadow.x * 0.5f, 0.5f), inv = 1.0f / (1.41421356f * sigma), rad = mn(q->max_rad, mn(q->hx, q->hy));
    const float ays = fabsf(py - q->cy - q->shadow.y) - (q->hy - rad), step = dither_step(0.0f) / 255.0f;
    const __m256 ay = _mm256_set1_ps(ays), oy = _mm256_max_ps(ay, zero), slope = _mm256_set1_ps(0.5f / sigma), to_width = _mm256_set1_ps(inv);
    const __m256 delta = _mm256_set1_ps(3.0f * sigma * sigma / (2.0f * mx(rad, 1e-3f)));
    for (int x = a; x < b; x += 8) {
        __m256 xs = pixels8(x), px = _mm256_sub_ps(_mm256_mul_ps(xs, _mm256_set1_ps(s->to_pt_x)), _mm256_set1_ps(q->cx));
        __m256 ax = _mm256_sub_ps(_mm256_andnot_ps(sign, px), _mm256_set1_ps(q->hx - rad)), ox = _mm256_max_ps(ax, zero);
        __m256 d = _mm256_sqrt_ps(_mm256_fmadd_ps(ox, ox, _mm256_mul_ps(oy, oy)));
        d = _mm256_sub_ps(_mm256_add_ps(d, _mm256_min_ps(_mm256_max_ps(ax, ay), zero)), _mm256_set1_ps(rad));
        __m256 base = fall8(_mm256_mul_ps(d, to_width)), arc = fall8(_mm256_mul_ps(_mm256_add_ps(d, delta), to_width));
        // Weight of the corner: whole past both edges, fading along the longer way in.
        __m256 along = _mm256_blendv_ps(ay, ax, _mm256_cmp_ps(ay, zero, _CMP_GT_OQ));
        __m256 w = _mm256_min_ps(_mm256_max_ps(_mm256_fmadd_ps(along, slope, half), zero), one);
        w = _mm256_blendv_ps(w, one, _mm256_and_ps(_mm256_cmp_ps(ax, zero, _CMP_GT_OQ), _mm256_cmp_ps(ay, zero, _CMP_GT_OQ)));
        w = _mm256_and_ps(w, _mm256_or_ps(_mm256_cmp_ps(ax, zero, _CMP_GT_OQ), _mm256_cmp_ps(ay, zero, _CMP_GT_OQ)));
        __m256 mixed = _mm256_fmadd_ps(_mm256_mul_ps(_mm256_sub_ps(arc, base), _mm256_set1_ps(0.3333333f)), w, base);
        __m256 alpha = _mm256_mul_ps(_mm256_min_ps(_mm256_max_ps(mixed, zero), one), _mm256_set1_ps(q->shadow.w));
        alpha = _mm256_and_ps(alpha, _mm256_cmp_ps(alpha, _mm256_set1_ps(0.0005f), _CMP_GT_OQ));
        __m256 lift = _mm256_mul_ps(_mm256_mul_ps(noise8(xs, (float)y + 0.5f), _mm256_set1_ps(step)), alpha);
        put8(t, at + x, b - x, lift, lift, lift, alpha);
    }
}

static void draw_quad(const UiSoft *s, Tile *t, const Op *op, int tx, int ty, int x0, int y0, int x1, int y1) {
    const UiSoftFrame *f = s->frame;
    const Quad q = quad_open(f, &f->quads[op->index]);
    // Inside its edge a plain rectangle is one colour, and a vertical gradient is one per row. Outside
    // it there is only shadow. The pixel function is left for the edge and for the other kinds.
    const float to_x = 1.0f / s->to_pt_x, border = q.border.x > 0.01f ? q.border.x : 0.0f;
    const bool fades = q.kind == 5u && q.shadow.x > 0.5f, even = q.r4.x == q.r4.y && q.r4.x == q.r4.z && q.r4.x == q.r4.w;
    const float radius = q.max_rad > 0.01f ? mn(q.max_rad, mn(q.hx, q.hy)) : 0.0f, inset = radius > 0.0f || border > 0.0f ? border + 1.0f : 0.0f;
    const bool shadow = q.kind == 0u && q.shadow.x > 0.01f && q.shadow.w > 0.001f && radius > 0.0f && even;
    const int left = (int)floorf((q.rect.x - 1.0f) * to_x), right = (int)ceilf((q.rect.x + q.rect.z + 1.0f) * to_x);
    for (int y = y0; y < y1; y++) {
        float py = ((float)y + 0.5f) * s->to_pt_y;
        int row = (y - ty) * TILE - tx, open[2] = { x0, x1 };
        clip_span(q.clip, py, to_x, open);
        int in[2] = { open[0], open[0] };
        if (q.kind == 0u || fades) {
            in[1] = open[1];
            row_span(q.rect, radius, inset, py, to_x, in);
        }
        const bool beside = py < q.rect.y - 1.0f || py > q.rect.y + q.rect.w + 1.0f;
        for (int x = x0; x < x1;) {
            if (x == in[0] && in[1] > in[0]) {
                if (fades) {
                    float k = sat((py - q.rect.y) / mx(q.rect.w, 1.0f));
                    put_noise(t, row, x, in[1], y, (V4){ mixf(q.fill.x, q.ink.x, k), mixf(q.fill.y, q.ink.y, k), mixf(q.fill.z, q.ink.z, k), mixf(q.fill.w, q.ink.w, k) });
                } else if (q.fill.w > 0.0005f) {
                    put_run(t, row + x, in[1] - x, q.fill);
                }
                x = in[1];
                continue;
            }
            if (shadow && x >= open[0] && x < open[1] && (beside || x < left || x >= right)) {
                int end = !beside && x < left && left < open[1] ? left : open[1];
                put_shadow(s, t, &q, row, x, end, y, py);
                x = end;
                continue;
            }
            V4 c = quad_px(&q, x, y, ((float)x + 0.5f) * s->to_pt_x, py);
            if (c.w > 0.0f || c.x > 0.0f) put(t, row + x, c);
            x++;
        }
    }
}

static void draw_image(const UiSoft *s, Tile *t, const Op *op, int tx, int ty, int x0, int y0, int x1, int y1) {
    const UiSoftFrame *f = s->frame;
    const ImageInst *m = &f->imgs[op->index];
    const UiSoftImage *im = f->image(f->image_ctx, m->image);
    if (!im) return;
    V4 rect = f4(&m->rect), uv = f4(&m->uv), tint = h4(&m->tint);
    const ClipRect *clip = (m->flags & 32u) != 0u ? &f->clips[m->flags >> 16u] : NULL;
    float aa = 0.5f / mx(f->scale, 1.0f), w = (float)im->w, h = (float)im->h;
    const __m256 lane = _mm256_setr_ps(0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f), onef = _mm256_set1_ps(1.0f);
    // Texture column of a pixel centre: u = x * du + u_at.
    float du = s->to_pt_x * (uv.z - uv.x) / rect.z * w, u_at = ((0.5f * s->to_pt_x - rect.x) / rect.z * (uv.z - uv.x) + uv.x) * w - 0.5f;
    const __m256i u_max = _mm256_set1_epi32((int)im->w - 1), byte = _mm256_set1_epi32(255), izero = _mm256_setzero_si256();
    for (int y = y0; y < y1; y++) {
        float py = ((float)y + 0.5f) * s->to_pt_y;
        float v = mixf(uv.y, uv.w, (py - rect.y) / rect.w) * h - 0.5f, fv = floorf(v), down = v - fv;
        int v0 = (int)fv, v1 = v0 + 1;
        v0 = v0 < 0 ? 0 : (v0 >= (int)im->h ? (int)im->h - 1 : v0);
        v1 = v1 < 0 ? 0 : (v1 >= (int)im->h ? (int)im->h - 1 : v1);
        const int *r0 = (const int *)(const void *)(im->rgba + (size_t)v0 * im->w * 4u), *r1 = (const int *)(const void *)(im->rgba + (size_t)v1 * im->w * 4u);
        int full[2] = { x0, x1 };
        clip_span(clip, py, 1.0f / s->to_pt_x, full);
        int row = (y - ty) * TILE - tx;
        const __m256 dn = _mm256_set1_ps(down), up = _mm256_set1_ps(1.0f - down);
        for (int x = x0; x < x1; x += 8) {
            int n = x1 - x < 8 ? x1 - x : 8;
            __m256 u = _mm256_fmadd_ps(_mm256_add_ps(_mm256_set1_ps((float)x), lane), _mm256_set1_ps(du), _mm256_set1_ps(u_at));
            __m256 fu = _mm256_floor_ps(u), right = _mm256_sub_ps(u, fu), left = _mm256_sub_ps(onef, right);
            __m256i i0 = _mm256_cvtps_epi32(fu), i1 = _mm256_add_epi32(i0, _mm256_set1_epi32(1));
            i0 = _mm256_min_epi32(_mm256_max_epi32(i0, izero), u_max);
            i1 = _mm256_min_epi32(_mm256_max_epi32(i1, izero), u_max);
            __m256i ta = _mm256_i32gather_epi32(r0, i0, 4), tb = _mm256_i32gather_epi32(r0, i1, 4), tc = _mm256_i32gather_epi32(r1, i0, 4), td = _mm256_i32gather_epi32(r1, i1, 4);
            __m256 wa = _mm256_mul_ps(left, up), wb = _mm256_mul_ps(right, up), wc = _mm256_mul_ps(left, dn), wd = _mm256_mul_ps(right, dn);
#define SUM4(f) _mm256_fmadd_ps(f(ta), wa, _mm256_fmadd_ps(f(tb), wb, _mm256_fmadd_ps(f(tc), wc, _mm256_mul_ps(f(td), wd))))
#define LINEAR(shift) SUM4(LIN_##shift)
#define LIN_0(q) _mm256_i32gather_ps(g_dec, _mm256_and_si256(q, byte), 4)
#define LIN_8(q) _mm256_i32gather_ps(g_dec, _mm256_and_si256(_mm256_srli_epi32(q, 8), byte), 4)
#define LIN_16(q) _mm256_i32gather_ps(g_dec, _mm256_and_si256(_mm256_srli_epi32(q, 16), byte), 4)
#define ALPHA(q) _mm256_cvtepi32_ps(_mm256_srli_epi32(q, 24))
            __m256 al = _mm256_mul_ps(SUM4(ALPHA), _mm256_set1_ps(1.0f / 255.0f)), cc = onef;
            if (clip && !(x >= full[0] && x + n <= full[1])) {
                _Alignas(32) float cv[8] = { 0 };
                for (int i = 0; i < n; i++) cv[i] = clip_coverage(clip, ((float)(x + i) + 0.5f) * s->to_pt_x, py, aa);
                cc = _mm256_load_ps(cv);
            } else if (n < 8) {
                cc = _mm256_and_ps(onef, _mm256_cmp_ps(lane, _mm256_set1_ps((float)n), _CMP_LT_OQ));
            }
            __m256 k = _mm256_mul_ps(im->premul ? onef : al, cc), oa = _mm256_mul_ps(_mm256_mul_ps(al, cc), _mm256_set1_ps(tint.w));
            __m256 keep = _mm256_sub_ps(onef, oa);
            // The planes are padded, so the lanes past the edge read and write back what is there.
#define BLEND(plane, shift, tone) _mm256_storeu_ps(&t->plane[row + x], _mm256_fmadd_ps(_mm256_loadu_ps(&t->plane[row + x]), keep, _mm256_mul_ps(_mm256_mul_ps(LINEAR(shift), k), _mm256_set1_ps(tone))))
            BLEND(r, 0, tint.x);
            BLEND(g, 8, tint.y);
            BLEND(b, 16, tint.z);
#undef BLEND
#undef ALPHA
#undef LIN_0
#undef LIN_8
#undef LIN_16
#undef LINEAR
#undef SUM4
        }
    }
}

static void draw_glyph(const UiSoft *s, Tile *t, const Op *op, int tx, int ty, int x0, int y0, int x1, int y1) {
    const UiSoftFrame *f = s->frame;
    const GlyphInst *g = &f->glyphs[op->index];
    V2 pos = f2(&g->pos), size = h2(&g->size), uvp = h2(&g->uv_pos);
    V4 ink = h4(&g->color);
    float bx = floorf(pos.x), by = floorf(pos.y), fx = pos.x - bx, fy = pos.y - by, al = mx(ink.w, 1e-6f);
    float lum = sat((ink.x * 0.2126f + ink.y * 0.7152f + ink.z * 0.0722f) / al);
    const float *ramp = text_ramp(t->ramps, &t->ramp_next, lum, g->clip_ix >> 30u);
    uint32_t slot = g->clip_ix & 0xFFFFu, feather = (g->clip_ix >> 16u) & 0x3FFFu;
    const ClipRect *clip = slot < f->clip_count ? &f->clips[slot] : NULL;
    float aa = 0.5f / mx(f->scale, 1.0f), sx = f->scale * s->to_pt_x, sy = f->scale * s->to_pt_y;
    int u0 = (int)lroundf(uvp.x * (float)UI_ATLAS_DIM), v0 = (int)lroundf(uvp.y * (float)UI_ATLAS_DIM), gw = (int)size.x, gh = (int)size.y;
    bool shifted = fx > 0.0f || fy > 0.0f;
    for (int y = y0; y < y1; y++) {
        float cy = ((float)y + 0.5f) * sy - by, py = ((float)y + 0.5f) * s->to_pt_y;
        int v = (int)floorf(cy);
        int row = (y - ty) * TILE - tx;
        for (int x = x0; x < x1; x++) {
            int u = (int)floorf(((float)x + 0.5f) * sx - bx);
#define TEXEL(uu, vv) ((uu) >= 0 && (vv) >= 0 && (uu) < gw && (vv) < gh ? (float)f->atlas[(size_t)(v0 + (vv)) * UI_ATLAS_DIM + (size_t)(u0 + (uu))] : 0.0f)
            float cov = TEXEL(u, v);
            if (shifted) {
                cov = mixf(mixf(cov, TEXEL(u - 1, v), fx), mixf(TEXEL(u, v - 1), TEXEL(u - 1, v - 1), fx), fy);
            }
#undef TEXEL
            if (cov <= 0.51f) continue;
            int i = (int)cov;
            float k = ramp[i] + (ramp[i + 1] - ramp[i]) * (cov - (float)i);
            if (clip) {
                float cc = clip_coverage(clip, ((float)x + 0.5f) * s->to_pt_x, py, aa);
                if (cc <= 0.0005f) continue;
                if (feather != 0u) {
                    float top = clip->rect[1], h = clip->rect[3];
                    cc *= sat(mn(py - top, top + h - py) * (64.0f / (float)feather));
                }
                k *= cc;
            }
            if (k > 0.002f) put(t, row + x, (V4){ ink.x * k, ink.y * k, ink.z * k, ink.w * k });
        }
    }
}

static void draw_op(const UiSoft *s, Tile *t, const Op *op, int tx, int ty) {
    int x0 = op->x0 > tx ? op->x0 : tx, y0 = op->y0 > ty ? op->y0 : ty;
    int x1 = op->x1 < tx + TILE ? op->x1 : tx + TILE, y1 = op->y1 < ty + TILE ? op->y1 : ty + TILE;
    if (x1 <= x0 || y1 <= y0) return;
    const UiSoftFrame *f = s->frame;
    switch (op->kind) {
        case UI_SOFT_QUAD: draw_quad(s, t, op, tx, ty, x0, y0, x1, y1); return;
        case UI_SOFT_IMAGE: draw_image(s, t, op, tx, ty, x0, y0, x1, y1); return;
        case UI_SOFT_GLYPH: draw_glyph(s, t, op, tx, ty, x0, y0, x1, y1); return;
        case UI_SOFT_TRI: {
            const TriInst *tri = &f->tris[op->index];
            const ClipRect *clip = tri->meta[0] != 0xFFFFFFFFu && tri->meta[0] < f->clip_count ? &f->clips[tri->meta[0]] : NULL;
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                V4 c = tri_px(tri, clip, 0.5f / mx(f->scale, 1.0f), x, y, ((float)x + 0.5f) * s->to_pt_x, ((float)y + 0.5f) * s->to_pt_y);
                if (c.w > 0.0f) put(t, (y - ty) * TILE + x - tx, c);
            }
            return;
        }
        default: {
            const StrokeInst *st = &f->strokes[op->index];
            const ClipRect *clip = st->meta[0] != 0xFFFFFFFFu && st->meta[0] < f->clip_count ? &f->clips[st->meta[0]] : NULL;
            Stroke o = stroke_open(st, clip, f->scale);
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                V4 c = stroke_px(&o, x, y, ((float)x + 0.5f) * s->to_pt_x, ((float)y + 0.5f) * s->to_pt_y);
                if (c.w > 0.0f) put(t, (y - ty) * TILE + x - tx, c);
            }
        }
    }
}

static void store_tile(const UiSoft *s, const Tile *t, int tx, int ty) {
    int w = (int)s->px_w - tx < TILE ? (int)s->px_w - tx : TILE, h = (int)s->px_h - ty < TILE ? (int)s->px_h - ty : TILE;
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), top = _mm256_set1_ps(4096.0f);
    const __m256i solid = _mm256_set1_epi32((int)0xFF000000u);
    for (int y = 0; y < h; y++) {
        uint32_t *out = s->bits + (size_t)(ty + y) * s->px_w + tx;
        for (int x = 0; x < w; x += 8) {
#define BYTE(p) _mm256_i32gather_epi32(g_enc, _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_sqrt_ps(_mm256_min_ps(_mm256_max_ps(_mm256_loadu_ps(p + y * TILE + x), zero), one)), top)), 4)
            __m256i px = _mm256_or_si256(_mm256_or_si256(solid, _mm256_slli_epi32(BYTE(t->r), 16)), _mm256_or_si256(_mm256_slli_epi32(BYTE(t->g), 8), BYTE(t->b)));
#undef BYTE
            if (w - x >= 8) {
                _mm256_storeu_si256((__m256i *)(void *)(out + x), px);
            } else {
                _Alignas(32) uint32_t last[8];
                _mm256_store_si256((__m256i *)(void *)last, px);
                memcpy(out + x, last, (size_t)(w - x) * 4u);
            }
        }
    }
}

static void draw_tile(const UiSoft *s, Tile *t, uint32_t at) {
    int tx = (int)(at % s->cols) * TILE, ty = (int)(at / s->cols) * TILE;
    for (int i = 0; i < TILE_PX; i++) {
        t->r[i] = s->frame->clear[0];
        t->g[i] = s->frame->clear[1];
        t->b[i] = s->frame->clear[2];
    }
    for (uint32_t i = s->start[at]; i < s->fill[at]; i++) draw_op(s, t, &s->ops[s->list[i]], tx, ty);
    store_tile(s, t, tx, ty);
}

static void CALLBACK work_tiles(PTP_CALLBACK_INSTANCE inst, PVOID ctx, PTP_WORK work) {
    (void)inst; (void)work;
    UiSoft *s = ctx;
    Tile *t = _aligned_malloc(sizeof(Tile), 64);
    if (!t) return;
    memset(t->ramps, 0, sizeof(t->ramps));
    t->ramp_next = 0u;
    for (;;) {
        LONG i = InterlockedIncrement(&s->next) - 1;
        if (i >= (LONG)s->dirty_n) break;
        draw_tile(s, t, s->dirty[i]);
    }
    _aligned_free(t);
}

static inline uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 0x9E3779B97F4A7C15uLL;
    return h ^ (h >> 29);
}
static uint64_t hash_bytes(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (; n >= 8u; n -= 8u, b += 8) {
        uint64_t v;
        memcpy(&v, b, 8);
        h = mix(h, v);
    }
    return h;
}

// Boxes inside which a plain rectangle is one colour: across its middle and between its corners.
static void solid_boxes(Op *o, const QuadInst *qi, const ClipRect *clip, float kx, float ky) {
    V4 r = f4(&qi->rect), rr = h4(&qi->radii), fill = h4(&qi->fill);
    float border = h4(&qi->border).x, max_rad = mx(mx(rr.x, rr.y), mx(rr.z, rr.w));
    float edge = border > 0.01f ? border + 1.0f : 1.0f;
    if (max_rad <= 0.01f && border <= 0.01f) edge = 0.0f;
    float rad = mx(mn(max_rad, mn(r.z, r.w) * 0.5f), edge);
    inner_box((V4){ r.x + rad - edge, r.y, r.z - 2.0f * (rad - edge), r.w }, edge, kx, ky, o->in);
    inner_box((V4){ r.x, r.y + rad - edge, r.z, r.w - 2.0f * (rad - edge) }, edge, kx, ky, o->wide);
    if (clip) {
        V4 cr = f4(&clip->rect), cc = f4(&clip->radii);
        if (cr.x != 0.0f || cr.y != 0.0f || cr.z != 0.0f || cr.w != 0.0f) {
            float round = mx(mx(cc.x, cc.y), mx(cc.z, cc.w));
            int c[4];
            inner_box(cr, round > 0.01f ? round + 1.0f : 0.0f, kx, ky, c);
            for (int k = 0; k < 2; k++) {
                if (o->in[k] < c[k]) o->in[k] = c[k];
                if (o->wide[k] < c[k]) o->wide[k] = c[k];
                if (o->in[k + 2] > c[k + 2]) o->in[k + 2] = c[k + 2];
                if (o->wide[k + 2] > c[k + 2]) o->wide[k + 2] = c[k + 2];
            }
        }
    }
    o->solid = true;
    o->opaque = fill.w >= 0.9995f;
    memcpy(&o->colour, &qi->fill, 8u);
}

static inline int32_t q256(float px) { return (int32_t)lroundf(mn(mx(px, -4e6f), 4e6f) * 256.0f); }

// Hash of what a rounded or plain clip does, without its place.
static uint64_t clip_shape(V4 rect, V4 radii, float kx, float ky) {
    int32_t v[2] = { q256(rect.z * kx), q256(rect.w * ky) };
    return hash_bytes(hash_bytes(0xC11Fu, v, 8u), &radii, 16u) | 1uLL;
}

// Adds one instance: the pixels its geometry covers, cut to its hard clip, and what they depend on.
static bool add_op(UiSoft *s, const UiSoftFrame *f, UiSoftKind kind, uint32_t index) {
    float lx = 0.0f, ly = 0.0f, hx = 0.0f, hy = 0.0f;
    float ox = 0.0f, oy = 0.0f; // Point the geometry is placed by
    const float kx = 1.0f / s->to_pt_x, ky = 1.0f / s->to_pt_y;
    Op o = { .kind = kind, .index = index };
    uint64_t h = mix(0x51ED270Bu, kind);
    V4 hard = k_none;
    const ClipRect *clip = NULL;
    switch (kind) {
        case UI_SOFT_QUAD: {
            const QuadInst *q = &f->quads[index];
            V4 r = f4(&q->rect), sh = h4(&q->shadow);
            float pad = (q->kind == 0u && sh.x > 0.01f && sh.w > 0.001f) ? sh.x * 2.4f + fabsf(sh.y) + 2.0f : 1.5f;
            lx = r.x - pad; ly = r.y - pad; hx = r.x + r.z + pad; hy = r.y + r.w + pad;
            if ((q->flags & 32u) != 0u) {
                if (q->flags >> 16u >= f->clip_count) return true;
                clip = &f->clips[q->flags >> 16u];
            } else hard = f4(&q->clip);
            ox = r.x; oy = r.y;
            int32_t size[2] = { q256(r.z * kx), q256(r.w * ky) };
            uint32_t look[2] = { q->kind, q->flags & 0x1Fu };
            h = hash_bytes(hash_bytes(hash_bytes(h, size, 8u), look, 8u), &q->radii, sizeof(*q) - offsetof(QuadInst, radii));
            if (q->kind == 0u) solid_boxes(&o, q, clip, kx, ky);
            break;
        }
        case UI_SOFT_TRI: {
            const TriInst *t = &f->tris[index];
            V2 a = f2(&t->a), b = f2(&t->b), c = f2(&t->c);
            lx = mn(a.x, mn(b.x, c.x)) - 1.5f; ly = mn(a.y, mn(b.y, c.y)) - 1.5f;
            hx = mx(a.x, mx(b.x, c.x)) + 1.5f; hy = mx(a.y, mx(b.y, c.y)) + 1.5f;
            if (t->meta[0] != 0xFFFFFFFFu && t->meta[0] < f->clip_count) clip = &f->clips[t->meta[0]];
            ox = a.x; oy = a.y;
            int32_t shape[4] = { q256((b.x - a.x) * kx), q256((b.y - a.y) * ky), q256((c.x - a.x) * kx), q256((c.y - a.y) * ky) };
            uint64_t look = t->meta[1];
            h = mix(hash_bytes(hash_bytes(h, shape, 16u), &t->ink_a, 24u), look);
            break;
        }
        case UI_SOFT_IMAGE: {
            const ImageInst *m = &f->imgs[index];
            const UiSoftImage *im = f->image(f->image_ctx, m->image);
            if (!im) return true;
            V4 r = f4(&m->rect);
            lx = r.x; ly = r.y; hx = r.x + r.z; hy = r.y + r.w;
            if ((m->flags & 32u) != 0u) {
                if (m->flags >> 16u >= f->clip_count) return true;
                clip = &f->clips[m->flags >> 16u];
            } else hard = f4(&m->clip);
            ox = r.x; oy = r.y;
            int32_t size[2] = { q256(r.z * kx), q256(r.w * ky) };
            h = hash_bytes(hash_bytes(hash_bytes(h, size, 8u), &m->uv, 16u), &m->tint, 8u);
            h = mix(mix(h, m->image), im->gen);
            break;
        }
        case UI_SOFT_STROKE: {
            const StrokeInst *st = &f->strokes[index];
            V4 c = f4(&st->ctrl), e = f4(&st->end_w);
            float pad = e.z + 2.0f;
            if (st->meta[3] == 2u) {
                float r = e.x + pad;
                lx = c.x - r; ly = c.y - r; hx = c.x + r; hy = c.y + r;
            } else {
                lx = mn(c.x, mn(c.z, e.x)) - pad; ly = mn(c.y, mn(c.w, e.y)) - pad;
                hx = mx(c.x, mx(c.z, e.x)) + pad; hy = mx(c.y, mx(c.w, e.y)) + pad;
            }
            if (st->meta[0] != 0xFFFFFFFFu && st->meta[0] < f->clip_count) clip = &f->clips[st->meta[0]];
            ox = c.x; oy = c.y;
            bool arc = st->meta[3] == 2u;
            float shape[6] = { arc ? c.z : (float)q256((c.z - c.x) * kx), arc ? c.w : (float)q256((c.w - c.y) * ky),
                               arc ? e.x : (float)q256((e.x - c.x) * kx), arc ? 0.0f : (float)q256((e.y - c.y) * ky), e.z, e.w };
            uint32_t look[4] = { st->meta[1], st->meta[2], st->meta[3], 0u };
            h = hash_bytes(hash_bytes(hash_bytes(h, shape, 24u), &st->arc, 16u), look, 16u);
            break;
        }
        case UI_SOFT_GLYPH: {
            const GlyphInst *g = &f->glyphs[index];
            V2 pos = f2(&g->pos), size = h2(&g->size);
            float inv = 1.0f / mx(f->scale, 1e-4f), bx = floorf(pos.x), by = floorf(pos.y);
            lx = bx * inv; ly = by * inv;
            hx = (bx + size.x + ceilf(pos.x - bx)) * inv; hy = (by + size.y + ceilf(pos.y - by)) * inv;
            uint32_t slot = g->clip_ix & 0xFFFFu;
            if (slot < f->clip_count) clip = &f->clips[slot];
            ox = pos.x * inv; oy = pos.y * inv;
            // Clip slots are handed out again every frame; the clip itself is hashed below.
            h = mix(mix(hash_bytes(hash_bytes(h, &g->color, 8u), &g->uv_pos, 8u), g->clip_ix & 0xFFFF0000u), f->atlas_gen);
            uint32_t sz;
            memcpy(&sz, &g->size, 4u);
            h = mix(h, sz);
            break;
        }
    }
    if (clip) {
        V4 c = f4(&clip->rect), cr = f4(&clip->radii);
        float round = mx(mx(cr.x, cr.y), mx(cr.z, cr.w));
        // A straight clip only cuts the box, unless the text fades towards its edges.
        bool fades = kind == UI_SOFT_GLYPH && ((f->glyphs[index].clip_ix >> 16u) & 0x3FFFu) != 0u;
        if (c.x != 0.0f || c.y != 0.0f || c.z != 0.0f || c.w != 0.0f) {
            hard = c;
            if (round > 0.01f || fades) {
                o.clip_hash = clip_shape(c, cr, kx, ky);
                o.clip_qx = q256(c.x * kx);
                o.clip_qy = q256(c.y * ky);
                if (!fades) inner_box(c, round + 1.0f, kx, ky, o.clip_box);
            }
        }
    }
    if (!(hx > lx) || !(hy > ly)) return true;
    // A pixel belongs to the box when its centre does.
    float w = (float)f->px_w, hgt = (float)f->px_h;
    int x0 = (int)ceilf(mn(mx(lx * kx, 0.0f), w) - 0.5f), y0 = (int)ceilf(mn(mx(ly * ky, 0.0f), hgt) - 0.5f);
    int x1 = (int)ceilf(mn(mx(hx * kx, 0.0f), w) - 0.5f), y1 = (int)ceilf(mn(mx(hy * ky, 0.0f), hgt) - 0.5f);
    if (hard.x != 0.0f || hard.y != 0.0f || hard.z != 0.0f || hard.w != 0.0f) {
        if (!(hard.z > 0.0f) || !(hard.w > 0.0f)) return true;
        // Unlike the geometry, a clip keeps the pixels whose centre lies on its far edge.
        int cx0 = (int)ceilf(mn(mx(hard.x * kx, 0.0f), w) - 0.5f), cy0 = (int)ceilf(mn(mx(hard.y * ky, 0.0f), hgt) - 0.5f);
        int cx1 = (int)floorf(mn(mx((hard.x + hard.z) * kx, 0.0f), w) - 0.5f) + 1, cy1 = (int)floorf(mn(mx((hard.y + hard.w) * ky, 0.0f), hgt) - 0.5f) + 1;
        x0 = x0 > cx0 ? x0 : cx0;
        y0 = y0 > cy0 ? y0 : cy0;
        x1 = x1 < cx1 ? x1 : cx1;
        y1 = y1 < cy1 ? y1 : cy1;
    }
    if (x1 <= x0 || y1 <= y0) return true;
    if (s->ops_n == s->ops_cap) {
        uint32_t cap = s->ops_cap ? s->ops_cap * 2u : 1024u;
        Op *grown = realloc(s->ops, (size_t)cap * sizeof(Op));
        if (!grown) return false;
        s->ops = grown;
        s->ops_cap = cap;
    }
    o.x0 = x0;
    o.y0 = y0;
    o.x1 = x1;
    o.y1 = y1;
    o.qx = q256(ox * kx);
    o.qy = q256(oy * ky);
    o.hash = h;
    s->ops[s->ops_n++] = o;
    return true;
}

static bool resize_tiles(UiSoft *s, uint32_t w, uint32_t h) {
    if (s->px_w == w && s->px_h == h && s->seen) return true;
    ui_soft_rest(s);
    uint32_t cols = (w + TILE - 1u) / TILE, rows = (h + TILE - 1u) / TILE;
    size_t n = (size_t)cols * rows;
    free(s->seen);
    s->seen = calloc(n, 8u * 3u + 4u * 4u + 2u);
    if (!s->seen) { s->px_w = 0u; return false; }
    s->now = s->seen + n;
    s->moved = s->now + n;
    s->start = (uint32_t *)(s->moved + n);
    s->fill = s->start + n;
    s->dirty = s->fill + n;
    s->first = s->dirty + n;
    s->valid = (uint8_t *)(s->first + n);
    s->mark = s->valid + n;
    s->old_n = 0u;
    s->px_w = w;
    s->px_h = h;
    s->cols = cols;
    s->rows = rows;
    return true;
}

static bool open_buffer(UiSoft *s) {
    if (s->bits) return true;
    BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = (LONG)s->px_w, .biHeight = -(LONG)s->px_h, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
    s->dc = CreateCompatibleDC(NULL);
    void *bits = NULL;
    s->dib = s->dc ? CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0u) : NULL;
    if (!s->dib) {
        if (s->dc) DeleteDC(s->dc);
        s->dc = NULL;
        return false;
    }
    s->dib_old = SelectObject(s->dc, s->dib);
    s->bits = bits;
    return true;
}

void ui_soft_rest(UiSoft *s) {
    if (!s || !s->bits) return;
    SelectObject(s->dc, s->dib_old);
    DeleteObject(s->dib);
    DeleteDC(s->dc);
    s->dc = NULL;
    s->dib = NULL;
    s->bits = NULL;
    memset(s->valid, 0, (size_t)s->cols * s->rows);
}

void ui_soft_rest_when_idle(UiSoft *s) {
    if (s && s->bits && GetTickCount64() - s->drawn_ms >= REST_AFTER_MS) ui_soft_rest(s);
}

bool ui_soft_paint(UiSoft *s, HDC dc, const RECT *area) {
    if (!s || !s->bits) return false;
    int x0 = area->left > 0 ? area->left : 0, y0 = area->top > 0 ? area->top : 0;
    int x1 = area->right < (LONG)s->px_w ? area->right : (int)s->px_w, y1 = area->bottom < (LONG)s->px_h ? area->bottom : (int)s->px_h;
    if (x1 <= x0 || y1 <= y0) return true;
    for (int r = y0 / TILE; r <= (y1 - 1) / TILE; r++) for (int c = x0 / TILE; c <= (x1 - 1) / TILE; c++) {
        if (!s->valid[(size_t)r * s->cols + (size_t)c]) return false;
    }
    return BitBlt(dc, x0, y0, x1 - x0, y1 - y0, s->dc, x0, y0, SRCCOPY) != 0;
}

void ui_soft_invalidate(UiSoft *s) {
    if (s && s->seen) memset(s->seen, 0, (size_t)s->cols * s->rows * 8u);
}

UiSoft *ui_soft_create(void) {
    if (!InitOnceExecuteOnce(&g_tables_once, make_tables, NULL, NULL)) return NULL;
    return calloc(1u, sizeof(UiSoft));
}

void ui_soft_destroy(UiSoft *s) {
    if (!s) return;
    ui_soft_rest(s);
    free(s->seen);
    free(s->list);
    free(s->ops);
    free(s->old);
    free(s);
}

uint64_t ui_soft_tiles_drawn(const UiSoft *s) { return s ? s->tiles_drawn : 0uLL; }

static inline bool box_has(const int32_t b[4], int x0, int y0, int x1, int y1) {
    return x0 >= b[0] && y0 >= b[1] && x1 <= b[2] && y1 <= b[3];
}

// Hashes every tile for a list of instances, moved by whole pixels. `first`, when given, receives
// the first instance that still shows in each tile.
static void hash_tiles(const UiSoft *s, const Op *ops, uint32_t n, int dx, int dy, uint64_t base, uint64_t *out, uint32_t *first) {
    size_t tiles = (size_t)s->cols * s->rows;
    for (size_t i = 0u; i < tiles; i++) out[i] = base;
    if (first) memset(first, 0, tiles * 4u);
    int w = (int)s->px_w, h = (int)s->px_h;
    for (uint32_t i = 0u; i < n; i++) {
        const Op *op = &ops[i];
        int x0 = op->x0 + dx, y0 = op->y0 + dy, x1 = op->x1 + dx, y1 = op->y1 + dy;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x1 <= x0 || y1 <= y0) continue;
        for (int r = y0 / TILE; r <= (y1 - 1) / TILE; r++) {
            for (int c = x0 / TILE; c <= (x1 - 1) / TILE; c++) {
                size_t at = (size_t)r * s->cols + (size_t)c;
                int tx = c * TILE, ty = r * TILE, ex = tx + TILE < w ? tx + TILE : w, ey = ty + TILE < h ? ty + TILE : h;
                int bx0 = x0 > tx ? x0 : tx, by0 = y0 > ty ? y0 : ty, bx1 = x1 < ex ? x1 : ex, by1 = y1 < ey ? y1 : ey;
                if (op->solid && (box_has(op->in, tx - dx, ty - dy, ex - dx, ey - dy) || box_has(op->wide, tx - dx, ty - dy, ex - dx, ey - dy))) {
                    // All one colour here: neither its place nor its shape shows.
                    if (op->opaque) {
                        out[at] = mix(0xF111u, op->colour);
                        if (first) first[at] = i;
                    } else {
                        out[at] = mix(mix(out[at], 0xF112u), op->colour);
                    }
                    continue;
                }
                uint64_t v = mix(op->hash, (uint64_t)(uint32_t)(op->qx + (dx - tx) * 256) << 32 | (uint32_t)(op->qy + (dy - ty) * 256));
                v = mix(v, (uint64_t)(uint32_t)(bx0 - tx) | (uint64_t)(uint32_t)(by0 - ty) << 16 | (uint64_t)(uint32_t)(bx1 - tx) << 32 | (uint64_t)(uint32_t)(by1 - ty) << 48);
                if (op->clip_hash != 0u && !box_has(op->clip_box, bx0 - dx, by0 - dy, bx1 - dx, by1 - dy)) {
                    v = mix(mix(v, op->clip_hash), (uint64_t)(uint32_t)(op->clip_qx + (dx - tx) * 256) << 32 | (uint32_t)(op->clip_qy + (dy - ty) * 256));
                }
                out[at] = mix(out[at], v);
            }
        }
    }
}

// Whole-pixel shift that most instances made since the last frame, or false when there is none.
static bool find_shift(const UiSoft *s, int *dx, int *dy) {
    enum { SLOTS = 1024, VOTES = 16 };
    if (s->old_n < 16u || s->ops_n < 16u) return false;
    static __declspec(thread) uint32_t table[SLOTS];
    memset(table, 0, sizeof(table));
    for (uint32_t i = 0u; i < s->old_n; i++) {
        uint32_t *slot = &table[s->old[i].hash >> 54];
        // Two instances that look alike cannot tell where either went.
        *slot = *slot == 0u ? i + 1u : UINT32_MAX;
    }
    struct { int dx, dy; uint32_t n; } votes[VOTES];
    uint32_t kinds = 0u, asked = 0u;
    for (uint32_t i = 0u; i < s->ops_n; i++) {
        const Op *op = &s->ops[i];
        uint32_t at = table[op->hash >> 54];
        if (at == 0u || at == UINT32_MAX || s->old[at - 1u].hash != op->hash) continue;
        int x = op->qx - s->old[at - 1u].qx, y = op->qy - s->old[at - 1u].qy;
        if (x == 0 && y == 0) continue;
        asked++;
        if ((x & 255) != 0 || (y & 255) != 0) continue;
        uint32_t k = 0u;
        while (k < kinds && (votes[k].dx != x || votes[k].dy != y)) k++;
        if (k == kinds) {
            if (kinds == VOTES) continue;
            votes[kinds].dx = x;
            votes[kinds].dy = y;
            votes[kinds++].n = 0u;
        }
        votes[k].n++;
    }
    uint32_t best = 0u;
    for (uint32_t k = 1u; k < kinds; k++) if (votes[k].n > votes[best].n) best = k;
    if (kinds == 0u || votes[best].n < 6u || votes[best].n * 2u < asked) return false;
    *dx = votes[best].dx / 256;
    *dy = votes[best].dy / 256;
    return true;
}

// True when the pixel buffer holds the whole source of tile `at` moved by (dx, dy).
static bool source_ready(const UiSoft *s, uint32_t at, int dx, int dy) {
    int x0 = (int)(at % s->cols) * TILE - dx, y0 = (int)(at / s->cols) * TILE - dy;
    int x1 = x0 + TILE, y1 = y0 + TILE;
    if ((int)(at % s->cols) == (int)s->cols - 1) x1 = (int)s->px_w - dx;
    if ((int)(at / s->cols) == (int)s->rows - 1) y1 = (int)s->px_h - dy;
    if (x0 < 0 || y0 < 0 || x1 > (int)s->px_w || y1 > (int)s->px_h) return false;
    for (int r = y0 / TILE; r <= (y1 - 1) / TILE; r++) for (int c = x0 / TILE; c <= (x1 - 1) / TILE; c++) {
        if (!s->valid[(size_t)r * s->cols + (size_t)c]) return false;
    }
    return true;
}

enum { TILE_STAYS, TILE_MOVED, TILE_DRAWN };

// Moves the tiles marked for it inside the pixel buffer, in the order that never reads pixels
// already written.
static void move_tiles(const UiSoft *s, int dx, int dy) {
    int h = (int)s->px_h, w = (int)s->px_w;
    for (int k = 0; k < h; k++) {
        int y = dy <= 0 ? k : h - 1 - k, from = y - dy;
        if (from < 0 || from >= h) continue;
        const uint8_t *row = s->mark + (size_t)(y / TILE) * s->cols;
        for (uint32_t i = 0u; i < s->cols; i++) {
            uint32_t c = dx > 0 ? s->cols - 1u - i : i;
            if (row[c] != TILE_MOVED) continue;
            int x0 = (int)c * TILE, x1 = x0 + TILE < w ? x0 + TILE : w;
            memmove(s->bits + (size_t)y * s->px_w + x0, s->bits + (size_t)from * s->px_w + (x0 - dx), (size_t)(x1 - x0) * 4u);
        }
    }
}

bool ui_soft_draw(UiSoft *s, HWND hwnd, const UiSoftFrame *f) {
    if (!s || f->px_w == 0u || f->px_h == 0u || !resize_tiles(s, f->px_w, f->px_h)) return false;
    s->frame = f;
    s->to_pt_x = f->width_pt / (float)f->px_w;
    s->to_pt_y = f->height_pt / (float)f->px_h;
    // The last frame's instances become the old ones; its array is filled again.
    Op *ops = s->old;
    uint32_t cap = s->old_cap;
    s->old = s->ops;
    s->old_n = s->ops_n;
    s->old_cap = s->ops_cap;
    s->ops = ops;
    s->ops_cap = cap;
    s->ops_n = 0u;
    for (uint32_t r = 0u; r < f->range_count; r++) {
        for (uint32_t i = 0u; i < f->ranges[r].count; i++) if (!add_op(s, f, f->ranges[r].kind, f->ranges[r].first + i)) return false;
    }
    size_t n = (size_t)s->cols * s->rows;
    uint64_t base = hash_bytes(1uLL, (float[4]){ f->clear[0], f->clear[1], f->clear[2], f->scale }, 16u);
    hash_tiles(s, s->ops, s->ops_n, 0, 0, base, s->now, s->first);
    uint32_t changed = 0u;
    for (size_t i = 0u; i < n; i++) changed += s->now[i] != s->seen[i];
    if (changed == 0u) return true;
    if (!open_buffer(s)) return false;

    int dx = 0, dy = 0;
    bool shift = changed > 8u && find_shift(s, &dx, &dy);
    if (shift) hash_tiles(s, s->old, s->old_n, dx, dy, base, s->moved, NULL);
    uint32_t moved = 0u;
    s->dirty_n = 0u;
    for (uint32_t i = 0u; i < (uint32_t)n; i++) {
        s->start[i] = 0u;
        s->mark[i] = TILE_STAYS;
        if (s->now[i] == s->seen[i]) continue;
        if (shift && s->moved[i] == s->now[i] && source_ready(s, i, dx, dy)) {
            s->mark[i] = TILE_MOVED;
            moved++;
        } else {
            s->mark[i] = TILE_DRAWN;
            s->dirty[s->dirty_n++] = i;
        }
    }
    if (moved > 0u) move_tiles(s, dx, dy);

    // List the instances that show in each tile to draw.
#define EACH_DRAWN_TILE(op, i) \
    for (uint32_t ty_ = (uint32_t)(op)->y0 / TILE, ye_ = (uint32_t)((op)->y1 - 1) / TILE; ty_ <= ye_; ty_++) \
        for (uint32_t at = ty_ * s->cols + (uint32_t)(op)->x0 / TILE, xe_ = ty_ * s->cols + (uint32_t)((op)->x1 - 1) / TILE; at <= xe_; at++) \
            if (s->mark[at] == TILE_DRAWN && (i) >= s->first[at])
    for (uint32_t i = 0u; i < s->ops_n; i++) EACH_DRAWN_TILE(&s->ops[i], i) s->start[at]++;
    size_t total = 0u;
    for (uint32_t i = 0u; i < s->dirty_n; i++) {
        uint32_t at = s->dirty[i], count = s->start[at];
        s->start[at] = s->fill[at] = (uint32_t)total;
        total += count;
    }
    if (total > s->list_cap) {
        uint32_t *grown = realloc(s->list, (total + total / 2u) * 4u);
        if (!grown) return false;
        s->list = grown;
        s->list_cap = total + total / 2u;
    }
    for (uint32_t i = 0u; i < s->ops_n; i++) EACH_DRAWN_TILE(&s->ops[i], i) s->list[s->fill[at]++] = i;
#undef EACH_DRAWN_TILE

    s->next = 0;
    PTP_WORK work = NULL;
    if (s->dirty_n > 12u) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        uint32_t extra = si.dwNumberOfProcessors / 2u;
        extra = extra > MAX_WORKERS ? MAX_WORKERS : extra;
        extra = extra > s->dirty_n / 12u ? s->dirty_n / 12u : extra;
        work = CreateThreadpoolWork(work_tiles, s, NULL);
        for (uint32_t i = 0u; work && i < extra; i++) SubmitThreadpoolWork(work);
    }
    if (s->dirty_n > 0u) work_tiles(NULL, s, NULL);
    if (work) {
        WaitForThreadpoolWorkCallbacks(work, FALSE);
        CloseThreadpoolWork(work);
    }
    s->tiles_drawn += s->dirty_n;
    s->drawn_ms = GetTickCount64();
    HDC dc = GetDC(hwnd);
    if (!dc) return false;
    // Neighbouring tiles of a row go to the window in one copy.
    for (uint32_t r = 0u; r < s->rows; r++) {
        const uint8_t *mark = s->mark + (size_t)r * s->cols;
        for (uint32_t c = 0u; c < s->cols;) {
            if (mark[c] == TILE_STAYS) { c++; continue; }
            uint32_t e = c;
            while (e < s->cols && mark[e] != TILE_STAYS) s->valid[(size_t)r * s->cols + e++] = 1u;
            int x = (int)c * TILE, y = (int)r * TILE, w = (int)(e - c) * TILE, h = TILE;
            if (x + w > (int)s->px_w) w = (int)s->px_w - x;
            if (y + h > (int)s->px_h) h = (int)s->px_h - y;
            BitBlt(dc, x, y, w, h, s->dc, x, y, SRCCOPY);
            c = e;
        }
    }
    ReleaseDC(hwnd, dc);
    GdiFlush();
    memcpy(s->seen, s->now, n * 8u);
    s->frame = NULL;
    return true;
}

#pragma clang attribute pop
