
#include <stdint.h>
#include <math.h>
#include <stdbool.h>

#define WIDTH       640
#define HEIGHT      360

#define MAX_STEPS   48
#define MAX_DIST    20.0f
#define EPSILON     0.001f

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

static float sdf_box(vec3 p, vec3 half_size)
{
    vec3 q = v3(
        fabsf(p.x) - half_size.x,
        fabsf(p.y) - half_size.y,
        fabsf(p.z) - half_size.z
    );

    vec3 outside = v3(
        fmaxf(q.x, 0.0f),
        fmaxf(q.y, 0.0f),
        fmaxf(q.z, 0.0f)
    );

    float inside = fminf(
        fmaxf(q.x, fmaxf(q.y, q.z)), 0.0f
    );

    return length3(outside) + inside;
}

static float scene_sdf(vec3 p, float c, float s)
{
    float x = p.x;
    float y = p.y;
    float z = p.z + 3.0f;

    vec3 local = v3(
        c * x - s * z,
        y,
        s * x + c * z
    );

    return sdf_box(local, v3(0.8f, 0.8f, 0.8f));
}

static vec3 scene_normal(vec3 p, float c, float s)
{
    vec3 q = sub(p, v3(0.0f, 0.0f, -3.0f));

    vec3 local = v3(
        c * q.x - s * q.z,
        q.y,
        s * q.x + c * q.z
    );

    float dx = fabsf(fabsf(local.x) - 0.8f);
    float dy = fabsf(fabsf(local.y) - 0.8f);
    float dz = fabsf(fabsf(local.z) - 0.8f);

    vec3 n;

    if (dx < dy && dx < dz) {
        n = v3(local.x >= 0.0f ? 1.0f : -1.0f, 0, 0);
    } else if (dy < dz) {
        n = v3(0, local.y >= 0.0f ? 1.0f : -1.0f, 0);
    } else {
        n = v3(0, 0, local.z >= 0.0f ? 1.0f : -1.0f);
    }

    return v3(
        c * n.x + s * n.z,
        n.y,
        -s * n.x + c * n.z
    );
}

typedef struct {
    vec3 position;
    vec3 half_size;
    float rotation_y;
} Cuboid;

typedef struct {
    float c, s;

    float origin_x;
    float origin_y;
    float origin_z;

    /* Object centre relative to the camera. */
    float centre_x;
    float centre_y;
    float centre_z;

    /* Bounding-sphere discriminant coefficients. */
    float sphere_c;
    float sphere_A;
    int32_t sphere_h_second_diff_q;

    /* Cached X/Z intersection data, indexed by screen column. */
    float xz_tmin[WIDTH];
    float xz_tmax[WIDTH];

    vec3 xz_nmin[WIDTH];
    vec3 xz_nmax[WIDTH];

    bool xz_valid[WIDTH];
} CuboidFrame;


static void prepare_cuboid(
    const Cuboid *object,
    vec3 camera,
    float rx0,
    float dx,
    float sphere_fp_scale,
    CuboidFrame *frame
) {
    const float eps = 1e-8f;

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

    float rx_col = rx0;

    for (int x = 0; x < WIDTH; ++x) {
        const float local_dx = c * rx_col + s;
        const float local_dz = s * rx_col - c;

        float tmin = -1e30f;
        float tmax =  1e30f;

        vec3 nmin = {0, 0, 0};
        vec3 nmax = {0, 0, 0};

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
            float near_n, far_n;

            if (t1 < t2) {
                near_t = t1;
                far_t = t2;
                near_n = -1.0f;
                far_n = 1.0f;
            } else {
                near_t = t2;
                far_t = t1;
                near_n = 1.0f;
                far_n = -1.0f;
            }

            if (near_t > tmin) {
                tmin = near_t;
                nmin = v3(near_n, 0, 0);
            }

            if (far_t < tmax) {
                tmax = far_t;
                nmax = v3(far_n, 0, 0);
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
                float near_n, far_n;

                if (t1 < t2) {
                    near_t = t1;
                    far_t = t2;
                    near_n = -1.0f;
                    far_n = 1.0f;
                } else {
                    near_t = t2;
                    far_t = t1;
                    near_n = 1.0f;
                    far_n = -1.0f;
                }

                if (near_t > tmin) {
                    tmin = near_t;
                    nmin = v3(0, 0, near_n);
                }

                if (far_t < tmax) {
                    tmax = far_t;
                    nmax = v3(0, 0, far_n);
                }

                if (tmin > tmax)
                    valid = false;
            }
        }

        frame->xz_valid[x] = valid;
        frame->xz_tmin[x] = tmin;
        frame->xz_tmax[x] = tmax;
        frame->xz_nmin[x] = nmin;
        frame->xz_nmax[x] = nmax;

        rx_col += dx;
    }
}


static inline bool raycast_cuboid(
    const Cuboid *object,
    const CuboidFrame *frame,
    int x,
    bool y_valid,
    float y_near_t,
    float y_far_t,
    float y_near_n,
    float y_far_n,
    float *t_hit,
    vec3 *normal_local
) {
    if (!y_valid || !frame->xz_valid[x])
        return false;

    float tmin = frame->xz_tmin[x];
    float tmax = frame->xz_tmax[x];

    vec3 nmin = frame->xz_nmin[x];
    vec3 nmax = frame->xz_nmax[x];

    if (y_near_t > tmin) {
        tmin = y_near_t;
        nmin = v3(0, y_near_n, 0);
    }

    if (y_far_t < tmax) {
        tmax = y_far_t;
        nmax = v3(0, y_far_n, 0);
    }

    if (tmin > tmax || tmax < 0.0f)
        return false;

    if (tmin >= 0.0f) {
        *t_hit = tmin;
        *normal_local = nmin;
    } else {
        *t_hit = tmax;
        *normal_local = nmax;
    }

    return true;
}

