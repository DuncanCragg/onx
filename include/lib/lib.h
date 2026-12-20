#ifndef LIB_H
#define LIB_H

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>

#define ALIGN_LH_TO_32_BIT(t) t __attribute__((aligned(4)))
#define ALIGN_RH_TO_32_BIT(x) (((x) + 3) & ~3)

#define min(a,b) \
   ({ __typeof__ (a) _a = (a); \
      __typeof__ (b) _b = (b); \
      _a < _b ? _a : _b; })

#define max(a,b) \
   ({ __typeof__ (a) _a = (a); \
      __typeof__ (b) _b = (b); \
      _a > _b ? _a : _b; })

bool vsnprintf_ok(char* out, size_t size, const char* fmt, ...);

char* find_unescaped_colon(char* p);

char* replace_char_in_place(char* s, char* replace, char with);
char* remove_char_in_place( char* s, char remove);
char* prefix_char_in_place( char* s, char prefix, char target);

uint16_t num_tokens(char* text);
int32_t strto_int32(char* val);
bool string_is_blank(char* s);
bool decent_string(char* u);

typedef struct { uint8_t angle, radius; } polar_t;
polar_t cartesian_to_polar(int16_t x, int16_t y);

#endif
