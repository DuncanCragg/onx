#ifndef PERSISTENCE_H
#define PERSISTENCE_H

list* persistence_init();
list* persistence_reload();
void  persistence_wipe();

void  persistence_get(char* uid, char* obj_text);
void  persistence_put(char* uid, uint32_t ver, char* obj_text);

void  persistence_dump();

#endif
