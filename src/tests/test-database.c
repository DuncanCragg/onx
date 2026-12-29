#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include <lib/lib.h>
#include <onx/mem.h>
#include <lib/database.h>
#include <onx/log.h>

#include <onn.h>

#include <lib/tests.h>
#include "database-storage-test.h"

// ----------- database tests --------------------

/*
  Record layout on "flash" (see database.h):

    sector = 16 byte header, then records appended
    record = 16 byte header + uid + payload (with its 0) + pad to 4 bytes

  With a 128 byte sector, uid-xxx and the 26 byte test objects below, a record is
  16 + 7 + 26 = 49 -> 52 bytes, so a sector holds two (16 + 52 + 52 = 120).

  Six sectors. The head moves on when it has no room; the new head is the tail, erased,
  and the live objects of the sector after it are copied in first.

     head                                                    live objects
    | 0         | 1         | 2         | 3         | 4         | 5         |
    |+123/1     |           |           |           |           |           |
    |+abc/1     |           |           |           |           |           |   123 abc
                 (456 won't fit: tail 1 erased and becomes head)
    | 123/1     |+456/1     |           |           |           |           |
    | abc/1     |+def/1     |           |           |           |           |   123 456 abc def
    | 123/1     | 456/1     |+abc/2     |           |           |           |
    | abc/1     | def/1     |+def/2     |           |           |           |
    | 123/1     | 456/1     | abc/2     |+abc/3     |           |           |
    | abc/1     | def/1     | def/2     |+def/3     |           |           |
    | 123/1     | 456/1     | abc/2     | abc/3     |+abc/4     |           |
    | abc/1     | def/1     | def/2     | def/3     |+def/4     |           |
                 (abc/5 won't fit: 5 is erased, 0 is the next tail so 123 is copied)
    | 123/1     | 456/1     | abc/2     | abc/3     | abc/4     |*123/1*    |
    | abc/1     | def/1     | def/2     | def/3     | def/4     |+abc/5     |
                 (def/5 won't fit: 0 is erased, 1 is the next tail so 456 is copied)
    |*456/1*    |           | abc/2     | abc/3     | abc/4     | 123/1     |
    |+def/5     |           | def/2     | def/3     | def/4     | abc/5     |
*/

#define DB_TEST_SECTOR_SIZE  128
#define DB_TEST_SECTOR_COUNT   6

#define DB_RECORD_HEADER_SIZE 16   // see database.h
#define DB_SECTOR_HEADER_SIZE 16
#define DB_TEST_UID_LEN        7   // "uid-123" etc

// where the text of the record at (sector, offset) is, in the raw backing store
static char* record_text(uint16_t sector, uint16_t offset){
  return (char*)database_storage_test
         + sector * DB_TEST_SECTOR_SIZE + offset + DB_RECORD_HEADER_SIZE + DB_TEST_UID_LEN;
}

#define FIRST  DB_SECTOR_HEADER_SIZE
#define SECOND (DB_SECTOR_HEADER_SIZE + 52)

static uint32_t database_test_failures=0;

