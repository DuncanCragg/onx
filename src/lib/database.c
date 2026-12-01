#include <string.h>
#include <inttypes.h>

#include <onx/boot.h>
#include <onx/serial.h>
#include <onx/log.h>
#include <onx/mem.h>
#include <lib/show-bytes-n-chars.h>
#include <lib/database.h>

#include <onn.h>   // MAX_UID_LEN, MAX_DB_OBJECTS

/*
 See database.h for the format. Summary of the moving parts:

 - put:     check capacity -> plan how many sectors must be recycled -> do it -> append.
            Everything that can fail "cleanly" fails BEFORE any erase.
 - roll:    erase tail -> write sector header (seq+1) -> copy live records of the next
            sector into it. After a roll the (new) tail holds no live data.
 - mount:   find head (max seq) -> replay tail..head, last write wins -> if the tail still
            holds live data, a roll was interrupted: wipe the head and redo its copy.
 - torn writes: every record has a CRC. A record with a sound frame but bad CRC is skipped.
            A record with a broken frame ends the sector, and a head sector with junk after
            its last record is closed (never appended to).
*/

#define SECTOR_MAGIC   0x4f4e5853u   /* 'ONXS' */
#define SECTOR_FORMAT  1u
#define MIN_SECTORS    3

#ifndef DB_RESERVE_SECTORS
#define DB_RESERVE_SECTORS  2        /* never plan to use these for live data */
#endif
#ifndef DB_MAX_FILL_PERCENT
#define DB_MAX_FILL_PERCENT 80       /* of the non-reserved space; bounds GC cost */
#endif

#define MIN_OBJ_SIZE_ROUGHLY 64

#define ALIGN4(x) (((uint32_t)(x) + 3u) & ~3u)

typedef struct sector_hdr {
  uint32_t magic;
  uint32_t seq;
  uint32_t format;
  uint32_t crc;      // of the 12 bytes above
} sector_hdr;

typedef struct rec_hdr {
  uint16_t rec_len;      // whole record, header and padding included
  uint16_t rec_len_inv;  // ~rec_len: cheap framing check
  uint32_t ver;
  uint8_t  uid_len;
  uint8_t  flags;
  uint16_t payload_len;
  uint32_t crc;          // over the whole record with this field as zero
} rec_hdr;

_Static_assert(sizeof(sector_hdr) == 16, "sector_hdr layout");
_Static_assert(sizeof(rec_hdr)    == 16, "rec_hdr layout");

#define SECTOR_HDR_SIZE ((uint16_t)sizeof(sector_hdr))
#define REC_HDR_SIZE    ((uint16_t)sizeof(rec_hdr))

// ---------------------------------------------------------------------------------
// RAM state

typedef struct idx_slot {
  char*    uid;      // 0 == empty slot
  uint32_t ver;
  uint16_t sector;
  uint16_t offset;
  uint16_t size;     // whole record, as on flash
  uint8_t  flags;
} idx_slot;

typedef struct database_state {
  uint8_t*   scratch;       // one sector. all flash reads/record building go through this
  uint16_t*  sector_live;   // live record bytes per sector
  idx_slot*  slots;         // open-addressing hash, linear probing, backward-shift delete
  uint32_t   nslots;        // power of two; grows on demand, never above max_slots
  uint32_t   max_slots;     // power of two, >= 2 * max_objects
  uint32_t   count;
  uint32_t   max_objects;
  uint32_t   live_bytes;
  uint32_t   capacity_bytes;
  uint32_t   head_seq;
  uint16_t   head;
  uint16_t   head_offset;
  bool       readonly;
  bool       needs_recovery;  // a GC copy failed half way; redo before next write
  database_stats stats;
} database_state;

// ---------------------------------------------------------------------------------
// CRC-32 (IEEE, reflected, 0xEDB88320), nibble-table version: small and fast enough.

static uint32_t crc32_update(uint32_t crc, const uint8_t* p, size_t n){
  static const uint32_t t[16] = {
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C
  };
  while(n--){
    crc ^= *p++;
    crc = (crc >> 4) ^ t[crc & 15];
    crc = (crc >> 4) ^ t[crc & 15];
  }
  return crc;
}

static uint32_t crc32_buf(const uint8_t* p, size_t n){
  return ~crc32_update(~0u, p, n);
}

static uint32_t rec_crc(const uint8_t* rec, uint16_t len){
  static const uint8_t zero[4] = {0,0,0,0};
  uint32_t c = ~0u;
  c = crc32_update(c, rec, 12);
  c = crc32_update(c, zero, 4);       // the crc field itself
  c = crc32_update(c, rec + 16, len - 16);
  return ~c;
}

