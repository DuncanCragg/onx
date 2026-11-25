#ifndef __DB_STORAGE_TEST__
#define __DB_STORAGE_TEST__

#include <stdint.h>
#include <stdbool.h>

#include <onx/database.h>

extern uint8_t database_storage_test[];

extern database_storage* database_storage_test_new(uint16_t sector_size, uint16_t sector_count);

// ---- test controls: this shim behaves like NOR flash and can lose power on demand ----

/** whole backing region back to 0xff, counters zeroed, power on. */
extern void     database_storage_test_reset(void);

/** sector erases since reset. */
extern uint32_t database_storage_test_erase_count;

/** writes over bytes that were not erased, misaligned writes/buffers, out-of-range access.
    The database promises never to do any of these, so tests assert this stays 0. */
extern uint32_t database_storage_test_violations;

/** write/erase calls since reset. */
extern uint32_t database_storage_test_ops(void);

/** the nth write-or-erase from now is cut short (a random prefix of a write lands; an erase
    leaves garbage) and returns false; so does everything after it until _revive().
    n == 0 disarms. */
extern void     database_storage_test_crash_after(uint32_t n, uint32_t seed);

/** power back on, same flash contents. */
extern void     database_storage_test_revive(void);

extern bool     database_storage_test_dead(void);

#endif
