#include <string.h>
#include <stdlib.h>
#include "user-2d-internal.h"
#include "edit-merge.h"
#include "edit-rebase.h"

/*
All edits use one mutable transmitted rule and one separate local intent object
per target. The intent retains the user's desired change independently of the
wire rule, allowing it to be rebased when the target changes. Paragraphs use
their semantic ver-edit property; other objects use ONN Ver only as a local
change signal, with property snapshots deciding whether a rebase is needed.
*/

#define EDIT_INTENT_MAX_PROPS 32
#define EDIT_RULE_MAX_PROPS  16

// -------------------- Key paths and rule text --------------------

static void rule_text(object* o, char* keyesc, char* out, uint16_t n){
  out[0] = 0;
  uint16_t len = object_property_length(o, keyesc);
  for(uint16_t t = 1; t <= len; t++){
    char* tk = object_property_get_n(o, keyesc, t);
    uint16_t l = strlen(out);
    snprintf(out + l, n - l, "%s%s", l? " ": "", tk? tk: "");
  }
}

static bool store_rule(object* buf, char* keypath, char* rule,
                       char* why, uint16_t why_len){

  bool result = object_property_set(buf, keypath, rule);

  // Verify what actually ended up in the object.
  char actual[RULE_LEN];
  rule_text(buf, keypath, actual, RULE_LEN);

  if(!strcmp(actual, rule)) return true;

  snprintf(why, why_len,
           "object_property_set returned %s; "
           "stored '%s', wanted '%s'",
           result? "true": "false", actual, rule);

  return false;
}

// -------------------- Edit operation storage --------------------

static bool is_edit_key(object* rule, int16_t i, char* keyesc){
  object_property_key_esc(rule, ":", i, keyesc, KEYPATH_LEN);
  /* Intent objects also store base-* snapshots and onr-* transport history.
     A value token such as "=>" must never be mistaken for an edit operation. */
  if(!*keyesc || !strncmp(keyesc, "base-", 5) ||
     !strncmp(keyesc, "onr-", 4)) return false;
  return object_property_contains(rule, keyesc, "=>");
}

static bool has_keys(object* rule){
  char keyesc[KEYPATH_LEN];
  for(int16_t i = object_property_size(rule, ":"); i >= 1; i--){
    if(is_edit_key(rule, i, keyesc)) return true;
  }
  return false;
}

static void clear_keys(object* rule){
  char keyesc[KEYPATH_LEN];
  for(int16_t i = object_property_size(rule, ":"); i >= 1; i--){
    if(is_edit_key(rule, i, keyesc)) object_property_set(rule, keyesc, 0);
  }
}

static bool edit_property_conflicted(object* intent, char* prop){
  char saved[KEYPATH_LEN + 24];
  snprintf(saved, sizeof(saved), "base-saved-%s", prop);
  return object_property_is(intent, saved, "conflict");
}

static bool edit_set_property_conflicted(object* intent, char* prop, bool conflicted){
  char saved[KEYPATH_LEN + 24];
  snprintf(saved, sizeof(saved), "base-saved-%s", prop);
  const char* value = conflicted? "conflict": "true";
  if(object_property_set(intent, saved, (char*)value)) return true;
  return object_property_is(intent, saved, (char*)value);
}

static bool edit_has_sendable_keys(object* intent){
  char keypath[KEYPATH_LEN], base[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(intent, ":"); i++){
    if(!is_edit_key(intent, i, keypath)) continue;
    edit_split_keypath(keypath, base, sizeof(base));
    if(!edit_property_conflicted(intent, base)) return true;
  }
  return false;
}

static void edit_clear_property_keys(object* intent, char* prop){
  char keypath[KEYPATH_LEN], base[KEYPATH_LEN];
  for(int16_t i = object_property_size(intent, ":"); i >= 1; i--){
    if(!is_edit_key(intent, i, keypath)) continue;
    edit_split_keypath(keypath, base, sizeof(base));
    if(!strcmp(base, prop)) object_property_set(intent, keypath, 0);
  }
}

// Add an edit to a rule that's being built: a new key if nothing there touches the same
// list, merged into the key that does if it can be, otherwise not at all

static bool place(object* buf, char* keypath, char* rule,
                  char* why, uint16_t why_len, uint8_t max_props){

  char base[KEYPATH_LEN];
  edit_split_keypath(keypath, base, KEYPATH_LEN);

  int16_t size = object_property_size(buf, ":");
  char keyesc[KEYPATH_LEN];

  // First, deal with an existing identical keypath.
  // There can only be one property with this name.
  for(int16_t i = size; i >= 1; i--){

    if(!is_edit_key(buf, i, keyesc)) continue;
    if(strcmp(keyesc, keypath)) continue;

    char erule[RULE_LEN], okp[KEYPATH_LEN], orule[RULE_LEN];
    rule_text(buf, keyesc, erule, RULE_LEN);

    if(!edit_merge_op(keyesc, erule, keypath, rule, okp, orule)){
      snprintf(why, why_len,
               "keypath %s already exists; edit_merge_op rejected the pair",
               keyesc);
      return false;
    }

    if(strcmp(okp, keyesc) && !object_property_set(buf, keyesc, 0)){
      snprintf(why, why_len, "could not remove old key %s", keyesc);
      return false;
    }

    if(!store_rule(buf, okp, orule, why, why_len)) return false;

    return true;
  }

  // No identical keypath. Try merging with any existing edit
  // against the same underlying property.
  for(int16_t i = size; i >= 1; i--){

    if(!is_edit_key(buf, i, keyesc)) continue;

    char ebase[KEYPATH_LEN];
    edit_split_keypath(keyesc, ebase, KEYPATH_LEN);

    if(strcmp(ebase, base)) continue;

    char erule[RULE_LEN], okp[KEYPATH_LEN], orule[RULE_LEN];
    rule_text(buf, keyesc, erule, RULE_LEN);

    // A failed merge is not necessarily fatal.
    // Another keypath can still be added independently.
    if(!edit_merge_op(keyesc, erule, keypath, rule, okp, orule))
      continue;

    if(strcmp(okp, keyesc) && !object_property_set(buf, keyesc, 0)){
      snprintf(why, why_len, "could not remove old key %s", keyesc);
      return false;
    }

    if(!store_rule(buf, okp, orule, why, why_len)) return false;

    return true;
  }

  // Nothing could be merged. A distinct keypath is perfectly valid.
  //
  if(size >= max_props){
    snprintf(why, why_len,
             "edit object is full (%d/%u properties)", size, max_props);
    return false;
  }

  if(!store_rule(buf, keypath, rule, why, why_len)) return false;

  return true;
}


