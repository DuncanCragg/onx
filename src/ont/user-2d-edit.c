#include <string.h>
#include <stdlib.h>

#include <onx/time.h>

#include "user-2d-internal.h"
#include "edit-merge.h"

/*
Paragraph edits now have one transmitted rule object per target, plus a
separate local intent object. The intent is the durable UI-side record; the
transmitted rule can be disabled when its ver-edit base becomes stale, without
losing the user's pending changes. Other object types still use the temporary
legacy two-rule path until they have their own idempotency mechanism.

The legacy path's live rule is identified by uid-match; the buffer has none,
so a target that observes it applies nothing.

The legacy non-paragraph path still consults edits-done/edits-refused, but
those acknowledgements are no longer produced by the unified ONR evaluator.
That path is therefore a temporary placeholder and may stall; it is not part of
the new paragraph protocol.

The legacy non-paragraph buffer merges edits into an existing key when it
can, and otherwise waits in a four-slot RAM queue. Backspace runs merge too:
text:3 w => followed by a delete at 2 becomes text:2 w2 w =>, and a delete at 3
again becomes text:3 w w2 =>. That resolves the delete-twice puzzle for the
editor's guarded deletes.

The paragraph path pings the one mutable wire rule by incrementing onr-ping.
Its ver-edit condition makes repeat delivery idempotent. A target-side
ver-edit change disables that wire rule; the intent remains for rebase.

The legacy non-paragraph path retains its old two-rule buffer temporarily.
Because its old acknowledgement metadata is no longer produced, that path is
incomplete; this change deliberately establishes the new protocol for para
objects first.
*/

#define RULE_MAX_PROPS 12
#define PARA_INTENT_MAX_PROPS 12
#define PARA_RULE_MAX_PROPS  16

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

// -------------------- The two rules for a target --------------------

static bool is_edit_key(object* rule, int16_t i, char* keyesc){
  object_property_key_esc(rule, ":", i, keyesc, KEYPATH_LEN);
  /* The paragraph intent object also stores base-* snapshots. A text token
     such as "=>" in those snapshots must never be mistaken for an edit op. */
  if(!*keyesc || !strncmp(keyesc, "base-", 5)) return false;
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
    object_property_set(a, "edit-other", buid_);
    object_property_set(b, "edit-other", auid_);
    object_property_set(responses, rkey, auid_);
  }
  bool a_live = object_property(a, "uid-match") != 0;
  bool b_live = object_property(b, "uid-match") != 0;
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

static bool place(object* buf, char* keypath, char* rule,
                  char* why, uint16_t why_len){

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
  // Keep two property slots available for promotion:
  // uid-match and Notifying.
  if(size >= RULE_MAX_PROPS - 2){
    snprintf(why, why_len,
             "backing rule is full (%d/%d properties); "
             "two slots are reserved for promotion",
             size, RULE_MAX_PROPS);
    return false;
  }

  if(!store_rule(buf, keypath, rule, why, why_len)) return false;

  return true;
}


static bool place_logged(object* rule, char* target,
                         char* keypath, char* edit){

  char why[512];

  if(place(rule, keypath, edit, why, sizeof(why)))
    return true;

  log_write("EDIT NOT STORED: target=%s key=%s rule='%s'\n",
            target, keypath, edit);

  log_write("Reason: %s\n", why);

  log_write("Current edit rule object:\n");
  object_log(rule);

  return false;
}


// -------------------- Paragraph intent and its one wire rule --------------------

static bool submit_para_edit(char* target, char* keypath, char* rule);

// -------------------- Edits waiting for room in the legacy buffer --------------------

static void submit_edit(char* target, char* keypath, char* rule){

  object* target_object = onn_get_from_cache(target);
  if(target_object && object_property_contains(target_object, "is", "para")){
    submit_para_edit(target, keypath, rule);
    return;
  }

  object* live;
  object* buf;

  if(!get_rules(target, true, &live, &buf))
    return;

  place_logged(buf, target, keypath, rule);
}

// -------------------- Sending, waiting, swapping --------------------

static void note_wake(uint32_t* wake){
  if(!wake) return;
  uint32_t at = (uint32_t)time_ms() + 1000;
  if(!*wake || (int32_t)(at - *wake) < 0) *wake = at;
}

