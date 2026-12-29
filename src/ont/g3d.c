
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <stdbool.h>

#include <sync-and-mem.h>

#include <onx/log.h>
#include <onx/time.h>

#include <g3d.h>
#include <g2d.h>

// --------------------------------------------------------------
#define G3D_WIDTH           G2D_WIDTH
#define G3D_HEIGHT          G2D_HEIGHT
#define G3D_BPP             G2D_BPP_DIRECT
#define G3D_LINES_PER_CHUNK G2D_LINES_PER_CHUNK
#define G3D_DISP_BIG_END    G2D_DISP_BIG_END
#define G3D_DISP_BGR        G2D_DISP_BGR

#if G3D_DISP_BIG_END && G3D_BPP == 2
#define PX_ENDIAN(v) ((px_t)__builtin_bswap16((uint16_t)(v)))
#else
#define PX_ENDIAN(v) ((px_t)(v))
#endif

/*
 * Bit position of each channel within the packed pixel value.
 * 16bpp: logical RGB565 is red on top; BGR puts blue on top.
 * 24bpp: store_px writes the low byte first, so BGR means low byte = blue
 *        (memory order B,G,R); RGB means low byte = red.
 */
#if G3D_BPP == 2
#define G3D_R_SHIFT  (G3D_DISP_BGR ? 0  : 11)
#define G3D_G_SHIFT  5
#define G3D_B_SHIFT  (G3D_DISP_BGR ? 11 : 0)
#else
#define G3D_R_SHIFT  (G3D_DISP_BGR ? 16 : 0)
#define G3D_G_SHIFT  8
#define G3D_B_SHIFT  (G3D_DISP_BGR ? 0  : 16)
#endif

// -----------------------------

#define G3D_GROUND_Y   (-2.5f)   /* world Y of the ground; keep below every object */
#define G3D_CELL       1.0f      /* grid spacing, world units */
#define G3D_LINE_W     0.01f     /* line half-width, in cells */
#define G3D_FADE_NEAR  0.08f     /* pixel footprint (cells) where fading starts */
#define G3D_FADE_FAR   0.45f     /* footprint where the grid is fully gone */
#define G3D_HAZE_DIST  30.0f     /* depth where ground has fully blended to sky */

#define FAR_R 0x28
#define FAR_G 0x60
#define FAR_B 0x30

#define GND_R 0x30
#define GND_G 0x80
#define GND_B 0x30
#define LINE_R 0x48
#define LINE_G 0x98
#define LINE_B 0x48
#define SKY_R 0x20
#define SKY_G 0x60
#define SKY_B 0xD0

#define G3D_MAX_AO       G3D_MAX_OBJECTS
#define G3D_AO_R         0.25f
#define G3D_AO_STRENGTH  0.28f
#define G3D_AO_LEVELS    16
#define G3D_AO_DITHER    1

#define INV_DX           (1.0f / DX)

typedef struct {
    bool  sphere;
    float xc, dc, rb;               /* centre X, centre depth (camera-relative), bound radius */
    float c, s, hx, hz, ox, oz;     /* box: rotation, half extents, local-frame ray origin */
    float rg2, rs2, k;              /* sphere: footprint r^2, (footprint+R)^2, level scale */
} ao_obj;

static ao_obj g_ao[G3D_MAX_AO];
static int    g_ao_n;

// -----------------------------

static bool g_ready;

static void render_rows(uint16_t first_y, uint16_t rows);

void g3d_render(bool g2d_to_display){

  TIME_BLOCK_START

  g2d_render(g2d_to_display);

  // TIME_BLOCK_END("g2d_render", 500)

  if(g2d_to_display){
    return;
  }

  if(!g_ready){
    return;
  }

  // TIME_BLOCK_START

  for (uint16_t y = 0; y < G3D_HEIGHT; y += G3D_LINES_PER_CHUNK) {

      uint16_t h = G3D_HEIGHT - y;

      if (h > G3D_LINES_PER_CHUNK) h = G3D_LINES_PER_CHUNK;

      render_rows(y, h);

      g2d_display(g2d_buf_strips, y, h);

      g2d_buf_draw = !g2d_buf_draw;
  }

  TIME_BLOCK_END("g3d_render", 500)
}


// --------------------------------------------------------------

#define CUBE_COUNT  G3D_MAX_OBJECTS   /* array capacity, not the live count */

/* 60 degree vertical FOV: 1 / tan(30 deg) */
#define SCALE       1.7320508f
#define ASPECT      ((float)G3D_WIDTH / (float)G3D_HEIGHT)
#define DX          (2.0f * ASPECT / ((float)G3D_WIDTH * SCALE))
#define RX0         ((1.0f / (float)G3D_WIDTH - 1.0f) * ASPECT / SCALE)
#define INV_SCALE   (1.0f / SCALE)
#define INV_HEIGHT  (1.0f / (float)G3D_HEIGHT)
#define FACE_ON_TOLERANCE 0.005f

#define CAM_X       (g_cam.x)
#define CAM_Y       (g_cam.y)
#define CAM_Z       (g_cam.z)

#define BIG         1e30f

/* Monotonic float <-> int32 key: float order == signed int order. Self-inverse. */
static inline int32_t fkey(float f)
{
    int32_t i;
    memcpy(&i, &f, sizeof i);
    return i ^ ((i >> 31) & 0x7FFFFFFF);
}

static inline float fkey_to_float(int32_t k)
{
    k ^= (k >> 31) & 0x7FFFFFFF;
    float f;
    memcpy(&f, &k, sizeof f);
    return f;
}

#define KEY_BIG   fkey(BIG)
#define KEY_NBIG  fkey(-BIG)

/* ui_row_y[]: >=0 face-on row, -1 no UI this row, UI_ROW_GENERAL rotated. */
#define UI_ROW_GENERAL  (-2)

typedef uint32_t __attribute__((may_alias)) u32a;
typedef uint16_t __attribute__((may_alias)) u16a;

#if G3D_BPP == 2
typedef uint16_t px_t;

static inline px_t pack_px(uint32_t r, uint32_t g, uint32_t b)
{
    return PX_ENDIAN(((r >> 3) << G3D_R_SHIFT) |
                     ((g >> 2) << G3D_G_SHIFT) |
                     ((b >> 3) << G3D_B_SHIFT));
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

    if (n){
        *(u16a *)q = px;
    }
}

#else
typedef uint32_t px_t;

static inline px_t pack_px(uint32_t r, uint32_t g, uint32_t b)
{
    return (r << G3D_R_SHIFT) | (g << G3D_G_SHIFT) | (b << G3D_B_SHIFT);
}