// ---------------------------------------------------------------------------------
// uid -> location index

static uint32_t hash_str(const char* s){
  uint32_t h = 2166136261u;
  while(*s){ h ^= (uint8_t)*s++; h *= 16777619u; }
  return h;
}

static char* dup_str(const char* s, size_t n){
  char* r = mem_alloc(n + 1);
  if(!r) return 0;
  memcpy(r, s, n);
  r[n] = 0;
  return r;
}

static void free_owned(char* p){ if(p) mem_free(p); }

static idx_slot* idx_find(database_state* st, const char* uid){
  uint32_t mask = st->nslots - 1;
  uint32_t i = hash_str(uid) & mask;
  while(st->slots[i].uid){
    if(!strcmp(st->slots[i].uid, uid)) return &st->slots[i];
    i = (i + 1) & mask;
  }
  return 0;
}

// caller has checked count < max_objects (so there is always an empty slot). takes ownership of uid.
static idx_slot* idx_insert_owned(database_state* st, char* uid){
  uint32_t mask = st->nslots - 1;
  uint32_t i = hash_str(uid) & mask;
  while(st->slots[i].uid) i = (i + 1) & mask;
  memset(&st->slots[i], 0, sizeof(idx_slot));
  st->slots[i].uid = uid;
  st->count++;
  return &st->slots[i];
}

static void idx_remove(database_state* st, idx_slot* s){
  uint32_t mask = st->nslots - 1;
  uint32_t i = (uint32_t)(s - st->slots);
  uint32_t j = i;
  mem_free(st->slots[i].uid);
  for(;;){
    st->slots[i].uid = 0;
    for(;;){
      j = (j + 1) & mask;
      if(!st->slots[j].uid){ st->count--; return; }
      uint32_t k = hash_str(st->slots[j].uid) & mask;
      bool k_in_i_j = (i <= j)? (i < k && k <= j): (i < k || k <= j);
      if(!k_in_i_j) break;
    }
    st->slots[i] = st->slots[j];
    i = j;
  }
}

// Make sure one more entry can be inserted without the table passing 50% full.
// The table starts small and doubles, so RAM follows the number of objects, not the limit.
// Never needed (and never fails) once nslots == max_slots: count < max_objects <= max_slots/2.
static bool idx_reserve(database_state* st){
  while((st->count + 1) * 2 > st->nslots){
    if(st->nslots >= st->max_slots) return false;

    uint32_t   n  = st->nslots * 2;
    idx_slot*  ns = mem_alloc(n * sizeof(idx_slot));
    if(!ns) return false;
    memset(ns, 0, n * sizeof(idx_slot));

    for(uint32_t i = 0; i < st->nslots; i++){
      if(!st->slots[i].uid) continue;
      uint32_t j = hash_str(st->slots[i].uid) & (n - 1);
      while(ns[j].uid) j = (j + 1) & (n - 1);
      ns[j] = st->slots[i];
    }
    mem_free(st->slots);
    st->slots  = ns;
    st->nslots = n;
  }
  return true;
}

static void idx_clear(database_state* st){
  for(uint32_t i = 0; i < st->nslots; i++){
    if(st->slots[i].uid) mem_free(st->slots[i].uid);
  }
  memset(st->slots, 0, st->nslots * sizeof(idx_slot));
  st->count = 0;
}

static void unlive(database_state* st, const idx_slot* e){
  st->sector_live[e->sector] -= e->size;
  st->live_bytes             -= e->size;
}

// ---------------------------------------------------------------------------------
// storage wrappers

static uint32_t saddr(database_storage* ds, uint16_t s){ return (uint32_t)s * ds->sector_size; }

static bool io_read(database_storage* ds, uint32_t a, uint8_t* b, uint16_t n){
  if(ds->read(a, b, n)) return true;
  ds->st->stats.io_errors++;
  log_write("db: read error @%"PRIu32"\n", a);
  return false;
}

static bool io_write(database_storage* ds, uint32_t a, const uint8_t* b, uint16_t n){
  if(ds->write(a, b, n)) return true;
  ds->st->stats.io_errors++;
  log_write("db: write error @%"PRIu32"\n", a);
  return false;
}

static bool io_erase(database_storage* ds, uint16_t s){
  boot_feed_watchdog();
  if(ds->erase(saddr(ds, s), ds->sector_size)) return true;
  ds->st->stats.io_errors++;
  log_write("db: erase error sector %d\n", s);
  return false;
}

// ---------------------------------------------------------------------------------
// sectors

static bool sector_hdr_ok(const sector_hdr* h){
  return h->magic  == SECTOR_MAGIC
      && h->format == SECTOR_FORMAT
      && h->seq    != 0 && h->seq != 0xffffffffu
      && h->crc    == crc32_buf((const uint8_t*)h, 12);
}