static bool para_edit_state(char* target, bool create,
                            object** intent, object** rule){

  char ikey[MAX_UID_LEN + 24], rkey[MAX_UID_LEN + 24];
  snprintf(ikey, sizeof(ikey), "edit-intent-%s", target);
  snprintf(rkey, sizeof(rkey), "edit-rule-%s", target);

  char* iuid = object_property(responses, ikey);
  char* ruid = object_property(responses, rkey);
  object* i = iuid? onn_get_from_cache(iuid): 0;
  object* r = ruid? onn_get_from_cache(ruid): 0;

  if(!i && create){
    i = object_new(0, 0, "edit intent", PARA_INTENT_MAX_PROPS);
    if(!i) return false;
    char uid[MAX_UID_LEN];
    snprintf(uid, sizeof(uid), "%s", object_property(i, "UID"));
    if(!object_property_set(responses, ikey, uid)) return false;
  }
  if(!r && create){
    r = object_new(0, 0, "edit rule", PARA_RULE_MAX_PROPS);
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

static bool para_base_version(object* intent, object* target){
  if(object_property(intent, "base-ver-edit")) return true;
  char* version = object_property(target, "ver-edit");
  return object_property_set(intent, "base-ver-edit", version? version: "1");
}

/* Keep the original property value beside the intent operations. The operations
   themselves describe the user's desired change from this base; retaining both
   lets a later rebase reconstruct that intent without relying on the wire rule. */
static bool para_snapshot_base(object* intent, object* target, char* keypath){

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

static bool para_copy_ops(object* from, object* to){
  char keyesc[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(from, ":"); i++){
    if(!is_edit_key(from, i, keyesc)) continue;
    char rule[RULE_LEN], why[128];
    rule_text(from, keyesc, rule, sizeof(rule));
    if(!store_rule(to, keyesc, rule, why, sizeof(why))){
      log_write("could not copy paragraph intent to wire rule: %s\n", why);
      return false;
    }
  }
  return true;
}

static bool para_version_matches(object* intent, object* target){
  char* base = object_property(intent, "base-ver-edit");
  char* current = object_property(target, "ver-edit");
  if(!base) base = "1";
  if(!current) current = "1";
  return !strcmp(base, current);
}

static void para_disable_rule(object* rule, char* target){
  object_property_remove(rule, "Notifying", target);
  object_property_set(rule, "uid-match", 0);
}

static bool para_next_ping(object* rule){
  uint32_t ping = (uint32_t)object_property_int32(rule, "onr-ping");
  ping++;
  if(!ping) ping = 1;
  return object_property_set_fmt(rule, "onr-ping", "%lu", (unsigned long)ping);
}

/* Rebuild the disposable wire rule from the independent local intent. The
   paragraph ver-edit condition makes repeated delivery of this snapshot safe. */
static bool para_sync_rule(object* intent, object* rule, object* target,
                           char* target_uid){

  if(!para_version_matches(intent, target)){
    para_disable_rule(rule, target_uid);
    return false;
  }

  bool active = object_property(rule, "uid-match") &&
                !strcmp(object_property(rule, "uid-match"), target_uid);

  /* Detach while rebuilding so a partially updated rule cannot be sent. */
  if(object_property_contains(rule, "Notifying", target_uid)){
    if(!object_property_remove(rule, "Notifying", target_uid) ||
       object_property_contains(rule, "Notifying", target_uid)) return false;
  }

  if(!active && !object_property_set(rule, "uid-match", target_uid)) goto failed;

  clear_keys(rule);
  char* base = object_property(intent, "base-ver-edit");
  if(!base) base = "1";
  if(!object_property_set(rule, "ver-edit", base)){
    char* existing = object_property(rule, "ver-edit");
    if(!existing || strcmp(existing, base)) goto failed;
  }
  if(!para_copy_ops(intent, rule)) goto failed;

  if(!object_property_set(rule, "edit-done", "=> true")){
    char existing[RULE_LEN];
    rule_text(rule, "edit-done", existing, sizeof(existing));
    if(strcmp(existing, "=> true")) goto failed;
  }

  if(!para_next_ping(rule)) goto failed;
  if(!object_property_add(rule, "Notifying", target_uid) &&
     !object_property_contains(rule, "Notifying", target_uid)) goto failed;
  return true;

failed:
  para_disable_rule(rule, target_uid);
  return false;
}

static bool submit_para_edit(char* target_uid, char* keypath, char* edit){
  object* target = onn_get_from_cache(target_uid);
  object* intent;
  object* rule;
  if(!target || !object_property_contains(target, "is", "para") ||
     !para_edit_state(target_uid, true, &intent, &rule)) return false;

  if(!para_base_version(intent, target) ||
     !para_snapshot_base(intent, target, keypath)) return false;

  if(!place_logged(intent, target_uid, keypath, edit)) return false;

  /* Preserve the user's intent even after the target has moved on. In that case
     the current wire rule is disabled and will be rebuilt by the rebase stage. */
  para_sync_rule(intent, rule, target, target_uid);
  return true;
}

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

typedef enum { RULE_WAITING, RULE_LANDED, RULE_REFUSED } rule_state_t;

// What the target says about the live rule. track: add the target to the user's "editing" list,
// which is how we get to see its edits-done and edits-refused

static rule_state_t rule_state(object* live, char* target, bool track){

  uint16_t at = editing_index(target);
  if(!at){
    if(track) object_property_setwise_insert(user, "editing", target);
    return RULE_WAITING;
  }
  char ruleuid[MAX_UID_LEN];
  snprintf(ruleuid, MAX_UID_LEN, "%s", object_property(live, "UID"));

  char entry[MAX_UID_LEN + 16];
  snprintf(entry, sizeof(entry), "%s@%d", ruleuid, object_property_int32(live, "Ver"));

  char path[48];
  snprintf(path, 48, "editing:%d:edits-done", at);
  if(object_property_contains(user, path, entry)) return RULE_LANDED;
  snprintf(path, 48, "editing:%d:edits-refused", at);
  if(object_property_contains(user, path, entry)) return RULE_REFUSED;
  return RULE_WAITING;
}

static void retire(object* rule, char* target){
  object_property_remove(rule, "Notifying", target);
  object_property_set(rule, "uid-match", 0);
  clear_keys(rule);
}

static void promote(object* rule, char* target){
  object_property_set(rule, "uid-match", target);
  object_property_add(rule, "Notifying", target);
  object_property_setwise_insert(user, "editing", target);
}

static void flash(char* target, uint16_t index){
  char* viewing = object_property(user, "viewing");
  if(!viewing || strcmp(viewing, target)) return;
  page.editor.flash_at = index? index: 1;
  page.editor.flash_until = (uint32_t)time_ms() + 700;
}

static char* text_at(void* ctx, char* list, uint16_t index){
  char path[96];
  snprintf(path, 96, "editing:%d:%s", *(uint16_t*)ctx, list);
  return object_property_get_n(user, path, index);
}

static uint16_t text_len(void* ctx, char* list){
  char path[96];
  snprintf(path, 96, "editing:%d:%s", *(uint16_t*)ctx, list);
  return object_property_length(user, path);
}

#define RETRY_MAX 4 // REVISIT - could be up to 12

// The target refused the live rule: what it expected isn't there. Put each edit where it
// can go now, if anywhere, back in the same rule (empty again), and send it. What can't be
// is dropped, with a red tick where it was.

static bool retry_refused(object* live, char* target){

  uint16_t at = editing_index(target);
  edit_text txt = { text_at, text_len, &at };

  char kps[RETRY_MAX][KEYPATH_LEN];
  char rules[RETRY_MAX][RULE_LEN];
  uint8_t n = 0;
  bool flashed = false;

  char keyesc[KEYPATH_LEN];
  for(int16_t i = 1; i <= object_property_size(live, ":"); i++){

    if(!is_edit_key(live, i, keyesc)) continue;

    char rule[RULE_LEN], base[KEYPATH_LEN];
    rule_text(live, keyesc, rule, RULE_LEN);

    uint16_t index = edit_split_keypath(keyesc, base, KEYPATH_LEN);
    if(!flashed){
      flash(target, index);
      flashed = true;
    }
    if(n < RETRY_MAX && edit_reanchor(keyesc, rule, &txt, kps[n], rules[n])) n++;
  }
  retire(live, target);
  if(!n) return false;

  for(uint8_t i = 0; i < n; i++) place_logged(live, target, kps[i], rules[i]);
  promote(live, target);
  return true;
}


static void service_para(char* target, uint32_t* wake){
  (void)wake;
  object* intent;
  object* rule;
  object* target_object = onn_get_from_cache(target);
  if(!target_object || !para_edit_state(target, false, &intent, &rule)) return;

  if(!para_version_matches(intent, target_object)){
    if(object_property(rule, "uid-match") ||
       object_property_contains(rule, "Notifying", target))
      para_disable_rule(rule, target);
    return;
  }

  /* Recover from a locally failed rule update without periodically pinging an
     already-active rule. A stale base is never reactivated here. */
  bool active = object_property(rule, "uid-match") &&
                !strcmp(object_property(rule, "uid-match"), target);
  bool notifying = object_property_contains(rule, "Notifying", target);
  if(has_keys(intent) && (!active || !notifying))
    para_sync_rule(intent, rule, target_object, target);
}

static void service(char* target, uint32_t* wake){

  object* live; object* buf;
  if(!get_rules(target, false, &live, &buf)) return;

  if(live){
    rule_state_t st = rule_state(live, target, true);
    if(st == RULE_WAITING){
      /* The old edits-done/refused ledger is no longer produced by ONR.
         Do not periodically replay non-idempotent legacy operations. */
      return;
    }
    if(st == RULE_REFUSED && retry_refused(live, target)){
      note_wake(wake);
      return;
    }
    retire(live, target);
    if(!has_keys(buf)) buf = live; // the empty one is what we fill next
  }
  if(has_keys(buf)){
    promote(buf, target);
    note_wake(wake);
  }
  else{
    editing_remove(target);
  }
}

// Call once an evaluation. Returns when it next needs to run, if it does (0 if not), ms.

uint32_t edit_flush(void){

  uint32_t wake = 0;
  int16_t n = object_property_size(responses, ":");
  for(int16_t i = 1; i <= n; i++){
    char* key = object_property_key(responses, ":", i);
    if(!key) continue;
    if(!strncmp(key, "edit-intent-", 12)){
      char target[MAX_UID_LEN];
      snprintf(target, MAX_UID_LEN, "%s", key + 12);
      service_para(target, &wake);
      continue;
    }
    if(!strncmp(key, "edit-rule-", 10)) continue;
    if(strncmp(key, "edit-", 5)) continue;
    char target[MAX_UID_LEN];
    snprintf(target, MAX_UID_LEN, "%s", key + 5);
    service(target, &wake);
  }
  if(page.editor.flash_until){
    uint32_t now = (uint32_t)time_ms();
    if((int32_t)(now - page.editor.flash_until) >= 0) page.editor.flash_until = 0;
    else
    if(!wake || (int32_t)(page.editor.flash_until - wake) < 0) wake = page.editor.flash_until;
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

// In the order they'll land: the live rule if still waiting,
// followed by the backing rule.
static void each_pending(char* target, edit_op_fn fn, void* ctx){
  object* target_object = onn_get_from_cache(target);
  if(target_object && object_property_contains(target_object, "is", "para")){
    object* intent;
    object* rule;
    if(para_edit_state(target, false, &intent, &rule)) each_key(intent, fn, ctx);
    return;
  }

  object* live; object* buf;
  if(get_rules(target, false, &live, &buf)){
    if(live && rule_state(live, target, false) == RULE_WAITING) each_key(live, fn, ctx);
    each_key(buf, fn, ctx);
  }
}

uint32_t edit_pending_stamp(char* target){

  uint32_t h = 17;
  if(!target) return h;

  object* target_object = onn_get_from_cache(target);
  if(target_object && object_property_contains(target_object, "is", "para")){
    object* intent;
    object* rule;
    if(para_edit_state(target, false, &intent, &rule))
      h = h * 31 + object_property_int32(intent, "Ver");
    return h;
  }

  object* live; object* buf;
  if(get_rules(target, false, &live, &buf)){
    h = h * 31 + object_property_int32(buf, "Ver");
    if(live) h = h * 31 + object_property_int32(live, "Ver");
  }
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

