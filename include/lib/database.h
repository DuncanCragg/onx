#ifndef DATABASE_H
#define DATABASE_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Round-robin (circular, log-structured) UID -> text-blob store.
 *
 * Flash layout
 * ------------
 *   [sector 0][sector 1] ... [sector N-1]        (a ring; N >= 3)
 *
 *   sector  = 16-byte header {magic, seq, format, crc} + records, appended in order
 *   record  = 16-byte header {len, ~len, ver, uid_len, flags, payload_len, crc}
 *             + uid bytes + payload bytes + zero pad to 4 bytes
 *
 *   - Newest data is in the "head" sector, the one with the highest seq.
 *   - The "tail" is the sector after the head: the oldest.
 *   - Replay at boot walks tail -> head: LAST WRITE WINS. Versions are
 *     stored for information only and never used for ordering.
 *   - Every record carries a CRC, so a torn write is detected and skipped.
 *   - Invariant: the tail never holds live data. When the head fills, the tail
 *     is erased to become the new head and the live records of the *next*
 *     sector are copied into it before anything else is written.
 *
 * Storage contract (backing store manager)
 * ----------------------------------------
 *   - sector_size must be a multiple of the flash erase size (4096 for QSPI)
 *     and a multiple of 4. Keep it <= 65532.
 *   - write(): address and size are multiples of 4, the area has been erased
 *     and is written at most once per erase. buf is word-aligned RAM.
 *   - All four functions return true on success.
 *   - Zero the struct (or at least set st = 0) before calling database_init().
 */

#define DB_OK               0
#define DB_ERR_BAD_ARG    (-1)
#define DB_ERR_TOO_BIG    (-2)  /* record cannot fit in a sector                   */
#define DB_ERR_FULL       (-3)  /* no room; NOTHING was erased or written          */
#define DB_ERR_INDEX_FULL (-4)  /* too many objects                                */
#define DB_ERR_IO         (-5)  /* storage reported a failure                      */
#define DB_ERR_NOT_FOUND  (-6)
#define DB_ERR_BUF_SMALL  (-7)
#define DB_ERR_CRC        (-8)  /* record on flash failed its checksum             */
#define DB_ERR_NOMEM      (-9)
#define DB_ERR_GEOMETRY  (-10)
#define DB_ERR_READONLY  (-11)  /* index overflowed during replay; not safe to GC  */
#define DB_ERR_CORRUPT   (-12)  /* internal invariant broken                       */

#define DB_FLAG_KEEP_ACTIVE 0x01  /* object is kicked at boot (see database_keep_actives) */
#define DB_FLAG_TOMBSTONE   0x02  /* internal: object deleted                              */

struct database_state;

typedef struct database_storage {

  char* storage_type; // "flash", "test", "null" are current choices

  uint16_t sector_size;   // 4096 for qspi_flash / mmap; >= 256 for tests
  uint16_t sector_count;  //  512 for 16Mbit qspi_flash

  bool (*init) (void);
  bool (*erase)(uint32_t address,                      uint16_t size);
  bool (*write)(uint32_t address, const uint8_t* buf,  uint16_t size);
  bool (*read) (uint32_t address,       uint8_t* buf,  uint16_t size);

  struct database_state* st;

} database_storage;

typedef struct database_stats {
  uint32_t objects;
  uint32_t max_objects;
  uint32_t index_bytes;      // RAM currently used by the uid index (grows with object count)
  uint32_t live_bytes;
  uint32_t capacity_bytes;   // live_bytes is never allowed to exceed this
  uint32_t head_sector;
  uint32_t head_offset;
  uint32_t head_seq;
  uint32_t erases;           // sector erases by GC since init (format not counted)
  uint32_t gc_copies;        // records moved by GC since init
  uint32_t crc_errors;       // bad-checksum records seen
  uint32_t io_errors;
  uint32_t records_dropped;  // replay found more objects than the index can hold
  uint32_t records_lost;     // live records lost to read-back corruption during GC
  uint32_t recoveries;       // interrupted GC copies redone (at mount or after an I/O error)
} database_stats;

// ----------------------

/** mount the DB; formats it if it is blank, or if format_db. DB_OK or an error.
    On DB_ERR_INDEX_FULL the DB is mounted read-only. On other errors it is unmounted. */
int  database_init(database_storage* ds, bool format_db);

/** unmount and release RAM. (flash is untouched.) */
void database_free(database_storage* ds);

/** erase everything. */
int  database_wipe(database_storage* ds);

/** store the latest version of an object. size includes the terminating 0 of buf.
    DB_ERR_FULL / DB_ERR_INDEX_FULL are decided before touching flash. */
int  database_put(database_storage* ds, const char* uid, uint32_t ver, uint8_t flags,
                  const uint8_t* buf, uint16_t size);

/** copy the latest payload into buf. returns payload length (>=1, includes the 0), or <0. */
int  database_get(database_storage* ds, const char* uid, uint8_t* buf, uint16_t size);

/** delete an object (writes a tombstone). deleting something absent is DB_OK. */
int  database_delete(database_storage* ds, const char* uid);

/** no flash access. false if uid not present. ver and flags may be 0. */
bool database_info(database_storage* ds, const char* uid, uint32_t* ver, uint8_t* flags);

/** call cb for each object saved with DB_FLAG_KEEP_ACTIVE. cb must not put/delete. */
void database_keep_actives(database_storage* ds, void (*cb)(const char* uid, void* ctx), void* ctx);

void database_get_stats(database_storage* ds, database_stats* out);

/** read everything back and cross-check the index. returns number of problems found. */
int  database_check(database_storage* ds);

const char* database_strerror(int rc);

void database_show(database_storage* ds);
void database_dump(database_storage* ds);

// ----------------------

#endif
