
#include <string.h>
#include <stdlib.h>

#include <onx/lib.h>
#include <onx/mem.h>
#include <onx/database.h>
#include <onx/log.h>

#include <onn.h>

#include <tests.h>
#include "database-storage-test.h"

// ----------- database tests --------------------

/*
      2/ww        2/ww        2/ww/head   1/tail
    | 0         | 1         | 2         | 3         |
    |+uid-abc/1+|+uid-def/1+|+uid-def/2+|           | +6 new no erase
    |+uid-123/1+|+uid-456/1+|+uid-abc/2+|           |

      2/tail      2           2           2/ww/head
    | 0         | 1         | 2         | 3         |
    | uid-abc/1 | uid-def/1 | uid-def/2 |+uid-abc/3+| +uid-abc/3
    | uid-123/1 | uid-456/1 | uid-abc/2 |*uid-123/1*|

      3/eww/head  2/tail      2           2
    | 0         | 1         | 2         | 3         |
    |+uid-def/3+| uid-def/1 | uid-def/2 | uid-abc/3 | +uid-def/3
    |*uid-456/1*| uid-456/1 | uid-abc/2 | uid-123/1 |

      3/w         3/eww/head  2/tail      2
    | 0         | 1         | 2         | 3         |
    | uid-def/3 |+uid-def/4+| uid-def/2 | uid-abc/3 | +uid-def/4
    | uid-456/1 |+uid-abc/4+| uid-abc/2 | uid-123/1 | +uid-abc/4

      3           3           3/ew/head   2/tail
    | 0         | 1         | 2         | 3         |
    | uid-def/3 | uid-def/4 |+uid-abc/5+| uid-abc/3 | +uid-abc/5
    | uid-456/1 | uid-abc/4 |*uid-123/1*| uid-123/1 |

      3/tail      3           3           3/ew/head
    | 0         | 1         | 2         | 3         |
    | uid-def/3 | uid-def/4 | uid-abc/5 |+uid-def/5+| +uid-def/5
    | uid-456/1 | uid-abc/4 | uid-123/1 |*uid-456/1*|
*/


#define DB_STORAGE_TEST_SECTOR_SIZE  64
#define DB_STORAGE_TEST_SECTOR_COUNT  4