static inline void store_px(uint8_t *p, px_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
}

static inline void fill_span(uint8_t *row, int x0, int x1, px_t px)
{
    uint8_t *p = row + (size_t)x0 * G3D_BPP;
    int n = x1 - x0;

    /* Align to a 4-pixel (12-byte) boundary. */
    while (n > 0 && (x0 & 3)) {
        store_px(p, px);
        p += G3D_BPP;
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
            q += G3D_BPP;
            n -= 4;
        } while (n >= 4);

        p = (uint8_t *)q;
    }

    while (n-- > 0) {
        store_px(p, px);
        p += G3D_BPP;
    }
}
#endif

static float        g_ground_y;

// --------------------------------------------------------------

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
    int32_t tmin, tmax;       /* fkey() of the float t values */
    uint8_t nmin, nmax;
    uint16_t pad;
} column;

typedef struct {
    float ocx, ocy, ocz;      /* camera - centre */
    float c;                  /* |oc|^2 - r^2 */
    float ocl;                /* dot(oc, L) */
    float lx, ly, lz;         /* world light direction (normalised) */
    float amb, dif_ir;        /* ambient, diffuse / r */
} sphere_params;

typedef struct {
    bool  visible;
    bool  ui;                 /* affine UI texturing available */
    bool  sphere;
    uint8_t ui_idx;           /* slot in g_ui_l*[] and g2d_affine_line[] */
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

    union {
        column       *col;    /* boxes: table from g_col_pool */
        sphere_params sph;    /* spheres: no table */
    };

} cuboid_frame;

/* Per-frame state. Lives in internal SRAM (.bss), ~31 KB. */
static cuboid       g_obj[CUBE_COUNT];
static cuboid_frame g_frame[CUBE_COUNT];
static column       g_col_pool[G3D_MAX_BOXES][G3D_WIDTH] __attribute__((aligned(64)));
static px_t         g_face_px[CUBE_COUNT][6];
static px_t         g_ui_lr[G3D_MAX_PANELS][32];
static px_t         g_ui_lg[G3D_MAX_PANELS][64];
static px_t         g_ui_lb[G3D_MAX_PANELS][32];
static px_t         g_bg_px;
static float        g_ui_w, g_ui_h;
static vec3         g_cam;
static float        g_yc = 1.0f, g_ys = 0.0f;
static int          g_count;

// --------------------------------------------------------------

static void prepare_cuboid(const cuboid *o, float c, float s, float cd, float sd, cuboid_frame *f)
{
    const float eps        = 1e-8f;
    const float near_plane = 0.05f;

    f->visible = false;
    f->sphere = false;
    f->c = cd;
    f->s = sd;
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

                const float rxw = wx - CAM_X;
                const float rzw = wz - CAM_Z;

                vx[corner]    = g_yc * rxw - g_ys * rzw;      /* camera space */
                vy[corner]    = wy - CAM_Y;
                depth[corner] = -(g_ys * rxw + g_yc * rzw);

                if (depth[corner] < min_depth) min_depth = depth[corner];
                if (depth[corner] > max_depth) max_depth = depth[corner];
                ++corner;
            }
        }
    }

    if (max_depth <= 0.0f){
        return;
    }

    if (min_depth <= near_plane) {
        f->x_min = 0;
        f->x_max = G3D_WIDTH - 1;
        f->y_min = 0;
        f->y_max = G3D_HEIGHT - 1;
    } else {
        float min_sx = BIG, max_sx = -BIG;
        float min_sy = BIG, max_sy = -BIG;

        for (int k = 0; k < 8; ++k) {
            const float inv = 1.0f / depth[k];
            const float sx = vx[k] * inv * SCALE / ASPECT;
            const float sy = vy[k] * inv * SCALE;

            const float screen_x = (sx + 1.0f) * (0.5f * G3D_WIDTH) - 0.5f;
            const float screen_y = (1.0f - sy) * (0.5f * G3D_HEIGHT) - 0.5f;

            if (screen_x < min_sx) min_sx = screen_x;
            if (screen_x > max_sx) max_sx = screen_x;
            if (screen_y < min_sy) min_sy = screen_y;
            if (screen_y > max_sy) max_sy = screen_y;
        }

        if (max_sx < -1.0f || min_sx > (float)G3D_WIDTH ||
            max_sy < -1.0f || min_sy > (float)G3D_HEIGHT) {
            return;
        }

        f->x_min = min_sx <= 1.0f ? 0 : (int)floorf(min_sx) - 1;
        f->x_max = max_sx >= (float)G3D_WIDTH - 2.0f ? G3D_WIDTH - 1 : (int)ceilf(max_sx) + 1;
        f->y_min = min_sy <= 1.0f ? 0 : (int)floorf(min_sy) - 1;
        f->y_max = max_sy >= (float)G3D_HEIGHT - 2.0f ? G3D_HEIGHT - 1 : (int)ceilf(max_sy) + 1;

        if (f->x_min < 0) f->x_min = 0;
        if (f->x_max >= G3D_WIDTH) f->x_max = G3D_WIDTH - 1;
        if (f->y_min < 0) f->y_min = 0;
        if (f->y_max >= G3D_HEIGHT) f->y_max = G3D_HEIGHT - 1;
    }

    if (f->x_min > f->x_max || f->y_min > f->y_max){
        return;
    }

    f->visible = true;

    const float hx = o->half_size.x;
    const float hz = o->half_size.z;

    for (int x = f->x_min; x <= f->x_max; ++x) {
        const float rx = RX0 + (float)x * DX;
        const float local_dx = cd * rx + sd;
        const float local_dz = sd * rx - cd;

        float tmin = -BIG;
        float tmax = BIG;
        uint8_t nmin_face = FACE_POS_X;
        uint8_t nmax_face = FACE_POS_X;
        bool valid = true;

        /* X slab */
        if (fabsf(local_dx) < eps) {
            if (f->origin_x < -hx || f->origin_x > hx){
                valid = false;
            }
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
                if (f->origin_z < -hz || f->origin_z > hz){
                    valid = false;
                }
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

        column *col = &f->col[x];

        if (valid) {
            col->tmin = fkey(tmin);
            col->tmax = fkey(tmax);
            col->nmin = nmin_face;
            col->nmax = nmax_face;
        } else {
            col->tmin = KEY_BIG;
            col->tmax = KEY_NBIG;
            col->nmin = FACE_POS_X;
            col->nmax = FACE_POS_X;
        }
    }
}