static bool place_logged(object* rule, char* target,
                         char* keypath, char* edit, uint8_t max_props){

  char why[512];

  if(place(rule, keypath, edit, why, sizeof(why), max_props))
    return true;

  log_write("EDIT NOT STORED: target=%s key=%s rule='%s'\n",
            target, keypath, edit);

  log_write("Reason: %s\n", why);

  log_write("Current edit rule object:\n");
  object_log(rule);

  return false;
}


// -------------------- One intent and one wire rule per target --------------------

static void submit_edit(char* target, char* keypath, char* rule);

// -------------------- Intent snapshots and rebasing --------------------

static bool edit_state(char* target, bool create,
                            object** intent, object** rule){

  char ikey[MAX_UID_LEN + 24], rkey[MAX_UID_LEN + 24];
  snprintf(ikey, sizeof(ikey), "edit-intent-%s", target);
  snprintf(rkey, sizeof(rkey), "edit-rule-%s", target);

  char* iuid = object_property(responses, ikey);
  char* ruid = object_property(responses, rkey);
  object* i = iuid? onn_get_from_cache(iuid): 0;
  object* r = ruid? onn_get_from_cache(ruid): 0;

  if(!i && create){
    i = object_new(0, 0, "edit intent", EDIT_INTENT_MAX_PROPS);
    if(!i) return false;
    char uid[MAX_UID_LEN];
    snprintf(uid, sizeof(uid), "%s", object_property(i, "UID"));
    if(!object_property_set(responses, ikey, uid)) return false;
  }
  if(!r && create){
    r = object_new(0, 0, "edit rule", EDIT_RULE_MAX_PROPS);
    if(!r) return false;
    char uid[MAX_UID_LEN];
    snprintf(uid, sizeof(uid), "%s", object_property(r, "UID"));
    if(!object_property_set(responses, rkey, uid)) return false;
  }

  if(!i || !r) return false;
  *intent = i;
  *rule = r;
  return true;
}

static bool edit_is_paragraph(object* target){
  return object_property_contains(target, "is", "para");
}

static const char* edit_version_key(object* target){
  return edit_is_paragraph(target)? "ver-edit": "Ver";
}

static const char* edit_base_version_key(object* target){
  return edit_is_paragraph(target)? "base-ver-edit": "base-Ver";
}

/* Paragraph base-ver-edit is the original intent base. The checkpoint tracks
   how far we've already rebased, without discarding that original version. */
static const char* edit_checkpoint_version_key(object* target){
  return edit_is_paragraph(target)? "checkpoint-ver-edit": "base-Ver";
}

static const char* edit_current_version(object* target){
  char* version = object_property(target, edit_version_key(target));
  if(version) return version;
  return edit_is_paragraph(target)? "1": "0";
}

static bool edit_base_version(object* intent, object* target){
  const char* base_key = edit_base_version_key(target);
  const char* checkpoint_key = edit_checkpoint_version_key(target);
  const char* version = edit_current_version(target);
  if(!object_property(intent, (char*)base_key) &&
     !object_property_set(intent, (char*)base_key, (char*)version)) return false;
  if(!object_property(intent, (char*)checkpoint_key) &&
     !object_property_set(intent, (char*)checkpoint_key, (char*)version)) return false;
  return true;
}

/* Keep the original property value beside the intent operations. The operations
   themselves describe the user's desired change from this base; retaining both
   lets a later rebase reconstruct that intent without relying on the wire rule. */
static bool edit_snapshot_base(object* intent, object* target, char* keypath){

  char base[KEYPATH_LEN];
  edit_split_keypath(keypath, base, sizeof(base));

  char saved[KEYPATH_LEN + 24];
  char basepath[KEYPATH_LEN + 16];
  char emptypath[KEYPATH_LEN + 24];
  snprintf(saved, sizeof(saved), "base-saved-%s", base);
  if(object_property(intent, saved)) return true;
  snprintf(basepath, sizeof(basepath), "base-%s", base);
  snprintf(emptypath, sizeof(emptypath), "base-empty-%s", base);

  uint16_t len = object_property_length(target, base);
  if(!len){
    if(!object_property_set(intent, emptypath, "true")) return false;
  }
  else{
    char values[MAX_OBJ_TEXT_LEN];
    size_t used = 0;
    values[0] = 0;
    for(uint16_t i = 1; i <= len; i++){
      char* value = object_property_get_n(target, base, i);
      if(!value) return false;
      size_t n = strlen(value);
      size_t sep = i > 1? 1: 0;
      if(used + sep + n + 1 > sizeof(values)) return false;
      if(sep) values[used++] = ' ';
      memcpy(values + used, value, n);
      used += n;
      values[used] = 0;
    }
    if(!object_property_set(intent, basepath, values)) return false;
  }
  return object_property_set(intent, saved, "true");
}


#define EDIT_REBASE_MAX_PROPERTIES 8
#define EDIT_REBASE_MAX_OPS       12

typedef struct {
  char keypath[KEYPATH_LEN];
  char rule[RULE_LEN];
} edit_rebase_op;

typedef struct {
  edit_sequence base, desired, current, merged;
  edit_sequence flight_base, flight, flight_check;
  char storage[MAX_OBJ_TEXT_LEN];
  char flight_storage[MAX_OBJ_TEXT_LEN];
  uint16_t storage_used;
  uint16_t flight_storage_used;
  edit_change changes[EDIT_REBASE_MAX_OPS];
  char properties[EDIT_REBASE_MAX_PROPERTIES][KEYPATH_LEN];
  uint8_t property_count;
  edit_rebase_op ops[EDIT_REBASE_MAX_OPS];
  uint8_t op_count;
} edit_rebase_workspace;

static edit_rebase_workspace edit_rebase_work;

static bool edit_sequence_from_object(edit_sequence* seq, object* o, char* key){
  seq->n = object_property_length(o, key);
  if(seq->n > EDIT_REBASE_MAX) return false;
  for(uint16_t i = 0; i < seq->n; i++){
    char* word = object_property_get_n(o, key, i + 1);
    if(!word) return false;
    seq->words[i] = word;
  }
  return true;
}

