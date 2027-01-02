#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"

#define CHANGE_KEYPATH_LEN 48
#define CHANGE_RULE_LEN 256

static bool change_keypath(char* out, const char* key, uint16_t index) {
  if(!index) return object_path_key_escape(out,CHANGE_KEYPATH_LEN,key);

  char escaped[CHANGE_KEYPATH_LEN];
  if(!object_path_key_escape(escaped,sizeof(escaped),key)) return false;
  return object_path_index_build(out,CHANGE_KEYPATH_LEN,escaped,index);
}

static bool change_escape_tokens(const char* in, char* out, size_t size) {
  char tmp[CHANGE_RULE_LEN];
  if(!snprintf_ok(tmp, sizeof(tmp), "%s", in)) {
    return false;
  }
  out[0] = 0;
  char* save = 0;
  for(char* token = strtok_r(tmp, " ", &save); token;
      token = strtok_r(0, " ", &save)) {
    bool escape = !strcmp(token, "=>") || !strcmp(token, "@.") ||
                  !strcmp(token, "#") || !strcmp(token, "*") || token[0] == '\\';
    size_t used = strlen(out);
    if(!snprintf_ok(out + used, size - used, "%s%s%s",
                    used? " ": "", escape? "\\": "", token)) {
      return false;
    }
  }
  return true;
}

static bool generic_change_rule_type(const char* target_type,
                                     char* out, size_t out_size) {
  if(!target_type || !*target_type) {
    return false;
  }
  return snprintf_ok(out, out_size, "%s change rule", target_type);
}

typedef struct {
  char* type;
  char* target_uid;
  char* version;
  char* keypath;
  char* operation;
} generic_change_update;

static bool update_generic_change_request(object* shadow, void* context) {
  const generic_change_update* update = context;
  if(!object_property_set(shadow, "type", update->type)) {
    return false;
  }
  if(!object_property_set(shadow, "uid-match", update->target_uid)) {
    return false;
  }
  if(!object_property_set(shadow, "ver-match", update->version)) {
    return false;
  }

  char key[CHANGE_KEYPATH_LEN];
  for(int16_t i = object_property_size(shadow, ":"); i >= 1; i--) {
    if(!object_property_key_esc(shadow, ":", i, key, sizeof(key))) {
      continue;
    }
    if(!strcmp(key, "type") || !strcmp(key, "Owner") ||
       !strcmp(key, "uid-match") || !strcmp(key, "ver-match") ||
       !strcmp(key, "onr-ping")) {
      continue;
    }
    if(!object_property_set(shadow, key, 0)) {
      return false;
    }
  }
  if(!object_property_set(shadow, update->keypath, update->operation)) {
    return false;
  }

  uint32_t ping = (uint32_t)object_property_int32(shadow, "onr-ping") + 1;
  if(!ping) {
    ping = 1;
  }
  return object_property_set_fmt(shadow, "onr-ping", "%lu", (unsigned long)ping);
}

static bool change_target_details(object* root, char* target_path,
                                 char** target_uid, char** target_version) {
  if(!root || !target_path || !*target_path || !target_uid || !target_version) {
    return false;
  }

  *target_uid = object_property(root, target_path);
  if(!is_uid(*target_uid)) {
    return false;
  }

  *target_version = object_pathpair(root, target_path, "Ver");
  return *target_version != 0;
}

static void submit_generic_change(object* root, char* target_path,
                                const char* target_type,
                                char* keypath, char* operation) {
  char* target_uid = 0;
  char* version = 0;
  if(!change_target_details(root, target_path, &target_uid, &version)) {
    return;
  }

  char type[CHANGE_KEYPATH_LEN];
  if(!generic_change_rule_type(target_type, type, sizeof(type))) {
    return;
  }

  char request_path[MAX_PATH_LEN];
  if(!get_or_make_response_path(root, target_uid, "change-rule-", type, true,
                                 request_path, sizeof(request_path))) {
    return;
  }

  generic_change_update update = { type, target_uid, version, keypath, operation };
  (void)object_transaction_linked(root, request_path,
                                  update_generic_change_request, &update);
}

void change_set(object* root, char* target_path, char* target_type,
              char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) {
    return;
  }
  char escaped[CHANGE_RULE_LEN], rule[CHANGE_RULE_LEN];
  if(!change_escape_tokens(val, escaped, sizeof(escaped))) {
    return;
  }
  if(!snprintf_ok(rule, sizeof(rule), "=> %s", escaped)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, key, rule);
}

void change_set_int(object* root, char* target_path, char* target_type,
                  char* key, int val) {
  char number[16];
  snprintf(number, sizeof(number), "%d", val);
  change_set(root, target_path, target_type, key, number);
}

void change_list_prepend(object* root, char* target_path,
                       char* target_type, char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) {
    return;
  }
  char escaped[CHANGE_RULE_LEN], rule[CHANGE_RULE_LEN];
  if(!change_escape_tokens(val, escaped, sizeof(escaped))) {
    return;
  }
  if(!snprintf_ok(rule, sizeof(rule), "=> %s @.", escaped)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, key, rule);
}

void change_list_append(object* root, char* target_path,
                      char* target_type, char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) {
    return;
  }
  char escaped[CHANGE_RULE_LEN], rule[CHANGE_RULE_LEN];
  if(!change_escape_tokens(val, escaped, sizeof(escaped))) {
    return;
  }
  if(!snprintf_ok(rule, sizeof(rule), "=> @. %s", escaped)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, key, rule);
}

void change_list_insert(object* root, char* target_path,
                      char* target_type, char* key, uint16_t index, char* val) {
  if(!root || !target_path || !target_type || !key || !val) {
    return;
  }
  char escaped[CHANGE_RULE_LEN], rule[CHANGE_RULE_LEN], keypath[CHANGE_KEYPATH_LEN];
  if(!change_escape_tokens(val, escaped, sizeof(escaped))) {
    return;
  }
  if(!snprintf_ok(rule, sizeof(rule), "=> %s @.", escaped)) {
    return;
  }
  if(!change_keypath(keypath, key, index)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, keypath, rule);
}

void change_delete_at(object* root, char* target_path,
                    char* target_type, char* key, uint16_t index) {
  if(!root || !target_path || !target_type || !key) {
    return;
  }
  char keypath[CHANGE_KEYPATH_LEN];
  if(!change_keypath(keypath, key, index)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, keypath, "=>");
}

void change_delete_this(object* root, char* target_path,
                      char* target_type, char* key, uint16_t index, char* val) {
  if(!root || !target_path || !target_type || !key || !val) {
    return;
  }
  char escaped[CHANGE_RULE_LEN], rule[CHANGE_RULE_LEN], keypath[CHANGE_KEYPATH_LEN];
  if(!change_escape_tokens(val, escaped, sizeof(escaped))) {
    return;
  }
  if(!snprintf_ok(rule, sizeof(rule), "%s =>", escaped)) {
    return;
  }
  if(!change_keypath(keypath, key, index)) {
    return;
  }
  submit_generic_change(root, target_path, target_type, keypath, rule);
}