static void prepare_sphere(const cuboid *o, float lx, float ly, float lz,
                           float ambient, float diffuse, cuboid_frame *f)
{
    const float near_plane = 0.05f;
    const float r = o->half_size.x;

    f->visible = false;
    f->sphere = true;
    f->ui = false;
    f->ui_affine = false;

    const float rxw = o->position.x - CAM_X;
    const float rzw = o->position.z - CAM_Z;
    const float cx  = g_yc * rxw - g_ys * rzw;     /* centre in camera space */
    const float cy  = o->position.y - CAM_Y;
    const float zc  = -(g_ys * rxw + g_yc * rzw);  /* depth, +ve in front */
    const float ox  = -cx;                         /* oc = camera - centre */
    const float oy  = -cy;
    const float oz  = zc;

    /* Light into camera space: n is a camera-space normal. */
    const float Lx = g_yc * lx - g_ys * lz;
    const float Lz = g_ys * lx + g_yc * lz;

    if (zc + r <= 0.0f){
        return;
    }

    if (zc - r <= near_plane) {
        f->x_min = 0;
        f->x_max = G3D_WIDTH - 1;
        f->y_min = 0;
        f->y_max = G3D_HEIGHT - 1;
    } else {
        /* Exact tangent-line bounds of the silhouette. */
        const float zz  = zc * zc - r * r;
        const float inv = 1.0f / zz;
        const float qx  = r * sqrtf(cx * cx + zz);
        const float qy  = r * sqrtf(cy * cy + zz);

        const float mx0 = (cx * zc - qx) * inv;
        const float mx1 = (cx * zc + qx) * inv;
        const float my0 = (cy * zc - qy) * inv;
        const float my1 = (cy * zc + qy) * inv;

        const float min_sx = (mx0 * SCALE / ASPECT + 1.0f) * (0.5f * G3D_WIDTH) - 0.5f;
        const float max_sx = (mx1 * SCALE / ASPECT + 1.0f) * (0.5f * G3D_WIDTH) - 0.5f;
        const float min_sy = (1.0f - my1 * SCALE) * (0.5f * G3D_HEIGHT) - 0.5f;
        const float max_sy = (1.0f - my0 * SCALE) * (0.5f * G3D_HEIGHT) - 0.5f;

        if (max_sx < -1.0f || min_sx > (float)G3D_WIDTH ||
            max_sy < -1.0f || min_sy > (float)G3D_HEIGHT) {
            return;
        }

        f->x_min = min_sx <= 1.0f ? 0 : (int)floorf(min_sx) - 1;
        f->x_max = max_sx >= (float)G3D_WIDTH - 2.0f ? G3D_WIDTH - 1 : (int)ceilf(max_sx) + 1;
        f->y_min = min_sy <= 1.0f ? 0 : (int)floorf(min_sy) - 1;
        f->y_max = max_sy >= (float)G3D_HEIGHT - 2.0f ? G3D_HEIGHT - 1 : (int)ceilf(max_sy) + 1;

        if (f->x_min < 0) f->x_min = 0;
        if (f->x_max >= G3D_WIDTH) f->x_max = G3D_WIDTH - 1;
        if (f->y_min < 0) f->y_min = 0;
        if (f->y_max >= G3D_HEIGHT) f->y_max = G3D_HEIGHT - 1;
    }

    if (f->x_min > f->x_max || f->y_min > f->y_max){
        return;
    }

    sphere_params *sp = &f->sph;
    sp->ocx = ox;  sp->ocy = oy;  sp->ocz = oz;
    sp->c   = ox * ox + oy * oy + oz * oz - r * r;
    sp->ocl = ox * Lx + oy * ly + oz * Lz;
    sp->lx  = Lx;  sp->ly  = ly;  sp->lz  = Lz;
    sp->amb = ambient;
    sp->dif_ir = diffuse / r;

    f->visible = true;
}

static void prepare_ao(const cuboid *o)
{
    if (g_ao_n >= G3D_MAX_AO || g_ground_y >= 0.0f){
        return;
    }

    ao_obj *a = &g_ao[g_ao_n];
    const float cy = o->position.y - CAM_Y;      /* centre height, camera-relative */

    const float rxw = o->position.x - CAM_X;
    const float rzw = o->position.z - CAM_Z;

    a->xc = g_yc * rxw - g_ys * rzw;
    a->dc = -(g_ys * rxw + g_yc * rzw);

    if (o->sphere) {
        const float r = o->half_size.x;
        const float h = cy - g_ground_y;         /* centre height above ground */

        if (h > r || h <= -r){
            return;                              /* not touching the ground */
        }

        const float rg2 = r * r - h * h;         /* footprint radius^2 where it meets the ground */
        const float rs  = sqrtf(rg2) + G3D_AO_R;

        a->sphere = true;
        a->rg2 = rg2;
        a->rs2 = rs * rs;
        a->k   = 1.0f / (a->rs2 - rg2);
        a->rb  = rs;
    } else {
        const float hy = o->half_size.y;

        if (cy - hy >= g_ground_y || cy + hy <= g_ground_y){
            return;                              /* doesn't cross the ground plane */
        }

        const float c = cosf(o->rotation_y);
        const float s = sinf(o->rotation_y);
        const float px = CAM_X - o->position.x;
        const float pz = CAM_Z - o->position.z;

        a->sphere = false;
        a->c = c * g_yc + s * g_ys;          /* cos(rot - yaw) */
        a->s = s * g_yc - c * g_ys;          /* sin(rot - yaw) */
        a->hx = o->half_size.x;
        a->hz = o->half_size.z;
        a->ox = c * px - s * pz;
        a->oz = s * px + c * pz;
        a->k  = 1.0f / G3D_AO_R;
        a->rb = sqrtf(a->hx * a->hx + a->hz * a->hz) + G3D_AO_R;
    }

    ++g_ao_n;
}

// --------------------------------------------------------------