static bool edit_sequence_from_base(edit_sequence* seq, object* intent, char* prop){
  char path[KEYPATH_LEN + 16], empty[KEYPATH_LEN + 24];
  snprintf(path, sizeof(path), "base-%s", prop);
  snprintf(empty, sizeof(empty), "base-empty-%s", prop);
  if(object_property_is(intent, empty, "true")){
    seq->n = 0;
    return true;
  }
  return edit_sequence_from_object(seq, intent, path);
}

static bool edit_parse_count(const char* text, uint16_t* count){
  if(!text || !*text) return false;
  char* end = 0;
  unsigned long n = strtoul(text, &end, 10);
  if(!end || *end || n > EDIT_REBASE_MAX) return false;
  *count = (uint16_t)n;
  return true;
}

/* onr-inflight is a bounded local history of rule snapshots which may still
   arrive after the mutable wire object has already been updated. Each record
   stores: property, base sequence, keypath, and the actual guarded operation. */
static bool edit_inflight_record_end(object* intent, uint16_t start,
                                     uint16_t* end){
  uint16_t len = object_property_length(intent, "onr-inflight");
  if(start < 1 || start + 1 > len) return false;
  uint16_t base_count;
  if(!edit_parse_count(object_property_get_n(intent, "onr-inflight", start + 1),
                       &base_count)) return false;
  uint32_t at = (uint32_t)start + 2 + base_count;
  if(at + 1 > len) return false;
  uint16_t rule_count;
  if(!edit_parse_count(object_property_get_n(intent, "onr-inflight", (uint16_t)at + 1),
                       &rule_count)) return false;
  at += 2 + rule_count;
  if(at > (uint32_t)len + 1) return false;
  *end = (uint16_t)at;
  return true;
}

static bool edit_flight_append_token(char* out, size_t cap, size_t* used,
                                     const char* token){
  size_t len = token? strlen(token): 0;
  size_t sep = *used? 1: 0;
  if(*used + sep + len + 1 > cap) return false;
  if(sep) out[(*used)++] = ' ';
  if(len) memcpy(out + *used, token, len);
  *used += len;
  out[*used] = 0;
  return true;
}

static bool edit_flight_append(object* intent, object* target,
                               char* keypath, char* rule){
  /* There is deliberately only one outstanding operation per target. While
     it is in flight, new UI changes update the durable intent, not the wire
     rule. This prevents an old delayed delivery from falling out of a bounded
     history of superseded mutable-rule snapshots. */
  if(object_property_length(intent, "onr-inflight")) return false;

  char base[KEYPATH_LEN];
  edit_split_keypath(keypath, base, sizeof(base));
  uint16_t base_count = object_property_length(target, base);
  uint16_t rule_count = edit_token_count(rule);
  uint16_t new_record_tokens = (uint16_t)(base_count + rule_count + 4);
  if(new_record_tokens > MAX_LIST_SIZE) return false;

  size_t used = 0;
  char* encoded = edit_rebase_work.storage;
  encoded[0] = 0;

  char count_text[8];
  if(!edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, base) ||
     !edit_fmt(count_text, sizeof(count_text), "%u", base_count) ||
     !edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, count_text)) return false;
  for(uint16_t i = 1; i <= base_count; i++){
    char* word = object_property_get_n(target, base, i);
    if(!word || !edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, word)) return false;
  }

  if(!edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, keypath)) return false;
  if(!edit_fmt(count_text, sizeof(count_text), "%u", rule_count) ||
     !edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, count_text)) return false;
  char rule_copy[RULE_LEN];
  if(!edit_fmt(rule_copy, sizeof(rule_copy), "%s", rule)) return false;
  char* save = 0;
  for(char* token = strtok_r(rule_copy, " ", &save); token;
      token = strtok_r(0, " ", &save)){
    if(!edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, token)) return false;
  }

  if(object_property_set(intent, "onr-inflight", encoded)) return true;
  char* stored = object_property(intent, "onr-inflight");
  return stored && !strcmp(stored, encoded);
}

static bool edit_flight_find(object* intent, char* prop,
                             const edit_sequence* current){
  uint16_t len = object_property_length(intent, "onr-inflight");
  uint16_t at = 1;
  while(at <= len){
    char* record_prop = object_property_get_n(intent, "onr-inflight", at++);
    uint16_t base_count;
    if(!edit_parse_count(object_property_get_n(intent, "onr-inflight", at++),
                         &base_count)) return false;
    if((uint32_t)at + base_count > (uint32_t)len + 1) return false;

    edit_rebase_work.flight_base.n = base_count;
    for(uint16_t i = 0; i < base_count; i++)
      edit_rebase_work.flight_base.words[i] =
        object_property_get_n(intent, "onr-inflight", at++);

    char keypath[KEYPATH_LEN];
    char* stored_keypath = object_property_get_n(intent, "onr-inflight", at++);
    if(!stored_keypath || !edit_fmt(keypath, sizeof(keypath), "%s", stored_keypath)) return false;

    uint16_t rule_count;
    if(!edit_parse_count(object_property_get_n(intent, "onr-inflight", at++),
                         &rule_count)) return false;
    if((uint32_t)at + rule_count > (uint32_t)len + 1) return false;

    char operation[RULE_LEN];
    size_t used = 0;
    operation[0] = 0;
    for(uint16_t i = 0; i < rule_count; i++){
      char* token = object_property_get_n(intent, "onr-inflight", at++);
      if(!edit_flight_append_token(operation, sizeof(operation), &used, token)) return false;
    }

    char operation_prop[KEYPATH_LEN];
    edit_split_keypath(keypath, operation_prop, sizeof(operation_prop));
    if(strcmp(record_prop, prop) || strcmp(operation_prop, prop)) continue;

    edit_rebase_work.flight = edit_rebase_work.flight_base;
    edit_rebase_work.flight_storage_used = 0;
    if(!edit_sequence_apply(&edit_rebase_work.flight, keypath, operation,
                            edit_rebase_work.flight_storage,
                            sizeof(edit_rebase_work.flight_storage),
                            &edit_rebase_work.flight_storage_used)) continue;

    if(edit_sequence_merge3(&edit_rebase_work.flight_base,
                            &edit_rebase_work.flight, current,
                            &edit_rebase_work.flight_check) == EDIT_REBASE_MERGED &&
       edit_sequence_equal(&edit_rebase_work.flight_check, current)) return true;
  }
  return false;
}

