#ifndef __G3D_H__
#define __G3D_H__

#include <stdbool.h>
#include <stddef.h>

#ifndef G3D_MAX_OBJECTS
#define G3D_MAX_OBJECTS 5
#endif

#ifndef G3D_MAX_BOXES      /* objects needing a column table (non-spheres) */
#define G3D_MAX_BOXES   4
#endif

#ifndef G3D_MAX_PANELS     /* objects with ui_panel (affine line + shade LUTs) */
#define G3D_MAX_PANELS  2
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
bool g3d_set_scene(const cuboid *scene, size_t object_count, vec3 camera_pos, float camera_yaw);

/* Actually do the render to g3d_buf and push to the display */
void g3d_render(bool g2d_to_display);

typedef struct {
    int   object;      /* index into the scene array, or -1 */
    int   face;        /* cuboid: 0..5 = FACE_POS_X, NEG_X, POS_Y, NEG_Y, POS_Z, NEG_Z; else -1 */
    float u, v;        /* cuboid: 0..1 on the face, seen from outside, v=0 at the top.
                          sphere: u = longitude 0..1, v = latitude 0 (north) .. 1 (south) */
    vec3  local;       /* hit point relative to the object centre, in its local frame */
    float depth;       /* camera-space z distance of the hit */
    bool  ui;          /* hit the front (+Z) face of a ui_panel: u,v map straight onto g2d */
    bool  ground;      /* object == -1 and the touch landed on the ground plane */
    vec3  ground_pos;  /* world position of that ground hit */
} g3d_pick_result;

/* Screen pixel -> object under it. Returns the object index, or -1 for sky/ground.
   'out' may be NULL. Call from the same context as g3d_set_scene/g3d_render. */
int g3d_pick(int x, int y, g3d_pick_result *out);

#endif
