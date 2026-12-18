#ifndef EDIT_REBASE_H
#define EDIT_REBASE_H

#include <stdbool.h>
#include <stdint.h>

#include <onn.h>

/* Rebase workspace is deliberately bounded by ONN's per-property list limit. */
#define EDIT_REBASE_MAX MAX_LIST_SIZE

typedef struct {
  const char* words[EDIT_REBASE_MAX];
  uint16_t n;
} edit_sequence;

typedef struct {
  uint16_t start;       /* zero-based start in the source sequence */
  uint16_t end;         /* zero-based exclusive end in the source sequence */
  uint16_t replacement_start;
  uint16_t replacement_count;
} edit_change;

typedef enum {
  EDIT_REBASE_MERGED,
  EDIT_REBASE_CONFLICT,
  EDIT_REBASE_LIMIT
} edit_rebase_result;

/* Apply one editor operation to a projected sequence. storage is owned by the
   caller and keeps newly inserted token strings alive across subsequent ops. */
bool edit_sequence_apply(edit_sequence* sequence, char* keypath, char* rule,
                         char* storage, uint16_t storage_size,
                         uint16_t* storage_used);

bool edit_sequence_equal(const edit_sequence* a, const edit_sequence* b);

/* Three-way sequence merge: preserve changes from current and apply desired's
   non-overlapping changes from base. Conflicts leave output undefined. */
edit_rebase_result edit_sequence_merge3(const edit_sequence* base,
                                        const edit_sequence* desired,
                                        const edit_sequence* current,
                                        edit_sequence* merged);

/* Changes which transform from into to. Replacement slices refer to to. */
bool edit_sequence_diff(const edit_sequence* from, const edit_sequence* to,
                        edit_change* changes, uint16_t capacity,
                        uint16_t* count);

#endif
