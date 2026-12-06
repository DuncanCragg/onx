#ifndef USER_2D_UTIL_H
#define USER_2D_UTIL_H

/*
 * Small pure helpers for the user-2d module. Header-only, with nothing from
 * ONN or g2d in them, so they can be tested on the host (user-2d-util-test.c).
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <g2d-gesture.h>   // for g2d_slide

// printf into buf. False if it didn't all fit (or failed), in which case buf
// is emptied: a truncated path would quietly name some other object.

static inline bool path_printf(char* buf, size_t size, const char* fmt, ...){

  if(!size) return false;

  va_list args;
  va_start(args, fmt);
  int n=vsnprintf(buf, size, fmt, args);
  va_end(args);

  if(n<0 || (size_t)n>=size){
    buf[0]=0;
    return false;
  }
  return true;
}

// -------------------- Remembering pages for going back --------------------
//
// The user object's "history" holds just the UIDs of the pages we came from, so
// going back would show each page afresh, scrolled to the top. This is a
// parallel stack of how each of those pages was being shown when we left it.
//
// The two are kept in step: push when pushing onto history, pop when popping,
// and both drop their oldest entry when over USER_2D_HISTORY_MAX. Each saved
// entry is tagged with a hash of its UID, so if the stacks ever stop lining up
// (history changed by something else, or after a restart, when this is empty
// but the history isn't) the saved states are discarded rather than applied
// to the wrong page.

#define USER_2D_HISTORY_MAX 16

static inline uint32_t uid_hash(const char* uid){   // FNV-1a
  uint32_t h=2166136261u;
  for(; *uid; uid++){ h^=(uint8_t)*uid; h*=16777619u; }
  return h;
}

typedef struct {
  uint32_t  uid_hash;
  int16_t   scroll_offset;
  g2d_slide slide;
} saved_page;

typedef struct {
  saved_page entries[USER_2D_HISTORY_MAX];
  uint8_t    count;
} saved_pages;

// How the page with this uid is being shown, as we leave it.
static inline void saved_pages_push(saved_pages* sp, const char* uid, int16_t scroll_offset, const g2d_slide* slide){

  if(sp->count==USER_2D_HISTORY_MAX){   // full: forget the oldest
    memmove(&sp->entries[0], &sp->entries[1], (USER_2D_HISTORY_MAX-1)*sizeof sp->entries[0]);
    sp->count--;
  }
  saved_page* e=&sp->entries[sp->count++];

  e->uid_hash=uid_hash(uid);
  e->scroll_offset=scroll_offset;

  if(g2d_slide_is_slid(slide)) e->slide=*slide;           // was slid aside when we left it: come back to it
  else                         g2d_slide_reset(&e->slide);   // mid-drag or at rest: come back to rest
}

// The state saved for the page with this uid, if it was the last one saved.
// If it wasn't, the stacks have drifted apart: everything saved is dropped.
static inline bool saved_pages_pop(saved_pages* sp, const char* uid, saved_page* out){

  if(!sp->count) return false;

  const saved_page* top=&sp->entries[sp->count-1];

  if(top->uid_hash != uid_hash(uid)){
    sp->count=0;
    return false;
  }
  *out=*top;
  sp->count--;
  return true;
}

#endif
