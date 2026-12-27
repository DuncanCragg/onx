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

/* Read an ONN property sequence without serialising it through text. Path may
   traverse linked objects. Word pointers borrow interned values; consume/copy
   them before mutating or releasing the source object. */
bool para_sequence_from_property(para_sequence* sequence, object* o, char* path);
/* As above, but form the linked property path from two caller-supplied parts. */
bool para_sequence_from_pathpair(para_sequence* sequence, object* o,
                                 char* path1, char* path2);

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

/* Paragraph text/version invariant:
   Every actual mutation of a paragraph's "text" must advance its "ver-edit"
   semantic version in the same transaction. The freshness window below is
   only sound if all paragraph text writers obey this rule. Writers outside
   the normal paragraph edit finalisation path must advance "ver-edit"
   themselves; never change paragraph text alone.

   Each delivery is accepted only against the current paragraph version or
   the immediately preceding version. The origin rebases compatible unsatisfied
   intentions onto newer visible versions and retries; immutable per-edit
   intentions can do so by creating a new delivery object. */
#define PARA_INTENT_MAX_AGE 1

/* Returns target ver-edit minus intent base-ver-edit, or -1 if either version
   is missing/invalid or the intent claims a future base. */
int32_t para_intent_version_age(object* target, object* intent);

/* As above, but read base-ver-edit through a link path rooted at target. */
int32_t para_intent_version_age_at_path(object* target, char* intent_path);

/* As above, but resolve the paragraph itself through a linked path rooted
   at root; the intent remains an explicitly supplied local helper object. */
int32_t para_intent_version_age_at_target_path(object* root, char* target_path,
                                                object* intent);

#endif
