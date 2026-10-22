/*
 * g3d.c - scanline cuboid ray-caster, tuned for ESP32-P4 (single core).
 *
 * Build notes
 *   - Compile this file with:  -O2 -fno-math-errno -ffinite-math-only
 *     (all sentinels are +/-1e30f, never inf/NaN, so finite-math is safe).
 *   - Define G3D_RGB565 to emit RGB565 instead of BGR888 (half the bytes).
 *   - Framebuffer pointer must be 4-byte aligned and stride a multiple of 4.
 *
 * Main changes vs. the original
 *   1. Per-frame setup (slab column caches, lighting, UI constants) is done
 *      ONCE per frame, not once per 24-line DMA strip. It is re-run lazily
 *      when `angle` changes, or explicitly via g3d_begin_frame().
 *   2. Column cache is one packed 12-byte struct per column, no xz_valid
 *      (invalid columns hold tmin>tmax sentinels).
 *   3. Fixed-point sphere pre-test removed (also removes overflow concerns).
 *   4. Face colours are precomputed packed pixels: per-pixel colour maths gone.
 *   5. UI panel: affine fast path when face-on, per-pixel hit-t path when rotated;
 *      both use per-channel shade LUTs.
 *   6. Background-only spans are filled with 32-bit stores.
 *   7. Optional RGB565 output; hot function lives in IRAM.
 *   8. rx is computed as RX0 + x*DX everywhere (no accumulated drift).
 *
 * Assumptions
 *   - Not reentrant: one render context (state is static, internal SRAM).
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <stdbool.h>

#include "g2d-rowcache.h"

#include <g2d.h>

#if defined(__has_include)
#  if __has_include("esp_attr.h")
#    include "esp_attr.h"
#  endif
#endif
#ifndef IRAM_ATTR
#  define IRAM_ATTR
#endif

// --------------------------------------------------------------

#ifndef WIDTH
#define WIDTH       640
#endif
#ifndef HEIGHT
#define HEIGHT      360
#endif

#define CUBE_COUNT  4

/* 60 degree vertical FOV: 1 / tan(30 deg) */
#define SCALE       1.7320508f
#define ASPECT      ((float)WIDTH / (float)HEIGHT)
#define DX          (2.0f * ASPECT / ((float)WIDTH * SCALE))
#define RX0         ((1.0f / (float)WIDTH - 1.0f) * ASPECT / SCALE)
#define INV_SCALE   (1.0f / SCALE)
#define INV_HEIGHT  (1.0f / (float)HEIGHT)
#define FACE_ON_TOLERANCE 0.005f

#define CAM_X       0.0f
#define CAM_Y       0.0f
#define CAM_Z       0.0f

#define BIG         1e30f

/* ui_row_y[]: >=0 face-on row, -1 no UI this row, UI_ROW_GENERAL rotated. */
#define UI_ROW_GENERAL  (-2)

typedef uint32_t __attribute__((may_alias)) u32a;
typedef uint16_t __attribute__((may_alias)) u16a;

// --------------------------------------------------------------
// Pixel format

#ifdef G3D_RGB565
typedef uint16_t px_t;
#define BPP 2

