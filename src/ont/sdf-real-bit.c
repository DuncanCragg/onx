#define NO_SDF_CUBE
#ifdef  DO_SDF_CUBE

#define MAX_STEPS   48
#define MAX_DIST    20.0f
#define EPSILON     0.001f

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