static bool write_sector_hdr(database_storage* ds, uint16_t s, uint32_t seq){
  sector_hdr h;
  h.magic  = SECTOR_MAGIC;
  h.seq    = seq;
  h.format = SECTOR_FORMAT;
  h.crc    = crc32_buf((const uint8_t*)&h, 12);
  return io_write(ds, saddr(ds, s), (const uint8_t*)&h, sizeof(h));
}

// A crash between the two steps leaves a sector with no valid header, which mount ignores
// and the next roll simply erases again.
static bool format_sector(database_storage* ds, uint16_t s, uint32_t seq){
  return io_erase(ds, s) && write_sector_hdr(ds, s, seq);
}

typedef enum { REC_BLANK, REC_BAD_FRAME, REC_BAD_CRC, REC_OK } rec_state;

static rec_state rec_check(const uint8_t* p, uint32_t avail, rec_hdr* h){
  if(avail < REC_HDR_SIZE) return REC_BAD_FRAME;
  memcpy(h, p, sizeof(*h));
  if(h->rec_len == 0xffff && h->rec_len_inv == 0xffff) return REC_BLANK;
  if((uint16_t)~h->rec_len != h->rec_len_inv)          return REC_BAD_FRAME;
  if(h->rec_len & 3)                                   return REC_BAD_FRAME;
  if(h->uid_len == 0 || h->uid_len >= MAX_UID_LEN)     return REC_BAD_FRAME;
  if(h->rec_len != ALIGN4(REC_HDR_SIZE + h->uid_len + h->payload_len)) return REC_BAD_FRAME;
  if(h->rec_len > avail)                               return REC_BAD_FRAME;
  if(memchr(p + REC_HDR_SIZE, 0, h->uid_len))          return REC_BAD_FRAME;
  if(h->crc != rec_crc(p, h->rec_len))                 return REC_BAD_CRC;
  return REC_OK;
}

// ---------------------------------------------------------------------------------
// replay

static void apply_record(database_storage* ds, const uint8_t* rec, const rec_hdr* h,
                         uint16_t s, uint16_t off){
  database_state* st = ds->st;

  char uid[MAX_UID_LEN];
  memcpy(uid, rec + REC_HDR_SIZE, h->uid_len);
  uid[h->uid_len] = 0;

  idx_slot* e = idx_find(st, uid);

  if(h->flags & DB_FLAG_TOMBSTONE){
    if(e){ unlive(st, e); idx_remove(st, e); }
    return;
  }
  if(!e){
    char* u = 0;
    if(st->count >= st->max_objects || !idx_reserve(st) || !(u = dup_str(uid, h->uid_len))){
      st->stats.records_dropped++;
      log_write("db: index full, dropping %s\n", uid);
      return;
    }
    e = idx_insert_owned(st, u);
  }
  else unlive(st, e);

  e->ver    = h->ver;
  e->sector = s;
  e->offset = off;
  e->size   = h->rec_len;
  e->flags  = h->flags & DB_FLAG_KEEP_ACTIVE;
  st->sector_live[s] += h->rec_len;
  st->live_bytes     += h->rec_len;
}

// sector data is in st->scratch
static void scan_sector(database_storage* ds, uint16_t s, bool is_head){
  database_state* st = ds->st;
  const uint8_t*  b  = st->scratch;
  uint32_t ss = ds->sector_size;
  uint32_t o  = SECTOR_HDR_SIZE;
  bool dirty  = false;

  while(o + REC_HDR_SIZE <= ss){
    rec_hdr h;
    rec_state rs = rec_check(b + o, ss - o, &h);
    if(rs == REC_BLANK) break;
    if(rs == REC_BAD_FRAME){ dirty = true; break; }
    if(rs == REC_BAD_CRC){
      st->stats.crc_errors++;
      log_write("db: bad crc, sector %d offset %"PRIu32", skipping\n", s, o);
      o += h.rec_len;
      continue;
    }
    apply_record(ds, b + o, &h, s, (uint16_t)o);
    o += h.rec_len;
  }
  if(!dirty){
    for(uint32_t i = o; i < ss; i++){ if(b[i] != 0xff){ dirty = true; break; } }
  }
  if(dirty) log_write("db: junk after last record in sector %d offset %"PRIu32"\n", s, o);

  // never append after junk: close the sector instead
  if(is_head) st->head_offset = dirty? (uint16_t)ss: (uint16_t)o;
}