bool g3d_set_scene(const cuboid *scene, size_t object_count, vec3 camera_pos, float camera_yaw) {

    if (!scene || object_count > G3D_MAX_OBJECTS){
        return false;
    }

    {
        size_t nbox = 0, npanel = 0;
        for (size_t k = 0; k < object_count; ++k) {
            if (scene[k].sphere){
                continue;
            }
            ++nbox;
            if (scene[k].ui_panel) ++npanel;
        }
        if (nbox > G3D_MAX_BOXES || npanel > G3D_MAX_PANELS){
            return false;
        }
    }

    g_ready = false;
    g_cam = camera_pos;
    g_yc = cosf(camera_yaw);
    g_ys = sinf(camera_yaw);
    g_count = (int)object_count;
    g_ao_n = 0;

    const float ambient = 0.20f;
    const float diffuse = 0.80f;

    /* Normalised light direction. */
    float lx = -0.5f, ly = 0.8f, lz = 0.6f;
    {
        const float len = sqrtf(lx * lx + ly * ly + lz * lz);
        const float il = 1.0f / len;
        lx *= il; ly *= il; lz *= il;
    }

    g_ui_w = (float)G2D_WIDTH;
    g_ui_h = (float)G2D_HEIGHT;
    const float ui_bias_x = 0.5f * (float)G2D_WIDTH;
    const float ui_bias_y = 0.5f * (float)G2D_HEIGHT;

    g_bg_px = pack_px(SKY_R, SKY_G, SKY_B);

    g_ground_y = G3D_GROUND_Y - camera_pos.y;     /* relative to camera; must be < 0 */

    int box_n = 0, panel_n = 0;

    for (int i = 0; i < g_count; ++i) {
        const cuboid *o = &scene[i];
        g_obj[i] = *o;

        prepare_ao(o);

        if (o->sphere) {
            prepare_sphere(o, lx, ly, lz, ambient, diffuse, &g_frame[i]);
            continue;
        }

        const float c = cosf(o->rotation_y);
        const float s = sinf(o->rotation_y);
        const float cd = c * g_yc + s * g_ys;    /* cos(rot - camera_yaw) */
        const float sd = s * g_yc - c * g_ys;    /* sin(rot - camera_yaw) */

        cuboid_frame *f = &g_frame[i];
        f->col = g_col_pool[box_n++];
        prepare_cuboid(&g_obj[i], c, s, cd, sd, f);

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

            const int pi = panel_n++;
            f->ui_idx = (uint8_t)pi;

            const float sx = ui_bias_x / o->half_size.x;
            const float sy = ui_bias_y / o->half_size.y;

            /* local ray x = c*rx + s = (c*RX0 + s) + x*(c*DX) */
            f->ui_a  = ui_bias_x + f->origin_x * sx;
            f->ui_b  = sx * (cd * RX0 + sd);
            f->ui_d  = sx * cd * DX;
            f->ui_v0 = ui_bias_y - f->origin_y * sy;
            f->ui_sy = sy;

            /* Face-on (Y rotation ~0, front towards camera): fast path. */
            if (fabsf(sd) < FACE_ON_TOLERANCE && cd > 0.0f) {
                const float t = f->origin_z - o->half_size.z; /* constant depth */
                f->ui_affine = true;
                f->ui_u0 = ui_bias_x + (f->origin_x + t * (cd * RX0 + sd)) * sx;
                f->ui_du = t * cd * DX * sx;
                f->ui_dv = -t * sy;
            }

            const uint32_t sh = shade[FACE_POS_Z];

            for (uint32_t k = 0; k < 32; ++k) {
#if G3D_BPP == 2
                const uint32_t v = (k * sh + 127u) / 255u;
#else
                const uint32_t e = (k * 255u + 15u) / 31u;
                const uint32_t v = (e * sh + 127u) / 255u;
#endif
                g_ui_lr[pi][k] = PX_ENDIAN(v << G3D_R_SHIFT);
                g_ui_lb[pi][k] = PX_ENDIAN(v << G3D_B_SHIFT);
            }

            for (uint32_t k = 0; k < 64; ++k) {
#if G3D_BPP == 2
                const uint32_t v = (k * sh + 127u) / 255u;
#else
                const uint32_t e = (k * 255u + 31u) / 63u;
                const uint32_t v = (e * sh + 127u) / 255u;
#endif
                g_ui_lg[pi][k] = PX_ENDIAN(v << G3D_G_SHIFT);
            }
        }
    }

    g_ready = true;
    return true;
}

// --------------------------------------------------------------

static uint8_t g2d_affine_line[G3D_MAX_PANELS][G2D_WIDTH * G2D_BPP_SAMPLED] __attribute__((aligned(64)));

typedef struct {
    const column *col;
    int32_t yn, yf;
    uint8_t nf, ff;
    uint8_t id;
} active;

typedef struct {
    const sphere_params *p;
    float rb, ra, rl;         /* per-row constants */
} sph_active;

static inline __attribute__((always_inline)) px_t sphere_shade(const sph_active *sa, float rx, float t)
{
    const sphere_params *p = sa->p;
    /* n.L = (oc + t*d).L / r, with d = (rx, ry, -1) */
    const float d = p->dif_ir * (p->ocl + t * (rx * p->lx + sa->rl));
    float i = p->amb + (d > 0.0f ? d : 0.0f);
    if (i > 1.0f) i = 1.0f;
    const uint32_t sh = (uint32_t)(i * 255.0f + 0.5f);
    return pack_px(sh, sh, sh);
}

typedef struct {
    bool  sphere;
    int   x0, x1;                 /* inclusive pixel interval */
    float lx0, lxd, lz0, lzd;     /* box: local hit pos, linear in x. sphere: lx0/lxd = X offset, lz0 = dz^2 */
    float hx, hz;                 /* box half extents */
    float rs2, k;                 /* sphere (rs2), and level scale for both */
} ao_row;

typedef struct {
    px_t  flat;               /* sky, ground, or whole-row z-line colour */
    px_t  line;               /* this row's (faded, hazed) x-line colour */
    bool  grid_x, grid_z;     /* per-pixel line tests on world X / world Z */
    float gx0, gdx, ghx;      /* line coord (+1024.5 bias), per-pixel step, half-width (cells) */
    float gz0, gdz, ghz;
    bool  ao;                 /* ground AO active on this row */
    int   y;                  /* screen row, for dithering */
    int   ax0, ax1;           /* union of the AO intervals */
    int   ar_n;
    ao_row ar[G3D_MAX_AO];
    px_t  lv_flat[G3D_AO_LEVELS], lv_line[G3D_AO_LEVELS];
} bgrow;

#if G3D_AO_DITHER
static const uint8_t g_bayer4[16] = { 0, 8, 2,10,
                                     12, 4,14, 6,
                                      3,11, 1, 9,
                                     15, 7,13, 5 };
#endif

