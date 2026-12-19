#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"

#define EDIT_RULE_MAX_PROPS 8
#define EDIT_KEYPATH_LEN 48
#define EDIT_RULE_LEN 256

static bool edit_format(char* out, size_t size, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(out, size, fmt, ap);
  va_end(ap);
  return n >= 0 && (size_t)n < size;
}

static bool edit_keypath(char* out, const char* key, uint16_t index) {
  return index? edit_format(out, EDIT_KEYPATH_LEN, "%s\\:%u", key, index):
                edit_format(out, EDIT_KEYPATH_LEN, "%s", key);
}

static bool edit_escape_tokens(const char* in, char* out, size_t size) {
  char tmp[EDIT_RULE_LEN];
  if(!edit_format(tmp, sizeof(tmp), "%s", in)) return false;
  out[0] = 0;
  char* save = 0;
  for(char* token = strtok_r(tmp, " ", &save); token;
      token = strtok_r(0, " ", &save)) {
    bool escape = !strcmp(token, "=>") || !strcmp(token, "@.") ||
                  !strcmp(token, "#") || !strcmp(token, "*") || token[0] == '\\';
    size_t used = strlen(out);
    if(!edit_format(out + used, size - used, "%s%s%s",
                    used? " ": "", escape? "\\": "", token)) return false;
  }
  return true;
}

static object* response_for(char* target_uid, const char* prefix,
                            const char* type, uint8_t max_props, bool create) {
  char key[MAX_UID_LEN + 32];
  if(!edit_format(key, sizeof(key), "%s%s", prefix, target_uid)) return 0;
  char* uid = object_property(responses, key);
  object* response = uid? onn_get_from_cache(uid): 0;
  if(!response && create) {
    response = object_new(0, 0, (char*)type, max_props);
    if(!response) return 0;
    char response_uid[MAX_UID_LEN];
    snprintf(response_uid, sizeof(response_uid), "%s", object_property(response, "UID"));
    if(!object_property_set(responses, key, response_uid)) return 0;
  }
  return response;
}

static bool property_is_single_value(object* o, const char* key,
                                     const char* value) {
  if(object_property_length(o, (char*)key) != 1) return false;
  char* have = object_property_get_n(o, (char*)key, 1);
  return have && !strcmp(have, value);
}

static bool set_or_same(object* o, const char* key, const char* value) {
  if(object_property_set(o, (char*)key, (char*)value)) return true;
  return property_is_single_value(o, key, value);
}


static bool generic_edit_rule_type(const char* target_type,
                                   char* out, size_t out_size) {
  /* The caller supplies the target's primary is-token. The ONR matcher treats
     the rule's type tokens as a subset of the target's is tokens. */
  return target_type && *target_type && !strchr(target_type, ' ') &&
         edit_format(out, out_size, "%s edit rule", target_type);
}

static void submit_generic_edit(char* target_uid, object* target,
                                const char* target_type,
                                char* keypath, char* operation) {
  char type[EDIT_KEYPATH_LEN];
  if(!generic_edit_rule_type(target_type, type, sizeof(type))) return;
  object* request = response_for(target_uid, "edit-rule-", type,
                                 EDIT_RULE_MAX_PROPS, true);
  if(!request) return;

  if(object_property_contains(request, "Notifying", target_uid))
    object_property_remove(request, "Notifying", target_uid);

  if(!object_property_set(request, "is", type) &&
     (!object_property_contains(request, "is", target_type) ||
      !object_property_contains(request, "is", "edit") ||
      !object_property_contains(request, "is", "rule"))) return;
  if(!set_or_same(request, "uid-match", target_uid)) return;
  char* version = object_property(target, "Ver");
  if(!version) version = "1";
  if(!set_or_same(request, "ver-match", version)) return;

  char key[EDIT_KEYPATH_LEN];
  for(int16_t i = object_property_size(request, ":"); i >= 1; i--) {
    if(!object_property_key_esc(request, ":", i, key, sizeof(key))) continue;
    if(!strcmp(key, "is") || !strcmp(key, "uid-match") ||
       !strcmp(key, "ver-match") || !strcmp(key, "onr-ping")) continue;
    object_property_set(request, key, 0);
  }
  if(!object_property_set(request, keypath, operation)) return;

  uint32_t ping = (uint32_t)object_property_int32(request, "onr-ping") + 1;
  if(!ping) ping = 1;
  object_property_set_fmt(request, "onr-ping", "%lu", (unsigned long)ping);
  if(!object_property_add(request, "Notifying", target_uid) &&
     !object_property_contains(request, "Notifying", target_uid)) return;
}

static void submit_edit_rule(char* target_uid, char* target_type,
                              char* keypath, char* operation) {
  object* target = onn_get_from_cache(target_uid);
  if(target) submit_generic_edit(target_uid, target, target_type, keypath, operation);
}


void edit_set(char* target_uid, char* target_type, char* key, char* val) {
  if(!target_uid || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s", escaped)) return;
  submit_edit_rule(target_uid, target_type, key, rule);
}

void edit_set_int(char* target_uid, char* target_type, char* key, int val) {
  char number[16];
  snprintf(number, sizeof(number), "%d", val);
  edit_set(target_uid, target_type, key, number);
}

void edit_list_prepend(char* target_uid, char* target_type, char* key, char* val) {
  if(!target_uid || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s @.", escaped)) return;
  submit_edit_rule(target_uid, target_type, key, rule);
}

void edit_list_append(char* target_uid, char* target_type, char* key, char* val) {
  if(!target_uid || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> @. %s", escaped)) return;
  submit_edit_rule(target_uid, target_type, key, rule);
}

void edit_list_insert(char* target_uid, char* target_type, char* key,
                      uint16_t index, char* val) {
  if(!target_uid || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s @.", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, target_type, keypath, rule);
}

void edit_delete(char* target_uid, char* target_type, char* key, uint16_t index) {
  if(!target_uid || !target_type || !key) return;
  char keypath[EDIT_KEYPATH_LEN];
  if(!edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, target_type, keypath, "=>");
}

void edit_delete_expecting(char* target_uid, char* target_type, char* key,
                           uint16_t index, char* expected) {
  if(!target_uid || !target_type || !key || !expected) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(expected, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "%s =>", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, target_type, keypath, rule);
}