static int replay_all(database_storage* ds){
  database_state* st = ds->st;

  idx_clear(st);
  memset(st->sector_live, 0, ds->sector_count * sizeof(uint16_t));
  st->live_bytes = 0;
  st->stats.records_dropped = 0;

  // ring order, oldest (tail) first, head last: last write wins
  for(uint16_t k = 1; k <= ds->sector_count; k++){
    uint16_t s = (st->head + k) % ds->sector_count;

    if(!io_read(ds, saddr(ds, s), st->scratch, ds->sector_size)) return DB_ERR_IO;

    sector_hdr h;
    memcpy(&h, st->scratch, sizeof(h));
    if(!sector_hdr_ok(&h)){
      log_write("db: sector %d has no valid header, ignored\n", s);
      continue;
    }
    scan_sector(ds, s, s == st->head);
    boot_feed_watchdog();
  }
  if(st->stats.records_dropped){
    st->readonly = true;
    return DB_ERR_INDEX_FULL;
  }
  return DB_OK;
}

// ---------------------------------------------------------------------------------
// garbage collection

static uint16_t tail_of(database_storage* ds){
  return (ds->st->head + 1) % ds->sector_count;
}

// Move the live records of the tail into the head. Afterwards the tail has no live data.
static int copy_live_from_tail(database_storage* ds){
  database_state* st = ds->st;
  uint16_t tail = tail_of(ds);

  if(st->sector_live[tail] == 0) return DB_OK;

  if(!io_read(ds, saddr(ds, tail), st->scratch, ds->sector_size)){
    st->needs_recovery = true;
    return DB_ERR_IO;
  }
  uint32_t ss = ds->sector_size;
  uint32_t o  = SECTOR_HDR_SIZE;

  while(o + REC_HDR_SIZE <= ss){
    uint8_t* r = st->scratch + o;
    rec_hdr h;
    rec_state rs = rec_check(r, ss - o, &h);
    if(rs == REC_BLANK || rs == REC_BAD_FRAME) break;

    char uid[MAX_UID_LEN];
    memcpy(uid, r + REC_HDR_SIZE, h.uid_len);
    uid[h.uid_len] = 0;

    idx_slot* e = idx_find(st, uid);
    bool live = e && e->sector == tail && e->offset == o;

    if(live && rs == REC_OK && !(h.flags & DB_FLAG_TOMBSTONE)){
      if((uint32_t)st->head_offset + h.rec_len > ss){
        st->needs_recovery = true;           // cannot happen unless the invariant is broken
        return DB_ERR_CORRUPT;
      }
      if(!io_write(ds, saddr(ds, st->head) + st->head_offset, r, h.rec_len)){
        st->head_offset = (uint16_t)ss;      // unknown state: never append here again
        st->needs_recovery = true;
        return DB_ERR_IO;
      }
      st->sector_live[tail]     -= h.rec_len;
      st->sector_live[st->head] += h.rec_len;
      e->sector = st->head;
      e->offset = st->head_offset;
      st->head_offset += h.rec_len;
      st->stats.gc_copies++;
    }
    else if(live){
      // the index says it is live, but what we read back is bad. nothing sane to copy.
      log_write("db: LOST %s (corrupt on read-back during GC)\n", uid);
      st->stats.records_lost++;
      unlive(st, e);
      idx_remove(st, e);
    }
    o += h.rec_len;
  }

  if(st->sector_live[tail]){
    // index entries that point into the tail but that we could not find or copy
    log_write("db: %d live bytes unaccounted for in tail %d, dropping them\n", st->sector_live[tail], tail);
    for(uint32_t i = 0; i < st->nslots; i++){
      while(st->slots[i].uid && st->slots[i].sector == tail){
        st->stats.records_lost++;
        unlive(st, &st->slots[i]);
        idx_remove(st, &st->slots[i]);
      }
    }
  }
  return DB_OK;
}

static int roll_head(database_storage* ds){
  database_state* st = ds->st;
  uint16_t tail = tail_of(ds);

  if(st->sector_live[tail]) return DB_ERR_CORRUPT;   // would lose data: refuse

  uint32_t seq = st->head_seq + 1;
  if(!format_sector(ds, tail, seq)) return DB_ERR_IO;

  st->head        = tail;
  st->head_seq    = seq;
  st->head_offset = SECTOR_HDR_SIZE;
  st->stats.erases++;

  return copy_live_from_tail(ds);
}

// How many rolls does it take to get rec_len bytes free in the head? -1 if it can never happen.
//
// Roll k erases sector head+k and fills it with the live records of head+k+1, so the put fits
// after the first k where that sector's live bytes leave enough room. This is exact, so a put
// that cannot succeed is refused before a single erase.
static int plan_rolls(database_storage* ds, uint32_t rec_len){
  database_state* st = ds->st;
  uint32_t ss = ds->sector_size;

  if(ss - st->head_offset >= rec_len) return 0;

  for(uint16_t k = 1; k <= ds->sector_count - 1; k++){
    uint16_t src = (st->head + k + 1) % ds->sector_count;
    if((uint32_t)st->sector_live[src] + SECTOR_HDR_SIZE + rec_len <= ss) return k;
  }
  return -1;
}

