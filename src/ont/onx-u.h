#ifndef __ONX_U_H__
#define __ONX_U_H__

#include <onn.h>
#include <g3d.h>
#include <onx.h>

extern void onx_u_init();
extern void onx_u_loop();

extern char* touchuid;
extern char* motionuid;
extern char* buttonuid;
extern char* batteryuid;
extern char* useruid;
extern char* homeuid;
extern char* inventoryuid;

extern object* user;
extern object* responses;

extern volatile bool button_pressed;
extern bool face_on;

extern vec3  camera_pos;
extern float camera_yaw;

#endif
