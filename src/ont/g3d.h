#ifndef __G3D_H__
#define __G3D_H__

#include <stdbool.h>
#include <stddef.h>

#ifndef G3D_MAX_OBJECTS
#define G3D_MAX_OBJECTS 5
#endif

typedef struct {
    float x, y, z;
} vec3;

typedef struct {
    vec3  position;
    vec3  half_size;
    float rotation_y;
    bool  ui_panel;
    bool  sphere;   /* radius = half_size.x, centre = position */
} cuboid;

/* Copies scene and prepares it for rendering. */
bool g3d_set_scene(const cuboid *scene, size_t object_count, vec3 camera);

/* Actually do the render to g3d_buf and push to the display */
void g3d_render(bool g2d_to_display);

#endif