#define DB_TEST_CHECK(c) \
  do{ if(!(c)){ database_test_failures++; log_write("FAIL line %d: %s\n", __LINE__, #c); } }while(0)

static void database_test_report(char* what){
  tests_assert(database_test_failures==0, what);
  database_test_failures=0;
}

static database_storage* ds=0;

static void database_test_start(uint16_t sector_size, uint16_t sector_count, bool format){
  database_storage_test_reset();
  ds=database_storage_test_new(sector_size, sector_count);
  tests_assert(ds!=0, "test storage created");
  int rc=database_init(ds, format);
  tests_assert_equal_num(rc, DB_OK, "database_init");
}

static void database_test_end(){
  tests_assert_equal_num(database_storage_test_violations, 0, "no flash rule broken (write over written, alignment)");
  database_free(ds);
  mem_free(ds);
  ds=0;
}

static void database_test_reboot(){
  database_free(ds);
  database_storage_test_revive();
  int rc=database_init(ds, false);
  if(rc){ database_test_failures++; log_write("FAIL reboot: %s\n", database_strerror(rc)); }
}

// ----------- placement of records --------------------

static void database_test_layout(){

  log_write("----------- database layout tests --------------------\n");

  char* test_object_123_1 = "UID: uid-123 Ver: 1 type: x"; // length 25 or 26 with 0
  char* test_object_456_1 = "UID: uid-456 Ver: 1 type: x"; // these don't update

  char* test_object_abc_1 = "UID: uid-abc Ver: 1 type: x";
  char* test_object_def_1 = "UID: uid-def Ver: 1 type: x";

  char* test_object_abc_2 = "UID: uid-abc Ver: 2 type: x";
  char* test_object_def_2 = "UID: uid-def Ver: 2 type: x";

  char* test_object_abc_3 = "UID: uid-abc Ver: 3 type: x";
  char* test_object_def_3 = "UID: uid-def Ver: 3 type: x";

  char* test_object_abc_4 = "UID: uid-abc Ver: 4 type: x";
  char* test_object_def_4 = "UID: uid-def Ver: 4 type: x";

  char* test_object_abc_5 = "UID: uid-abc Ver: 5 type: x";
  char* test_object_def_5 = "UID: uid-def Ver: 5 type: x";

  char* test_object_aaa_1 = "UID: uid-aaa Ver: 1 type: x";
  char* test_object_bbb_1 = "UID: uid-bbb Ver: 1 type: x";
  char* test_object_ccc_1 = "UID: uid-ccc Ver: 1 type: x";

  uint8_t test_object_len = strlen(test_object_123_1) + 1;

  // ----- Initialisation
  database_test_start(DB_TEST_SECTOR_SIZE, DB_TEST_SECTOR_COUNT, true);

  int rc;

  // ----- Sector 0 Object 1
  rc=database_put(ds, "uid-123", 1, 0, (uint8_t*)test_object_123_1, test_object_len);
  tests_assert_equal_num(rc, DB_OK, "put uid-123/1");
  tests_assert_equal(record_text(0, FIRST), test_object_123_1, "uid-123/1 written to correct place");

  // ----- Sector 0 Object 2
  database_put(ds, "uid-abc", 1, 0, (uint8_t*)test_object_abc_1, test_object_len);
  tests_assert_equal(record_text(0, SECOND), test_object_abc_1, "uid-abc/1 written to correct place");

  // ----- Sector 1 Object 1
  database_put(ds, "uid-456", 1, 0, (uint8_t*)test_object_456_1, test_object_len);
  tests_assert_equal(record_text(1, FIRST), test_object_456_1, "uid-456/1 written to correct place");

  // ----- Sector 1 Object 2
  database_put(ds, "uid-def", 1, 0, (uint8_t*)test_object_def_1, test_object_len);
  tests_assert_equal(record_text(1, SECOND), test_object_def_1, "uid-def/1 written to correct place");

  // ----- Sector 2 Object 1
  database_put(ds, "uid-abc", 2, 0, (uint8_t*)test_object_abc_2, test_object_len);
  tests_assert_equal(record_text(2, FIRST), test_object_abc_2, "uid-abc/2 written to correct place");

  // ----- Sector 2 Object 2
  database_put(ds, "uid-def", 2, 0, (uint8_t*)test_object_def_2, test_object_len);
  tests_assert_equal(record_text(2, SECOND), test_object_def_2, "uid-def/2 written to correct place");

  // ----- Sector 3 Object 1
  database_put(ds, "uid-abc", 3, 0, (uint8_t*)test_object_abc_3, test_object_len);
  tests_assert_equal(record_text(3, FIRST), test_object_abc_3, "uid-abc/3 written to correct place");

  // ----- Sector 3 Object 2
  database_put(ds, "uid-def", 3, 0, (uint8_t*)test_object_def_3, test_object_len);
  tests_assert_equal(record_text(3, SECOND), test_object_def_3, "uid-def/3 written to correct place");

  // ----- Sector 4 Object 1
  database_put(ds, "uid-abc", 4, 0, (uint8_t*)test_object_abc_4, test_object_len);
  tests_assert_equal(record_text(4, FIRST), test_object_abc_4, "uid-abc/4 written to correct place");

  // ----- Re-initialisation
  database_show(ds);
  database_free(ds);
  rc=database_init(ds, false);
  tests_assert_equal_num(rc, DB_OK, "database_init without format");
  database_show(ds);

  // ----- Sector 4 Object 2
  database_put(ds, "uid-def", 4, 0, (uint8_t*)test_object_def_4, test_object_len);
  tests_assert_equal(record_text(4, SECOND), test_object_def_4, "uid-def/4 written to correct place");

  // ----- Sector 5: 0 is the next tail, so uid-123 is copied in ahead of the new object
  database_put(ds, "uid-abc", 5, 0, (uint8_t*)test_object_abc_5, test_object_len);
  tests_assert_equal(record_text(5, FIRST),  test_object_123_1, "uid-123 safe from erase");
  tests_assert_equal(record_text(5, SECOND), test_object_abc_5, "uid-abc/5 written to correct place");

  // ----- Sector 0: 1 is the next tail, so uid-456 is copied in
  database_put(ds, "uid-def", 5, 0, (uint8_t*)test_object_def_5, test_object_len);
  tests_assert_equal(record_text(0, FIRST),  test_object_456_1, "uid-456 safe from erase");
  tests_assert_equal(record_text(0, SECOND), test_object_def_5, "uid-def/5 written to correct place");

  // -------------------------------------------------------

  char b[128];
  int s;

  s=database_get(ds, "uid-123", (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-123 Ver: 1 type: x", "can get uid-123");
  tests_assert_equal_num(s, test_object_len, "length correct");

  s=database_get(ds, "uid-456", (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-456 Ver: 1 type: x", "can get uid-456");
  tests_assert_equal_num(s, test_object_len, "length correct");

  s=database_get(ds, "uid-abc", (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-abc Ver: 5 type: x", "can get uid-abc");
  tests_assert_equal_num(s, test_object_len, "length correct");

  s=database_get(ds, "uid-def", (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-def Ver: 5 type: x", "can get uid-def");
  tests_assert_equal_num(s, test_object_len, "length correct");

  tests_assert_equal_num(database_get(ds, "uid-zzz", (uint8_t*)b, 128), DB_ERR_NOT_FOUND, "unknown uid not found");

  // ------------------------------------------

  database_show(ds);

  // 4 live objects of 52 bytes; room for 6 under the fill limit
  rc=database_put(ds, "uid-aaa", 1, 0, (uint8_t*)test_object_aaa_1, test_object_len);
  tests_assert_equal_num(rc, DB_OK, "can add 1 more");
  rc=database_put(ds, "uid-bbb", 1, 0, (uint8_t*)test_object_bbb_1, test_object_len);
  tests_assert_equal_num(rc, DB_OK, "can add 2 more");

  uint32_t erases=database_storage_test_erase_count;
  rc=database_put(ds, "uid-ccc", 1, 0, (uint8_t*)test_object_ccc_1, test_object_len);
  tests_assert_equal_num(rc, DB_ERR_FULL, "can't add 3 more");
  tests_assert_equal_num(database_storage_test_erase_count, erases, "refused put erased nothing");

  tests_assert_equal_num(database_check(ds), 0, "database consistent");

  database_test_end();
}

// ----------- api --------------------

static void keep_active_counter(const char* uid, void* ctx){ (*(int*)ctx)++; }

static void database_test_api(){

  log_write("----------- database api tests --------------------\n");

  database_test_start(DB_TEST_SECTOR_SIZE, DB_TEST_SECTOR_COUNT, false); // blank flash: formats itself

  char b[128];

  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), DB_ERR_NOT_FOUND, "empty db has nothing");

  tests_assert_equal_num(database_put(ds, "uid-a", 1, 0, (uint8_t*)"hello", 6), DB_OK, "put");
  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), 6, "get returns length with 0");
  tests_assert_equal(b, "hello", "get returns text");
  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 3), DB_ERR_BUF_SMALL, "buffer too small");

  database_put(ds, "uid-a", 2, DB_FLAG_KEEP_ACTIVE, (uint8_t*)"hello2", 7);
  database_put(ds, "uid-b", 1, DB_FLAG_KEEP_ACTIVE, (uint8_t*)"bee", 4);
  database_put(ds, "uid-c", 1, 0, (uint8_t*)"cee", 4);

  tests_assert_equal_num(database_put(ds, "uid-x", 1, 0, (uint8_t*)"no-nul", 6), DB_ERR_BAD_ARG, "text must end in 0");
  tests_assert_equal_num(database_put(ds, "", 1, 0, (uint8_t*)"x", 2), DB_ERR_BAD_ARG, "uid can't be empty");

  char big[200]; memset(big, 'z', sizeof(big)-1); big[sizeof(big)-1]=0;
  tests_assert_equal_num(database_put(ds, "uid-big", 1, 0, (uint8_t*)big, sizeof(big)), DB_ERR_TOO_BIG, "can't be bigger than a sector");

  database_test_reboot();

  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), 7, "survives reboot");
  tests_assert_equal(b, "hello2", "latest version after reboot");

  uint32_t ver=0; uint8_t flags=0;
  tests_assert(database_info(ds, "uid-a", &ver, &flags), "info finds uid-a");
  tests_assert_equal_num(ver, 2, "version");
  tests_assert_equal_num(flags, DB_FLAG_KEEP_ACTIVE, "keep-active flag");
  tests_assert(!database_info(ds, "uid-nope", 0, 0), "info doesn't find unknown uid");

  int ka_count=0;
  database_keep_actives(ds, keep_active_counter, &ka_count);
  tests_assert_equal_num(ka_count, 2, "two keep-active objects");

  tests_assert_equal_num(database_delete(ds, "uid-a"), DB_OK, "delete");
  tests_assert_equal_num(database_delete(ds, "uid-nope"), DB_OK, "deleting nothing is fine");
  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), DB_ERR_NOT_FOUND, "deleted");

  database_test_reboot();

  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), DB_ERR_NOT_FOUND, "still deleted after reboot");
  tests_assert_equal_num(database_get(ds, "uid-c", (uint8_t*)b, 128), 4, "others unharmed");
  tests_assert_equal_num(database_put(ds, "uid-a", 3, 0, (uint8_t*)"back", 5), DB_OK, "can be re-created");

  database_test_reboot();

  tests_assert_equal_num(database_get(ds, "uid-a", (uint8_t*)b, 128), 5, "re-created survives reboot");
  tests_assert_equal(b, "back", "re-created text");

  tests_assert_equal_num(database_check(ds), 0, "database consistent");
  database_test_report("api checks");
  database_test_end();
}

