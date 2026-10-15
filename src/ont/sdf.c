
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

static inline bool raycast_cuboid(
    bool y_valid,
    float y_near_t,
    float y_far_t,
    float y_near_n,
    float y_far_n,
    float tmin,
    float tmax,
    vec3 nmin,
    vec3 nmax,
    float *t_hit,
    vec3 *normal_local
) {
    if (!y_valid)
        return false;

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

    vec3 n;

    if (tmin >= 0.0f) {
        *t_hit = tmin;
        n = nmin;
    } else {
        *t_hit = tmax;
        n = nmax;
    }

    *normal_local = n;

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

    const float scale = 1.0f / tanf(60.0f * 0.5f * 0.01745329252f);
    const float aspect = (float)WIDTH / (float)HEIGHT;

    const uint8_t bg_r = 0x20;
    const uint8_t bg_g = 0x60;
    const uint8_t bg_b = 0xD0;

    const float c = cosf(angle);
    const float s = sinf(angle);

    const vec3 light_local = v3(
        c * light_dir.x - s * light_dir.z,
        light_dir.y,
        s * light_dir.x + c * light_dir.z
    );

    const vec3 face_normals[6] = {
        { 1.0f,  0.0f,  0.0f},
        {-1.0f,  0.0f,  0.0f},
        { 0.0f,  1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f},
        { 0.0f,  0.0f, -1.0f}
    };

    uint8_t face_shade[6];

    for (int f = 0; f < 6; ++f) {
        float ndotl = fmaxf(dot(face_normals[f], light_local), 0.0f);
        float intensity = ambient + diffuse * ndotl;

        face_shade[f] = (uint8_t)(
            fminf(fmaxf(intensity, 0.0f), 1.0f) * 255.0f
        );
    }

    const float cube_centre_x[CUBE_COUNT] = { 1.0f, -1.0f,  0.0f };
    const float cube_centre_y[CUBE_COUNT] = { 0.0f,  0.0f,  0.0f };
    const float cube_centre_z[CUBE_COUNT] = {-3.0f, -3.0f, -3.0f };

    const float half = 0.8f;
    const float eps = 1e-8f;

    const float sphere_radius = 1.386f;
    const float sphere_radius_sq = sphere_radius * sphere_radius;

    const float dx = 2.0f * aspect / ((float)WIDTH * scale);

    const float sx0 = 1.0f / (float)WIDTH - 1.0f;
    const float rx0 = sx0 * aspect / scale;

    float cube_ox[CUBE_COUNT];
    float cube_oy[CUBE_COUNT];
    float cube_oz[CUBE_COUNT];

    float sphere_c[CUBE_COUNT];
    float sphere_A[CUBE_COUNT];

    int32_t sphere_h_second_diff_q[CUBE_COUNT];

    const float sphere_fp_scale = 16777216.0f;
    const int32_t sphere_fp_guard = 167772; /* Approximately 0.01 */

    static float xz_tmin_col[CUBE_COUNT][WIDTH];
    static float xz_tmax_col[CUBE_COUNT][WIDTH];
    static vec3 xz_nmin_col[CUBE_COUNT][WIDTH];
    static vec3 xz_nmax_col[CUBE_COUNT][WIDTH];
    static bool xz_valid_col[CUBE_COUNT][WIDTH];

    for (int i = 0; i < CUBE_COUNT; ++i) {
        const float px = camera.x - cube_centre_x[i];
        const float py = camera.y - cube_centre_y[i];
        const float pz = camera.z - cube_centre_z[i];

        cube_ox[i] = c * px - s * pz;
        cube_oy[i] = py;
        cube_oz[i] = s * px + c * pz;

        const float centre_dist_sq =
            cube_centre_x[i] * cube_centre_x[i] +
            cube_centre_y[i] * cube_centre_y[i] +
            cube_centre_z[i] * cube_centre_z[i];

        sphere_c[i] = centre_dist_sq - sphere_radius_sq;
        sphere_A[i] = cube_centre_x[i] * cube_centre_x[i] - sphere_c[i];

        const float second_diff = 2.0f * sphere_A[i] * dx * dx;
        sphere_h_second_diff_q[i] = (int32_t)lrintf(second_diff * sphere_fp_scale);
    }

    for (int i = 0; i < CUBE_COUNT; ++i) {

        float rx_col = rx0;

        for (int x = 0; x < WIDTH; ++x) {
            const float local_dx = c * rx_col + s;
            const float local_dz = s * rx_col - c;

            float tmin = -1e30f;
            float tmax =  1e30f;

            vec3 nmin = {0, 0, 0};
            vec3 nmax = {0, 0, 0};

            bool valid = true;

            if (fabsf(local_dx) < eps) {
                if (cube_ox[i] < -half ||
                    cube_ox[i] > half) {
                    valid = false;
                }
            } else {
                const float inv = 1.0f / local_dx;
                const float t1 = (-half - cube_ox[i]) * inv;
                const float t2 = ( half - cube_ox[i]) * inv;

                float near_t, far_t;
                float near_n, far_n;

                if (t1 < t2) {
                    near_t = t1; far_t = t2;
                    near_n = -1.0f; far_n = 1.0f;
                } else {
                    near_t = t2; far_t = t1;
                    near_n = 1.0f; far_n = -1.0f;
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

            if (valid) {
                if (fabsf(local_dz) < eps) {
                    if (cube_oz[i] < -half ||
                        cube_oz[i] > half) {
                        valid = false;
                    }
                } else {
                    const float inv = 1.0f / local_dz;
                    const float t1 = (-half - cube_oz[i]) * inv;
                    const float t2 = ( half - cube_oz[i]) * inv;

                    float near_t, far_t;
                    float near_n, far_n;

                    if (t1 < t2) {
                        near_t = t1; far_t = t2;
                        near_n = -1.0f; far_n = 1.0f;
                    } else {
                        near_t = t2; far_t = t1;
                        near_n = 1.0f; far_n = -1.0f;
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

            xz_valid_col[i][x] = valid;
            xz_tmin_col[i][x] = tmin;
            xz_tmax_col[i][x] = tmax;
            xz_nmin_col[i][x] = nmin;
            xz_nmax_col[i][x] = nmax;

            rx_col += dx;
        }
    }

    for (int y = 0; y < HEIGHT; ++y) {

        uint8_t *row = framebuffer + (size_t)y * stride;

        const float sy = 1.0f - 2.0f * ((float)y + 0.5f) / HEIGHT;
        const float ry = sy / scale;

        const bool y_parallel = fabsf(ry) < 1e-8f;
        const float inv_ry = y_parallel ? 0.0f : 1.0f / ry;

        float y_near_t[CUBE_COUNT];
        float y_far_t[CUBE_COUNT];
        float y_near_n[CUBE_COUNT];
        float y_far_n[CUBE_COUNT];
        bool y_valid[CUBE_COUNT];

        for (int i = 0; i < CUBE_COUNT; ++i) {

            y_near_n[i] = 0.0f;
            y_far_n[i] = 0.0f;
            y_near_t[i] = -1e30f;
            y_far_t[i] = 1e30f;

            if (y_parallel) {
                y_valid[i] =
                    cube_oy[i] >= -half && cube_oy[i] <= half;
            } else {
                y_valid[i] = true;

                const float t1 = (-half - cube_oy[i]) * inv_ry;
                const float t2 = ( half - cube_oy[i]) * inv_ry;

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

            const float b = cube_centre_x[i] * rx - cube_centre_z[i];

            const float h = b * b - (rx * rx + ray_a) * sphere_c[i];

            const float dh = sphere_A[i] * (2.0f * rx * dx + dx * dx)
                                 - 2.0f * cube_centre_x[i] * cube_centre_z[i] * dx;

            sphere_h_q[i] = (int32_t)lrintf(h * sphere_fp_scale);
            sphere_dh_q[i] = (int32_t)lrintf(dh * sphere_fp_scale);
        }

        for (int x = 0; x < WIDTH; ++x) {
            uint8_t r = bg_r;
            uint8_t g = bg_g;
            uint8_t b = bg_b;

#define NO_SDF_CUBE
#ifdef  DO_SDF_CUBE
            {
                float a = rx * rx + ry * ry + 1.0f;

                float sphere_b = rx - 3.0f;
                float h = sphere_b * sphere_b - a * sphere_c;

                if (h >= 0.0f) {
                    float inv_len = 1.0f / sqrtf(a);

                    vec3 rd = v3(
                        rx * inv_len,
                        ry * inv_len,
                        -inv_len
                    );

                    float t = 0.0f;
                    bool hit = false;
                    vec3 p = mul(rd, t);

                    for (int i = 0; i < MAX_STEPS; ++i) {
                        p = mul(rd, t);

                        vec3 local_p = v3(
                            p.x + 1.0f,
                            p.y,
                            p.z
                        );

                        float d = scene_sdf(local_p, c, s);

                        if (d < EPSILON) {
                            hit = true;
                            break;
                        }

                        t += d;

                        if (t > MAX_DIST)
                            break;
                    }

                    if (hit) {
                        vec3 local_p = v3(
                            p.x + 1.0f,
                            p.y,
                            p.z
                        );

                        vec3 n = scene_normal(local_p, c, s);

                        float ndotl = fmaxf(dot(n, light_dir), 0.0f);
                        float intensity = ambient + diffuse * ndotl;

                        uint8_t shade = (uint8_t)(
                            fminf(fmaxf(intensity, 0.0f), 1.0f)
                            * 255.0f
                        );

                        r = g = b = shade;
                    }
                }
            }
#endif

            float nearest_t = 1e30f;
            vec3 nearest_n = {0, 0, 0};
            bool hit_any = false;

            for (int i = 0; i < CUBE_COUNT; ++i) {
                if (sphere_h_q[i] >= -sphere_fp_guard && xz_valid_col[i][x]) {

                    float t_hit;
                    vec3 n;

                    if (raycast_cuboid(
                            y_valid[i],
                            y_near_t[i],
                            y_far_t[i],
                            y_near_n[i],
                            y_far_n[i],
                            xz_tmin_col[i][x],
                            xz_tmax_col[i][x],
                            xz_nmin_col[i][x],
                            xz_nmax_col[i][x],
                            &t_hit, &n)) {

                        if (!hit_any || t_hit < nearest_t) {
                            nearest_t = t_hit;
                            nearest_n = n;
                            hit_any = true;
                        }
                    }
                }

                sphere_h_q[i] += sphere_dh_q[i];
                sphere_dh_q[i] += sphere_h_second_diff_q[i];
            }

            if (hit_any) {

                int face_id;

                if      (nearest_n.x > 0.0f) face_id = 0;
                else if (nearest_n.x < 0.0f) face_id = 1;
                else if (nearest_n.y > 0.0f) face_id = 2;
                else if (nearest_n.y < 0.0f) face_id = 3;
                else if (nearest_n.z > 0.0f) face_id = 4;
                else                 face_id = 5;

                r = g = b = face_shade[face_id];
            }

            uint8_t *pixel = row + (size_t)x * 3;

            pixel[0] = b;
            pixel[1] = g;
            pixel[2] = r;

            rx += dx;
        }
    }
}



