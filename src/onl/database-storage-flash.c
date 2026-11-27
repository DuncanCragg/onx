
// shim for matching a storage (qspi-flash here) to the database-storage API

#include <inttypes.h>
#include <string.h>

#include <lib/items.h>
#include <lib/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onx/qspi-flash.h>
#include <lib/database.h>

#define QSPI_ERASE_BYTES 4096

static bool db_storage_flash_init(void){
  char allids[64];
  char* err = qspi_flash_init(allids);
  if(err){ log_write("qspi_flash_init error: %s\n", err); return false; }
  log_write("flash ids: %s\n", allids);
  return true;
}

// size is a whole number of sectors; sector_size must be a multiple of the 4KB erase size
static bool db_storage_flash_erase(uint32_t address, uint16_t size){
  if(size % QSPI_ERASE_BYTES){
    log_write("db_storage_flash_erase: size %d not a multiple of %d\n", size, QSPI_ERASE_BYTES);
    return false;
  }
  for(uint16_t off = 0; off < size; off += QSPI_ERASE_BYTES){
    char* err = qspi_flash_erase(address + off, QSPI_FLASH_ERASE_LEN_4KB, 0);
    if(err){ log_write("db_storage_flash_erase error: %s\n", err); return false; }
  }
  return true;
}

static bool db_storage_flash_write(uint32_t address, const uint8_t* buf, uint16_t size){
  char* err = qspi_flash_write(address, (uint8_t*)buf, size, 0);
  if(err){ log_write("db_storage_flash_write error: %s\n", err); return false; }
  return true;
}

static bool db_storage_flash_read(uint32_t address, uint8_t* buf, uint16_t size){
  char* err = qspi_flash_read(address, buf, size, 0);
  if(err){ log_write("db_storage_flash_read error: %s\n", err); return false; }
  return true;
}

database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage \"flash\"\n");

  database_storage* ds = mem_alloc(sizeof(database_storage));
  if(!ds) return 0;
  memset(ds, 0, sizeof(*ds));            // st must start out 0

  ds->storage_type = "flash";

  ds->sector_size  = sector_size;
  ds->sector_count = sector_count;

  ds->init  = db_storage_flash_init;
  ds->erase = db_storage_flash_erase;
  ds->write = db_storage_flash_write;
  ds->read  = db_storage_flash_read;

  return ds;
}
