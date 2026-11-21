
// Not sure what this is for: it's just a thin wrapper around database.
// Move code up to ONN?

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onn.h>

#include <onx/database.h>

#include <persistence.h>

static database_storage* db = 0;

static list* keep_actives = 0;

database_storage* flash_db_storage_new();

list* persistence_init(){
  db = flash_db_storage_new();
  keep_actives = database_init(db, onn_test_clear_db);
  return keep_actives;
}

// for testing
list* persistence_reload(){
  database_free(db);
  keep_actives = database_init(db, false);
  return keep_actives;
}

void  persistence_wipe(){
  if(db) database_wipe(db);
  else log_write("persistence_wipe but no db\n");
}

void persistence_dump(){
  if(db) database_dump(db);
  else log_write("persistence_dump but no db\n");
}

void persistence_get(char* uid, char* obj_text){
  uint16_t s = database_get(db, uid, 0, (uint8_t*)obj_text, MAX_OBJ_TEXT_LEN);
}

void persistence_put(char* uid, uint32_t ver, char* obj_text) {
  if(!obj_text || !(*obj_text)) return;
  bool ok=database_put(db, uid, ver, (uint8_t*)obj_text, strlen(obj_text)+1);
}