typedef enum {
  EDIT_FLIGHT_NONE,
  EDIT_FLIGHT_PENDING,
  EDIT_FLIGHT_APPLIED,
  EDIT_FLIGHT_CONFLICT
} edit_flight_state;

/* Classify the single outstanding operation. APPLIED means the target now
   contains its result (possibly alongside disjoint remote changes); PENDING
   means the guarded operation can still apply to the current property; anything
   else is a real overlap. We also read older multi-entry histories so devices
   can recover cleanly after upgrading from the previous bounded-history code. */
static edit_flight_state edit_flight_check(object* intent, object* target){
  uint16_t len = object_property_length(intent, "onr-inflight");
  if(!len) return EDIT_FLIGHT_NONE;

  bool pending = false;
  uint16_t at = 1;
  while(at <= len){
    char* record_prop = object_property_get_n(intent, "onr-inflight", at++);
    uint16_t base_count;
    if(!record_prop ||
       !edit_parse_count(object_property_get_n(intent, "onr-inflight", at++),
                         &base_count)) return EDIT_FLIGHT_CONFLICT;
    if((uint32_t)at + base_count > (uint32_t)len + 1) return EDIT_FLIGHT_CONFLICT;

    edit_rebase_work.flight_base.n = base_count;
    for(uint16_t i = 0; i < base_count; i++)
      edit_rebase_work.flight_base.words[i] =
        object_property_get_n(intent, "onr-inflight", at++);

    char keypath[KEYPATH_LEN];
    char* stored_keypath = object_property_get_n(intent, "onr-inflight", at++);
    if(!stored_keypath || !edit_fmt(keypath, sizeof(keypath), "%s", stored_keypath))
      return EDIT_FLIGHT_CONFLICT;

    uint16_t rule_count;
    if(!edit_parse_count(object_property_get_n(intent, "onr-inflight", at++),
                         &rule_count)) return EDIT_FLIGHT_CONFLICT;
    if((uint32_t)at + rule_count > (uint32_t)len + 1) return EDIT_FLIGHT_CONFLICT;

    char operation[RULE_LEN];
    size_t used = 0;
    operation[0] = 0;
    for(uint16_t i = 0; i < rule_count; i++){
      char* token = object_property_get_n(intent, "onr-inflight", at++);
      if(!edit_flight_append_token(operation, sizeof(operation), &used, token))
        return EDIT_FLIGHT_CONFLICT;
    }

    char op_property[KEYPATH_LEN];
    edit_split_keypath(keypath, op_property, sizeof(op_property));
    if(strcmp(record_prop, op_property)) continue;

    if(!edit_sequence_from_object(&edit_rebase_work.current, target, record_prop))
      return EDIT_FLIGHT_CONFLICT;

    /* First ask whether this snapshot's result is already visible. */
    edit_rebase_work.flight = edit_rebase_work.flight_base;
    edit_rebase_work.flight_storage_used = 0;
    if(edit_sequence_apply(&edit_rebase_work.flight, keypath, operation,
                           edit_rebase_work.flight_storage,
                           sizeof(edit_rebase_work.flight_storage),
                           &edit_rebase_work.flight_storage_used) &&
       edit_sequence_merge3(&edit_rebase_work.flight_base,
                            &edit_rebase_work.flight,
                            &edit_rebase_work.current,
                            &edit_rebase_work.flight_check) == EDIT_REBASE_MERGED &&
       edit_sequence_equal(&edit_rebase_work.flight_check,
                           &edit_rebase_work.current)) return EDIT_FLIGHT_APPLIED;

    /* If the exact guarded operation still applies to the current value, it
       has not landed yet. Keep the wire rule unchanged, even if the user has
       continued moving the slider locally. */
    edit_rebase_work.flight_check = edit_rebase_work.current;
    edit_rebase_work.flight_storage_used = 0;
    if(edit_sequence_apply(&edit_rebase_work.flight_check, keypath, operation,
                           edit_rebase_work.flight_storage,
                           sizeof(edit_rebase_work.flight_storage),
                           &edit_rebase_work.flight_storage_used)) pending = true;
  }

  if(!pending) return EDIT_FLIGHT_CONFLICT;

  /* A paragraph rule is also guarded by ver-edit. If that semantic version
     moved without this operation appearing, the old rule is no longer live,
     even when its text-level guard would still match. Rebase it instead. */
  if(edit_is_paragraph(target)){
    char* checkpoint = object_property(intent,
                         (char*)edit_checkpoint_version_key(target));
    const char* current_version = edit_current_version(target);
    if(checkpoint && strcmp(checkpoint, current_version))
      return EDIT_FLIGHT_CONFLICT;
  }

  return EDIT_FLIGHT_PENDING;
}

static bool edit_collect_properties(object* intent);


static bool edit_flight_clear_property(object* intent, char* prop){
  uint16_t len = object_property_length(intent, "onr-inflight");
  uint16_t at = 1;
  size_t used = 0;
  char* encoded = edit_rebase_work.storage;
  encoded[0] = 0;
  while(at <= len){
    uint16_t start = at;
    char* record_prop = object_property_get_n(intent, "onr-inflight", at++);
    uint16_t end;
    if(!edit_inflight_record_end(intent, start, &end)) return false;
    if(strcmp(record_prop, prop)){
      for(uint16_t i = start; i < end; i++){
        char* token = object_property_get_n(intent, "onr-inflight", i);
        if(!edit_flight_append_token(encoded, MAX_OBJ_TEXT_LEN, &used, token)) return false;
      }
    }
    at = end;
  }
  if(used){
    if(object_property_set(intent, "onr-inflight", encoded)) return true;
    char* stored = object_property(intent, "onr-inflight");
    return stored && !strcmp(stored, encoded);
  }
  object_property_set(intent, "onr-inflight", 0);
  return object_property_length(intent, "onr-inflight") == 0;
}

static bool edit_flight_clear_all(object* intent){
  object_property_set(intent, "onr-inflight", 0);
  return object_property_length(intent, "onr-inflight") == 0;
}