// A GC copy was cut short. Everything in the head is a copy of tail data, so wipe the head,
// re-read the ring (the index then points at the tail originals) and copy again.
static int redo_copy(database_storage* ds){
  database_state* st = ds->st;
  log_write("db: interrupted GC copy, redoing\n");
  st->needs_recovery = true;
  st->stats.recoveries++;

  if(!format_sector(ds, st->head, st->head_seq)) return DB_ERR_IO;

  int rc = replay_all(ds);
  if(rc) return rc;

  rc = copy_live_from_tail(ds);
  if(rc) return rc;

  st->needs_recovery = false;
  return DB_OK;
}

// ---------------------------------------------------------------------------------
// writing

static int write_record(database_storage* ds, const char* uid, uint32_t ver, uint8_t flags,
                        const uint8_t* payload, uint16_t plen){

  database_state* st = ds->st;

  size_t ulen = strlen(uid);
  if(ulen == 0 || ulen >= MAX_UID_LEN) return DB_ERR_BAD_ARG;

  uint32_t rec_len = ALIGN4(REC_HDR_SIZE + ulen + plen);
  if(rec_len > (uint32_t)(ds->sector_size - SECTOR_HDR_SIZE)) return DB_ERR_TOO_BIG;

  if(st->readonly) return DB_ERR_READONLY;

  if(st->needs_recovery){
    int rc = redo_copy(ds);
    if(rc) return rc;
  }

  bool tomb = (flags & DB_FLAG_TOMBSTONE) != 0;
  idx_slot* slot = idx_find(st, uid);
  char* owned = 0;

  if(tomb){
    if(!slot) return DB_OK;
  }
  else{
    if(!slot && st->count >= st->max_objects) return DB_ERR_INDEX_FULL;
    uint32_t newlive = st->live_bytes - (slot? slot->size: 0) + rec_len;
    if(newlive > st->capacity_bytes) return DB_ERR_FULL;
    if(!slot && (!idx_reserve(st) || !(owned = dup_str(uid, ulen)))) return DB_ERR_NOMEM;
  }

  int rolls = plan_rolls(ds, rec_len);
  if(rolls < 0){ free_owned(owned); return DB_ERR_FULL; }

  for(int i = 0; i < rolls; i++){
    int rc = roll_head(ds);
    if(rc){ free_owned(owned); return rc; }
  }
  if((uint32_t)ds->sector_size - st->head_offset < rec_len){
    free_owned(owned);
    return DB_ERR_FULL;
  }

  // build the record in the scratch sector
  uint8_t* r = st->scratch;
  memset(r, 0, rec_len);
  rec_hdr h;
  h.rec_len     = (uint16_t)rec_len;
  h.rec_len_inv = (uint16_t)~rec_len;
  h.ver         = ver;
  h.uid_len     = (uint8_t)ulen;
  h.flags       = flags;
  h.payload_len = plen;
  h.crc         = 0;
  memcpy(r, &h, sizeof(h));
  memcpy(r + REC_HDR_SIZE, uid, ulen);
  if(plen) memcpy(r + REC_HDR_SIZE + ulen, payload, plen);
  h.crc = rec_crc(r, (uint16_t)rec_len);
  memcpy(r, &h, sizeof(h));

  uint16_t at = st->head_offset;
  if(!io_write(ds, saddr(ds, st->head) + at, r, (uint16_t)rec_len)){
    st->head_offset = ds->sector_size;      // might be torn: close this sector
    free_owned(owned);
    return DB_ERR_IO;
  }
  st->head_offset = at + (uint16_t)rec_len;

  // commit to the index. cannot fail: capacity was checked and the uid is already copied.
  slot = idx_find(st, uid);
  if(tomb){
    if(slot){ unlive(st, slot); idx_remove(st, slot); }
    return DB_OK;
  }
  if(slot){ unlive(st, slot); free_owned(owned); }
  else      slot = idx_insert_owned(st, owned);

  slot->ver    = ver;
  slot->sector = st->head;
  slot->offset = at;
  slot->size   = (uint16_t)rec_len;
  slot->flags  = flags & DB_FLAG_KEEP_ACTIVE;
  st->sector_live[st->head] += (uint16_t)rec_len;
  st->live_bytes            += rec_len;
  return DB_OK;
}

