#ifndef ONP_H
#define ONP_H

#define ONN_LOCAL_ROOT_UID "uid-0"

#include <onn.h>

void onp_init();
bool onp_loop();
void onp_send_observe(char* uid, char* device);
void onp_send_object( char* uid, char* device);
void onn_recv_observe(observe obs);
void onn_recv_object(object* n);

object* object_from_text(char* text, bool need_uid_ver);

bool evaluate_device_logic(object* o, void* d);

#endif