static bool edit_snapshot_current(object* intent, object* target, char* prop){
  char path[KEYPATH_LEN + 16], empty[KEYPATH_LEN + 24], saved[KEYPATH_LEN + 24];
  snprintf(path, sizeof(path), "base-%s", prop);
  snprintf(empty, sizeof(empty), "base-empty-%s", prop);
  snprintf(saved, sizeof(saved), "base-saved-%s", prop);

  uint16_t n = object_property_length(target, prop);
  if(!n){
    object_property_set(intent, path, 0);
    if(!object_property_set(intent, empty, "true") &&
       !object_property_is(intent, empty, "true")) return false;
  }
  else{
    /* The sequence scratch has been consumed by the merge; reuse its storage
       rather than reserving another MAX_OBJ_TEXT_LEN buffer in static RAM. */
    char* values = edit_rebase_work.storage;
    size_t used = 0;
    values[0] = 0;
    bool same = object_property_length(intent, path) == n;
    for(uint16_t i = 1; i <= n; i++){
      char* word = object_property_get_n(target, prop, i);
      if(!word) return false;
      char* have = object_property_get_n(intent, path, i);
      if(!have || strcmp(have, word)) same = false;
      size_t len = strlen(word);
      size_t sep = i > 1? 1: 0;
      if(used + sep + len + 1 > MAX_OBJ_TEXT_LEN) return false;
      if(sep) values[used++] = ' ';
      memcpy(values + used, word, len);
      used += len;
      values[used] = 0;
    }
    if(!same && !object_property_set(intent, path, values)) return false;
    object_property_set(intent, empty, 0);
  }
  if(!object_property_set(intent, saved, "true") &&
     !object_property_is(intent, saved, "true")) return false;
  return true;
}

static void edit_clear_snapshot(object* intent, char* prop){
  char path[KEYPATH_LEN + 16], empty[KEYPATH_LEN + 24], saved[KEYPATH_LEN + 24];
  snprintf(path, sizeof(path), "base-%s", prop);
  snprintf(empty, sizeof(empty), "base-empty-%s", prop);
  snprintf(saved, sizeof(saved), "base-saved-%s", prop);
  object_property_set(intent, path, 0);
  object_property_set(intent, empty, 0);
  object_property_set(intent, saved, 0);
}

static bool edit_join_words(const edit_sequence* seq, uint16_t start,
                            uint16_t count, char* out, uint16_t out_size){
  size_t used = 0;
  out[0] = 0;
  if(start + count > seq->n) return false;
  for(uint16_t i = 0; i < count; i++){
    const char* word = seq->words[start + i];
    size_t len = strlen(word), sep = i? 1: 0;
    if(used + sep + len + 1 > out_size) return false;
    if(sep) out[used++] = ' ';
    memcpy(out + used, word, len);
    used += len;
    out[used] = 0;
  }
  return true;
}

static bool edit_collect_properties(object* intent){
  edit_rebase_work.property_count = 0;
  char keypath[KEYPATH_LEN], base[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(intent, ":"); i++){
    if(!is_edit_key(intent, i, keypath)) continue;
    edit_split_keypath(keypath, base, sizeof(base));
    bool found = false;
    for(uint8_t p = 0; p < edit_rebase_work.property_count; p++)
      if(!strcmp(edit_rebase_work.properties[p], base)) found = true;
    if(found) continue;
    if(edit_rebase_work.property_count == EDIT_REBASE_MAX_PROPERTIES) return false;
    snprintf(edit_rebase_work.properties[edit_rebase_work.property_count++],
             KEYPATH_LEN, "%s", base);
  }
  return edit_rebase_work.property_count > 0;
}

static bool edit_make_rebase_ops(char* prop, const edit_sequence* from,
                                 const edit_sequence* to){
  uint16_t nchanges = 0;
  if(!edit_sequence_diff(from, to, edit_rebase_work.changes,
                         EDIT_REBASE_MAX_OPS, &nchanges)) return false;

  /* A mutable rule carries one operation at a time. After it lands, the target
     increments ver-edit and the next operation is rebased against that result.
     Keep the whole pending delta in the local intent, in ascending order. */
  int16_t shift = 0;
  for(uint16_t i = 0; i < nchanges; i++){
    edit_change* change = &edit_rebase_work.changes[i];
    char old_words[RULE_LEN], new_words[RULE_LEN];
    char old_esc[RULE_LEN], new_esc[RULE_LEN];
    uint16_t removed = change->end - change->start;
    if(!edit_join_words(from, change->start, removed, old_words, sizeof(old_words)) ||
       !edit_join_words(to, change->replacement_start, change->replacement_count,
                        new_words, sizeof(new_words)) ||
       !edit_escape_tokens(old_words, old_esc, sizeof(old_esc)) ||
       !edit_escape_tokens(new_words, new_esc, sizeof(new_esc))) return false;

    if(edit_rebase_work.op_count == EDIT_REBASE_MAX_OPS) return false;
    int32_t index = (int32_t)change->start + 1 + shift;
    if(index < 1 || index > UINT16_MAX) return false;
    edit_rebase_op* op = &edit_rebase_work.ops[edit_rebase_work.op_count];
    if(!edit_make_keypath(op->keypath, prop, (uint16_t)index)) return false;

    if(!removed){
      /* Inserts must be guarded too: without a metadata match key, a replay
         would otherwise duplicate an append/prepend. Insert before the token
         at this index, or require absence at the end of the list. */
      if(!*new_esc) return false;
      if(index <= from->n){
        char anchor[2 * RULE_LEN];
        char anchor_esc[2 * RULE_LEN];
        if(!edit_join_words(from, (uint16_t)index - 1, 1, anchor, sizeof(anchor)) ||
           !edit_escape_tokens(anchor, anchor_esc, sizeof(anchor_esc)) ||
           !edit_fmt(op->rule, sizeof(op->rule), "%s => %s @.", anchor_esc, new_esc)) return false;
      }
      else if(index == (int32_t)from->n + 1){
        if(!edit_fmt(op->rule, sizeof(op->rule), "# => %s", new_esc)) return false;
      }
      else return false;
    }
    else if(!change->replacement_count){
      if(!edit_fmt(op->rule, sizeof(op->rule), "%s =>", old_esc)) return false;
    }
    else if(!edit_fmt(op->rule, sizeof(op->rule), "%s => %s", old_esc, new_esc)) return false;

    edit_rebase_work.op_count++;
    shift += (int16_t)change->replacement_count - (int16_t)removed;
  }
  return true;
}

/* Reconstruct the user's desired value from the original snapshot and its
   ordered editor operations, then merge that intent onto the latest target. */
