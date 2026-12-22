#ifndef PARA_MERGE_H
#define PARA_MERGE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include <onn.h>

#define PARA_MERGE_MAX 256 /* bounded paragraph sequence; not container capacity */

typedef struct {
  const char* words[PARA_MERGE_MAX];
  uint16_t n;
} para_sequence;

/* Shared ONN-loop scratch. Sequences borrow value strings and this workspace is
   deliberately non-reentrant, matching para_sequence_merge3's static LCS
   scratch. UI and target evaluators use it sequentially on the ONN loop. */
typedef struct {
  para_sequence base, desired, current, merged;
} para_sequence_workspace;

para_sequence_workspace* para_sequence_work(void);

/* Read an ONN property sequence without serialising it through text.
   Word pointers borrow interned values from the source object; consume/copy
   them before mutating or releasing that object. */
bool para_sequence_from_property(para_sequence* sequence, object* o, char* path);

typedef enum {
  PARA_MERGE_OK,
  PARA_MERGE_CONFLICT,
  PARA_MERGE_LIMIT
} para_merge_result;

/* Append a bounded slice of one sequence to another. */
bool para_sequence_append(para_sequence* to, const para_sequence* from,
                          uint16_t start, uint16_t count);

/* Merge a user's intended sequence onto the paragraph's current sequence. */
para_merge_result para_sequence_merge3(const para_sequence* base,
                                       const para_sequence* desired,
                                       const para_sequence* current,
                                       para_sequence* merged);

bool para_sequence_equal(const para_sequence* a, const para_sequence* b);

/* Bounded target-side ledger. One list property stores the most recent
   receipts; the oldest entry is evicted when the cap is reached. */
#define PARA_INTENT_RECEIPTS_MAX 16

typedef enum {
  PARA_INTENT_RECEIPT_NONE,
  PARA_INTENT_RECEIPT_ACCEPTED,
  PARA_INTENT_RECEIPT_CONFLICT,
  PARA_INTENT_RECEIPT_LIMIT
} para_intent_receipt_status;

/* Stable across transport-only notification pings. FNV-1a is deliberately
   non-cryptographic: this fingerprint is for accidental replay suppression,
   not sender authentication or protection against malicious collisions. */
uint64_t para_intent_fingerprint(object* intent);
para_intent_receipt_status para_intent_receipt_get(object* target,
                                                     const char* intent_uid,
                                                     uint64_t fingerprint);
/* Mutates the supplied transaction shadow. Replaces this UID's previous
   entry and appends the new outcome as the newest receipt. */
bool para_intent_receipt_set(object* shadow, const char* intent_uid,
                             uint64_t fingerprint,
                             para_intent_receipt_status status);

#endif