// ----------- full / index full --------------------

static void database_test_full(){

  log_write("----------- database full tests --------------------\n");

  database_test_start(256, 10, true);

  char v[41]; memset(v, 'q', 40); v[40]=0;     // ~64 byte records, ~3 to a sector

  int n=0, rc=DB_OK;
  for(; n<200; n++){
    char uid[16]; snprintf(uid, 16, "uid-f%03d", n);
    rc=database_put(ds, uid, 1, 0, (uint8_t*)v, 41);
    if(rc!=DB_OK) break;
  }
  tests_assert_equal_num(rc, DB_ERR_FULL, "fills up");
  log_write("stored %d objects before full\n", n);
  tests_assert(n>=16, "a useful amount fits");

  uint32_t erases=database_storage_test_erase_count;
  for(int i=0; i<20; i++){
    char uid[16]; snprintf(uid, 16, "uid-g%03d", i);
    DB_TEST_CHECK(database_put(ds, uid, 1, 0, (uint8_t*)v, 41)==DB_ERR_FULL);
  }
  tests_assert_equal_num(database_storage_test_erase_count, erases, "20 refused puts: no erases, no wear");

  for(int i=0; i<100; i++){                    // existing objects can still be updated when full
    char uid[16]; snprintf(uid, 16, "uid-f%03d", i % n);
    DB_TEST_CHECK(database_put(ds, uid, 2, 0, (uint8_t*)v, 41)==DB_OK);
  }
  DB_TEST_CHECK(database_check(ds)==0);

  DB_TEST_CHECK(database_delete(ds, "uid-f000")==DB_OK);       // deleting makes room
  DB_TEST_CHECK(database_put(ds, "uid-new", 1, 0, (uint8_t*)v, 41)==DB_OK);

  database_test_reboot();
  DB_TEST_CHECK(database_check(ds)==0);
  database_test_report("full checks");
  database_test_end();

  // ----- records over half a sector pack badly: capacity drops, but refusal stays clean

  database_test_start(256, 10, true);
  char w[100]; memset(w, 'q', 99); w[99]=0;
  for(n=0; n<50; n++){
    char uid[16]; snprintf(uid, 16, "uid-h%03d", n);
    rc=database_put(ds, uid, 1, 0, (uint8_t*)w, 100);
    if(rc!=DB_OK) break;
  }
  tests_assert_equal_num(rc, DB_ERR_FULL, "big records fill up");
  log_write("stored %d big objects before full\n", n);
  erases=database_storage_test_erase_count;
  DB_TEST_CHECK(database_put(ds, "uid-zzz", 1, 0, (uint8_t*)w, 100)==DB_ERR_FULL);
  tests_assert_equal_num(database_storage_test_erase_count, erases, "big refused put: no erases");
  tests_assert_equal_num(database_check(ds), 0, "consistent");
  database_test_end();

  // ----- index full: sector 128 x 40 gives room for 80 objects

  database_test_start(128, 40, true);
  database_stats stats; database_get_stats(ds, &stats);
  log_write("max objects %d\n", (int)stats.max_objects);
  for(n=0; n<1000; n++){
    char uid[16]; snprintf(uid, 16, "u%04d", n);
    rc=database_put(ds, uid, 1, 0, (uint8_t*)"x", 2);
    if(rc!=DB_OK) break;
  }
  tests_assert_equal_num(rc, DB_ERR_INDEX_FULL, "index fills up");
  tests_assert_equal_num(n, stats.max_objects, "as many objects as the index allows");
  tests_assert_equal_num(database_put(ds, "u0000", 2, 0, (uint8_t*)"y", 2), DB_OK, "updates still fine");
  tests_assert_equal_num(database_check(ds), 0, "consistent");
  database_test_end();
}

