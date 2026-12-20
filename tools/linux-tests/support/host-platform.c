#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>

#include <onx/mem.h>
#include <onx/log.h>
#include <onx/random.h>
#include <onx/time.h>
#include <onx/irq-callbacks.h>
#include <lib/database.h>
#include <lib/items.h>
#include <onn.h>
#include <onp.h>

bool mem_fillin_up = false;
void* mem_alloc_fl(char* func, int line, size_t n) { (void)func; (void)line; return calloc(1,n); }
void mem_free_fl(char* func, int line, void* p) { (void)func; (void)line; free(p); }
char* mem_strdup_fl(char* func, int line, const char* s) { (void)func; (void)line; return s? strdup(s): NULL; }
void mem_freestr_fl(char* func, int line, char* s) { (void)func; (void)line; free(s); }
void mem_strncpy(char* dst, const char* src, size_t n) { if(n) { strncpy(dst, src, n); dst[n-1] = 0; } }
void mem_init(void) {}
uint32_t mem_irq_violations(void) { return 0; }
uint32_t mem_used(void) { return 0; }
void mem_show_allocated(bool clear) { (void)clear; }
void mem_report_every(uint64_t ms) { (void)ms; }
void* mem_alloc_conf(size_t n, mem_region_t r, size_t a, uint32_t f) { (void)r; (void)a; (void)f; return calloc(1,n); }
size_t mem_cache_line(mem_region_t r) { (void)r; return 0; }
size_t mem_padded_size(mem_region_t r, size_t n) { (void)r; return n; }
int mem_cache_writeback(void* p, size_t n) { (void)p; (void)n; return 0; }
int mem_cache_invalidate(void* p, size_t n) { (void)p; (void)n; return 0; }
void mem_get_stats(mem_region_t r, mem_stats_t* s) { (void)r; memset(s,0,sizeof(*s)); }
int mem_region_of(const void* p, mem_region_t* r) { (void)p; (void)r; return -1; }
void mem_show_all_region_stats(char* where) { (void)where; }

const bool log_to_g2d=false, log_to_rtt=false, log_to_led=false, log_to_std=true;
volatile list* g2d_log_buffer = NULL;
int16_t log_write_mode(uint8_t mode, char* file, uint32_t line, const char* fmt, ...) {
  (void)mode; (void)file; (void)line;
  va_list ap; va_start(ap,fmt); int r=vprintf(fmt,ap); va_end(ap); return (int16_t)r;
}
void log_flash_current_file_line(char* file, uint32_t line, uint8_t r, uint8_t g, uint8_t b) {(void)file;(void)line;(void)r;(void)g;(void)b;}
void log_flush(void) {}
void log_init(void) {}
bool log_loop(void) { return false; }
void log_set_usb_cb(log_usb_cb cb) {(void)cb;}
void log_char_recvd(uint8_t ch) {(void)ch;}
void log_user_key_cb(void) {}
bool log_connected(void) { return true; }

static unsigned uid_seq = 1;
void random_init(void) {}
uint8_t random_byte(void) { return (uint8_t)(uid_seq++ * 37u + 11u); }
uint8_t random_ish_byte(void) { return random_byte(); }
static value* make_uid(const char* prefix) {
  char b[24];
  if(prefix && strlen(prefix) >= 4){
    snprintf(b, sizeof(b), "uid-%.4s-%02x%02x-%02x%02x-%02x%02x",
      prefix, random_ish_byte(), random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte(), random_ish_byte());
  } else {
    snprintf(b, sizeof(b), "uid-%02x%02x-%02x%02x-%02x%02x-%02x%02x",
      random_ish_byte(), random_ish_byte(), random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte(), random_ish_byte(), random_ish_byte());
  }
  return value_new(b);
}
value* random_uid(char* p) { return make_uid(p); }
value* random_device_uid(char* p) { return make_uid(p); }

static uint64_t host_ms = 1000;
void time_init(void) {}
void time_init_set(uint64_t es) {(void)es;}
uint32_t time_s(void) { return (uint32_t)(host_ms/1000); }
uint64_t time_ms(void) { return host_ms; }
uint64_t time_us(void) { return host_ms*1000; }
void time_delay_ms(uint32_t ms) { host_ms += ms; }
void time_delay_us(uint32_t us) { host_ms += us/1000; }
void time_es_set(uint64_t es) {(void)es;}
uint64_t time_es(void) { return 1700000000 + host_ms/1000; }
uint16_t time_tick(time_up_cb cb, void* a, uint32_t every) {(void)cb;(void)a;(void)every; return 1;}
uint16_t time_once(time_up_cb cb, void* a, uint32_t after) {(void)cb;(void)a;(void)after; return 1;}
bool time_stop(uint16_t id) {(void)id; return true;}
void irq_callbacks_loop(void) {}

/* In-memory flash used by ONN's real persistence layer. */
#define HOST_SECTOR_SIZE 2048
#define HOST_SECTOR_COUNT 16
static uint8_t flash[HOST_SECTOR_SIZE*HOST_SECTOR_COUNT];
static bool flash_initialised;
static bool db_init(void) { if(!flash_initialised) { memset(flash,0xff,sizeof(flash)); flash_initialised=true; } return true; }
static bool db_erase(uint32_t a,uint16_t n) { if(a+n>sizeof(flash)) return false; memset(flash+a,0xff,n); return true; }
static bool db_write(uint32_t a,const uint8_t* b,uint16_t n) { if(a+n>sizeof(flash)) return false; for(unsigned i=0;i<n;i++) flash[a+i]&=b[i]; return true; }
static bool db_read(uint32_t a,uint8_t* b,uint16_t n) { if(a+n>sizeof(flash)) return false; memcpy(b,flash+a,n); return true; }
database_storage* database_storage_new(uint16_t size,uint16_t count) {
  if(size!=HOST_SECTOR_SIZE || count>HOST_SECTOR_COUNT) return NULL;
  database_storage* d=calloc(1,sizeof(*d)); if(!d) return NULL;
  d->storage_type="host-memory"; d->sector_size=size; d->sector_count=count;
  d->init=db_init; d->erase=db_erase; d->write=db_write; d->read=db_read; return d;
}
const char* onn_test_uid_prefix="host";
const bool onn_test_clear_db=true;
const uint16_t onn_database_storage_sector_size=HOST_SECTOR_SIZE;
const uint16_t onn_database_storage_sector_count=HOST_SECTOR_COUNT;

void onp_init(void) {}
bool onp_loop(void) { return false; }
void onp_send_observe(char* uid,char* dev) {(void)uid;(void)dev;}
void onp_send_object(char* uid,char* dev) {(void)uid;(void)dev;}
void boot_feed_watchdog(void) {}
bool serial_loop(void) { return false; }
void show_bytes_and_chars(uint32_t a, uint8_t* b, uint16_t n) {(void)a;(void)b;(void)n;}
