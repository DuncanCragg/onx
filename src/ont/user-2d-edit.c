#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"

#define EDIT_KEYPATH_LEN 48
#define EDIT_RULE_LEN 256

static bool edit_keypath(char* out, const char* key, uint16_t index) {
  return index? snprintf_ok(out, EDIT_KEYPATH_LEN, "%s\\:%u", key, index):
                snprintf_ok(out, EDIT_KEYPATH_LEN, "%s", key);
}

static bool edit_escape_tokens(const char* in, char* out, size_t size) {
  char tmp[EDIT_RULE_LEN];
  if(!snprintf_ok(tmp, sizeof(tmp), "%s", in)) return false;
  out[0] = 0;
  char* save = 0;
  for(char* token = strtok_r(tmp, " ", &save); token;
      token = strtok_r(0, " ", &save)) {
    bool escape = !strcmp(token, "=>") || !strcmp(token, "@.") ||
                  !strcmp(token, "#") || !strcmp(token, "*") || token[0] == '\\';
    size_t used = strlen(out);
    if(!snprintf_ok(out + used, size - used, "%s%s%s",
                    used? " ": "", escape? "\\": "", token)) return false;
  }
  return true;
}

static bool generic_edit_rule_type(const char* target_type,
                                   char* out, size_t out_size) {
  /* The caller supplies the target's semantic type tokens. The ONR matcher
     treats the rule's type tokens as a subset of the target's is tokens. */
  return target_type && *target_type &&
         snprintf_ok(out, out_size, "%s edit rule", target_type);
}

typedef struct {
  char* type;
  char* target_uid;
  char* version;
  char* keypath;
  char* operation;
} generic_edit_update;

/* The rule is a helper owned by this UI evaluator. Update its complete request
   atomically rather than generating a series of live-object writes. */
static bool update_generic_edit_request(object* shadow, void* context) {
  const generic_edit_update* update = context;
  if(!object_property_set(shadow, "is", update->type)) return false;
  if(!object_property_set(shadow, "uid-match", update->target_uid) ||
     !object_property_set(shadow, "ver-match", update->version)) return false;

  char key[EDIT_KEYPATH_LEN];
  for(int16_t i = object_property_size(shadow, ":"); i >= 1; i--) {
    if(!object_property_key_esc(shadow, ":", i, key, sizeof(key))) continue;
    if(!strcmp(key, "is") || !strcmp(key, "uid-match") ||
       !strcmp(key, "ver-match") || !strcmp(key, "onr-ping")) continue;
    if(!object_property_set(shadow, key, 0)) return false;
  }
  if(!object_property_set(shadow, update->keypath, update->operation)) return false;

  uint32_t ping = (uint32_t)object_property_int32(shadow, "onr-ping") + 1;
  if(!ping) ping = 1;
  return object_property_set_fmt(shadow, "onr-ping", "%lu", (unsigned long)ping);
}

static bool edit_target_details(object* root, char* target_path,
                                 char** target_uid, char** target_version) {
  if(!root || !target_path || !*target_path || !target_uid || !target_version)
    return false;

  char uid_path[MAX_PATH_LEN], version_path[MAX_PATH_LEN];
  if(!snprintf_ok(uid_path, sizeof(uid_path), "%s:UID", target_path) ||
     !snprintf_ok(version_path, sizeof(version_path), "%s:Ver", target_path))
    return false;

  /* The terminal metadata fields force traversal through the link; merely
     reading the UID stored in the root property would not observe its target. */
  *target_uid = object_property(root, uid_path);
  if(!is_uid(*target_uid)) return false;

  /* Both UID and Ver are read through the same link, observing the target
     without exposing or retrieving its object pointer in application code. */
  *target_version = object_property(root, version_path);
  if(!*target_version) *target_version = "1";
  return true;
}

static void submit_generic_edit(object* root, char* target_path,
                                const char* target_type,
                                char* keypath, char* operation) {
  char* target_uid = 0;
  char* version = 0;
  if(!edit_target_details(root, target_path, &target_uid, &version)) return;

  char type[EDIT_KEYPATH_LEN];
  if(!generic_edit_rule_type(target_type, type, sizeof(type))) return;

  object* request = get_or_make_response_for(target_uid,
                                            "edit-rule-",
                                             type,
                                             true);
  if(!request) return;

  generic_edit_update update = { type, target_uid, version, keypath, operation };
  (void)object_transaction(request, update_generic_edit_request, &update);
}

void edit_set(object* root, char* target_path, char* target_type,
              char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !snprintf_ok(rule, sizeof(rule), "=> %s", escaped)) return;
  submit_generic_edit(root, target_path, target_type, key, rule);
}

void edit_set_int(object* root, char* target_path, char* target_type,
                  char* key, int val) {
  char number[16];
  snprintf(number, sizeof(number), "%d", val);
  edit_set(root, target_path, target_type, key, number);
}

void edit_list_prepend(object* root, char* target_path,
                       char* target_type, char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !snprintf_ok(rule, sizeof(rule), "=> %s @.", escaped)) return;
  submit_generic_edit(root, target_path, target_type, key, rule);
}

void edit_list_append(object* root, char* target_path,
                      char* target_type, char* key, char* val) {
  if(!root || !target_path || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !snprintf_ok(rule, sizeof(rule), "=> @. %s", escaped)) return;
  submit_generic_edit(root, target_path, target_type, key, rule);
}

void edit_list_insert(object* root, char* target_path,
                      char* target_type, char* key, uint16_t index, char* val) {
  if(!root || !target_path || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !snprintf_ok(rule, sizeof(rule), "=> %s @.", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_generic_edit(root, target_path, target_type, keypath, rule);
}

void edit_delete_at(object* root, char* target_path,
                    char* target_type, char* key, uint16_t index) {
  if(!root || !target_path || !target_type || !key) return;
  char keypath[EDIT_KEYPATH_LEN];
  if(!edit_keypath(keypath, key, index)) return;
  submit_generic_edit(root, target_path, target_type, keypath, "=>");
}

void edit_delete_this(object* root, char* target_path,
                      char* target_type, char* key, uint16_t index, char* val){
  if(!root || !target_path || !target_type || !key || !val) return;
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !snprintf_ok(rule, sizeof(rule), "%s =>", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_generic_edit(root, target_path, target_type, keypath, rule);
}