// ----------- damage --------------------

static void database_test_corruption(){

  log_write("----------- database corruption tests --------------------\n");

  database_test_start(256, 10, true);

  for(int i=0; i<6; i++){
    char uid[16], v[48];
    snprintf(uid, 16, "uid-r%d", i);
    snprintf(v, 48, "value-%d-xxxxxxxxxxxx", i);
    database_put(ds, uid, 1, 0, (uint8_t*)v, strlen(v)+1);
  }

  // find uid-r3's text in the raw store and flip one bit
  char* at=0;
  for(uint16_t i=0; i<256*10-12; i++){
    if(!memcmp(database_storage_test+i, "value-3-xxxx", 12)){ at=(char*)database_storage_test+i; break; }
  }
  tests_assert(at!=0, "found record to damage");
  at[3]^=0x04;

  char b[128];
  tests_assert_equal_num(database_get(ds, "uid-r3", (uint8_t*)b, 128), DB_ERR_CRC, "damage noticed on read");

  database_test_reboot();

  tests_assert_equal_num(database_get(ds, "uid-r3", (uint8_t*)b, 128), DB_ERR_NOT_FOUND, "damaged record dropped at boot");
  tests_assert(database_get(ds, "uid-r2", (uint8_t*)b, 128)>0, "record before it survives");
  tests_assert(database_get(ds, "uid-r4", (uint8_t*)b, 128)>0, "record after it survives");
  database_stats stats; database_get_stats(ds, &stats);
  tests_assert(stats.crc_errors>=1, "counted");
  tests_assert_equal_num(database_check(ds), 0, "consistent");

  database_test_end();
}

