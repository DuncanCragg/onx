
// Not sure what this is for: it's just a thin wrapper around
// qspi-flash. Move down to qspi-flash?

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onx/qspi-flash.h>
#include <onx/database.h>

#include <persistence.h>

#define FLASH_DB_SECTOR_SIZE  4096
#define FLASH_DB_SECTOR_COUNT  32 // 512 REVISIT: we only do 2Mb flash!
#define FLASH_SIZE (FLASH_DB_SECTOR_SIZE * FLASH_DB_SECTOR_COUNT)

static void flash_db_init(database_storage* db){
}

static void flash_db_erase(database_storage* db, uint32_t address, uint16_t len, void (*cb)()){
  char* err = qspi_flash_erase(address, QSPI_FLASH_ERASE_LEN_4KB, 0);
  if(err){ log_write("flash_db_erase error: %s", err); return; }
}

static void flash_db_write(database_storage* db, uint32_t address, uint8_t* buf, uint16_t len, void (*cb)()){
  char* err = qspi_flash_write(address, buf, len, 0);
  if(err){ log_write("flash_db_write error: %s", err); return; }
}

static void flash_db_read(database_storage* db, uint32_t address, uint8_t* buf, uint16_t len, void (*cb)()){
  char* err = qspi_flash_read(address, buf, len, 0);
  if(decent_string((char*)buf)) log_write("flash_db_read: len=%d len=%d [%s]\n", len, strlen((char*)buf), buf);
  if(err){ log_write("flash_db_read error: %s", err); return; }
}

static void flash_db_format(database_storage* db){
  log_write("flash_db_format\n");
  for(uint16_t s=0; s < db->sector_count; s++){
    flash_db_erase(db, db->sector_size * s, db->sector_size, 0);
    database_sector_info dsi;
    dsi.erase_count = (s==0? 2: 1);
    dsi.zero_term = 0;
    flash_db_write(db, db->sector_size * s, (uint8_t*)&dsi, sizeof(database_sector_info), 0);
    boot_feed_watchdog(); // REVISIT: use the callbacks, duh
    log_write(".");
    serial_loop();
  }
  log_write("\nflash_db_format done\n");
}

database_storage* flash_db_storage_new(){

  char allids[64];
  char* err = qspi_flash_init(allids);
  if(err){ log_write("persistence_init error: %s", err); return 0; }
  else     log_write("flash: %s\n", allids);

  database_storage* db=mem_alloc(sizeof(database_storage));
  if(!db) return 0;

  (*db).sector_size  = FLASH_DB_SECTOR_SIZE;
  (*db).sector_count = FLASH_DB_SECTOR_COUNT;

  (*db).init   = flash_db_init;
  (*db).format = flash_db_format;
  (*db).erase  = flash_db_erase;
  (*db).write  = flash_db_write;
  (*db).read   = flash_db_read;

  return db;
}





