
// shim for matching a storage (qspi-flash here) to the database-storage API

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onx/qspi-flash.h>
#include <onx/database.h>

static void db_storage_flash_init(){
  char allids[64];
  char* err = qspi_flash_init(allids);
  if(err) log_write("qspi_flash_init error: %s", err);
  else    log_write("flash ids: %s\n", allids);
}

static void db_storage_flash_erase(uint32_t address, uint16_t size, void (*cb)()){
  log_write("db_storage_flash_erase size=%d << should be sector size\n", size);
  char* err = qspi_flash_erase(address, QSPI_FLASH_ERASE_LEN_4KB, 0);
  if(err){ log_write("db_storage_flash_erase error: %s", err); return; }
}

static void db_storage_flash_write(uint32_t address, uint8_t* buf, uint16_t size, void (*cb)()){
  char* err = qspi_flash_write(address, buf, size, 0);
  if(err){ log_write("db_storage_flash_write error: %s", err); return; }
}

static void db_storage_flash_read(uint32_t address, uint8_t* buf, uint16_t size, void (*cb)()){
  char* err = qspi_flash_read(address, buf, size, 0);
//if(decent_string((char*)buf)) log_write("db_storage_flash_read: size=%d strlen=%d [%s]\n",
//                                                                size, strlen((char*)buf), buf);
  if(err){ log_write("db_storage_flash_read error: %s", err); return; }
}

database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage 'flash'\n");

  database_storage* ds=mem_alloc(sizeof(database_storage));
  if(!ds) return 0;

  (*ds).sector_size  = sector_size;
  (*ds).sector_count = sector_count;

  (*ds).init   = db_storage_flash_init;
  (*ds).erase  = db_storage_flash_erase;
  (*ds).write  = db_storage_flash_write;
  (*ds).read   = db_storage_flash_read;

  return ds;
}





