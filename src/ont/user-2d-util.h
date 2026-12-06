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

#endif