static inline int ao_level(const bgrow *b, int x)
{
    const float fx = (float)x;
    float best = 0.0f;

    for (int j = 0; j < b->ar_n; ++j) {
        const ao_row *r = &b->ar[j];
        if (x < r->x0 || x > r->x1){
            continue;
        }

        float s;                                   /* 1 at the contact line, 0 at the halo edge */
        if (r->sphere) {
            const float dx = r->lx0 + fx * r->lxd;
            s = (r->rs2 - (dx * dx + r->lz0)) * r->k;
        } else {
            float dx = fabsf(r->lx0 + fx * r->lxd) - r->hx;
            float dz = fabsf(r->lz0 + fx * r->lzd) - r->hz;
            if (dx < 0.0f) dx = 0.0f;
            if (dz < 0.0f) dz = 0.0f;
            s = (G3D_AO_R - (dx > dz ? dx : dz)) * r->k;
        }

        if (s <= 0.0f){
            continue;
        }
        if (s > 1.0f) s = 1.0f;
        s *= s;                                    /* soft tail */
        if (s > best) best = s;
    }

    if (best <= 0.0f){
        return 0;
    }

#if G3D_AO_DITHER
    const float d = ((float)g_bayer4[((b->y & 3) << 2) | (x & 3)] + 0.5f) * (1.0f / 16.0f);
#else
    const float d = 0.5f;
#endif
    const int lv = (int)(best * (float)(G3D_AO_LEVELS - 1) + d);
    return lv > G3D_AO_LEVELS - 1 ? G3D_AO_LEVELS - 1 : lv;
}

static inline float grid_d(float a)
{
    return fabsf(a - (float)(int)a - 0.5f);        /* distance to nearest integer line */
}

static inline __attribute__((always_inline)) px_t bg_px(const bgrow *b, int x)
{
    bool line = false;

    if (b->grid_x){
        line = grid_d(b->gx0 + (float)x * b->gdx) < b->ghx;
    }
    if (!line && b->grid_z){
        line = grid_d(b->gz0 + (float)x * b->gdz) < b->ghz;
    }

    if (b->ao && x >= b->ax0 && x <= b->ax1) {
        const int lv = ao_level(b, x);
        if (lv){
            return line ? b->lv_line[lv] : b->lv_flat[lv];
        }
    }

    return line ? b->line : b->flat;
}

static inline __attribute__((always_inline)) void bg_span(uint8_t *row, int x0, int x1, const bgrow *b)
{
    if (!b->grid_x && !b->grid_z) {
        if (!b->ao) {
            fill_span(row, x0, x1, b->flat);
            return;
        }
        /* AO only: fast fill outside the AO interval, per-pixel inside. */
        const int a = x0 > b->ax0 ? x0 : b->ax0;
        const int e = x1 < b->ax1 + 1 ? x1 : b->ax1 + 1;
        if (a >= e) {
            fill_span(row, x0, x1, b->flat);
            return;
        }
        if (x0 < a) fill_span(row, x0, a, b->flat);
        for (int x = a; x < e; ++x)
            store_px(row + (size_t)x * G3D_BPP, bg_px(b, x));
        if (e < x1) fill_span(row, e, x1, b->flat);
        return;
    }
    for (int x = x0; x < x1; ++x)
        store_px(row + (size_t)x * G3D_BPP, bg_px(b, x));
}

static inline uint32_t lerp8(uint32_t a, uint32_t b, float f)
{
    return (uint32_t)((float)a + ((float)b - (float)a) * f + 0.5f);
}

static px_t shade_hit(int best, uint8_t best_face, int32_t best_k, int x,
                      int row_y, float row_kv, float ui_w, float ui_h);

/*
 * Render a screen-row range into a chunk buffer (row 0 of the buffer is
 * screen row first_y).
 */