void draw_frame(
    uint8_t *framebuffer,
    int stride,
    float angle
) {
    enum { CUBE_COUNT = 1 };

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
            { 1.0f, 0.0f, -3.0f },
            { 0.8f, 0.8f,  0.8f },
            angle
        },
        {
            {-1.0f, 0.0f, -3.0f },
            { 0.8f, 0.8f,  0.8f },
            angle
        }
    };

    /*
     * Static storage avoids putting the large column caches on
     * the task stack. Every column is refreshed each frame.
     */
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

    for (int i = 0; i < CUBE_COUNT; ++i) {
        prepare_cuboid(
            &objects[i],
            camera,
            rx0,
            dx,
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

    for (int y = 0; y < HEIGHT; ++y) {
        uint8_t *row = framebuffer + (size_t)y * stride;

        const float sy =
            1.0f - 2.0f * ((float)y + 0.5f) / HEIGHT;

        const float ry = sy / scale;

        const bool y_parallel = fabsf(ry) < 1e-8f;
        const float inv_ry = y_parallel ? 0.0f : 1.0f / ry;

        float y_near_t[CUBE_COUNT];
        float y_far_t[CUBE_COUNT];
        float y_near_n[CUBE_COUNT];
        float y_far_n[CUBE_COUNT];
        bool y_valid[CUBE_COUNT];

        for (int i = 0; i < CUBE_COUNT; ++i) {
            const float oy = frames[i].origin_y;
            const float half_y = objects[i].half_size.y;

            y_near_t[i] = -1e30f;
            y_far_t[i] = 1e30f;
            y_near_n[i] = 0.0f;
            y_far_n[i] = 0.0f;

            if (y_parallel) {
                y_valid[i] = oy >= -half_y && oy <= half_y;
            } else {
                y_valid[i] = true;

                const float t1 = (-half_y - oy) * inv_ry;
                const float t2 = ( half_y - oy) * inv_ry;

                if (t1 < t2) {
                    y_near_t[i] = t1;
                    y_far_t[i] = t2;
                    y_near_n[i] = -1.0f;
                    y_far_n[i] = 1.0f;
                } else {
                    y_near_t[i] = t2;
                    y_far_t[i] = t1;
                    y_near_n[i] = 1.0f;
                    y_far_n[i] = -1.0f;
                }
            }
        }

        float rx = rx0;

        int32_t sphere_h_q[CUBE_COUNT];
        int32_t sphere_dh_q[CUBE_COUNT];

        const float ray_a = ry * ry + 1.0f;

        for (int i = 0; i < CUBE_COUNT; ++i) {
            const float cx = frames[i].centre_x;
            const float cy = frames[i].centre_y;
            const float cz = frames[i].centre_z;

            const float k = cy * ry - cz;
            const float b = cx * rx + k;

            const float h =
                b * b - (rx * rx + ray_a) * frames[i].sphere_c;

            const float dh =
                frames[i].sphere_A * (2.0f * rx * dx + dx * dx)
                + 2.0f * cx * k * dx;

            sphere_h_q[i] =
                (int32_t)lrintf(h * sphere_fp_scale);

            sphere_dh_q[i] =
                (int32_t)lrintf(dh * sphere_fp_scale);
        }

        for (int x = 0; x < WIDTH; ++x) {
            uint8_t r = bg_r;
            uint8_t g = bg_g;
            uint8_t b = bg_b;

            float nearest_t = 1e30f;
            uint8_t nearest_shade = 0;
            bool hit_any = false;

            for (int i = 0; i < CUBE_COUNT; ++i) {
                if (sphere_h_q[i] >= -sphere_fp_guard) {
                    float t_hit;
                    vec3 n;

                    if (raycast_cuboid(
                            &objects[i],
                            &frames[i],
                            x,
                            y_valid[i],
                            y_near_t[i],
                            y_far_t[i],
                            y_near_n[i],
                            y_far_n[i],
                            &t_hit,
                            &n)) {

                        if (!hit_any || t_hit < nearest_t) {
                            int face_id;

                            if      (n.x > 0.0f) face_id = 0;
                            else if (n.x < 0.0f) face_id = 1;
                            else if (n.y > 0.0f) face_id = 2;
                            else if (n.y < 0.0f) face_id = 3;
                            else if (n.z > 0.0f) face_id = 4;
                            else                 face_id = 5;

                            nearest_t = t_hit;
                            nearest_shade = face_shade[i][face_id];
                            hit_any = true;
                        }
                    }
                }

                sphere_h_q[i] += sphere_dh_q[i];
                sphere_dh_q[i] += frames[i].sphere_h_second_diff_q;
            }

            if (hit_any)
                r = g = b = nearest_shade;

            uint8_t *pixel = row + (size_t)x * 3;

            pixel[0] = b;
            pixel[1] = g;
            pixel[2] = r;

            rx += dx;
        }
    }
}



