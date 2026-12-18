#ifndef EDIT_MERGE_H
#define EDIT_MERGE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>

#define KEYPATH_LEN  48
#define RULE_LEN    256

typedef enum { K_SET, K_INSERT, K_APPEND, K_DELETE, K_OTHER } rule_kind;

bool     edit_make_keypath(char* out, char* key, uint16_t index);
uint16_t edit_split_keypath(char* keypath, char* base, uint16_t n);
uint16_t edit_token_count(char* s);
bool     edit_escape_tokens(char* in, char* out, uint16_t n);

bool     edit_fmt(char* out, uint16_t n, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

// Merge a new edit into an existing one on the same list, if they make one edit between them.
// Key paths are escaped ("text\:3"). Returns false, leaving the outputs undefined, if not.
bool     edit_merge_op(char* ekp, char* erule, char* nkp, char* nrule, char* okp, char* orule);

rule_kind edit_classify(char* rule, char* body, uint16_t n);


#endif