void IRAM_ATTR render_rows(uint16_t first_y, uint16_t rows) {

    if (first_y >= G3D_HEIGHT || rows == 0) return;

    if (rows > (uint16_t)(G3D_HEIGHT - first_y)){
        rows = (uint16_t)(G3D_HEIGHT - first_y);
    }

    const int last_y = (int)first_y + rows;

    const int count = g_count;
    const float ui_w = g_ui_w;
    const float ui_h = g_ui_h;

    for (int y = (int)first_y; y < last_y; ++y) {

        uint8_t *row = g2d_buf_strips + (size_t)(y - first_y) * (G3D_WIDTH * G3D_BPP);

        const float ry = (1.0f - (2.0f * (float)y + 1.0f) * INV_HEIGHT) * INV_SCALE;
        const bool y_parallel = fabsf(ry) < 1e-8f;
        const float inv_ry = y_parallel ? 0.0f : 1.0f / ry;

        bgrow bgr;
        bgr.flat = g_bg_px;
        bgr.line = g_bg_px;
        bgr.grid_x = bgr.grid_z = false;
        bgr.ao = false;
        bgr.y = y;
        bgr.ar_n = 0;
        bgr.ax0 = 0;
        bgr.ax1 = 0;
        bgr.gx0 = 0.0f;  bgr.gdx = 0.0f;  bgr.ghx = 0.0f;
        bgr.gz0 = 0.0f;  bgr.gdz = 0.0f;  bgr.ghz = 0.0f;
        uint32_t frgb[3] = {0, 0, 0}, lrgb[3] = {0, 0, 0};
        int32_t gk = KEY_BIG;                             /* ground depth key; BIG = no ground this row */

        if (ry < 0.0f && g_ground_y < 0.0f) {
            const float t  = g_ground_y * inv_ry;         /* ground depth for this row */
            const float ic = 1.0f / G3D_CELL;
            gk = fkey(t);

            /* One pixel's footprint on the ground, in cells. */
            const float fz = t * (2.0f * INV_HEIGHT * INV_SCALE) * fabsf(inv_ry) * ic;
            const float fx = DX * t * ic;
            const float yc = g_yc, ys = g_ys;
            const float fwx = fabsf(yc) * fx + fabsf(ys) * fz;   /* pixel footprint along world X (cells) */
            const float fwz = fabsf(ys) * fx + fabsf(yc) * fz;   /* ... and along world Z */
            const float foot = fwx > fwz ? fwx : fwz;

            /* Grid contrast: 1 up close, 0 once cells are about a pixel. */
            float alpha = (G3D_FADE_FAR - foot) * (1.0f / (G3D_FADE_FAR - G3D_FADE_NEAR));
            if (alpha > 1.0f) alpha = 1.0f;

            /* Haze toward the sky colour. */
            float haze = t * (1.0f / G3D_HAZE_DIST);
            if (haze > 1.0f) haze = 1.0f;

            const uint32_t gr = lerp8(GND_R, FAR_R, haze);
            const uint32_t gg = lerp8(GND_G, FAR_G, haze);
            const uint32_t gb = lerp8(GND_B, FAR_B, haze);

            bgr.flat = pack_px(gr, gg, gb);
            frgb[0] = lrgb[0] = gr;
            frgb[1] = lrgb[1] = gg;
            frgb[2] = lrgb[2] = gb;


            if (alpha > 0.02f) {
                const uint32_t lr = lerp8(lerp8(GND_R, LINE_R, alpha), FAR_R, haze);
                const uint32_t lg = lerp8(lerp8(GND_G, LINE_G, alpha), FAR_G, haze);
                const uint32_t lb = lerp8(lerp8(GND_B, LINE_B, alpha), FAR_B, haze);
                bgr.line = pack_px(lr, lg, lb);
                const float hwx = (0.5f * fwx > G3D_LINE_W) ? 0.5f * fwx : G3D_LINE_W;
                const float hwz = (0.5f * fwz > G3D_LINE_W) ? 0.5f * fwz : G3D_LINE_W;

                /* World cell coords along this row; both are linear in x. */
                float bx = (CAM_X + t * (yc * RX0 - ys)) * ic;
                float bz = (CAM_Z - t * (ys * RX0 + yc)) * ic;
                bx -= floorf(bx);                 /* only the fraction matters; keeps floats small */
                bz -= floorf(bz);

                bgr.grid_x = true;
                bgr.gx0 = bx + 1024.5f;           /* bias must exceed |step| * width; it does (step < 0.45) */
                bgr.gdx = t * yc * DX * ic;
                bgr.ghx = hwx;

                if (ys == 0.0f) {
                    /* No yaw: z is constant along the row, so it's a whole-row line or nothing. */
                    if (grid_d(bz + 1024.5f) < hwz) {
                        bgr.flat = bgr.line;
                        bgr.grid_x = false;
                        frgb[0] = lrgb[0];  frgb[1] = lrgb[1];  frgb[2] = lrgb[2];
                    }
                } else {
                    bgr.grid_z = true;
                    bgr.gz0 = bz + 1024.5f;
                    bgr.gdz = -t * ys * DX * ic;
                    bgr.ghz = hwz;
                }
            }

            if (g_ao_n) {
                const float inv_t = ry / g_ground_y;      /* 1/t, no divide */
                int ax0 = G3D_WIDTH, ax1 = -1;

                for (int j = 0; j < g_ao_n; ++j) {
                    const ao_obj *a = &g_ao[j];
                    const float dz = t - a->dc;
                    const float w2 = a->rb * a->rb - dz * dz;
                    if (w2 <= 0.0f){
                        continue;                         /* row misses this object's halo */
                    }

                    const float w = sqrtf(w2);
                    float fx0 = ((a->xc - w) * inv_t - RX0) * INV_DX;
                    float fx1 = ((a->xc + w) * inv_t - RX0) * INV_DX;
                    if (fx0 < 0.0f) fx0 = 0.0f;
                    if (fx1 > (float)(G3D_WIDTH - 1)) fx1 = (float)(G3D_WIDTH - 1);
                    if (fx0 > fx1){
                        continue;
                    }

                    ao_row *r = &bgr.ar[bgr.ar_n++];
                    r->sphere = a->sphere;
                    r->x0 = (int)fx0;
                    r->x1 = (int)fx1 + 1;
                    if (r->x1 > G3D_WIDTH - 1) r->x1 = G3D_WIDTH - 1;
                    r->k = a->k;

                    if (a->sphere) {
                        r->lx0 = RX0 * t - a->xc;
                        r->lxd = DX * t;
                        r->lz0 = dz * dz;
                        r->rs2 = a->rs2;
                    } else {
                        r->lx0 = a->ox + t * (a->c * RX0 + a->s);
                        r->lxd = t * a->c * DX;
                        r->lz0 = a->oz + t * (a->s * RX0 - a->c);
                        r->lzd = t * a->s * DX;
                        r->hx = a->hx;
                        r->hz = a->hz;
                    }

                    if (r->x0 < ax0) ax0 = r->x0;
                    if (r->x1 > ax1) ax1 = r->x1;
                }

                if (bgr.ar_n) {
                    bgr.ao = true;
                    bgr.ax0 = ax0;
                    bgr.ax1 = ax1;

                    for (int L = 1; L < G3D_AO_LEVELS; ++L) {
                        const float f = 1.0f - G3D_AO_STRENGTH * (float)L * (1.0f / (float)(G3D_AO_LEVELS - 1));
                        bgr.lv_flat[L] = pack_px((uint32_t)(frgb[0] * f + 0.5f),
                                                 (uint32_t)(frgb[1] * f + 0.5f),
                                                 (uint32_t)(frgb[2] * f + 0.5f));
                        bgr.lv_line[L] = pack_px((uint32_t)(lrgb[0] * f + 0.5f),
                                                 (uint32_t)(lrgb[1] * f + 0.5f),
                                                 (uint32_t)(lrgb[2] * f + 0.5f));
                    }
                }
            }
        }

        int32_t y_near_t[CUBE_COUNT];
        int32_t y_far_t[CUBE_COUNT];
        uint8_t y_near_face[CUBE_COUNT];
        uint8_t y_far_face[CUBE_COUNT];
        bool    row_active[CUBE_COUNT];
        float   ui_row_kv[CUBE_COUNT];
        int     ui_row_y[CUBE_COUNT];

        for (int i = 0; i < count; ++i) {
            const cuboid_frame *f = &g_frame[i];

            row_active[i] = false;
            ui_row_y[i] = -1;
            ui_row_kv[i] = 0.0f;

            if (!f->visible || y < f->y_min || y > f->y_max){
                continue;
            }

            if (f->sphere) {
                row_active[i] = true;
                continue;
            }

            const float oy = f->origin_y;
            const float half_y = f->half_y;

            if (y_parallel) {
                if (oy < -half_y || oy > half_y){
                    continue;
                }
                y_near_t[i] = KEY_NBIG;
                y_far_t[i] = KEY_BIG;
                y_near_face[i] = FACE_NEG_Y;
                y_far_face[i] = FACE_POS_Y;
            } else {
                const float t1 = (-half_y - oy) * inv_ry;
                const float t2 = ( half_y - oy) * inv_ry;

                if (t1 < t2) {
                    y_near_t[i] = fkey(t1);  y_far_t[i] = fkey(t2);
                    y_near_face[i] = FACE_NEG_Y;
                    y_far_face[i] = FACE_POS_Y;
                } else {
                    y_near_t[i] = fkey(t2);  y_far_t[i] = fkey(t1);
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

                        const uint8_t* line_cache = g2d_rowcache_get((uint16_t)ui_row_y[i]);

                        if (line_cache) {
                            memcpy(g2d_affine_line[f->ui_idx], line_cache, (size_t)G2D_WIDTH * G2D_BPP_SAMPLED);
                        } else {
                            ui_row_y[i] = -1;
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
        boundaries[boundary_count++] = G3D_WIDTH;

        for (int i = 0; i < count; ++i) {
            if (!row_active[i]){
                continue;
            }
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

            if (x_start >= x_end){
                continue;
            }

            active act[CUBE_COUNT];
            int active_count = 0;
            sph_active sact[CUBE_COUNT];
            int sphere_count = 0;

            for (int i = 0; i < count; ++i) {
                if (row_active[i] &&
                    x_start >= g_frame[i].x_min &&
                    x_start <= g_frame[i].x_max) {

                    if (g_frame[i].sphere) {
                        const sphere_params *sp = &g_frame[i].sph;
                        sph_active *sa = &sact[sphere_count++];
                        sa->p  = sp;
                        sa->rb = ry * sp->ocy - sp->ocz;
                        sa->ra = ry * ry + 1.0f;
                        sa->rl = ry * sp->ly - sp->lz;
                        continue;
                    }
                    active *a = &act[active_count++];
                    a->col = g_frame[i].col;
                    a->yn = y_near_t[i];
                    a->yf = y_far_t[i];
                    a->nf = y_near_face[i];
                    a->ff = y_far_face[i];
                    a->id = (uint8_t)i;
                }
            }

            /* Fast path: nothing here but sky. */
            if (active_count == 0 && sphere_count == 0) {
                bg_span(row, x_start, x_end, &bgr);
                continue;
            }

            /* Fast path: single candidate, no best-t bookkeeping. */
            if (active_count == 1 && sphere_count == 0) {
                const active *a = &act[0];
                const int id = a->id;
                const int row_y = ui_row_y[id];
                const float row_kv = ui_row_kv[id];

                for (int x = x_start; x < x_end; ++x) {
                    const column *col = &a->col[x];

                    int32_t tmin = col->tmin;
                    int32_t tmax = col->tmax;
                    uint8_t nf = col->nmin;
                    uint8_t ff = col->nmax;

                    if (a->yn > tmin) { tmin = a->yn; nf = a->nf; }
                    if (a->yf < tmax) { tmax = a->yf; ff = a->ff; }

                    if (tmin > tmax || tmax < 0) {
                        store_px(row + (size_t)x * G3D_BPP, bg_px(&bgr, x));
                        continue;
                    }

                    int32_t t;
                    uint8_t face;

                    if (tmin >= 0) { t = tmin; face = nf; }
                    else           { t = tmax; face = ff; }

                    if (t >= gk) {
                        store_px(row + (size_t)x * G3D_BPP, bg_px(&bgr, x));
                        continue;
                    }

                    store_px(row + (size_t)x * G3D_BPP,
                             shade_hit(id, face, t, x, row_y, row_kv, ui_w, ui_h));
                }
                continue;
            }

            for (int x = x_start; x < x_end; ++x) {
                int32_t best_k = KEY_BIG;
                int     best = -1;
                uint8_t best_face = FACE_POS_X;
                int     sbest = -1;
                float   st = 0.0f;

                for (int a = 0; a < active_count; ++a) {
                    const column *col = &act[a].col[x];

                    int32_t tmin = col->tmin;
                    int32_t tmax = col->tmax;
                    uint8_t nf = col->nmin;
                    uint8_t ff = col->nmax;

                    if (act[a].yn > tmin) { tmin = act[a].yn; nf = act[a].nf; }
                    if (act[a].yf < tmax) { tmax = act[a].yf; ff = act[a].ff; }

                    if (tmin > tmax || tmax < 0){
                        continue;
                    }

                    int32_t t;
                    uint8_t face;

                    if (tmin >= 0) { t = tmin; face = nf; }
                    else           { t = tmax; face = ff; }

                    if (t < best_k) {
                        best_k = t;
                        best = act[a].id;
                        best_face = face;
                    }
                }
                const float rx = RX0 + (float)x * DX;

                for (int s = 0; s < sphere_count; ++s) {
                    const sph_active *sa = &sact[s];
                    const float b = rx * sa->p->ocx + sa->rb;
                    const float a = rx * rx + sa->ra;
                    const float h = b * b - a * sa->p->c;

                    if (h < 0.0f){
                        continue;
                    }

                    const float t = (-b - sqrtf(h)) / a;

                    if (t < 0.0f){
                        continue;
                    }

                    const int32_t k = fkey(t);

                    if (k < best_k) {
                        best_k = k;
                        sbest = s;
                        st = t;
                    }
                }

                px_t px;

                if (best_k >= gk || (sbest < 0 && best < 0)) {
                    px = bg_px(&bgr, x);                  /* miss, or behind the ground */
                } else if (sbest >= 0) {
                    px = sphere_shade(&sact[sbest], rx, st);
                } else {
                    px = shade_hit(best, best_face, best_k, x, ui_row_y[best], ui_row_kv[best], ui_w, ui_h);
                }

                store_px(row + (size_t)x * G3D_BPP, px);
            }
        }
    }
}

/* Sampled UI texel -> logical RGB565. Buffer endianness follows the display. */
static inline uint16_t texel16(const uint8_t *p)
{
#if G3D_DISP_BIG_END
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
#else
    return (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
#endif
}

/* Logical RGB565 -> shaded display pixel. The LUTs already hold shift, BGR and endian. */
static inline px_t ui_lut_px(int idx, uint16_t c)
{
    return g_ui_lr[idx][c >> 11] |
           g_ui_lg[idx][(c >> 5) & 0x3Fu] |
           g_ui_lb[idx][c & 0x1Fu];
}

static inline __attribute__((always_inline))
px_t shade_hit(int best, uint8_t best_face, int32_t best_k, int x,
               int row_y, float row_kv, float ui_w, float ui_h){

    px_t px = g_face_px[best][best_face];

    if (best_face == FACE_POS_Z && row_y != -1) {
        const cuboid_frame *f = &g_frame[best];
        float u;

        if (row_y >= 0) {

            /* Face-on: no t, no per-pixel v. */
            u = f->ui_u0 + (float)x * f->ui_du;

            if (u >= 0.0f && u < ui_w) {
                const uint8_t *p = g2d_affine_line[f->ui_idx] + (size_t)(uint16_t)u * G2D_BPP_SAMPLED;
                px = ui_lut_px(f->ui_idx, texel16(p));
            }

        } else {

            /* Rotated: perspective-correct via hit t. */
            const float best_t = fkey_to_float(best_k);
            u = f->ui_a + best_t * (f->ui_b + (float)x * f->ui_d);
            const float v = f->ui_v0 + best_t * row_kv;

            if (v >= 0.0f && v < ui_h && u >= 0.0f && u < ui_w) {
                const uint8_t *p = g2d_scene_sample((uint16_t)u, (uint16_t)v);
                if (p){
                    px = ui_lut_px(f->ui_idx, texel16(p));
                }
            }
        }
    }

    return px;
}

static bool pick_slab(float o, float d, float h, uint8_t fneg, uint8_t fpos,
                      float *tmin, float *tmax, uint8_t *nmin, uint8_t *nmax)
{
    if (fabsf(d) < 1e-8f){
        return !(o < -h || o > h);
    }

    const float inv = 1.0f / d;
    const float t1 = (-h - o) * inv;
    const float t2 = ( h - o) * inv;
    float nt, ft;
    uint8_t nf, ff;

    if (t1 < t2) { nt = t1; ft = t2; nf = fneg; ff = fpos; }
    else         { nt = t2; ft = t1; nf = fpos; ff = fneg; }

    if (nt > *tmin) { *tmin = nt; *nmin = nf; }
    if (ft < *tmax) { *tmax = ft; *nmax = ff; }
    return *tmin <= *tmax;
}

static inline float pick_unit(float a)
{
    return a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
}

/* Face-local 0..1 coords as seen from outside the face. */
static void pick_face_uv(int face, vec3 l, vec3 h, float *u, float *v)
{
    float a, b;
    switch (face) {
    case FACE_POS_Z: a = (l.x + h.x) / (2*h.x); b = (h.y - l.y) / (2*h.y); break;
    case FACE_NEG_Z: a = (h.x - l.x) / (2*h.x); b = (h.y - l.y) / (2*h.y); break;
    case FACE_POS_X: a = (h.z - l.z) / (2*h.z); b = (h.y - l.y) / (2*h.y); break;
    case FACE_NEG_X: a = (l.z + h.z) / (2*h.z); b = (h.y - l.y) / (2*h.y); break;
    case FACE_POS_Y: a = (l.x + h.x) / (2*h.x); b = (l.z + h.z) / (2*h.z); break;
    default:         a = (l.x + h.x) / (2*h.x); b = (h.z - l.z) / (2*h.z); break; /* NEG_Y */
    }
    *u = pick_unit(a);
    *v = pick_unit(b);
}

int g3d_pick(int x, int y, g3d_pick_result *out)
{
    g3d_pick_result r;
    r.object = -1;  r.face = -1;  r.u = r.v = 0.0f;
    r.local = (vec3){ 0, 0, 0 };
    r.depth = 0.0f;  r.ui = false;  r.ground = false;
    r.ground_pos = (vec3){ 0, 0, 0 };

    if (g_ready && x >= 0 && y >= 0 && x < G3D_WIDTH && y < G3D_HEIGHT) {

        const float rx = RX0 + (float)x * DX;
        const float ry = (1.0f - (2.0f * (float)y + 1.0f) * INV_HEIGHT) * INV_SCALE;
        float best = BIG;

        for (int i = 0; i < g_count; ++i) {
            const cuboid_frame *f = &g_frame[i];

            if (!f->visible || x < f->x_min || x > f->x_max || y < f->y_min || y > f->y_max){
                continue;
            }

            if (f->sphere) {
                const sphere_params *p = &f->sph;
                const float a = rx * rx + ry * ry + 1.0f;
                const float b = rx * p->ocx + ry * p->ocy - p->ocz;
                const float h = b * b - a * p->c;
                if (h < 0.0f) continue;

                const float t = (-b - sqrtf(h)) / a;
                if (t < 0.0f || t >= best) continue;

                const float rad = g_obj[i].half_size.x;
                const vec3 lc = { p->ocx + t * rx, p->ocy + t * ry, p->ocz - t };   /* camera space */
                const vec3 l  = { g_yc * lc.x + g_ys * lc.z, lc.y,                  /* world-aligned */
                                  -g_ys * lc.x + g_yc * lc.z };
                const float ny = pick_unit(0.5f - 0.5f * l.y / rad) * 2.0f - 1.0f; /* clamp, -1..1 */

                best = t;
                r.object = i;  r.face = -1;  r.ui = false;
                r.local = l;   r.depth = t;
                r.u = atan2f(l.x, l.z) * (1.0f / 6.2831853f) + 0.5f;   /* longitude */
                r.v = acosf(-ny) * (1.0f / 3.1415927f);                 /* 0 = top */
                r.v = 1.0f - r.v;
                continue;
            }

            /* Box: same local-frame ray as prepare_cuboid. */
            const vec3 hs = g_obj[i].half_size;
            const float dx = f->c * rx + f->s;
            const float dz = f->s * rx - f->c;

            float tmin = -BIG, tmax = BIG;
            uint8_t nmin = FACE_POS_X, nmax = FACE_POS_X;

            if (!pick_slab(f->origin_x, dx, hs.x, FACE_NEG_X, FACE_POS_X, &tmin, &tmax, &nmin, &nmax)) continue;
            if (!pick_slab(f->origin_y, ry, hs.y, FACE_NEG_Y, FACE_POS_Y, &tmin, &tmax, &nmin, &nmax)) continue;
            if (!pick_slab(f->origin_z, dz, hs.z, FACE_NEG_Z, FACE_POS_Z, &tmin, &tmax, &nmin, &nmax)) continue;
            if (tmax < 0.0f) continue;

            float t;  uint8_t face;
            if (tmin >= 0.0f) { t = tmin; face = nmin; }
            else              { t = tmax; face = nmax; }

            if (t >= best) continue;

            best = t;
            r.object = i;  r.face = face;  r.depth = t;
            r.local = (vec3){ f->origin_x + t * dx, f->origin_y + t * ry, f->origin_z + t * dz };
            r.ui = f->ui && face == FACE_POS_Z;
            pick_face_uv(face, r.local, hs, &r.u, &r.v);
        }

        /* Ground occludes anything further away than it. */
        if (ry < 0.0f && g_ground_y < 0.0f) {
            const float tg = g_ground_y / ry;
            if (tg < best) {
                r.object = -1;  r.face = -1;  r.ui = false;
                r.ground = true;  r.depth = tg;
                r.ground_pos = (vec3){ CAM_X + tg * (g_yc * rx - g_ys),
                                       CAM_Y + g_ground_y,
                                       CAM_Z - tg * (g_ys * rx + g_yc) };
            }
        }
    }

    if (out) *out = r;
    return r.object;
}

