
// shim for matching a storage (null stub here) to the database-storage API

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onx/database.h>

static bool db_storage_null_init(){ }
static bool db_storage_null_erase(uint32_t address, uint16_t size){ }
static bool db_storage_null_write(uint32_t address, uint8_t* buf, uint16_t size){ }
static bool db_storage_null_read(uint32_t address, uint8_t* buf, uint16_t size){ buf[0]=0x0; }

database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage 'null'\n");

  database_storage* ds=mem_alloc(sizeof(database_storage));
  if(!ds) return 0;
  memset(ds, 0, sizeof(*ds));            // st must start out 0

  ds->sector_size  = sector_size;
  ds->sector_count = sector_count;

  ds->init   = db_storage_null_init;
  ds->erase  = db_storage_null_erase;
  ds->write  = db_storage_null_write;
  ds->read   = db_storage_null_read;

  return ds;
}





