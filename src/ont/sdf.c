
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

/* Signed distance to an axis-aligned cuboid. */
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

/* Scene: one cuboid, centred at (0, 0, -3). */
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

/* Estimate the surface normal using central differences. */
static vec3 scene_normal(vec3 p, float c, float s)
{
    /* Transform the hit point into cuboid-local coordinates. */
    vec3 q = sub(p, v3(0.0f, 0.0f, -3.0f));

    vec3 local = v3(
        c * q.x - s * q.z,
        q.y,
        s * q.x + c * q.z
    );

    /* Determine the nearest cuboid face. */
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

    /* Rotate the normal back into world space. */
    return v3(
        c * n.x + s * n.z,
        n.y,
        -s * n.x + c * n.z
    );
}

static inline uint32_t pack_rgb(float r, float g, float b)
{
    uint32_t ri = (uint32_t)(fminf(fmaxf(r, 0.0f), 1.0f) * 255.0f);
    uint32_t gi = (uint32_t)(fminf(fmaxf(g, 0.0f), 1.0f) * 255.0f);
    uint32_t bi = (uint32_t)(fminf(fmaxf(b, 0.0f), 1.0f) * 255.0f);

    return (ri << 16) | (gi << 8) | bi;
}

typedef enum {
    PIXEL_RGB,
    PIXEL_BGR
} pixel_order_t;


void draw_frame(
    uint8_t *framebuffer,
    int stride,
    float angle
) {
    pixel_order_t order = PIXEL_BGR;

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

    const float c = cosf(angle);
    const float s = sinf(angle);

    const float sphere_radius = 1.386f;
    const float sphere_radius_sq =
        sphere_radius * sphere_radius;
    const float sphere_c = 9.0f - sphere_radius_sq;

    const float dx =
        2.0f * aspect / ((float)WIDTH * scale);
    const float sx0 =
        1.0f / (float)WIDTH - 1.0f;
    const float rx0 = sx0 * aspect / scale;

    for (int y = 0; y < HEIGHT; ++y) {
        uint8_t *row = framebuffer + (size_t)y * stride;

        float sy =
            1.0f - 2.0f * ((float)y + 0.5f) / HEIGHT;
        float ry = sy / scale;

        float rx = rx0;

        for (int x = 0; x < WIDTH; ++x) {
            uint8_t r = bg_r;
            uint8_t g = bg_g;
            uint8_t b = bg_b;

            float a = rx * rx + ry * ry + 1.0f;
            float h = 9.0f - a * sphere_c;

            if (h >= 0.0f) {
                float inv_len =
                    1.0f / sqrtf(rx * rx + ry * ry + 1.0f);

                vec3 rd = v3(
                    rx * inv_len,
                    ry * inv_len,
                    -inv_len
                );

                /*
                 * Start at the near intersection with the
                 * bounding sphere, with a small safety margin.
                 */
                float t = 0.0f;

                bool hit = false;
                vec3 p = mul(rd, t);

                for (int i = 0; i < MAX_STEPS; ++i) {
                    p = mul(rd, t);

                    float d = scene_sdf(p, c, s);

                    if (d < EPSILON) {
                        hit = true;
                        break;
                    }

                    t += d;

                    if (t > MAX_DIST)
                        break;
                }

                if (hit) {
                    vec3 n = scene_normal(p, c, s);

                    float ndotl =
                        fmaxf(dot(n, light_dir), 0.0f);
                    float intensity =
                        ambient + diffuse * ndotl;

                    uint8_t shade = (uint8_t)(
                        fminf(fmaxf(intensity, 0.0f), 1.0f)
                        * 255.0f
                    );

                    r = g = b = shade;
                }
            }

            uint8_t *pixel = row + (size_t)x * 3;

            if (order == PIXEL_RGB) {
                pixel[0] = r;
                pixel[1] = g;
                pixel[2] = b;
            } else {
                pixel[0] = b;
                pixel[1] = g;
                pixel[2] = r;
            }

            rx += dx;
        }
    }
}