static bool edit_rebase_intent(object* intent, object* target){
  edit_rebase_work.op_count = 0;
  if(!edit_collect_properties(intent)) return false;

  /* Rebase each property independently. A conflict on one property must not
     prevent safe changes to another property from progressing. Conflicted
     operations and their original snapshots remain intact in the intent. */
  bool conflicts[EDIT_REBASE_MAX_PROPERTIES] = { false };
  bool changed[EDIT_REBASE_MAX_PROPERTIES] = { false };
  bool flight_progress[EDIT_REBASE_MAX_PROPERTIES] = { false };
  uint8_t generated_ops[EDIT_REBASE_MAX_PROPERTIES] = { 0 };

  for(uint8_t p = 0; p < edit_rebase_work.property_count; p++){
    char* prop = edit_rebase_work.properties[p];
    edit_sequence* base = &edit_rebase_work.base;
    edit_sequence* desired = &edit_rebase_work.desired;
    edit_sequence* current = &edit_rebase_work.current;
    edit_sequence* merged = &edit_rebase_work.merged;
    if(!edit_sequence_from_base(base, intent, prop)) return false;
    *desired = *base;
    edit_rebase_work.storage_used = 0;

    char keypath[KEYPATH_LEN];
    for(int16_t i = 1; i <= object_property_size(intent, ":"); i++){
      if(!is_edit_key(intent, i, keypath)) continue;
      char op_base[KEYPATH_LEN];
      edit_split_keypath(keypath, op_base, sizeof(op_base));
      if(strcmp(op_base, prop)) continue;
      char rule[RULE_LEN];
      rule_text(intent, keypath, rule, sizeof(rule));
      if(!edit_sequence_apply(desired, keypath, rule,
                              edit_rebase_work.storage, sizeof(edit_rebase_work.storage),
                              &edit_rebase_work.storage_used)) return false;
    }

    if(!edit_sequence_from_object(current, target, prop)) return false;

    /* A target may apply an older snapshot of the mutable wire rule after a
       newer one has already been sent. Recognise any still-in-flight operation
       which is now visible, then continue from that state instead of treating
       our own delayed result as a competing edit. */
    edit_rebase_result result;
    if(edit_flight_find(intent, prop, current)){
      flight_progress[p] = true;
      result = edit_sequence_merge3(&edit_rebase_work.flight, desired,
                                    current, merged);
    }
    else{
      result = edit_sequence_merge3(base, desired, current, merged);
    }
    if(result == EDIT_REBASE_CONFLICT || result == EDIT_REBASE_LIMIT){
      conflicts[p] = true;
      continue;
    }

    changed[p] = true;
    uint8_t before = edit_rebase_work.op_count;
    if(!edit_sequence_equal(merged, current) &&
       !edit_make_rebase_ops(prop, current, merged)) return false;
    generated_ops[p] = (uint8_t)(edit_rebase_work.op_count - before);
  }

  /* Account for retained conflict operations as well as newly generated ones
     before modifying the durable intent object. */
  uint8_t retained_ops = 0;
  int16_t old_ops = 0;
  char old_key[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(intent, ":"); i++){
    if(!is_edit_key(intent, i, old_key)) continue;
    old_ops++;
    char base[KEYPATH_LEN];
    edit_split_keypath(old_key, base, sizeof(base));
    for(uint8_t p = 0; p < edit_rebase_work.property_count; p++)
      if(conflicts[p] && !strcmp(base, edit_rebase_work.properties[p])) retained_ops++;
  }
  int16_t non_ops = object_property_size(intent, ":") - old_ops;
  if(non_ops + retained_ops + edit_rebase_work.op_count > EDIT_INTENT_MAX_PROPS)
    return false;

  /* Replace only the properties which merged cleanly. Conflicted properties
     retain their original operations and base snapshots for a later retry. */
  for(uint8_t p = 0; p < edit_rebase_work.property_count; p++){
    char* prop = edit_rebase_work.properties[p];
    if(conflicts[p]){
      if(!edit_set_property_conflicted(intent, prop, true)) return false;
      continue;
    }

    if(!changed[p]) return false;
    edit_clear_property_keys(intent, prop);
    if(!edit_set_property_conflicted(intent, prop, false)) return false;

    if(generated_ops[p]){
      if(!edit_snapshot_current(intent, target, prop)) return false;
    }
    else edit_clear_snapshot(intent, prop);

    /* Once a published operation is observed (or the desired value is already
       present), older snapshots based on that property state can no longer be
       applied. Keep unrelated-property flight records intact. */
    if(flight_progress[p] || !generated_ops[p])
      if(!edit_flight_clear_property(intent, prop)) return false;
  }

  /* A conflict is local intent, not a reason to keep the old object version as
     the checkpoint. Revisit it when the target changes again. */
  const char* version_key = edit_base_version_key(target);
  const char* checkpoint_key = edit_checkpoint_version_key(target);
  const char* version = edit_current_version(target);
  if(!retained_ops && !edit_rebase_work.op_count){
    object_property_set(intent, (char*)version_key, 0);
    if(strcmp(version_key, checkpoint_key))
      object_property_set(intent, (char*)checkpoint_key, 0);
    return true; /* every requested property is already satisfied */
  }

  if(!object_property_set(intent, (char*)checkpoint_key, (char*)version)){
    char* existing = object_property(intent, (char*)checkpoint_key);
    if(!existing || strcmp(existing, version)) return false;
  }

  for(uint8_t i = 0; i < edit_rebase_work.op_count; i++){
    char why[128];
    if(!place(intent, edit_rebase_work.ops[i].keypath, edit_rebase_work.ops[i].rule,
              why, sizeof(why), EDIT_INTENT_MAX_PROPS)) return false;
  }
  return true;
}

typedef struct {
  char keypath[KEYPATH_LEN];
  char rule[RULE_LEN];
  bool present;
} edit_flight_op;

static bool edit_copy_ops(object* from, object* to, edit_flight_op* outgoing){
  memset(outgoing, 0, sizeof(*outgoing));
  char keyesc[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(from, ":"); i++){
    if(!is_edit_key(from, i, keyesc)) continue;
    char base[KEYPATH_LEN];
    edit_split_keypath(keyesc, base, sizeof(base));
    if(edit_property_conflicted(from, base)) continue;
    char rule[RULE_LEN], why[128];
    rule_text(from, keyesc, rule, sizeof(rule));
    if(!store_rule(to, keyesc, rule, why, sizeof(why))){
      log_write("could not copy edit intent to wire rule: %s\n", why);
      return false;
    }
    if(!edit_fmt(outgoing->keypath, sizeof(outgoing->keypath), "%s", keyesc) ||
       !edit_fmt(outgoing->rule, sizeof(outgoing->rule), "%s", rule)) return false;
    outgoing->present = true;
    /* Send one guarded delta at a time; the next one is rebased after the
       target's semantic version or an in-flight result becomes visible. */
    return true;
  }
  return true;
}

