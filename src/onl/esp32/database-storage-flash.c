
// shim for matching a storage (esp32 external flash, via a data partition) to the
// database-storage API
//
// sector_size must be a multiple of the 4096 byte erase size.
// sector_count is clamped to what the partition holds, so passing a huge count (65535)
// means "use the whole partition".

#include <inttypes.h>
#include <string.h>

#include <esp_partition.h>
#include <esp_err.h>

#include <onx/mem.h>
#include <onx/log.h>

#include <lib/database.h>

#define ONX_DB_PARTITION_NAME    "onxdb"
#define ONX_DB_PARTITION_SUBTYPE 0x40

// Referenced from CMake with "-u database_storage_flash" so that the linker pulls this file out
// of the archive. Otherwise the weak database_storage_new() in the test shim is already
// satisfying the reference, and this strong one is never linked.
int database_storage_flash = 1;

static const esp_partition_t* part = 0;

static const esp_partition_t* find_partition(void){
  if(!part){
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    (esp_partition_subtype_t)ONX_DB_PARTITION_SUBTYPE,
                                    ONX_DB_PARTITION_NAME);
  }
  return part;
}

static bool db_storage_esp32_init(void){
  if(!find_partition()){
    log_write("db storage: no '%s' data partition (subtype 0x%x) - see partitions.csv\n",
              ONX_DB_PARTITION_NAME, ONX_DB_PARTITION_SUBTYPE);
    return false;
  }
  log_write("db storage: '%s' at 0x%x, %u bytes, erase size %u\n", ONX_DB_PARTITION_NAME,
            (unsigned)part->address, (unsigned)part->size, (unsigned)part->erase_size);
  return true;
}

static bool db_storage_esp32_erase(uint32_t address, uint16_t size){
  esp_err_t e = esp_partition_erase_range(part, address, size);
  if(e != ESP_OK){ log_write("db_storage_esp32_erase @%u: %s\n", (unsigned)address, esp_err_to_name(e)); return false; }
  return true;
}

static bool db_storage_esp32_write(uint32_t address, const uint8_t* buf, uint16_t size){
  esp_err_t e = esp_partition_write(part, address, buf, size);
  if(e != ESP_OK){ log_write("db_storage_esp32_write @%u: %s\n", (unsigned)address, esp_err_to_name(e)); return false; }
  return true;
}

static bool db_storage_esp32_read(uint32_t address, uint8_t* buf, uint16_t size){
  esp_err_t e = esp_partition_read(part, address, buf, size);
  if(e != ESP_OK){ log_write("db_storage_esp32_read @%u: %s\n", (unsigned)address, esp_err_to_name(e)); return false; }
  return true;
}

database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count){

  log_write("New database storage \"flash\"\n");

  if(!find_partition()){
    log_write("db storage: no '%s' data partition\n", ONX_DB_PARTITION_NAME);
    return 0;
  }
  if(sector_size == 0 || sector_size % part->erase_size){
    log_write("db storage: sector size %d is not a multiple of erase size %u\n", sector_size, (unsigned)part->erase_size);
    return 0;
  }

  uint32_t fit = part->size / sector_size;
  if(fit > 0xffff) fit = 0xffff;
  if(sector_count > fit){
    log_write("db storage: wanted %d sectors, partition holds %u: using that\n", sector_count, (unsigned)fit);
    sector_count = (uint16_t)fit;
  }

  database_storage* ds = mem_alloc(sizeof(database_storage));
  if(!ds) return 0;
  memset(ds, 0, sizeof(*ds));            // st must start out 0

  ds->storage_type = "flash";

  ds->sector_size  = sector_size;
  ds->sector_count = sector_count;

  ds->init  = db_storage_esp32_init;
  ds->erase = db_storage_esp32_erase;
  ds->write = db_storage_esp32_write;
  ds->read  = db_storage_esp32_read;

  return ds;
}