// ----------- model-based: random work, compared with a plain array --------------------

#define DB_TEST_OBJECTS 12

typedef struct { bool present; char val[160]; } db_test_value;
static db_test_value db_test_model[DB_TEST_OBJECTS];

static uint32_t db_test_rng=1;
static uint32_t db_test_rand(void){
  db_test_rng^=db_test_rng<<13; db_test_rng^=db_test_rng>>17; db_test_rng^=db_test_rng<<5;
  return db_test_rng;
}

static int db_test_hot=DB_TEST_OBJECTS;   // only the first few are updated after the initial fill: the rest are cold
static int db_test_op_index=0;

typedef struct { int uid; bool is_delete; char val[160]; } db_test_inflight;
static db_test_inflight db_test_in_flight;
static bool db_test_have_in_flight=false;

static void db_test_make_value(char* o, int maxlen){
  int len=8 + db_test_rand() % (maxlen-8);
  for(int i=0; i<len; i++) o[i]=(db_test_rand()%9==0)? ' ': 'a' + db_test_rand()%26;
  o[len]=0;
}

// false if the storage lost power part way through
static bool db_test_op(int maxlen){
  bool filling = db_test_hot < DB_TEST_OBJECTS && db_test_op_index < DB_TEST_OBJECTS;
  int u = filling? db_test_op_index: (int)(db_test_rand() % db_test_hot);
  int r = filling? 0: (int)(db_test_rand() % 100);
  db_test_op_index++;
  char uid[24]; snprintf(uid, 24, "uid-t%02d", u);
  db_test_have_in_flight=false;

  if(r<70){
    char v[160]; db_test_make_value(v, maxlen);
    int rc=database_put(ds, uid, 1 + db_test_rand()%1000, 0, (uint8_t*)v, strlen(v)+1);
    if(rc==DB_OK){ db_test_model[u].present=true; strcpy(db_test_model[u].val, v); }
    else if(rc==DB_ERR_FULL || rc==DB_ERR_INDEX_FULL){ /* refused cleanly: nothing changed */ }
    else{ db_test_have_in_flight=true; db_test_in_flight.uid=u; db_test_in_flight.is_delete=false; strcpy(db_test_in_flight.val, v); return false; }
  }
  else if(r<85){
    int rc=database_delete(ds, uid);
    if(rc==DB_OK) db_test_model[u].present=false;
    else{ db_test_have_in_flight=true; db_test_in_flight.uid=u; db_test_in_flight.is_delete=true; return false; }
  }
  else{
    char b[256]; int rc=database_get(ds, uid, (uint8_t*)b, sizeof(b));
    if(db_test_model[u].present) DB_TEST_CHECK(rc>0 && !strcmp(b, db_test_model[u].val));
    else                         DB_TEST_CHECK(rc==DB_ERR_NOT_FOUND);
  }
  return true;
}

