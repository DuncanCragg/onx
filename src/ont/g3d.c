
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <stdbool.h>

#include <g2d.h>

// --------------------------------------------------------------

#ifndef WIDTH
#define WIDTH       640
#endif
#ifndef HEIGHT
#define HEIGHT      360
#endif

typedef struct {
    float x, y, z;
} vec3;

static inline vec3 v3(float x, float y, float z)
{
    return (vec3){x, y, z};
}

static inline vec3 add(vec3 a, vec3 b)
{
    return v3(a.x+b.x, a.y+b.y, a.z+b.z);
}

static inline vec3 sub(vec3 a, vec3 b)
{
    return v3(a.x-b.x, a.y-b.y, a.z-b.z);
}

static inline vec3 mul(vec3 a, float s)
{
    return v3(a.x*s, a.y*s, a.z*s);
}

static inline float dot(vec3 a, vec3 b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

static inline float length3(vec3 a)
{
    return sqrtf(dot(a, a));
}

static inline vec3 normalise(vec3 a)
{
    float len = length3(a);
    return len > 0.0f ? mul(a, 1.0f / len) : v3(0, 0, 1);
}

// --------------------------------------------------------------

typedef struct {
    vec3 position;
    vec3 half_size;
    float rotation_y;
    bool ui_panel;
} Cuboid;

enum {
    FACE_POS_X = 0,
    FACE_NEG_X = 1,
    FACE_POS_Y = 2,
    FACE_NEG_Y = 3,
    FACE_POS_Z = 4,
    FACE_NEG_Z = 5
};

typedef struct {

    bool visible;
    int x_min, x_max;
    int y_min, y_max;

    float c, s;

    float origin_x;
    float origin_y;
    float origin_z;

    float centre_x;
    float centre_y;
    float centre_z;

    float sphere_c;
    float sphere_A;
    int32_t sphere_h_second_diff_q;

    float xz_tmin[WIDTH];
    float xz_tmax[WIDTH];

    uint8_t xz_nmin_face[WIDTH];
    uint8_t xz_nmax_face[WIDTH];

    bool xz_valid[WIDTH];

} CuboidFrame;

static void prepare_cuboid(
    const Cuboid *object,
    vec3 camera,
    float rx0,
    float dx,
    float scale,
    float aspect,
    float sphere_fp_scale,
    CuboidFrame *frame
) {
    const float eps = 1e-8f;
    const float near_plane = 0.05f;

    frame->visible = false;

    frame->c = cosf(object->rotation_y);
    frame->s = sinf(object->rotation_y);

    const float c = frame->c;
    const float s = frame->s;

    frame->centre_x = object->position.x - camera.x;
    frame->centre_y = object->position.y - camera.y;
    frame->centre_z = object->position.z - camera.z;

    const float px = -frame->centre_x;
    const float py = -frame->centre_y;
    const float pz = -frame->centre_z;

    frame->origin_x = c * px - s * pz;
    frame->origin_y = py;
    frame->origin_z = s * px + c * pz;

    const float radius_sq =
        object->half_size.x * object->half_size.x +
        object->half_size.y * object->half_size.y +
        object->half_size.z * object->half_size.z;

    frame->sphere_c =
        frame->centre_x * frame->centre_x +
        frame->centre_y * frame->centre_y +
        frame->centre_z * frame->centre_z -
        radius_sq;

    frame->sphere_A =
        frame->centre_x * frame->centre_x - frame->sphere_c;

    const float second_diff =
        2.0f * frame->sphere_A * dx * dx;

    frame->sphere_h_second_diff_q =
        (int32_t)lrintf(second_diff * sphere_fp_scale);

    /* Project the eight corners to obtain conservative screen bounds. */
    float vx[8], vy[8], depth[8];

    float min_depth = 1e30f;
    float max_depth = -1e30f;

    int corner = 0;

    for (int ix = 0; ix < 2; ++ix) {
        const float lx = ix
            ? object->half_size.x
            : -object->half_size.x;

        for (int iy = 0; iy < 2; ++iy) {
            const float ly = iy
                ? object->half_size.y
                : -object->half_size.y;

            for (int iz = 0; iz < 2; ++iz) {
                const float lz = iz
                    ? object->half_size.z
                    : -object->half_size.z;

                const float wx =
                    object->position.x + c * lx + s * lz;

                const float wy =
                    object->position.y + ly;

                const float wz =
                    object->position.z - s * lx + c * lz;

                vx[corner] = wx - camera.x;
                vy[corner] = wy - camera.y;
                depth[corner] = camera.z - wz;

                if (depth[corner] < min_depth)
                    min_depth = depth[corner];

                if (depth[corner] > max_depth)
                    max_depth = depth[corner];

                ++corner;
            }
        }
    }

    /* The whole cuboid is behind the camera. */
    if (max_depth <= 0.0f)
        return;

    if (min_depth <= near_plane) {
        /* Conservative fallback for near-plane crossings. */
        frame->x_min = 0;
        frame->x_max = WIDTH - 1;
        frame->y_min = 0;
        frame->y_max = HEIGHT - 1;
    } else {
        float min_sx = 1e30f, max_sx = -1e30f;
        float min_sy = 1e30f, max_sy = -1e30f;

        for (int k = 0; k < 8; ++k) {
            const float sx =
                (vx[k] / depth[k]) * scale / aspect;

            const float sy =
                (vy[k] / depth[k]) * scale;

            const float screen_x =
                (sx + 1.0f) * (0.5f * WIDTH) - 0.5f;

            const float screen_y =
                (1.0f - sy) * (0.5f * HEIGHT) - 0.5f;

            if (screen_x < min_sx) min_sx = screen_x;
            if (screen_x > max_sx) max_sx = screen_x;
            if (screen_y < min_sy) min_sy = screen_y;
            if (screen_y > max_sy) max_sy = screen_y;
        }

        if (max_sx < -1.0f || min_sx > (float)WIDTH ||
            max_sy < -1.0f || min_sy > (float)HEIGHT) {
            return;
        }

        frame->x_min = min_sx <= 1.0f
            ? 0 : (int)floorf(min_sx) - 1;

        frame->x_max = max_sx >= (float)WIDTH - 2.0f
            ? WIDTH - 1 : (int)ceilf(max_sx) + 1;

        frame->y_min = min_sy <= 1.0f
            ? 0 : (int)floorf(min_sy) - 1;

        frame->y_max = max_sy >= (float)HEIGHT - 2.0f
            ? HEIGHT - 1 : (int)ceilf(max_sy) + 1;

        if (frame->x_min < 0) frame->x_min = 0;
        if (frame->x_max >= WIDTH) frame->x_max = WIDTH - 1;
        if (frame->y_min < 0) frame->y_min = 0;
        if (frame->y_max >= HEIGHT) frame->y_max = HEIGHT - 1;
    }

    if (frame->x_min > frame->x_max ||
        frame->y_min > frame->y_max) {
        return;
    }

    frame->visible = true;

    /* Cache the X/Z slab interval and face IDs for each visible column. */
    float rx_col = rx0 + (float)frame->x_min * dx;

    for (int x = frame->x_min; x <= frame->x_max; ++x) {
        const float local_dx = c * rx_col + s;
        const float local_dz = s * rx_col - c;

        float tmin = -1e30f;
        float tmax = 1e30f;

        uint8_t nmin_face = FACE_POS_X;
        uint8_t nmax_face = FACE_POS_X;

        bool valid = true;

        /* X slab */
        if (fabsf(local_dx) < eps) {
            if (frame->origin_x < -object->half_size.x ||
                frame->origin_x >  object->half_size.x) {
                valid = false;
            }
        } else {
            const float inv = 1.0f / local_dx;

            const float t1 =
                (-object->half_size.x - frame->origin_x) * inv;

            const float t2 =
                ( object->half_size.x - frame->origin_x) * inv;

            float near_t, far_t;
            uint8_t near_face, far_face;

            if (t1 < t2) {
                near_t = t1;
                far_t = t2;
                near_face = FACE_NEG_X;
                far_face = FACE_POS_X;
            } else {
                near_t = t2;
                far_t = t1;
                near_face = FACE_POS_X;
                far_face = FACE_NEG_X;
            }

            if (near_t > tmin) {
                tmin = near_t;
                nmin_face = near_face;
            }

            if (far_t < tmax) {
                tmax = far_t;
                nmax_face = far_face;
            }

            if (tmin > tmax)
                valid = false;
        }

        /* Z slab */
        if (valid) {
            if (fabsf(local_dz) < eps) {
                if (frame->origin_z < -object->half_size.z ||
                    frame->origin_z >  object->half_size.z) {
                    valid = false;
                }
            } else {
                const float inv = 1.0f / local_dz;

                const float t1 =
                    (-object->half_size.z - frame->origin_z) * inv;

                const float t2 =
                    ( object->half_size.z - frame->origin_z) * inv;

                float near_t, far_t;
                uint8_t near_face, far_face;

                if (t1 < t2) {
                    near_t = t1;
                    far_t = t2;
                    near_face = FACE_NEG_Z;
                    far_face = FACE_POS_Z;
                } else {
                    near_t = t2;
                    far_t = t1;
                    near_face = FACE_POS_Z;
                    far_face = FACE_NEG_Z;
                }

                if (near_t > tmin) {
                    tmin = near_t;
                    nmin_face = near_face;
                }

                if (far_t < tmax) {
                    tmax = far_t;
                    nmax_face = far_face;
                }

                if (tmin > tmax)
                    valid = false;
            }
        }

        frame->xz_valid[x] = valid;
        frame->xz_tmin[x] = tmin;
        frame->xz_tmax[x] = tmax;

        frame->xz_nmin_face[x] = nmin_face;
        frame->xz_nmax_face[x] = nmax_face;

        rx_col += dx;
    }
}

static inline bool raycast_cuboid(
    const CuboidFrame *frame,
    int x,
    bool y_valid,
    float y_near_t,
    float y_far_t,
    uint8_t y_near_face,
    uint8_t y_far_face,
    float *t_hit,
    uint8_t *hit_face
) {
    if (!y_valid || !frame->xz_valid[x])
        return false;

    float tmin = frame->xz_tmin[x];
    float tmax = frame->xz_tmax[x];

    uint8_t nmin_face = frame->xz_nmin_face[x];
    uint8_t nmax_face = frame->xz_nmax_face[x];

    if (y_near_t > tmin) {
        tmin = y_near_t;
        nmin_face = y_near_face;
    }

    if (y_far_t < tmax) {
        tmax = y_far_t;
        nmax_face = y_far_face;
    }

    if (tmin > tmax || tmax < 0.0f)
        return false;

    if (tmin >= 0.0f) {
        *t_hit = tmin;
        *hit_face = nmin_face;
    } else {
        *t_hit = tmax;
        *hit_face = nmax_face;
    }

    return true;
}

/*
 * Render a screen-row range into a chunk buffer.
 * The ray calculations use absolute screen coordinates; only the
 * destination row is local to the supplied buffer.
 */
void g3d_draw_frame_rows(
    uint8_t *framebuffer,
    int stride,
    float angle,
    uint16_t first_y,
    uint16_t rows
) {
    if (framebuffer == NULL || stride < WIDTH * 3 ||
        rows == 0 || first_y >= HEIGHT) {
        return;
    }

    if (rows > HEIGHT - first_y)
        rows = (uint16_t)(HEIGHT - first_y);

    const int last_y = (int)first_y + rows;

    enum { CUBE_COUNT = 4 };

    const vec3 camera = {0.0f, 0.0f, 0.0f};
    const vec3 light = {-0.5f, 0.8f, 0.6f};

    const float ambient = 0.20f;
    const float diffuse = 0.80f;

    const vec3 light_dir = normalise(light);

    const float scale =
        1.0f / tanf(60.0f * 0.5f * 0.01745329252f);

    const float aspect = (float)WIDTH / (float)HEIGHT;

    const uint8_t bg_r = 0x20;
    const uint8_t bg_g = 0x60;
    const uint8_t bg_b = 0xD0;

    const float dx =
        2.0f * aspect / ((float)WIDTH * scale);

    const float sx0 = 1.0f / (float)WIDTH - 1.0f;
    const float rx0 = sx0 * aspect / scale;

    const float sphere_fp_scale = 16777216.0f;
    const int32_t sphere_fp_guard = 167772;

    const Cuboid objects[CUBE_COUNT] = {
        {
            { 1.5f, -0.5f, -3.0f },
            { 0.2f,  0.8f,  0.8f },
            angle,
            false
        },

        {
            { 0.8f, 1.0f, -5.0f },
            { 0.8f, 0.2f, 0.8f },
            angle,
            false
        },
        {
            {-1.3f, 0.1f, -2.2f },
            { 1.0f, 1.17f, 0.02f },
            0.0f,
            true
        },
        {
            { 0.0f, 0.0f, -3.0f },
            { 0.3f, 0.3f, 0.3f },
            angle,
            false
        }
    };

    const float ui_bias_x = 0.5f * (float)g2d_width;
    const float ui_bias_y = 0.5f * (float)g2d_height;

    float ui_scale_x[CUBE_COUNT];
    float ui_scale_y[CUBE_COUNT];

    for (int i = 0; i < CUBE_COUNT; ++i) {
        ui_scale_x[i] = ui_bias_x / objects[i].half_size.x;
        ui_scale_y[i] = ui_bias_y / objects[i].half_size.y;
    }

    static CuboidFrame frames[CUBE_COUNT];

    const vec3 face_normals[6] = {
        { 1.0f,  0.0f,  0.0f},
        {-1.0f,  0.0f,  0.0f},
        { 0.0f,  1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f},
        { 0.0f,  0.0f, -1.0f}
    };

    uint8_t face_shade[CUBE_COUNT][6];

    /* Prepare per-object transforms, caches and face lighting. */
    for (int i = 0; i < CUBE_COUNT; ++i) {
        prepare_cuboid(
            &objects[i],
            camera,
            rx0,
            dx,
            scale,
            aspect,
            sphere_fp_scale,
            &frames[i]
        );

        const float c = frames[i].c;
        const float s = frames[i].s;

        const vec3 light_local = v3(
            c * light_dir.x - s * light_dir.z,
            light_dir.y,
            s * light_dir.x + c * light_dir.z
        );

        for (int f = 0; f < 6; ++f) {
            const float ndotl =
                fmaxf(dot(face_normals[f], light_local), 0.0f);

            const float intensity = ambient + diffuse * ndotl;

            face_shade[i][f] = (uint8_t)(
                fminf(fmaxf(intensity, 0.0f), 1.0f) * 255.0f
            );
        }
    }

    for (int y = (int)first_y; y < last_y; ++y) {
        uint8_t *row = framebuffer + (size_t)(y - first_y) * (size_t)stride;

        const float sy =
            1.0f - 2.0f * ((float)y + 0.5f) / HEIGHT;

        const float ry = sy / scale;

        const bool y_parallel = fabsf(ry) < 1e-8f;
        const float inv_ry = y_parallel ? 0.0f : 1.0f / ry;

        float y_near_t[CUBE_COUNT];
        float y_far_t[CUBE_COUNT];

        uint8_t y_near_face[CUBE_COUNT];
        uint8_t y_far_face[CUBE_COUNT];

        bool y_valid[CUBE_COUNT];
        bool row_active[CUBE_COUNT];

        int32_t sphere_h_q[CUBE_COUNT];
        int32_t sphere_dh_q[CUBE_COUNT];

        const float ray_a = ry * ry + 1.0f;

        /* Prepare row-dependent values for each visible cuboid. */
        for (int i = 0; i < CUBE_COUNT; ++i) {
            y_valid[i] = false;
            row_active[i] = false;

            sphere_h_q[i] = 0;
            sphere_dh_q[i] = 0;

            y_near_t[i] = -1e30f;
            y_far_t[i] = 1e30f;

            y_near_face[i] = FACE_NEG_Y;
            y_far_face[i] = FACE_POS_Y;

            if (!frames[i].visible ||
                y < frames[i].y_min ||
                y > frames[i].y_max) {
                continue;
            }

            const float oy = frames[i].origin_y;
            const float half_y = objects[i].half_size.y;

            if (y_parallel) {
                y_valid[i] =
                    oy >= -half_y && oy <= half_y;
            } else {
                y_valid[i] = true;

                const float t1 = (-half_y - oy) * inv_ry;
                const float t2 = ( half_y - oy) * inv_ry;

                if (t1 < t2) {
                    y_near_t[i] = t1;
                    y_far_t[i] = t2;

                    y_near_face[i] = FACE_NEG_Y;
                    y_far_face[i] = FACE_POS_Y;
                } else {
                    y_near_t[i] = t2;
                    y_far_t[i] = t1;

                    y_near_face[i] = FACE_POS_Y;
                    y_far_face[i] = FACE_NEG_Y;
                }
            }

            if (!y_valid[i])
                continue;

            row_active[i] = true;

            const float rx_start =
                rx0 + (float)frames[i].x_min * dx;

            const float cx = frames[i].centre_x;
            const float cy = frames[i].centre_y;
            const float cz = frames[i].centre_z;

            const float k = cy * ry - cz;
            const float b = cx * rx_start + k;

            const float h =
                b * b -
                (rx_start * rx_start + ray_a) * frames[i].sphere_c;

            const float dh =
                frames[i].sphere_A *
                    (2.0f * rx_start * dx + dx * dx)
                + 2.0f * cx * k * dx;

            sphere_h_q[i] =
                (int32_t)lrintf(h * sphere_fp_scale);

            sphere_dh_q[i] =
                (int32_t)lrintf(dh * sphere_fp_scale);
        }

        /* Segment this scanline at the projected rectangle edges. */
        int boundaries[2 * CUBE_COUNT + 2];
        int boundary_count = 0;

        boundaries[boundary_count++] = 0;
        boundaries[boundary_count++] = WIDTH;

        for (int i = 0; i < CUBE_COUNT; ++i) {
            if (!row_active[i])
                continue;

            boundaries[boundary_count++] = frames[i].x_min;
            boundaries[boundary_count++] = frames[i].x_max + 1;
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

            int active_ids[CUBE_COUNT];
            int active_count = 0;

            for (int i = 0; i < CUBE_COUNT; ++i) {
                if (row_active[i] &&
                    x_start >= frames[i].x_min &&
                    x_start <= frames[i].x_max) {
                    active_ids[active_count++] = i;
                }
            }

            for (int x = x_start; x < x_end; ++x) {
                uint8_t r = bg_r;
                uint8_t g = bg_g;
                uint8_t b = bg_b;

                float nearest_t = 1e30f;
                uint8_t nearest_shade = 0;
                uint8_t nearest_face = FACE_POS_X;
                int nearest_object = -1;
                bool hit_any = false;

                for (int a = 0; a < active_count; ++a) {
                    const int i = active_ids[a];

                    if (sphere_h_q[i] >= -sphere_fp_guard) {
                        float t_hit;
                        uint8_t hit_face;

                        if (raycast_cuboid(
                                &frames[i],
                                x,
                                y_valid[i],
                                y_near_t[i],
                                y_far_t[i],
                                y_near_face[i],
                                y_far_face[i],
                                &t_hit,
                                &hit_face)) {

                            if (!hit_any || t_hit < nearest_t) {
                                nearest_t = t_hit;
                                nearest_shade = face_shade[i][hit_face];
                                nearest_face = hit_face;
                                nearest_object = i;
                                hit_any = true;
                            }
                        }
                    }

                    sphere_h_q[i] += sphere_dh_q[i];
                    sphere_dh_q[i] +=
                        frames[i].sphere_h_second_diff_q;
                }

                if (hit_any) {
                    bool ui_pixel = false;
#define DO_G2D
#ifdef  DO_G2D
                    /* Only the panel's local +Z/front face shows the UI. */
                    if (nearest_object >= 0 &&
                        objects[nearest_object].ui_panel &&
                        nearest_face == FACE_POS_Z) {

                        const CuboidFrame *frame = &frames[nearest_object];

                        const float rx = rx0 + (float)x * dx;
                        const float local_ray_x = frame->c * rx + frame->s;

                        const float local_x = frame->origin_x + nearest_t * local_ray_x;
                        const float local_y = frame->origin_y + nearest_t * ry;

                        const float u = ui_bias_x + local_x * ui_scale_x[nearest_object];
                        const float v = ui_bias_y - local_y * ui_scale_y[nearest_object];

                        if (u >= 0.0f && v >= 0.0f &&
                            u < (float)g2d_width &&
                            v < (float)g2d_height) {

                            const uint16_t ui_x = (uint16_t)u;
                            const uint16_t ui_y = (uint16_t)v;

                            uint16_t ui_colour;

                            if (g2d_scene_sample(ui_x, ui_y, &ui_colour)) {

                                /* Expand RGB565 to RGB888. */
                                uint32_t cr = (ui_colour >> 11) & 0x1Fu;
                                uint32_t cg = (ui_colour >> 5) & 0x3Fu;
                                uint32_t cb = ui_colour & 0x1Fu;

                                cr = (cr * 255u + 15u) / 31u;
                                cg = (cg * 255u + 31u) / 63u;
                                cb = (cb * 255u + 15u) / 31u;

                                /* Apply the same face shade as the panel. */
                                r = (uint8_t)((cr * nearest_shade + 127u) / 255u);
                                g = (uint8_t)((cg * nearest_shade + 127u) / 255u);
                                b = (uint8_t)((cb * nearest_shade + 127u) / 255u);

                                ui_pixel = true;
                            }
                        }
                    }
#endif
                    /* Uncovered UI points and blank panel surfaces stay shaded. */
                    if (!ui_pixel)
                        r = g = b = nearest_shade;
                }

                uint8_t *pixel = row + (size_t)x * 3u;
                pixel[0] = b;
                pixel[1] = g;
                pixel[2] = r;
            }
        }
    }
}

void g3d_draw_frame( uint8_t *framebuffer, int stride, float angle) {
  g3d_draw_frame_rows(framebuffer, stride, angle, 0, HEIGHT);
}


