#ifndef EDIT_VIEW_H
#define EDIT_VIEW_H

#include <stdint.h>

#define VIEW_ADD           1
#define VIEW_DEL           2
#define VIEW_MAX         300
#define VIEW_PENDING_MAX  32
#define VIEW_POOL        512

typedef struct {
  uint16_t src;   // in the target's text (1-based), or for VIEW_ADD in pending[]
  uint8_t  flags;
} view_word;

// The text as it will be once what's pending has landed, in order. Deleted words stay,
// flagged, so they can be shown; positions in later edits don't count them.
typedef struct {
  view_word words[VIEW_MAX];
  uint16_t  n;
  uint16_t  logical;    // how many aren't deleted
  char      pool[VIEW_POOL];
  uint16_t  pool_used;
  char*     pending[VIEW_PENDING_MAX];
  uint8_t   np;
} edit_view;

void edit_view_begin(edit_view* v, uint16_t base_len);

// Apply one pending edit, if it's to this list
void edit_view_apply(edit_view* v, char* list, char* keypath, char* rule);

#endif