static bool edit_version_matches(object* intent, object* target){
  char* base = object_property(intent, (char*)edit_checkpoint_version_key(target));
  if(!base) base = object_property(intent, (char*)edit_base_version_key(target));
  const char* current = edit_current_version(target);
  return base && !strcmp(base, current);
}

/* ONN Ver can change for unrelated properties. Before rebasing a non-paragraph
   intent, compare every touched property's saved base with the current value.
   If all are unchanged, advance only the local Ver checkpoint and leave the
   already-active wire rule alone. */
static bool edit_snapshots_match_current(object* intent, object* target){
  if(!edit_collect_properties(intent)) return false;
  for(uint8_t p = 0; p < edit_rebase_work.property_count; p++){
    if(!edit_sequence_from_base(&edit_rebase_work.base, intent,
                                edit_rebase_work.properties[p]) ||
       !edit_sequence_from_object(&edit_rebase_work.current, target,
                                  edit_rebase_work.properties[p]) ||
       !edit_sequence_equal(&edit_rebase_work.base, &edit_rebase_work.current))
      return false;
  }
  return true;
}

static bool edit_advance_base_version(object* intent, object* target){
  const char* key = edit_checkpoint_version_key(target);
  const char* version = edit_current_version(target);
  if(object_property_set(intent, (char*)key, (char*)version)) return true;
  char* have = object_property(intent, (char*)key);
  return have && !strcmp(have, version);
}

static void edit_disable_rule(object* rule, char* target){
  object_property_remove(rule, "Notifying", target);
  object_property_set(rule, "uid-match", 0);
}

static bool edit_next_ping(object* rule){
  uint32_t ping = (uint32_t)object_property_int32(rule, "onr-ping");
  ping++;
  if(!ping) ping = 1;
  return object_property_set_fmt(rule, "onr-ping", "%lu", (unsigned long)ping);
}

/* While a request is outstanding, ping the same immutable operation again.
   Further slider changes remain local until the target reports progress. */
static void edit_reping_rule(object* rule, char* target_uid){
  char* uid_match = object_property(rule, "uid-match");
  if(!uid_match || strcmp(uid_match, target_uid)) return;
  if(!edit_next_ping(rule)) return;
  if(!object_property_add(rule, "Notifying", target_uid) &&
     !object_property_contains(rule, "Notifying", target_uid))
    log_write("could not re-notify in-flight edit for %s\n", target_uid);
}

/* Rebuild the disposable wire rule from the independent local intent. Each
   operation is guarded against the actual target sequence; paragraphs add an
   ordinary ver-edit condition and request their ONT wrap-up through edit-done. */
static bool edit_sync_rule(object* intent, object* rule, object* target,
                           char* target_uid){

  if(!edit_version_matches(intent, target)){
    edit_disable_rule(rule, target_uid);
    return false;
  }

  bool paragraph = edit_is_paragraph(target);
  bool active = object_property(rule, "uid-match") &&
                !strcmp(object_property(rule, "uid-match"), target_uid);

  /* Detach while rebuilding so a partially updated rule cannot be sent. */
  if(object_property_contains(rule, "Notifying", target_uid)){
    if(!object_property_remove(rule, "Notifying", target_uid) ||
       object_property_contains(rule, "Notifying", target_uid)) return false;
  }

  if(!active && !object_property_set(rule, "uid-match", target_uid)) goto failed;

  clear_keys(rule);
  object_property_set(rule, "ver-edit", 0);
  object_property_set(rule, "edit-done", 0);
  if(paragraph){
    char* base = (char*)edit_current_version(target);
    if(!base) base = "1";
    if(!object_property_set(rule, "ver-edit", base)){
      char* existing = object_property(rule, "ver-edit");
      if(!existing || strcmp(existing, base)) goto failed;
    }
  }
  edit_flight_op outgoing;
  if(!edit_copy_ops(intent, rule, &outgoing)) goto failed;

  if(paragraph && !object_property_set(rule, "edit-done", "=> true")){
    char existing[RULE_LEN];
    rule_text(rule, "edit-done", existing, sizeof(existing));
    if(strcmp(existing, "=> true")) goto failed;
  }

  /* Persist the exact outgoing operation before notifying transport. Never
     send an edit which cannot be recognised when it later appears on target. */
  if(outgoing.present &&
     !edit_flight_append(intent, target, outgoing.keypath, outgoing.rule)) goto failed;
  if(!edit_next_ping(rule)) goto failed;
  if(!object_property_add(rule, "Notifying", target_uid) &&
     !object_property_contains(rule, "Notifying", target_uid)) goto failed;
  return true;

failed:
  edit_disable_rule(rule, target_uid);
  return false;
}

static void submit_edit(char* target_uid, char* keypath, char* edit){
  object* target = onn_get_from_cache(target_uid);
  object* intent;
  object* rule;
  if(!target || !edit_state(target_uid, true, &intent, &rule)) return;

  if(!edit_base_version(intent, target) ||
     !edit_snapshot_base(intent, target, keypath)) return;
  if(!place_logged(intent, target_uid, keypath, edit, EDIT_INTENT_MAX_PROPS)) return;

  edit_flight_state flight = edit_flight_check(intent, target);
  if(flight == EDIT_FLIGHT_PENDING){
    /* Coalesce slider movement in the intent. Do not replace the one request
       which may already be travelling through the mesh. */
    edit_reping_rule(rule, target_uid);
    return;
  }
  if(flight == EDIT_FLIGHT_APPLIED){
    edit_disable_rule(rule, target_uid);
    /* edit_rebase_intent recognises the applied snapshot and advances its base. */
  }
  else if(flight == EDIT_FLIGHT_CONFLICT){
    edit_disable_rule(rule, target_uid);
    edit_flight_clear_all(intent);
  }

  /* Canonicalise the latest durable intent into guarded operations. */
  if(edit_rebase_intent(intent, target)){
    if(edit_has_sendable_keys(intent)) edit_sync_rule(intent, rule, target, target_uid);
    else edit_disable_rule(rule, target_uid);
  }
  else edit_disable_rule(rule, target_uid);
}

