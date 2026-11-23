
// shim for matching a storage (test in-mem here) to the database-storage API

#include <inttypes.h>

#include <onx/items.h>
#include <onx/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <onx/database.h>
#include "database-storage-test.h"

#define DB_MAX_STORAGE_TEST_SECTOR_SIZE  2048  // example numbers for max size
#define DB_MAX_STORAGE_TEST_SECTOR_COUNT    8

#define DB_MAX_SIZE (DB_MAX_STORAGE_TEST_SECTOR_SIZE * DB_MAX_STORAGE_TEST_SECTOR_COUNT)

uint8_t database_storage_test[DB_MAX_SIZE];

static void db_storage_test_init(){
}

static void db_storage_test_erase(uint32_t address, uint16_t size, void (*cb)()){
  for(uint16_t i=0; i<size; i++) database_storage_test[address+i]=0xff;
}

static void db_storage_test_write(uint32_t address, uint8_t* buf, uint16_t size, void (*cb)()){
  for(uint16_t i=0; i<size; i++) database_storage_test[address+i]=buf[i];
}

static void db_storage_test_read(uint32_t address, uint8_t* buf, uint16_t size, void (*cb)()){
  for(uint16_t i=0; i<size; i++) buf[i]=database_storage_test[address+i];
}

database_storage* database_storage_test_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage 'test'\n");

  database_storage* ds=mem_alloc(sizeof(database_storage));
  if(!ds) return 0;

  (*ds).sector_size  = sector_size;
  (*ds).sector_count = sector_count;

  (*ds).init   = db_storage_test_init;
  (*ds).erase  = db_storage_test_erase;
  (*ds).write  = db_storage_test_write;
  (*ds).read   = db_storage_test_read;

  return ds;
}

__attribute__((weak)) // can be overridden by real flash for test if device has it
database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  return database_storage_test_new(sector_size, sector_count);
}