static void db_test_verify_exact(char* what){
  for(int i=0; i<DB_TEST_OBJECTS; i++){
    char uid[16], b[256]; snprintf(uid, 16, "uid-t%02d", i);
    int rc=database_get(ds, uid, (uint8_t*)b, sizeof(b));
    if(db_test_model[i].present){
      if(!(rc>0 && !strcmp(b, db_test_model[i].val))){ database_test_failures++; log_write("FAIL %s: %s wrong\n", what, uid); }
    }
    else if(rc!=DB_ERR_NOT_FOUND){ database_test_failures++; log_write("FAIL %s: %s should be absent\n", what, uid); }
  }
  if(database_check(ds)){ database_test_failures++; log_write("FAIL %s: database_check\n", what); }
}

// after a power cut each object is either as acknowledged, or (for the one operation in flight) as it would have been
static void db_test_reconcile(char* what){
  for(int i=0; i<DB_TEST_OBJECTS; i++){
    char uid[16], b[256]; snprintf(uid, 16, "uid-t%02d", i);
    int rc=database_get(ds, uid, (uint8_t*)b, sizeof(b));
    bool present = rc>0;
    bool ok = (present==db_test_model[i].present) && (!present || !strcmp(b, db_test_model[i].val));
    if(!ok && db_test_have_in_flight && db_test_in_flight.uid==i){
      if(db_test_in_flight.is_delete) ok = !present;
      else                            ok = present && !strcmp(b, db_test_in_flight.val);
    }
    if(!ok){ database_test_failures++; log_write("FAIL %s: %s inconsistent after power cut (rc %d)\n", what, uid, rc); }
    if(rc>0 || rc==DB_ERR_NOT_FOUND){ db_test_model[i].present=present; if(present) strcpy(db_test_model[i].val, b); }
  }
  if(database_check(ds)){ database_test_failures++; log_write("FAIL %s: database_check after power cut\n", what); }
}

#define DB_TEST_MODEL_SECTOR_SIZE  256
#define DB_TEST_MODEL_SECTOR_COUNT  10

#ifndef DB_TEST_LONG_RUN_OPS
#define DB_TEST_LONG_RUN_OPS 3000
#endif

static void database_test_long_run(){

  log_write("----------- database long run test --------------------\n");

  database_test_start(DB_TEST_MODEL_SECTOR_SIZE, DB_TEST_MODEL_SECTOR_COUNT, true);

  memset(db_test_model, 0, sizeof(db_test_model));
  db_test_rng=777; db_test_hot=3; db_test_op_index=0;

  for(int i=0; i<DB_TEST_LONG_RUN_OPS; i++){
    DB_TEST_CHECK(db_test_op(80));
    if(i % 97 == 0) database_test_reboot();
    if(i % 500 == 0) db_test_verify_exact("long run");
  }
  db_test_verify_exact("long run end");
  db_test_hot=DB_TEST_OBJECTS;

  log_write("%d operations, %d sector erases\n", DB_TEST_LONG_RUN_OPS, (int)database_storage_test_erase_count);
  database_test_report("long run: many laps of the ring, reboots, cold data, always matches the model");
  database_test_end();
}

// ----------- power cut at every write and erase --------------------

