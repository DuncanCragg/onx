#include <string.h>
#include <stdlib.h>

#include <onx/time.h>

#include "user-2d-internal.h"
#include "edit-merge.h"

/*
Two rules per target. Each rule has an edit-other link to its twin, so
responses only needs one entry, now keyed edit-<target> so I don't collide with
anything else using responses (the old plain-uid mappings are simply orphaned).
The live rule is whichever has edit-target; the buffer has none, so a target
that observes it applies nothing.

State-based done. The live rule has landed when the target's edits-done holds
rule-uid@Ver. To read that for any target, not only the viewed one, I add the
target to a list on the user object, editing, and read editing:N:edits-done.
That drops the viewing-only limit. The target is removed from editing once it's
idle.

Merging happens in the rule. An edit joins the buffer as a new key if nothing
there touches the same list, merges into the key that does if it can, and
otherwise waits in a four-slot RAM queue. The rule text:3 => a b @. simply
grows. Backspace runs merge too: text:3 w => followed by a delete at 2 becomes
text:2 w2 w =>, and a delete at 3 again becomes text:3 w w2 =>. That resolves
the delete-twice puzzle for the editor's guarded deletes.

Swap. When the live rule has landed it's stripped (it becomes the next buffer),
the queue drains into the buffer, and the buffer goes live: edit-target set and
Notifying added.

Retry. A backoff re-notify (1s doubling to 16s) using the add that doesn't bump
Ver. edit_flush now returns when it next needs waking.
*/

#define RULE_MAX_PROPS 12
#define HELD_MAX        4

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

// -------------------- The two rules for a target --------------------

