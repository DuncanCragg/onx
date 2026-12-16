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
  // edit-target and Notifying.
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


// -------------------- Edits waiting for room in the buffer --------------------

static void submit_edit(char* target, char* keypath, char* rule){

  object* live;
  object* buf;

  if(!get_rules(target, true, &live, &buf))
    return;

  place_logged(buf, target, keypath, rule);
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
  snprintf(entry, sizeof(entry), "%s@%ld", ruleuid, object_property_int32(live, "Ver"));

  char path[48];
  snprintf(path, 48, "editing:%d:edits-done", at);
  if(object_property_contains(user, path, entry)) return RULE_LANDED;
  snprintf(path, 48, "editing:%d:edits-refused", at);
  if(object_property_contains(user, path, entry)) return RULE_REFUSED;
  return RULE_WAITING;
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

static void note_wake(uint32_t* wake){
  if(!*wake || (int32_t)(ping_at - *wake) < 0) *wake = ping_at;
}

static void service(char* target, uint32_t* wake){

  object* live; object* buf;
  if(!get_rules(target, false, &live, &buf)) return;

  if(live){
    rule_state_t st = rule_state(live, target, true);
    if(st == RULE_WAITING){
      uint32_t now = time_ms();
      if((int32_t)(now - ping_at) >= 0){
        log_write("pinging target about edit\n");
        object_property_add(live, "Notifying", target);
        ping_gap = !ping_gap? 731: (ping_gap < 16000? ping_gap * 2: ping_gap);
        ping_at  = now + ping_gap;
      }
      note_wake(wake);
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
    if(!key || strncmp(key, "edit-", 5)) continue;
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
  object* live; object* buf;
  if(get_rules(target, false, &live, &buf)){
    if(live && rule_state(live, target, false) == RULE_WAITING) each_key(live, fn, ctx);
    each_key(buf, fn, ctx);
  }
}

uint32_t edit_pending_stamp(char* target){

  uint32_t h = 17;
  if(!target) return h;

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