void run_database_tests(){

  log_write("----------- database tests --------------------\n");

  char* test_object_123_1 = "UID: uid-123 Ver: 1 is: x"; // length 25 or 26 with 0; 28 aligned to 32bits
  char* test_object_456_1 = "UID: uid-456 Ver: 1 is: x"; // these don't update

  char* test_object_abc_1 = "UID: uid-abc Ver: 1 is: x";
  char* test_object_def_1 = "UID: uid-def Ver: 1 is: x";

  char* test_object_abc_2 = "UID: uid-abc Ver: 2 is: x";
  char* test_object_def_2 = "UID: uid-def Ver: 2 is: x";

  char* test_object_abc_3 = "UID: uid-abc Ver: 3 is: x";
  char* test_object_def_3 = "UID: uid-def Ver: 3 is: x";

  char* test_object_abc_4 = "UID: uid-abc Ver: 4 is: x";
  char* test_object_def_4 = "UID: uid-def Ver: 4 is: x";

  char* test_object_abc_5 = "UID: uid-abc Ver: 5 is: x";
  char* test_object_def_5 = "UID: uid-def Ver: 5 is: x";

  char* test_object_aaa_1 = "UID: uid-aaa Ver: 1 is: x";
  char* test_object_bbb_1 = "UID: uid-bbb Ver: 1 is: x";
  char* test_object_ccc_1 = "UID: uid-ccc Ver: 1 is: x";

  uint8_t test_object_len = strlen(test_object_123_1) + 1;
  uint8_t test_object_len_aligned = ALIGN_RH_TO_32_BIT(test_object_len);


  // ----- Initialisation
  database_storage* ds = database_storage_test_new(DB_STORAGE_TEST_SECTOR_SIZE, DB_STORAGE_TEST_SECTOR_COUNT);
  list_free(database_init(ds, true), false);

  char* base = (char*)database_storage_test + sizeof(database_sector_info);
  uint16_t w_point;

  // ----- Sector 0 Object 1
  database_put(ds, "uid-123", 1, (uint8_t*)test_object_123_1, test_object_len);
  w_point = 0;
  tests_assert_equal(base + w_point, test_object_123_1, "uid-123/1 written to correct place");

  // ----- Sector 0 Object 2
  database_put(ds, "uid-abc", 1, (uint8_t*)test_object_abc_1, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 0 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_abc_1, "uid-abc/1 written to correct place");

  // ----- Sector 1 Object 1
  database_put(ds, "uid-456", 1, (uint8_t*)test_object_456_1, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE;
  tests_assert_equal(base + w_point, test_object_456_1, "uid-456/1 written to correct place");

  // ----- Sector 1 Object 2
  database_put(ds, "uid-def", 1, (uint8_t*)test_object_def_1, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 1 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_def_1, "uid-def/1 written to correct place");

  // ----- Sector 2 Object 1
  database_put(ds, "uid-abc", 2, (uint8_t*)test_object_abc_2, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 2;
  tests_assert_equal(base + w_point, test_object_abc_2, "uid-abc/2 written to correct place");

  // ----- Sector 2 Object 2
  database_put(ds, "uid-def", 2, (uint8_t*)test_object_def_2, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 2 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_def_2, "uid-def/2 written to correct place");

  // ----- Sector 3 Object 1
  database_put(ds, "uid-abc", 3, (uint8_t*)test_object_abc_3, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 3;
  tests_assert_equal(base + w_point, test_object_123_1, "uid-123 safe from erase");
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 3 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_abc_3, "uid-abc/3 written to correct place");

  // ----- Sector 0 Object 1
  database_put(ds, "uid-def", 3, (uint8_t*)test_object_def_3, test_object_len);
  w_point = 0;
  tests_assert_equal(base + w_point, test_object_456_1, "uid-456 safe from erase");
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 0 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_def_3, "uid-def/3 written to correct place");

  // ----- Sector 1 Object 1
  database_put(ds, "uid-abc", 4, (uint8_t*)test_object_abc_4, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE;
  tests_assert_equal(base + w_point, test_object_abc_4, "uid-abc/4 written to correct place");

  // ----- Re-initialisation
  database_show(ds);
  database_free(ds);
  list_free(database_init(ds, false), false);
  database_show(ds);

  // ----- Sector 1 Object 2
  database_put(ds, "uid-def", 4, (uint8_t*)test_object_def_4, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 1 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_def_4, "uid-def/4 written to correct place");

  // ----- Sector 2 Object 1
  database_put(ds, "uid-abc", 5, (uint8_t*)test_object_abc_5, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 2;
  tests_assert_equal(base + w_point, test_object_123_1, "uid-123 safe from erase");
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 2 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_abc_5, "uid-abc/5 written to correct place");

  // ----- Sector 3 Object 1
  database_put(ds, "uid-def", 5, (uint8_t*)test_object_def_5, test_object_len);
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 3;
  tests_assert_equal(base + w_point, test_object_456_1, "uid-456 safe from erase");
  w_point = DB_STORAGE_TEST_SECTOR_SIZE * 3 + test_object_len_aligned;
  tests_assert_equal(base + w_point, test_object_def_5, "uid-def/5 written to correct place");

  // -------------------------------------------------------

  char b[128];
  uint16_t s;

  s=database_get(ds, "uid-123", 0, (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-123 Ver: 1 is: x", "can get uid-123");
  tests_assert_equal_num(s, test_object_len_aligned, "length correct");

  s=database_get(ds, "uid-456", 0, (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-456 Ver: 1 is: x", "can get uid-456");
  tests_assert_equal_num(s, test_object_len_aligned, "length correct");

  s=database_get(ds, "uid-abc", 0, (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-abc Ver: 5 is: x", "can get uid-abc");
  tests_assert_equal_num(s, test_object_len_aligned, "length correct");

  s=database_get(ds, "uid-def", 0, (uint8_t*)b, 128);
  tests_assert_equal(b, "UID: uid-def Ver: 5 is: x", "can get uid-def");
  tests_assert_equal_num(s, test_object_len_aligned, "length correct");

  // ------------------------------------------

  database_show(ds);

  bool ok;
  ok=database_put(ds, "uid-aaa", 1, (uint8_t*)test_object_aaa_1, test_object_len);
  tests_assert(ok, "can add 1 more");
  ok=database_put(ds, "uid-bbb", 1, (uint8_t*)test_object_bbb_1, test_object_len);
  tests_assert(ok, "can add 2 more");
  ok=database_put(ds, "uid-ccc", 1, (uint8_t*)test_object_ccc_1, test_object_len);
  tests_assert(!ok, "can't add 3 more");

  // ------------------------------------------

  database_show(ds);

  database_free(ds);
  mem_free(ds);

  onn_persist_wipe();
}

// ----------- end database tests --------------------


