int database_put(database_storage* ds, const char* uid, uint32_t ver, uint8_t flags,
                 const uint8_t* buf, uint16_t size){
  if(!ds || !ds->st || !uid || !buf || size == 0) return DB_ERR_BAD_ARG;
  if(buf[size - 1] != 0) return DB_ERR_BAD_ARG;   // payloads are NUL-terminated text
  return write_record(ds, uid, ver, flags & DB_FLAG_KEEP_ACTIVE, buf, size);
}

int database_delete(database_storage* ds, const char* uid){
  if(!ds || !ds->st || !uid) return DB_ERR_BAD_ARG;
  return write_record(ds, uid, 0, DB_FLAG_TOMBSTONE, 0, 0);
}

// ---------------------------------------------------------------------------------
// reading

int database_get(database_storage* ds, const char* uid, uint8_t* buf, uint16_t size){
  if(!ds || !ds->st || !uid || !buf) return DB_ERR_BAD_ARG;
  database_state* st = ds->st;

  if(size) *buf = 0;

  idx_slot* e = idx_find(st, uid);
  if(!e) return DB_ERR_NOT_FOUND;

  if(!io_read(ds, saddr(ds, e->sector) + e->offset, st->scratch, e->size)) return DB_ERR_IO;

  rec_hdr h;
  if(rec_check(st->scratch, e->size, &h) != REC_OK
     || h.uid_len != strlen(uid)
     || memcmp(st->scratch + REC_HDR_SIZE, uid, h.uid_len)
     || (h.flags & DB_FLAG_TOMBSTONE)){
    st->stats.crc_errors++;
    log_write("db: record for %s failed read-back check\n", uid);
    return DB_ERR_CRC;
  }
  if(h.payload_len > size) return DB_ERR_BUF_SMALL;

  memcpy(buf, st->scratch + REC_HDR_SIZE + h.uid_len, h.payload_len);
  return h.payload_len;
}

bool database_info(database_storage* ds, const char* uid, uint32_t* ver, uint8_t* flags){
  if(!ds || !ds->st || !uid) return false;
  idx_slot* e = idx_find(ds->st, uid);
  if(!e) return false;
  if(ver)   *ver   = e->ver;
  if(flags) *flags = e->flags;
  return true;
}

void database_keep_actives(database_storage* ds, void (*cb)(const char* uid, void* ctx), void* ctx){
  if(!ds || !ds->st || !cb) return;
  database_state* st = ds->st;
  for(uint32_t i = 0; i < st->nslots; i++){
    if(st->slots[i].uid && (st->slots[i].flags & DB_FLAG_KEEP_ACTIVE)) cb(st->slots[i].uid, ctx);
  }
}

void database_get_stats(database_storage* ds, database_stats* out){
  if(!out) return;
  memset(out, 0, sizeof(*out));
  if(!ds || !ds->st) return;
  database_state* st = ds->st;
  *out = st->stats;
  out->objects        = st->count;
  out->max_objects    = st->max_objects;
  out->index_bytes    = st->nslots * sizeof(idx_slot);
  out->live_bytes     = st->live_bytes;
  out->capacity_bytes = st->capacity_bytes;
  out->head_sector    = st->head;
  out->head_offset    = st->head_offset;
  out->head_seq       = st->head_seq;
}

// ---------------------------------------------------------------------------------
// mount / format / free

static void free_state(database_storage* ds){
  database_state* st = ds->st;
  if(!st) return;
  if(st->slots){ idx_clear(st); mem_free(st->slots); }
  if(st->sector_live) mem_free(st->sector_live);
  if(st->scratch)     mem_free(st->scratch);
  mem_free(st);
  ds->st = 0;
}

void database_free(database_storage* ds){
  if(ds) free_state(ds);
}

int database_wipe(database_storage* ds){
  if(!ds || !ds->st) return DB_ERR_BAD_ARG;
  database_state* st = ds->st;

  log_write("formatting DB!\n");

  idx_clear(st);
  memset(st->sector_live, 0, ds->sector_count * sizeof(uint16_t));
  st->live_bytes = 0;
  st->readonly = false;
  st->needs_recovery = false;

  // erase everything first, then write headers: a crash part-way leaves either no valid
  // header at all (reformatted on next boot) or a plain valid ring with invalid sectors in it.
  for(uint16_t s = 0; s < ds->sector_count; s++){
    if(!io_erase(ds, s)) return DB_ERR_IO;
    log_write(".");
    if(!((s+1)%80)) log_write("\n");
    serial_loop();        // REVISIT
  }
  // sector 0 gets the highest seq so it is the head: the first writes land there
  for(uint16_t s = 0; s < ds->sector_count; s++){
    if(!write_sector_hdr(ds, s, s? (uint32_t)s: (uint32_t)ds->sector_count)) return DB_ERR_IO;
  }
  st->head        = 0;
  st->head_seq    = ds->sector_count;
  st->head_offset = SECTOR_HDR_SIZE;

  log_write("\nDB format done\n");
  return DB_OK;
}