static inline px_t pack_px(uint32_t r, uint32_t g, uint32_t b)
{
    return (px_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

static inline void store_px(uint8_t *p, px_t v)
{
    *(u16a *)p = v;
}

static inline void fill_span(uint8_t *row, int x0, int x1, px_t px)
{
    u16a *p = (u16a *)row + x0;
    int n = x1 - x0;

    if ((x0 & 1) && n > 0) {
        *p++ = px;
        --n;
    }

    u32a *q = (u32a *)p;
    const uint32_t v = (uint32_t)px | ((uint32_t)px << 16);

    for (; n >= 2; n -= 2)
        *q++ = v;

    if (n)
        *(u16a *)q = px;
}

#else /* BGR888, byte order in memory: B, G, R */
typedef uint32_t px_t;
#define BPP 3

static inline px_t pack_px(uint32_t r, uint32_t g, uint32_t b)
{
    return (r << 16) | (g << 8) | b;
}

static inline void store_px(uint8_t *p, px_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
}

static inline void fill_span(uint8_t *row, int x0, int x1, px_t px)
{
    uint8_t *p = row + (size_t)x0 * 3u;
    int n = x1 - x0;

    /* Align to a 4-pixel (12-byte) boundary. */
    while (n > 0 && (x0 & 3)) {
        store_px(p, px);
        p += 3;
        ++x0;
        --n;
    }

    if (n >= 4) {
        const uint32_t b = px & 0xFFu;
        const uint32_t g = (px >> 8) & 0xFFu;
        const uint32_t r = (px >> 16) & 0xFFu;

        /* Little-endian: bytes B G R B | G R B G | R B G R */
        const uint32_t w0 = b | (g << 8) | (r << 16) | (b << 24);
        const uint32_t w1 = g | (r << 8) | (b << 16) | (g << 24);
        const uint32_t w2 = r | (b << 8) | (g << 16) | (r << 24);

        u32a *q = (u32a *)p;

        do {
            q[0] = w0;
            q[1] = w1;
            q[2] = w2;
            q += 3;
            n -= 4;
        } while (n >= 4);

        p = (uint8_t *)q;
    }

    while (n-- > 0) {
        store_px(p, px);
        p += 3;
    }
}
#endif

// --------------------------------------------------------------

typedef struct {
    float x, y, z;
} vec3;

typedef struct {
    vec3  position;
    vec3  half_size;
    float rotation_y;
    bool  ui_panel;
} Cuboid;

enum {
    FACE_POS_X = 0,
    FACE_NEG_X = 1,
    FACE_POS_Y = 2,
    FACE_NEG_Y = 3,
    FACE_POS_Z = 4,
    FACE_NEG_Z = 5
};

/* One entry per screen column, 12 bytes. Invalid columns: tmin > tmax. */
typedef struct {
    float   tmin, tmax;
    uint8_t nmin, nmax;
    uint16_t pad;
} Col;

typedef struct {
    bool  visible;
    bool  ui;                 /* affine UI texturing available */
    int   x_min, x_max;
    int   y_min, y_max;

    float c, s;
    float origin_x, origin_y, origin_z;
    float half_y;

    /*
     * UI mapping, chosen once per frame:
     *
     * Face-on panel (ui_affine): depth is constant across the face, so
     *   u = ui_u0 + x * ui_du ;  v = ui_v0 + ry * ui_dv   (v constant per row)
     *
     * Rotated panel (general): use the per-pixel hit distance t:
     *   u = ui_a + t * (ui_b + x * ui_d) ;  v = ui_v0 + t * (-ry * ui_sy)
     */
    bool  ui_affine;
    float ui_u0, ui_du, ui_dv;
    float ui_a, ui_b, ui_d;
    float ui_v0, ui_sy;

    Col col[WIDTH] __attribute__((aligned(64)));
} CuboidFrame;

/* Per-frame state. Lives in internal SRAM (.bss), ~31 KB. */
static Cuboid      g_obj[CUBE_COUNT];
static CuboidFrame g_frame[CUBE_COUNT];
static px_t        g_face_px[CUBE_COUNT][6];
static px_t        g_ui_lr[CUBE_COUNT][32];
static px_t        g_ui_lg[CUBE_COUNT][64];
static px_t        g_ui_lb[CUBE_COUNT][32];
static px_t        g_bg_px;
static float       g_ui_w, g_ui_h;
static float       g_angle;
static bool        g_ready;

// --------------------------------------------------------------

static void prepare_cuboid(const Cuboid *o, float c, float s, CuboidFrame *f)
{
    const float eps        = 1e-8f;
    const float near_plane = 0.05f;

    f->visible = false;
    f->c = c;
    f->s = s;
    f->half_y = o->half_size.y;

    const float px = CAM_X - o->position.x;
    const float py = CAM_Y - o->position.y;
    const float pz = CAM_Z - o->position.z;

    f->origin_x = c * px - s * pz;
    f->origin_y = py;
    f->origin_z = s * px + c * pz;

    /* Project the eight corners for conservative screen bounds. */
    float vx[8], vy[8], depth[8];
    float min_depth = BIG;
    float max_depth = -BIG;
    int corner = 0;

    for (int ix = 0; ix < 2; ++ix) {
        const float lx = ix ? o->half_size.x : -o->half_size.x;
        for (int iy = 0; iy < 2; ++iy) {
            const float ly = iy ? o->half_size.y : -o->half_size.y;
            for (int iz = 0; iz < 2; ++iz) {
                const float lz = iz ? o->half_size.z : -o->half_size.z;

                const float wx = o->position.x + c * lx + s * lz;
                const float wy = o->position.y + ly;
                const float wz = o->position.z - s * lx + c * lz;

                vx[corner]    = wx - CAM_X;
                vy[corner]    = wy - CAM_Y;
                depth[corner] = CAM_Z - wz;

                if (depth[corner] < min_depth) min_depth = depth[corner];
                if (depth[corner] > max_depth) max_depth = depth[corner];
                ++corner;
            }
        }
    }

    if (max_depth <= 0.0f)
        return;

    if (min_depth <= near_plane) {
        f->x_min = 0;
        f->x_max = WIDTH - 1;
        f->y_min = 0;
        f->y_max = HEIGHT - 1;
    } else {
        float min_sx = BIG, max_sx = -BIG;
        float min_sy = BIG, max_sy = -BIG;

        for (int k = 0; k < 8; ++k) {
            const float inv = 1.0f / depth[k];
            const float sx = vx[k] * inv * SCALE / ASPECT;
            const float sy = vy[k] * inv * SCALE;

            const float screen_x = (sx + 1.0f) * (0.5f * WIDTH) - 0.5f;
            const float screen_y = (1.0f - sy) * (0.5f * HEIGHT) - 0.5f;

            if (screen_x < min_sx) min_sx = screen_x;
            if (screen_x > max_sx) max_sx = screen_x;
            if (screen_y < min_sy) min_sy = screen_y;
            if (screen_y > max_sy) max_sy = screen_y;
        }

        if (max_sx < -1.0f || min_sx > (float)WIDTH ||
            max_sy < -1.0f || min_sy > (float)HEIGHT) {
            return;
        }

        f->x_min = min_sx <= 1.0f ? 0 : (int)floorf(min_sx) - 1;
        f->x_max = max_sx >= (float)WIDTH - 2.0f ? WIDTH - 1 : (int)ceilf(max_sx) + 1;
        f->y_min = min_sy <= 1.0f ? 0 : (int)floorf(min_sy) - 1;
        f->y_max = max_sy >= (float)HEIGHT - 2.0f ? HEIGHT - 1 : (int)ceilf(max_sy) + 1;

        if (f->x_min < 0) f->x_min = 0;
        if (f->x_max >= WIDTH) f->x_max = WIDTH - 1;
        if (f->y_min < 0) f->y_min = 0;
        if (f->y_max >= HEIGHT) f->y_max = HEIGHT - 1;
    }

    if (f->x_min > f->x_max || f->y_min > f->y_max)
        return;

    f->visible = true;

    const float hx = o->half_size.x;
    const float hz = o->half_size.z;

    for (int x = f->x_min; x <= f->x_max; ++x) {
        const float rx = RX0 + (float)x * DX;
        const float local_dx = c * rx + s;
        const float local_dz = s * rx - c;

        float tmin = -BIG;
        float tmax = BIG;
        uint8_t nmin_face = FACE_POS_X;
        uint8_t nmax_face = FACE_POS_X;
        bool valid = true;

        /* X slab */
        if (fabsf(local_dx) < eps) {
            if (f->origin_x < -hx || f->origin_x > hx)
                valid = false;
        } else {
            const float inv = 1.0f / local_dx;
            const float t1 = (-hx - f->origin_x) * inv;
            const float t2 = ( hx - f->origin_x) * inv;
            float near_t, far_t;
            uint8_t near_face, far_face;

            if (t1 < t2) {
                near_t = t1; far_t = t2;
                near_face = FACE_NEG_X; far_face = FACE_POS_X;
            } else {
                near_t = t2; far_t = t1;
                near_face = FACE_POS_X; far_face = FACE_NEG_X;
            }

            if (near_t > tmin) { tmin = near_t; nmin_face = near_face; }
            if (far_t  < tmax) { tmax = far_t;  nmax_face = far_face; }
            if (tmin > tmax) valid = false;
        }

        /* Z slab */
        if (valid) {
            if (fabsf(local_dz) < eps) {
                if (f->origin_z < -hz || f->origin_z > hz)
                    valid = false;
            } else {
                const float inv = 1.0f / local_dz;
                const float t1 = (-hz - f->origin_z) * inv;
                const float t2 = ( hz - f->origin_z) * inv;
                float near_t, far_t;
                uint8_t near_face, far_face;

                if (t1 < t2) {
                    near_t = t1; far_t = t2;
                    near_face = FACE_NEG_Z; far_face = FACE_POS_Z;
                } else {
                    near_t = t2; far_t = t1;
                    near_face = FACE_POS_Z; far_face = FACE_NEG_Z;
                }

                if (near_t > tmin) { tmin = near_t; nmin_face = near_face; }
                if (far_t  < tmax) { tmax = far_t;  nmax_face = far_face; }
                if (tmin > tmax) valid = false;
            }
        }

        Col *col = &f->col[x];

        if (valid) {
            col->tmin = tmin;
            col->tmax = tmax;
            col->nmin = nmin_face;
            col->nmax = nmax_face;
        } else {
            col->tmin = BIG;
            col->tmax = -BIG;
            col->nmin = FACE_POS_X;
            col->nmax = FACE_POS_X;
        }
    }
}

// --------------------------------------------------------------

/*
 * Once-per-frame setup. Called lazily from g3d_draw_frame_rows() when the
 * angle changes, but you can call it yourself (e.g. before kicking off the
 * first DMA strip) so the cost is paid at a time of your choosing.
 */
void g3d_begin_frame(float angle)
{
    const Cuboid scene[CUBE_COUNT] = {
        { {-0.75f,  0.33f, -2.5f }, { 1.78f, 1.0f,  0.02f }, 0.0f /* (angle-0.1)/40 */,  true  },
        { { 3.30f, -1.50f, -5.0f }, { 1.00f, 0.7f,  0.02f }, angle, true },
        { { 2.80f,  1.00f, -5.0f }, { 0.80f, 0.2f,  0.8f  }, angle, false },
        { { 2.40f,  0.00f, -3.0f }, { 0.30f, 0.3f,  0.3f  }, angle, false },
    };

    const float ambient = 0.20f;
    const float diffuse = 0.80f;

    /* Normalised light direction. */
    float lx = -0.5f, ly = 0.8f, lz = 0.6f;
    {
        const float len = sqrtf(lx * lx + ly * ly + lz * lz);
        const float il = 1.0f / len;
        lx *= il; ly *= il; lz *= il;
    }

    g_ui_w = (float)g2d_width;
    g_ui_h = (float)g2d_height;
    const float ui_bias_x = 0.5f * (float)g2d_width;
    const float ui_bias_y = 0.5f * (float)g2d_height;

    g_bg_px = pack_px(0x20, 0x60, 0xD0);

    for (int i = 0; i < CUBE_COUNT; ++i) {
        const Cuboid *o = &scene[i];
        g_obj[i] = *o;

        const float c = cosf(o->rotation_y);
        const float s = sinf(o->rotation_y);

        CuboidFrame *f = &g_frame[i];
        prepare_cuboid(&g_obj[i], c, s, f);

        /* Face lighting -> packed flat-colour pixels. */
        const float llx = c * lx - s * lz;
        const float lly = ly;
        const float llz = s * lx + c * lz;
        const float ln[6] = { llx, -llx, lly, -lly, llz, -llz };

        uint8_t shade[6];

        for (int k = 0; k < 6; ++k) {
            const float ndotl = ln[k] > 0.0f ? ln[k] : 0.0f;
            float intensity = ambient + diffuse * ndotl;
            if (intensity > 1.0f) intensity = 1.0f;
            shade[k] = (uint8_t)(intensity * 255.0f + 0.5f);
            g_face_px[i][k] = pack_px(shade[k], shade[k], shade[k]);
        }

        /* UI panel: affine texture mapping + shade LUTs. */
        f->ui = o->ui_panel;
        f->ui_affine = false;

        if (f->ui) {
            const float sx = ui_bias_x / o->half_size.x;
            const float sy = ui_bias_y / o->half_size.y;

            /* local ray x = c*rx + s = (c*RX0 + s) + x*(c*DX) */
            f->ui_a  = ui_bias_x + f->origin_x * sx;
            f->ui_b  = sx * (c * RX0 + s);
            f->ui_d  = sx * c * DX;
            f->ui_v0 = ui_bias_y - f->origin_y * sy;
            f->ui_sy = sy;

            /* Face-on (Y rotation ~0, front towards camera): fast path. */
            if (fabsf(s) < FACE_ON_TOLERANCE && c > 0.0f) {
                const float t = f->origin_z - o->half_size.z; /* constant depth */
                f->ui_affine = true;
                f->ui_u0 = ui_bias_x + (f->origin_x + t * (c * RX0 + s)) * sx;
                f->ui_du = t * c * DX * sx;
                f->ui_dv = -t * sy;
            }

            const uint32_t sh = shade[FACE_POS_Z];

            for (uint32_t k = 0; k < 32; ++k) {
#ifdef G3D_RGB565
                const uint32_t v = (k * sh + 127u) / 255u;
                g_ui_lr[i][k] = (px_t)(v << 11);
                g_ui_lb[i][k] = (px_t)v;
#else
                const uint32_t e = (k * 255u + 15u) / 31u;
                const uint32_t v = (e * sh + 127u) / 255u;
                g_ui_lr[i][k] = (px_t)(v << 16);
                g_ui_lb[i][k] = (px_t)v;
#endif
            }

            for (uint32_t k = 0; k < 64; ++k) {
#ifdef G3D_RGB565
                const uint32_t v = (k * sh + 127u) / 255u;
                g_ui_lg[i][k] = (px_t)(v << 5);
#else
                const uint32_t e = (k * 255u + 31u) / 63u;
                const uint32_t v = (e * sh + 127u) / 255u;
                g_ui_lg[i][k] = (px_t)(v << 8);
#endif
            }
        }
    }

    g_angle = angle;
    g_ready = true;
}

// --------------------------------------------------------------

static uint8_t g_ui_affine_line[CUBE_COUNT][WIDTH * 3] __attribute__((aligned(64)));

typedef struct {
    const Col *col;
    float   yn, yf;
    uint8_t nf, ff;
    uint8_t id;
} Active;

/*
 * Render a screen-row range into a chunk buffer (row 0 of the buffer is
 * screen row first_y). Per-frame state is cached across calls with the same
 * angle, so 24-line DMA strips only pay the per-row cost.
 */
void IRAM_ATTR g3d_draw_frame_rows(
    uint8_t *framebuffer,
    int stride,
    float angle,
    uint16_t first_y,
    uint16_t rows
) {
    if (framebuffer == NULL || stride < WIDTH * BPP ||
        rows == 0 || first_y >= HEIGHT) {
        return;
    }

    if (rows > HEIGHT - first_y)
        rows = (uint16_t)(HEIGHT - first_y);

    if (!g_ready || angle != g_angle)
        g3d_begin_frame(angle);

    const int last_y = (int)first_y + rows;
    const px_t bg = g_bg_px;
    const float ui_w = g_ui_w;
    const float ui_h = g_ui_h;

    for (int y = (int)first_y; y < last_y; ++y) {
        uint8_t *row = framebuffer + (size_t)(y - first_y) * (size_t)stride;

        const float ry = (1.0f - (2.0f * (float)y + 1.0f) * INV_HEIGHT) * INV_SCALE;
        const bool y_parallel = fabsf(ry) < 1e-8f;
        const float inv_ry = y_parallel ? 0.0f : 1.0f / ry;

        float   y_near_t[CUBE_COUNT];
        float   y_far_t[CUBE_COUNT];
        uint8_t y_near_face[CUBE_COUNT];
        uint8_t y_far_face[CUBE_COUNT];
        bool    row_active[CUBE_COUNT];
        float   ui_row_kv[CUBE_COUNT];
        int     ui_row_y[CUBE_COUNT];

        for (int i = 0; i < CUBE_COUNT; ++i) {
            const CuboidFrame *f = &g_frame[i];

            row_active[i] = false;
            ui_row_y[i] = -1;

            if (!f->visible || y < f->y_min || y > f->y_max)
                continue;

            const float oy = f->origin_y;
            const float half_y = f->half_y;

            if (y_parallel) {
                if (oy < -half_y || oy > half_y)
                    continue;
                y_near_t[i] = -BIG;
                y_far_t[i] = BIG;
                y_near_face[i] = FACE_NEG_Y;
                y_far_face[i] = FACE_POS_Y;
            } else {
                const float t1 = (-half_y - oy) * inv_ry;
                const float t2 = ( half_y - oy) * inv_ry;

                if (t1 < t2) {
                    y_near_t[i] = t1;  y_far_t[i] = t2;
                    y_near_face[i] = FACE_NEG_Y;
                    y_far_face[i] = FACE_POS_Y;
                } else {
                    y_near_t[i] = t2;  y_far_t[i] = t1;
                    y_near_face[i] = FACE_POS_Y;
                    y_far_face[i] = FACE_NEG_Y;
                }
            }

            row_active[i] = true;

            if (f->ui) {
                if (f->ui_affine) {
                    const float v = f->ui_v0 + ry * f->ui_dv;

                    if (v >= 0.0f && v < ui_h) {
                        ui_row_y[i] = (int)v;

                        if ((size_t)g2d_width * 3u <= sizeof(g_ui_affine_line[i])) {

                            const uint8_t *src = g2d_rowcache_get((uint16_t)ui_row_y[i]);

                            if (src != NULL) {
                                memcpy(g_ui_affine_line[i], src, (size_t)g2d_width * 3u);
                            } else {
                                ui_row_y[i] = -1;
                            }
                        } else {
                            ui_row_y[i] = UI_ROW_GENERAL;
                            ui_row_kv[i] = -ry * f->ui_sy;
                        }
                    }
                } else {
                    ui_row_kv[i] = -ry * f->ui_sy;
                    ui_row_y[i] = UI_ROW_GENERAL;
                }
            }
        }

        /* Segment the scanline at projected rectangle edges. */
        int boundaries[2 * CUBE_COUNT + 2];
        int boundary_count = 0;

        boundaries[boundary_count++] = 0;
        boundaries[boundary_count++] = WIDTH;

        for (int i = 0; i < CUBE_COUNT; ++i) {
            if (!row_active[i])
                continue;
            boundaries[boundary_count++] = g_frame[i].x_min;
            boundaries[boundary_count++] = g_frame[i].x_max + 1;
        }

        for (int i = 1; i < boundary_count; ++i) {
            const int value = boundaries[i];
            int j = i;
            while (j > 0 && boundaries[j - 1] > value) {
                boundaries[j] = boundaries[j - 1];
                --j;
            }
            boundaries[j] = value;
        }

        int unique_count = 0;
        for (int i = 0; i < boundary_count; ++i) {
            if (unique_count == 0 ||
                boundaries[i] != boundaries[unique_count - 1]) {
                boundaries[unique_count++] = boundaries[i];
            }
        }

        for (int seg = 0; seg < unique_count - 1; ++seg) {
            const int x_start = boundaries[seg];
            const int x_end = boundaries[seg + 1];

            if (x_start >= x_end)
                continue;

            Active act[CUBE_COUNT];
            int active_count = 0;

            for (int i = 0; i < CUBE_COUNT; ++i) {
                if (row_active[i] &&
                    x_start >= g_frame[i].x_min &&
                    x_start <= g_frame[i].x_max) {
                    Active *a = &act[active_count++];
                    a->col = g_frame[i].col;
                    a->yn = y_near_t[i];
                    a->yf = y_far_t[i];
                    a->nf = y_near_face[i];
                    a->ff = y_far_face[i];
                    a->id = (uint8_t)i;
                }
            }

            /* Fast path: nothing here but sky. */
            if (active_count == 0) {
                fill_span(row, x_start, x_end, bg);
                continue;
            }

            for (int x = x_start; x < x_end; ++x) {
                float   best_t = BIG;
                int     best = -1;
                uint8_t best_face = FACE_POS_X;

                for (int a = 0; a < active_count; ++a) {
                    const Col *col = &act[a].col[x];

                    float tmin = col->tmin;
                    float tmax = col->tmax;
                    uint8_t nf = col->nmin;
                    uint8_t ff = col->nmax;

                    if (act[a].yn > tmin) { tmin = act[a].yn; nf = act[a].nf; }
                    if (act[a].yf < tmax) { tmax = act[a].yf; ff = act[a].ff; }

                    if (tmin > tmax || tmax < 0.0f)
                        continue;

                    float t;
                    uint8_t face;

                    if (tmin >= 0.0f) { t = tmin; face = nf; }
                    else              { t = tmax; face = ff; }

                    if (t < best_t) {
                        best_t = t;
                        best = act[a].id;
                        best_face = face;
                    }
                }

                px_t px;

                if (best < 0) {
                    px = bg;
                } else {
                    px = g_face_px[best][best_face];

                    if (best_face == FACE_POS_Z && ui_row_y[best] != -1) {
                        const CuboidFrame *f = &g_frame[best];
                        const int row_y = ui_row_y[best];
                        float u;
                        int vi;

                        if (row_y >= 0) {

                            /* Face-on: no t, no per-pixel v. */
                            u = f->ui_u0 + (float)x * f->ui_du;

                            if (u >= 0.0f && u < ui_w) {
                                const uint16_t ux = (uint16_t)u;

                                const uint8_t *p = g_ui_affine_line[best] + (size_t)ux * 3u;

                                const uint16_t c = G2D_RGB256(p[2], p[1], p[0]);

                                px = g_ui_lr[best][c >> 11] |
                                     g_ui_lg[best][(c >> 5) & 0x3Fu] |
                                     g_ui_lb[best][c & 0x1Fu];
                            }

                        } else {

                            /* Rotated: perspective-correct via hit t. */
                            u = f->ui_a + best_t * (f->ui_b + (float)x * f->ui_d);
                            const float v = f->ui_v0 + best_t * ui_row_kv[best];
                            vi = (v >= 0.0f && v < ui_h) ? (int)v : -1;

                            if (vi >= 0 && u >= 0.0f && u < ui_w) {
                                uint16_t c;
                                if(g2d_scene_sample((uint16_t)u, (uint16_t)vi, &c)) {
                                    px = g_ui_lr[best][c >> 11] |
                                         g_ui_lg[best][(c >> 5) & 0x3Fu] |
                                         g_ui_lb[best][c & 0x1Fu];
                                }
                            }
                        }
                    }
                }

                store_px(row + (size_t)x * BPP, px);
            }
        }
    }
}

void g3d_draw_frame(uint8_t *framebuffer, int stride, float angle)
{
    g3d_draw_frame_rows(framebuffer, stride, angle, 0, HEIGHT);
}