static bool is_edit_key(object* rule, int16_t i, char* keyesc){
  object_property_key_esc(rule, ":", i, keyesc, KEYPATH_LEN);
  return *keyesc && object_property_contains(rule, keyesc, "=>");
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

static bool get_rules(char* target, bool create, object** live, object** buf){

  char rkey[MAX_UID_LEN + 8];
  snprintf(rkey, sizeof(rkey), "edit-%s", target);

  object* a = 0;
  object* b = 0;
  char* auid = object_property(responses, rkey);
  if(auid){
    a = onn_get_from_cache(auid);
    char* buid = a? object_property(a, "edit-other"): 0;
    b = buid? onn_get_from_cache(buid): 0;
  }
  if(!a || !b){
    if(!create) return false;
    a = object_new(0, 0, "edit rule", RULE_MAX_PROPS);
    b = object_new(0, 0, "edit rule", RULE_MAX_PROPS);
    char auid_[MAX_UID_LEN], buid_[MAX_UID_LEN];
    snprintf(auid_, MAX_UID_LEN, "%s", object_property(a, "UID"));
    snprintf(buid_, MAX_UID_LEN, "%s", object_property(b, "UID"));
    object_property_set(a, "edit-user",  useruid);
    object_property_set(b, "edit-user",  useruid);
    object_property_set(a, "edit-other", buid_);
    object_property_set(b, "edit-other", auid_);
    object_property_set(responses, rkey, auid_);
  }
  bool a_live = object_property(a, "edit-target") != 0;
  bool b_live = object_property(b, "edit-target") != 0;
  if(a_live){ *live = a; *buf = b; }
  else
  if(b_live){ *live = b; *buf = a; }
  else{
    *live = 0;
    *buf = (!has_keys(a) && has_keys(b))? b: a;
  }
  return true;
}

// Add an edit to a rule that's being built: a new key if nothing there touches the same
// list, merged into the key that does if it can be, otherwise not at all

static bool place(object* buf, char* keypath, char* rule){

  char base[KEYPATH_LEN];
  edit_split_keypath(keypath, base, KEYPATH_LEN);

  char keyesc[KEYPATH_LEN];
  for(int16_t i = object_property_size(buf, ":"); i >= 1; i--){

    if(!is_edit_key(buf, i, keyesc)) continue;

    char ebase[KEYPATH_LEN];
    edit_split_keypath(keyesc, ebase, KEYPATH_LEN);
    if(strcmp(ebase, base)) continue;

    char erule[RULE_LEN], okp[KEYPATH_LEN], orule[RULE_LEN];
    rule_text(buf, keyesc, erule, RULE_LEN);
    if(!edit_merge_op(keyesc, erule, keypath, rule, okp, orule)) return false;
    if(strcmp(okp, keyesc)) object_property_set(buf, keyesc, 0);
    return object_property_set(buf, okp, orule);
  }
  return object_property_set(buf, keypath, rule);
}

// -------------------- Edits waiting for room in the buffer --------------------

typedef struct {
  char target[MAX_UID_LEN];
  char keypath[KEYPATH_LEN];
  char rule[RULE_LEN];
} held_op;

static held_op  held[HELD_MAX];
static uint8_t  held_n = 0;

static int8_t last_held(char* target){
  for(int8_t i = held_n - 1; i >= 0; i--) if(!strcmp(held[i].target, target)) return i;
  return -1;
}

static void hold(char* target, char* keypath, char* rule){

  int8_t l = last_held(target);
  if(l >= 0){
    char okp[KEYPATH_LEN], orule[RULE_LEN];
    if(edit_merge_op(held[l].keypath, held[l].rule, keypath, rule, okp, orule)){
      snprintf(held[l].keypath, KEYPATH_LEN, "%s", okp);
      snprintf(held[l].rule, RULE_LEN, "%s", orule);
      return;
    }
  }
  if(held_n == HELD_MAX){
    log_write("edit hold o/f");
    return;
  }
  held_op* h = &held[held_n++];
  snprintf(h->target, MAX_UID_LEN, "%s", target);
  snprintf(h->keypath, KEYPATH_LEN, "%s", keypath);
  snprintf(h->rule, RULE_LEN, "%s", rule);
}

static void queue_edit(char* target, char* keypath, char* rule){

  if(last_held(target) >= 0){ // they go in order
    hold(target, keypath, rule);
    return;
  }
  object* live; object* buf;
  if(!get_rules(target, true, &live, &buf)) return;
  if(!place(buf, keypath, rule)) hold(target, keypath, rule);
}

// -------------------- Sending, waiting, swapping --------------------

static uint32_t ping_at  = 0;
static uint32_t ping_gap = 0;

static uint16_t editing_index(char* target){
  uint16_t n = object_property_length(user, "editing");
  for(uint16_t i = 1; i <= n; i++){
    char* t = object_property_get_n(user, "editing", i);
    if(t && !strcmp(t, target)) return i;
  }
  return 0;
}

static void editing_remove(char* target){
  uint16_t i = editing_index(target);
  if(!i) return;
  char path[32];
  snprintf(path, 32, "editing:%d", i);
  object_property_set(user, path, 0);
}

// The target says it's applied a rule by listing rule-uid@Ver in edits-done

static bool edit_landed(object* live, char* target){

  uint16_t at = editing_index(target);
  if(!at){
    object_property_setwise_insert(user, "editing", target);
    return false;
  }
  char ruleuid[MAX_UID_LEN];
  snprintf(ruleuid, MAX_UID_LEN, "%s", object_property(live, "UID"));

  char entry[MAX_UID_LEN + 16];
  snprintf(entry, sizeof(entry), "%s@%ld", ruleuid, object_property_int32(live, "Ver"));

  char path[48];
  snprintf(path, 48, "editing:%d:edits-done", at);
  return object_property_contains(user, path, entry);
}

static void retire(object* rule, char* target){
  object_property_remove(rule, "Notifying", target);
  object_property_set(rule, "edit-target", 0);
  clear_keys(rule);
}

static void promote(object* rule, char* target){
  object_property_set(rule, "edit-target", target);
  object_property_add(rule, "Notifying", target);
  object_property_setwise_insert(user, "editing", target);
  ping_gap = 0;
  ping_at  = time_ms() + 1000;
}

static void note_wake(uint32_t* wake){
  if(!*wake || (int32_t)(ping_at - *wake) < 0) *wake = ping_at;
}

static void service(char* target, uint32_t* wake){

  object* live; object* buf;
  if(!get_rules(target, false, &live, &buf)) return;

  if(live){
    if(!edit_landed(live, target)){
      uint32_t now = time_ms();
      if((int32_t)(now - ping_at) >= 0){
        log_write("pinging target about edit");
        object_property_add(live, "Notifying", target);
        ping_gap = !ping_gap? 1000: (ping_gap < 16000? ping_gap * 2: ping_gap);
        ping_at  = now + ping_gap;
      }
      note_wake(wake);
      return;
    }
    retire(live, target);
    if(!has_keys(buf)) buf = live; // the empty one is what we fill next
  }
  for(uint8_t i = 0; i < held_n; ){
    if(strcmp(held[i].target, target)){ i++; continue; }
    if(!place(buf, held[i].keypath, held[i].rule)) break;
    for(uint8_t j = i + 1; j < held_n; j++) held[j - 1] = held[j];
    held_n--;
  }
  if(has_keys(buf)){
    promote(buf, target);
    note_wake(wake);
  }
  else editing_remove(target);
}

// Call once an evaluation. Returns when it next needs to run, if it does (0 if not), ms.

uint32_t edit_flush(void){

  uint32_t wake = 0;
  int16_t n = object_property_size(responses, ":");
  for(int16_t i = 1; i <= n; i++){
    char* key = object_property_key(responses, ":", i);
    if(!key || strncmp(key, "edit-", 5)) continue;
    char target[MAX_UID_LEN];
    snprintf(target, MAX_UID_LEN, "%s", key + 5);
    service(target, &wake);
  }
  return wake;
}

// -------------------- Named edits --------------------------
//
// "=>" sets, "@." stands for the existing values, tokens before "=>" are what's expected there

void edit_set(char* target_uid, char* key, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> %s", esc)){
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, key, rule);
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
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, key, rule);
}

void edit_list_append(char* target_uid, char* key, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> @. %s", esc)){
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, key, rule);
}

void edit_list_insert(char* target_uid, char* key, uint16_t index, char* val){
  if(!target_uid || !val) return;
  char esc[RULE_LEN], rule[RULE_LEN], keypath[KEYPATH_LEN];
  if(!edit_escape_tokens(val, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "=> %s @.", esc) ||
     !edit_make_keypath(keypath, key, index)){
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, keypath, rule);
}

void edit_delete(char* target_uid, char* key, uint16_t index){
  if(!target_uid) return;
  char keypath[KEYPATH_LEN];
  if(!edit_make_keypath(keypath, key, index)){
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, keypath, "=>");
}

void edit_delete_expecting(char* target_uid, char* key, uint16_t index, char* expected){
  if(!target_uid || !expected) return;
  char esc[RULE_LEN], rule[RULE_LEN], keypath[KEYPATH_LEN];
  if(!edit_escape_tokens(expected, esc, RULE_LEN) || !edit_fmt(rule, RULE_LEN, "%s =>", esc) ||
     !edit_make_keypath(keypath, key, index)){
    log_write("edit too long");
    return;
  }
  queue_edit(target_uid, keypath, rule);
}