static void service_edit(char* target_uid){
  object* intent;
  object* rule;
  object* target = onn_get_from_cache(target_uid);
  /* The intent is durable; the wire rule is disposable and may need
     recreating after cache or transport lifecycle changes. */
  if(!target || !edit_state(target_uid, true, &intent, &rule)) return;

  edit_flight_state flight = edit_flight_check(intent, target);
  if(flight == EDIT_FLIGHT_PENDING){
    /* ONN Ver may move for unrelated changes on ordinary objects. Advance only
       the local checkpoint when all edited properties still equal their saved
       bases; never rebuild or ping the outstanding wire operation here. */
    if(!edit_is_paragraph(target) && !edit_version_matches(intent, target) &&
       edit_snapshots_match_current(intent, target))
      edit_advance_base_version(intent, target);
    return;
  }

  if(flight == EDIT_FLIGHT_APPLIED || flight == EDIT_FLIGHT_CONFLICT){
    edit_disable_rule(rule, target_uid);
    if(flight == EDIT_FLIGHT_CONFLICT) edit_flight_clear_all(intent);
    if(has_keys(intent) && edit_rebase_intent(intent, target)){
      if(edit_has_sendable_keys(intent)) edit_sync_rule(intent, rule, target, target_uid);
      else edit_disable_rule(rule, target_uid);
    }
    return;
  }

  if(!edit_version_matches(intent, target)){
    /* General Ver is deliberately only a wake-up hint. If none of the
       properties this user is editing changed, retain the active wire rule. */
    if(!edit_is_paragraph(target) && edit_snapshots_match_current(intent, target)){
      edit_advance_base_version(intent, target);
      bool active = object_property(rule, "uid-match") &&
                    !strcmp(object_property(rule, "uid-match"), target_uid);
      if(edit_has_sendable_keys(intent) && !active)
        edit_sync_rule(intent, rule, target, target_uid);
      return;
    }

    edit_disable_rule(rule, target_uid);
    if(has_keys(intent) && edit_rebase_intent(intent, target)){
      if(edit_has_sendable_keys(intent)) edit_sync_rule(intent, rule, target, target_uid);
      else edit_disable_rule(rule, target_uid);
    }
    return;
  }

  /* Notifying is consumed by transport. Do not re-ping an active rule merely
     because that marker disappeared after transmission. */
  bool active = object_property(rule, "uid-match") &&
                !strcmp(object_property(rule, "uid-match"), target_uid);
  if(edit_has_sendable_keys(intent) && !active)
    edit_sync_rule(intent, rule, target, target_uid);
}

// Service retained edit intents after each user evaluation.

void edit_flush(void){
  int16_t n = object_property_size(responses, ":");
  for(int16_t i = 1; i <= n; i++){
    char* key = object_property_key(responses, ":", i);
    if(!key || strncmp(key, "edit-intent-", 12)) continue;
    char target[MAX_UID_LEN];
    snprintf(target, sizeof(target), "%s", key + 12);
    service_edit(target);
  }
}

// -------------------- Named edits --------------------------
//
// "=>" sets, "@." stands for the existing values, tokens before "=>" are what's expected there

void edit_set(char* target_uid, char* key, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> %s", esc)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, key, rule);
}

void edit_set_int(char* target_uid, char* key, int val){
  char num[16];
  snprintf(num, 16, "%d", val);
  edit_set(target_uid, key, num);
}

void edit_list_prepend(char* target_uid, char* key, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> %s @.", esc)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, key, rule);
}

void edit_list_append(char* target_uid, char* key, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> @. %s", esc)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, key, rule);
}

void edit_list_insert(char* target_uid, char* key, uint16_t index, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN], keypath[KEYPATH_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> %s @.", esc) ||
     !edit_make_keypath(keypath, key, index)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, keypath, rule);
}

void edit_delete(char* target_uid, char* key, uint16_t index){
  if(!target_uid) return;
  char keypath[KEYPATH_LEN];
  if(!edit_make_keypath(keypath, key, index)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, keypath, "=>");
}

void edit_delete_expecting(char* target_uid, char* key, uint16_t index, char* expected){
  if(!target_uid || !expected) return;
  char esc[RULE_LEN], rule[RULE_LEN], keypath[KEYPATH_LEN];
  if(!edit_escape_tokens(expected, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "%s =>", esc) ||
     !edit_make_keypath(keypath, key, index)){
    log_write("edit too long\n");
    return;
  }
  submit_edit(target_uid, keypath, rule);
}

// -------------------- What's pending, for showing --------------------

typedef void (*edit_op_fn)(void* ctx, char* keypath, char* rule);

static void each_key(object* rule, edit_op_fn fn, void* ctx){
  char keyesc[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(rule, ":"); i++){
    if(!is_edit_key(rule, i, keyesc)) continue;
    char r[RULE_LEN];
    rule_text(rule, keyesc, r, RULE_LEN);
    fn(ctx, keyesc, r);
  }
}

// The local intent, rather than the disposable wire rule, is the UI's
// authoritative view of the user's pending changes.
static void each_pending(char* target, edit_op_fn fn, void* ctx){
  object* intent;
  object* rule;
  if(edit_state(target, false, &intent, &rule)) each_key(intent, fn, ctx);
}

uint32_t edit_pending_stamp(char* target){
  uint32_t h = 17;
  if(!target) return h;
  object* intent;
  object* rule;
  if(edit_state(target, false, &intent, &rule))
    h = h * 31 + object_property_int32(intent, "Ver");
  return h;
}

static edit_view the_view;

static void view_op(void* ctx, char* keypath, char* rule){
  edit_view_apply((edit_view*)ctx, "text", keypath, rule);
}

edit_view* edit_view_of(char* path){
  edit_view_begin(&the_view, object_pathpair_length(user, path, "text"));
  char* target = object_property(user, path);
  if(target) each_pending(target, view_op, &the_view);
  return &the_view;
}

char* edit_view_text(edit_view* v, char* path, view_word* w){
  char* word = (w->flags & VIEW_ADD)? v->pending[w->src]: object_pathpair_get_n(user, path, "text", w->src);
  return word? word: "";
}

char* edit_view_logical_word(edit_view* v, char* path, uint16_t index){
  uint16_t seen = 0;
  for(uint16_t i = 0; i < v->n; i++){
    if(v->words[i].flags & VIEW_DEL) continue;
    if(++seen == index) return edit_view_text(v, path, &v->words[i]);
  }
  return 0;
}

