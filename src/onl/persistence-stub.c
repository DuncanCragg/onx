
// Not sure what this is for: it's just a thin wrapper around database.
// Move code up to ONN?

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onn.h>

#include <persistence.h>

#define MAX_OBJECTS 64

static properties* persistence_objects_text=0;

static list* keep_actives = 0;

list* persistence_init(){
  persistence_objects_text=properties_new(MAX_OBJECTS);
  keep_actives = list_new(64);
  return 0;
}

// for testing
list* persistence_reload(){
  return keep_actives;
}

void  persistence_wipe(){
  log_write("persistence_wipe in stub\n");
}

void persistence_dump(){
  log_write("persistence_dump in stub\n");
}

void persistence_get(char* uid, char* obj_text){
  char* ot = properties_get(persistence_objects_text, uid);
  mem_strncpy(obj_text, ot, MAX_OBJ_TEXT_LEN);
}

void persistence_put(char* uid, uint32_t ver, char* obj_text) {
  mem_freestr(properties_del(persistence_objects_text, uid));
  properties_set(persistence_objects_text, uid, mem_strdup(obj_text));
  bool ka = strstr(obj_text, "Cache: keep-active");
  if(ka) list_vals_set_add(keep_actives, uid);
}