static bool find_head(database_storage* ds, uint16_t* head, uint32_t* seq){
  bool found = false;
  uint16_t invalid = 0;
  for(uint16_t s = 0; s < ds->sector_count; s++){
    sector_hdr h;
    if(!io_read(ds, saddr(ds, s), (uint8_t*)&h, sizeof(h)) || !sector_hdr_ok(&h)){ invalid++; continue; }
    if(!found || h.seq > *seq){ found = true; *head = s; *seq = h.seq; }
  }
  if(invalid) log_write("db: %d sectors without a valid header\n", invalid);
  return found;
}

static int mount(database_storage* ds){
  database_state* st = ds->st;

  if(!find_head(ds, &st->head, &st->head_seq)){
    log_write("db: no valid sectors, formatting\n");
    return database_wipe(ds);
  }

  int rc = replay_all(ds);
  if(rc) return rc;

  if(st->sector_live[tail_of(ds)]) rc = redo_copy(ds);

  log_write("db: head sector %d offset %d seq %"PRIu32", %"PRIu32" objects\n",
            st->head, st->head_offset, st->head_seq, st->count);
  return rc;
}

int database_init(database_storage* ds, bool format_db){

  if(!ds) return DB_ERR_BAD_ARG;

  if(ds->sector_count < MIN_SECTORS || (ds->sector_size & 3)
     || ds->sector_size < SECTOR_HDR_SIZE + REC_HDR_SIZE + 16){
    return DB_ERR_GEOMETRY;
  }

  if(!ds->init()) return DB_ERR_IO;

  database_state* st = mem_alloc(sizeof(database_state));
  if(!st) return DB_ERR_NOMEM;
  memset(st, 0, sizeof(*st));
  ds->st = st;

  uint32_t total = (uint32_t)ds->sector_size * ds->sector_count;
  st->max_objects = total / MIN_OBJ_SIZE_ROUGHLY;
  if(st->max_objects > MAX_DB_OBJECTS) st->max_objects = MAX_DB_OBJECTS;
  if(st->max_objects < 8) st->max_objects = 8;
  st->max_slots = 16;
  while(st->max_slots < 2 * st->max_objects) st->max_slots <<= 1;
  st->nslots = 64 < st->max_slots? 64: st->max_slots;     // grows as objects arrive

  st->capacity_bytes = (uint32_t)(ds->sector_count - DB_RESERVE_SECTORS)
                     * (ds->sector_size - SECTOR_HDR_SIZE) / 100 * DB_MAX_FILL_PERCENT;

  st->scratch     = mem_alloc(ds->sector_size);
  st->sector_live = mem_alloc(ds->sector_count * sizeof(uint16_t));
  st->slots       = mem_alloc(st->nslots * sizeof(idx_slot));
  if(!st->scratch || !st->sector_live || !st->slots){
    free_state(ds);
    return DB_ERR_NOMEM;
  }
  memset(st->sector_live, 0, ds->sector_count * sizeof(uint16_t));
  memset(st->slots, 0, st->nslots * sizeof(idx_slot));

  log_write("database max objects=%"PRIu32"\n", st->max_objects);
  log_write("%s the database\n", format_db? "formatting": "mounting");

  int rc = format_db? database_wipe(ds): mount(ds);

  if(rc && rc != DB_ERR_INDEX_FULL) free_state(ds);
  return rc;
}

// ---------------------------------------------------------------------------------
// diagnostics

const char* database_strerror(int rc){
  switch(rc){
    case DB_OK:              return "ok";
    case DB_ERR_BAD_ARG:     return "bad argument";
    case DB_ERR_TOO_BIG:     return "record too big for a sector";
    case DB_ERR_FULL:        return "database full";
    case DB_ERR_INDEX_FULL:  return "too many objects";
    case DB_ERR_IO:          return "storage I/O error";
    case DB_ERR_NOT_FOUND:   return "not found";
    case DB_ERR_BUF_SMALL:   return "buffer too small";
    case DB_ERR_CRC:         return "checksum failed";
    case DB_ERR_NOMEM:       return "out of memory";
    case DB_ERR_GEOMETRY:    return "bad storage geometry";
    case DB_ERR_READONLY:    return "read-only";
    case DB_ERR_CORRUPT:     return "internal inconsistency";
  }
  return "?";
}

