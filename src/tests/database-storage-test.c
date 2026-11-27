
// shim for matching a storage (test in-mem here) to the database-storage API
//
// Behaves like NOR flash: erase sets bytes to 0xff, a write can only clear bits, and
// (for the benefit of the tests) writing over anything that was not erased is counted.
// It can also "lose power" part way through a write or erase.

#include <inttypes.h>
#include <string.h>

#include <lib/items.h>
#include <lib/lib.h>
#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/mem.h>
#include <onx/log.h>

#include <lib/database.h>
#include "database-storage-test.h"

#define DB_MAX_STORAGE_TEST_SECTOR_SIZE  2048  // example numbers for max size
#define DB_MAX_STORAGE_TEST_SECTOR_COUNT    8

#define DB_MAX_SIZE (DB_MAX_STORAGE_TEST_SECTOR_SIZE * DB_MAX_STORAGE_TEST_SECTOR_COUNT)

uint8_t  database_storage_test[DB_MAX_SIZE];

uint32_t database_storage_test_erase_count=0;
uint32_t database_storage_test_violations=0;

static uint32_t ops=0;
static uint32_t fail_at=0;
static bool     dead=false;
static uint32_t rng=1;

static uint32_t next_random(void){
  rng^=rng<<13; rng^=rng>>17; rng^=rng<<5;
  return rng;
}

// true if this is the operation that loses power
static bool power_cut(void){
  ops++;
  if(fail_at && ops==fail_at){ dead=true; return true; }
  return false;
}

static bool db_storage_test_init(void){
  return true;
}

static bool db_storage_test_erase(uint32_t address, uint16_t size){
  if(dead) return false;
  if(address+size > DB_MAX_SIZE){ database_storage_test_violations++; return false; }
  if(power_cut()){
    if(next_random() & 1){                              // garbage
      for(uint16_t i=0; i<size; i++) database_storage_test[address+i]=(uint8_t)next_random();
    }
    else{                                               // only a prefix erased
      uint16_t p=next_random() % (size+1);
      for(uint16_t i=0; i<p; i++) database_storage_test[address+i]=0xff;
    }
    return false;
  }
  for(uint16_t i=0; i<size; i++) database_storage_test[address+i]=0xff;
  database_storage_test_erase_count++;
  return true;
}

static bool db_storage_test_write(uint32_t address, const uint8_t* buf, uint16_t size){
  if(dead) return false;
  if(address+size > DB_MAX_SIZE){ database_storage_test_violations++; return false; }
  if((address|size|(uintptr_t)buf) & 3) database_storage_test_violations++;
  bool cut=power_cut();
  uint16_t n=cut? (uint16_t)(next_random() % (size+1)): size;   // torn write: only a prefix lands
  for(uint16_t i=0; i<n; i++){
    if(database_storage_test[address+i]!=0xff) database_storage_test_violations++;
    database_storage_test[address+i] &= buf[i];
  }
  return !cut;
}

static bool db_storage_test_read(uint32_t address, uint8_t* buf, uint16_t size){
  if(dead) return false;
  if(address+size > DB_MAX_SIZE) return false;
  for(uint16_t i=0; i<size; i++) buf[i]=database_storage_test[address+i];
  return true;
}

void database_storage_test_reset(void){
  memset(database_storage_test, 0xff, DB_MAX_SIZE);
  database_storage_test_erase_count=0;
  database_storage_test_violations=0;
  ops=0; fail_at=0; dead=false;
}

uint32_t database_storage_test_ops(void){ return ops; }

void database_storage_test_crash_after(uint32_t n, uint32_t seed){
  fail_at = n? ops+n: 0;
  rng = seed? seed: 1;
}

void database_storage_test_revive(void){ dead=false; fail_at=0; }

bool database_storage_test_dead(void){ return dead; }

database_storage* database_storage_test_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage \"test\"\n");

  if((uint32_t)sector_size*sector_count > DB_MAX_SIZE){
    log_write("database_storage_test_new: %d x %d is too big for the test region\n", sector_size, sector_count);
    return 0;
  }

  database_storage* ds=mem_alloc(sizeof(database_storage));
  if(!ds) return 0;
  memset(ds, 0, sizeof(*ds));            // st must start out 0

  ds->storage_type = "test";

  ds->sector_size  = sector_size;
  ds->sector_count = sector_count;

  ds->init   = db_storage_test_init;
  ds->erase  = db_storage_test_erase;
  ds->write  = db_storage_test_write;
  ds->read   = db_storage_test_read;

  return ds;
}

__attribute__((weak)) // can be overridden by real flash for test if device has it
database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  return database_storage_test_new(sector_size, sector_count);
}