/*
  Runs a workload on a fresh database with the power cut at the nth write-or-erase,
  "reboots", checks every object is as it should be, carries on, checks again, reboots, checks again.
  Sweeping n over every write and erase of the workload covers every torn write and torn erase,
  including a power cut half way through the copying of live objects when a sector is recycled.

  DB_TEST_CRASH_STEP 1 tries every point (a few thousand runs per configuration); the default
  tries every 5th to keep device test time reasonable.
*/

#ifndef DB_TEST_CRASH_STEP
#define DB_TEST_CRASH_STEP 5
#endif

#ifndef DB_TEST_CRASH_SEEDS
#define DB_TEST_CRASH_SEEDS 1
#endif

static uint32_t db_test_recoveries=0;

// returns number of storage operations the workload used
static uint32_t db_test_crash_run(int seed, uint32_t crash_at, int maxlen){

  memset(db_test_model, 0, sizeof(db_test_model));
  db_test_have_in_flight=false;
  db_test_op_index=0;
  db_test_rng=1000+seed;

  database_storage_test_reset();
  ds=database_storage_test_new(DB_TEST_MODEL_SECTOR_SIZE, DB_TEST_MODEL_SECTOR_COUNT);
  if(crash_at) database_storage_test_crash_after(crash_at, 99 + crash_at);

  int rc=database_init(ds, true);
  bool died = rc!=DB_OK;

  for(int i=0; !died && i<250; i++){
    if(!db_test_op(maxlen)) died=true;
  }
  uint32_t ops=database_storage_test_ops();

  if(died){
    database_free(ds);
    database_storage_test_revive();
    rc=database_init(ds, false);
    if(rc){
      database_test_failures++;
      log_write("FAIL seed %d crash_at %d: init after power cut: %s\n", seed, (int)crash_at, database_strerror(rc));
    }
    else{
      database_stats stats; database_get_stats(ds, &stats);
      db_test_recoveries += stats.recoveries;
      db_test_reconcile("power cut");

      db_test_have_in_flight=false;
      for(int i=0; i<80; i++){
        if(!db_test_op(maxlen)){ database_test_failures++; log_write("FAIL op failed after recovery\n"); break; }
      }
      db_test_verify_exact("after recovery");
      database_test_reboot();
      db_test_verify_exact("after recovery and reboot");
    }
  }
  else if(!crash_at){
    db_test_verify_exact("no power cut");
  }
  if(database_storage_test_violations){
    database_test_failures++;
    log_write("FAIL seed %d crash_at %d: broke flash rules\n", seed, (int)crash_at);
  }
  if(ds->st) database_free(ds);
  mem_free(ds);
  ds=0;
  return ops;
}

static void database_test_power_cut(){

  log_write("----------- database power cut tests --------------------\n");

  db_test_recoveries=0;
  uint32_t points=0;

  for(int cfg=0; cfg<4; cfg++){
    int maxlen = (cfg & 1)? 120: 60;                 // big records need several recycled sectors per put
    db_test_hot = (cfg & 2)? 3: DB_TEST_OBJECTS;     // cold objects have to be copied every lap
    for(int seed=1; seed<=DB_TEST_CRASH_SEEDS; seed++){
      uint32_t total=db_test_crash_run(seed, 0, maxlen);
      for(uint32_t c=1; c<=total; c+=DB_TEST_CRASH_STEP){
        db_test_crash_run(seed, c, maxlen);
        points++;
      }
    }
  }
  db_test_hot=DB_TEST_OBJECTS;

  log_write("%d power cuts, %d interrupted recycles recovered\n", (int)points, (int)db_test_recoveries);
  tests_assert(db_test_recoveries>0, "power cuts during copying of live objects were exercised");
  database_test_report("every power cut recovered with nothing lost");
}

// ----------- run --------------------

void run_database_tests(){

  log_write("----------- database tests --------------------\n");

  database_test_layout();
  database_test_api();
  database_test_full();
  database_test_corruption();
  database_test_long_run();
#define NO_DATABASE_TEST_POWER_CUT // don't forget to do one before checking in
#ifdef  DO_DATABASE_TEST_POWER_CUT
  database_test_power_cut();
#endif

  // the shared test region now holds our scribbles: put the real database back in order if
  // it's a shared "test" storage type
  if(!strcmp(onn_persist_type(), "test")) onn_persist_wipe();
}

// ----------- end database tests --------------------