int database_check(database_storage* ds){
  if(!ds || !ds->st) return 1;
  database_state* st = ds->st;
  int problems = 0;

  uint32_t* sum = mem_alloc(ds->sector_count * sizeof(uint32_t));
  if(!sum) return 1;
  memset(sum, 0, ds->sector_count * sizeof(uint32_t));

  uint32_t total = 0, n = 0;
  for(uint32_t i = 0; i < st->nslots; i++){
    idx_slot* e = &st->slots[i];
    if(!e->uid) continue;
    n++;
    rec_hdr h;
    if(e->sector >= ds->sector_count
       || (uint32_t)e->offset + e->size > ds->sector_size
       || !io_read(ds, saddr(ds, e->sector) + e->offset, st->scratch, e->size)
       || rec_check(st->scratch, e->size, &h) != REC_OK
       || h.rec_len != e->size || h.ver != e->ver
       || h.uid_len != strlen(e->uid)
       || memcmp(st->scratch + REC_HDR_SIZE, e->uid, h.uid_len)){
      log_write("db_check: bad record for %s\n", e->uid);
      problems++;
      continue;
    }
    sum[e->sector] += e->size;
    total += e->size;
  }
  for(uint16_t s = 0; s < ds->sector_count; s++){
    if(sum[s] != st->sector_live[s]){ log_write("db_check: sector %d live %d != %d\n", s, (int)st->sector_live[s], (int)sum[s]); problems++; }
  }
  if(total != st->live_bytes){ log_write("db_check: live_bytes mismatch\n"); problems++; }
  if(n != st->count){ log_write("db_check: count mismatch\n"); problems++; }
  if(st->sector_live[tail_of(ds)] && !st->needs_recovery){ log_write("db_check: tail holds live data\n"); problems++; }
  if(st->live_bytes > st->capacity_bytes){ log_write("db_check: over capacity\n"); problems++; }
  if(st->head_offset > ds->sector_size || st->head_offset < SECTOR_HDR_SIZE){ log_write("db_check: head offset\n"); problems++; }

  mem_free(sum);
  return problems;
}

void database_show(database_storage* ds){
  if(!ds || !ds->st) return;
  database_state* st = ds->st;

  log_write("+------------ DB: %d sectors x %d bytes --------------------------------------\n",
            ds->sector_count, ds->sector_size);
  for(uint16_t s = 0; s < ds->sector_count; s++){
    sector_hdr h;
    bool ok = ds->read(saddr(ds, s), (uint8_t*)&h, sizeof(h)) && sector_hdr_ok(&h);
    if(!ok){ log_write("| sector %3d  <no valid header>\n", s); continue; }
    if(h.seq <= ds->sector_count && st->sector_live[s] == 0 && s != st->head) continue; // still blank from format
    log_write("| sector %3d  seq %"PRIu32"  live %d%s%s\n", s, h.seq, st->sector_live[s],
              s == st->head? "  HEAD": "", s == tail_of(ds)? "  TAIL": "");
  }
  log_write("+------------ objects (%"PRIu32"/%"PRIu32", live %"PRIu32"/%"PRIu32" bytes) ------\n",
            st->count, st->max_objects, st->live_bytes, st->capacity_bytes);
  for(uint32_t i = 0; i < st->nslots; i++){
    idx_slot* e = &st->slots[i];
    if(!e->uid) continue;
    log_write("| %s ver %"PRIu32" sec %d off %d size %d%s\n", e->uid, e->ver, e->sector, e->offset, e->size,
              (e->flags & DB_FLAG_KEEP_ACTIVE)? " keep-active": "");
  }
  log_write("+-------------------------------------------------------------------------------\n");
}

void database_dump(database_storage* ds){
  if(!ds || !ds->st) return;
  database_state* st = ds->st;
  log_write("+-------- database: %d sectors --------------------------------------------\n", ds->sector_count);
  for(uint16_t s = 0; s < ds->sector_count; s++){
    if(!io_read(ds, saddr(ds, s), st->scratch, ds->sector_size)) continue;
    if(st->scratch[SECTOR_HDR_SIZE] == 0xff && s != st->head){ continue; }   // empty: skip the slow serial dump
    log_write("------ sector %d -------\n", s);

    #define NUM_CHUNKS 16
    uint16_t chunk_size = ds->sector_size / NUM_CHUNKS;
    for(uint16_t c = 0; c < NUM_CHUNKS; c++){
      uint16_t offset = c * chunk_size;
      show_bytes_and_chars(ds->sector_size * s + offset, st->scratch + offset, chunk_size);
      boot_feed_watchdog(); // REVISIT
      serial_loop();        // REVISIT
    }
  }
  log_write("+------------------------------------------------------------------------------\n");
}
