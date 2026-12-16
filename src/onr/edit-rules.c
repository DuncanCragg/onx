
#include <time.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <lib/lib.h>
#include <onx/log.h>
#include <onx/mem.h>
#include <onx/time.h>
#include <lib/items.h>
#include <onn.h>
#include <onr.h>

// ---------------------------------------------------------------------------------
// Edit rules.
//
// A rule is an object whose properties say how to change the object that observes it:
//
//   key:  [expected...] => [new...] [@.]
//
//   key       a property of the target, or key:N for the Nth element of a list
//   expected  what must be there now: tokens to match, * for any one value, # for nothing
//   new       what to put there: nothing, or #, deletes. No @. replaces what was expected
//             (one element if nothing was). With @., tokens before it go in before what's
//             there and tokens after it go in after it
//   \         escapes a token: \=> \@. \# \* are those words, \\x is \x
//
// Each key is checked against the state the rule was written for and, only if all hold,
// they're applied (all-or-none, as in ONR rules) from the highest index down so each still
// means what it meant when written. Ranges that overlap are undefined.
//
// A rule that holds is applied once: the target notes rule-uid@Ver in edits-done. One that
// doesn't hold is left standing and applies if the target comes to match. The rule has to name
// its target (edit-target), so one still being built, or just being observed, does nothing.

#define EDIT_KEYS_MAX 16
#define EDIT_KEY_LEN  96
#define EDIT_UID_LEN  128

typedef struct {
  char     key[EDIT_KEY_LEN];              // on the target: "fruits" or "fruits:3"
  char     list[EDIT_KEY_LEN];             // "fruits"
  char     pathkey[EDIT_KEY_LEN * 2 + 16]; // on the rule
  uint16_t index;                          // the 3, or 0
  uint16_t ln;                             // tokens in the rule property
  uint16_t arrow;
  uint16_t atdot;
} edit_key;

static bool sym(char* token, char* s){
  return token && !strcmp(token, s);
}

static char* literal(char* token){
  return (token && token[0] == '\\')? token + 1: token;
}

static char* tok(object* o, edit_key* k, uint16_t t){
  return object_property_get_n(o, k->pathkey, t);
}

static bool parse_edit_key(object* o, uint16_t pos, edit_key* k){

  char* key = object_property_key(o, "Alerted:", pos);
  if(!key || !strcmp(key, "is") || !strcmp(key, "edit-target") || !strcmp(key, "edit-user")) return false;

  snprintf(k->key, EDIT_KEY_LEN, "%s", key);
  snprintf(k->list, EDIT_KEY_LEN, "%s", key);

  char keyesc[EDIT_KEY_LEN * 2];
  mem_strncpy(keyesc, key, EDIT_KEY_LEN);
  prefix_char_in_place(keyesc, '\\', ':');
  snprintf(k->pathkey, sizeof(k->pathkey), "Alerted:%s", keyesc);

  k->index = 0;
  char* colon = strrchr(k->key, ':');
  if(colon && colon[1] && strspn(colon + 1, "0123456789") == strlen(colon + 1)){
    k->index = atoi(colon + 1);
    if(!k->index) return false;
    k->list[colon - k->key] = 0;
  }
  k->ln = object_property_length(o, k->pathkey);
  k->arrow = 0;
  k->atdot = 0;
  for(uint16_t j = 1; j <= k->ln; j++){
    char* t = tok(o, k, j);
    if(!k->arrow){
      if(sym(t, "=>")) k->arrow = j;
    }
    else
    if(sym(t, "@.")){
      k->atdot = j;
      break;
    }
  }
  return k->arrow > 0;
}

static bool deletes(object* o, edit_key* k){
  return k->ln == k->arrow || (k->ln == k->arrow + 1 && sym(tok(o, k, k->ln), "#"));
}

static bool expects_absent(object* o, edit_key* k){
  return k->arrow == 2 && sym(tok(o, k, 1), "#");
}

static bool matches(char* have, char* want){
  if(sym(want, "*")) return have != 0;
  return have && want && !strcmp(have, literal(want));
}

// Does the target look the way the rule was written for?

static bool holds(object* o, edit_key* k){

  uint16_t nexp = k->arrow - 1;
  uint16_t len  = object_property_length(o, k->list);
  bool     absent = expects_absent(o, k);

  if(!k->index){
    if(absent) return len == 0;
    if(!nexp) return true;
    if(nexp == 1 && sym(tok(o, k, 1), "*")) return len >= 1;
    if(len != nexp) return false;
    for(uint16_t t = 1; t <= nexp; t++){
      if(!matches(object_property_get_n(o, k->list, t), tok(o, k, t))) return false;
    }
    return true;
  }
  if(absent) return k->index == len + 1;
  if(nexp){
    for(uint16_t t = 1; t <= nexp; t++){
      uint16_t at = k->index + t - 1;
      if(at > len || !matches(object_property_get_n(o, k->list, at), tok(o, k, t))) return false;
    }
    return true;
  }
  if(deletes(o, k)) return k->index <= len;
  if(!k->atdot)     return k->index <= len + 1;
  return k->index <= ((k->ln > k->atdot)? len: len + 1);
}

// Put a token in at the rule's position: before what's there, or at the end if the rule's
// index is just past it. Never addresses key:N on a list that's down to one value.

static void put_in(object* o, edit_key* k, uint16_t len, char* token){
  if(k->index <= 1){
    object_property_insert(o, k->list, token);
  }
  else
  if(k->index > len){
    char last[EDIT_KEY_LEN + 16];
    snprintf(last, sizeof(last), "%s:%d", k->list, len);
    object_property_append(o, last, token);
  }
  else{
    object_property_insert(o, k->key, token);
  }
}

static void apply_edit_key(object* o, edit_key* k){

  uint16_t nexp = k->arrow - 1;
  bool     absent = expects_absent(o, k);
  uint16_t len = object_property_length(o, k->list);
  uint16_t gone = (k->index && nexp && !absent)? nexp: 1;

  if(deletes(o, k)){
    if(absent) return;
    for(uint16_t t = 0; t < gone; t++) object_property_set(o, k->key, 0);
    return;
  }
  if(!k->atdot){ // replace
    if(!k->index || k->index <= len){
      for(uint16_t t = 0; t < gone; t++) object_property_set(o, k->key, 0);
    }
    len = object_property_length(o, k->list);
    for(uint16_t j = k->ln; j > k->arrow; j--){
      put_in(o, k, len, literal(tok(o, k, j)));
    }
    return;
  }
  if(!len){ // nothing there, so it all just goes in, in order
    for(uint16_t j = k->ln; j > k->arrow; j--){
      if(j != k->atdot) object_property_insert(o, k->list, literal(tok(o, k, j)));
    }
    return;
  }
  char keyind[EDIT_KEY_LEN + 16] = "";
  if(k->ln > k->atdot){
    if(k->index) snprintf(keyind, sizeof(keyind), "%s",    k->key);
    else         snprintf(keyind, sizeof(keyind), "%s:%d", k->list, len); // after the last
  }
  for(uint16_t j = k->ln; j > k->arrow; j--){
    if(j == k->atdot) continue;
    char* token = literal(tok(o, k, j));
    if(j > k->atdot) object_property_append(o, keyind, token);
    else             put_in(o, k, len, token);
  }
}

// edits-done and edits-refused: rule-uid@Ver for each rule, the latest only

static uint16_t ledger_find(object* o, char* list, char* ruleuid){
  uint16_t len = object_property_length(o, list);
  uint16_t ul = strlen(ruleuid);
  for(uint16_t i = 1; i <= len; i++){
    char* e = object_property_get_n(o, list, i);
    if(e && !strncmp(e, ruleuid, ul) && e[ul] == '@') return i;
  }
  return 0;
}

static bool ledger_has(object* o, char* list, char* ruleuid, char* entry){
  uint16_t i = ledger_find(o, list, ruleuid);
  if(!i) return false;
  char* e = object_property_get_n(o, list, i);
  return e && !strcmp(e, entry);
}

static void ledger_drop(object* o, char* list, char* ruleuid){
  uint16_t i = ledger_find(o, list, ruleuid);
  if(!i) return;
  char path[32];
  snprintf(path, 32, "%s:%d", list, i);
  object_property_set(o, path, 0);
}

static void ledger_record(object* o, char* list, char* ruleuid, char* entry){
  ledger_drop(o, list, ruleuid);
  object_property_insert(o, list, entry);
}

bool evaluate_edit_rule(object* o, void* d){

  if(!(object_property_contains(o, "Alerted:is", "edit") &&
       object_property_contains(o, "Alerted:is", "rule")   )) return true;

  char selfuid[EDIT_UID_LEN];
  char ruleuid[EDIT_UID_LEN];

  char* v = object_property(o, "UID");
  if(!v) return true;
  snprintf(selfuid, EDIT_UID_LEN, "%s", v);

  v = object_property(o, "Alerted:edit-target");
  if(!v || strcmp(v, selfuid)) return true;     // not for us, or not live

  v = object_property(o, "Alerted:UID");
  if(!v) return true;
  snprintf(ruleuid, EDIT_UID_LEN, "%s", v);

  char entry[EDIT_UID_LEN + 16];
  snprintf(entry, sizeof(entry), "%s@%ld", ruleuid, object_property_int32(o, "Alerted:Ver"));
  if(ledger_has(o, "edits-done", ruleuid, entry)) return true;  // already applied

  uint16_t pos[EDIT_KEYS_MAX];
  uint16_t idx[EDIT_KEYS_MAX];
  uint8_t  n = 0;

  edit_key k;
  uint16_t size = object_property_size(o, "Alerted:");
  for(uint16_t i = 1; i <= size; i++){
    if(!parse_edit_key(o, i, &k)) continue;
    if(n == EDIT_KEYS_MAX){
      log_write("edit rule has too many keys\n");
      return true;
    }
    pos[n] = i;
    idx[n] = k.index;
    n++;
  }
  if(!n) return true;

  for(uint8_t i = 0; i < n; i++){
    parse_edit_key(o, pos[i], &k);
    if(!holds(o, &k)){
      log_write("edit rule doesn't hold\n");
      if(!ledger_has(o, "edits-refused", ruleuid, entry)) ledger_record(o, "edits-refused", ruleuid, entry);
      return true; // it stands: if the target comes to match, it'll be applied
    }
  }
  for(uint8_t i = 1; i < n; i++){ // highest index first
    uint16_t p = pos[i], x = idx[i];
    int8_t   j = i - 1;
    for(; j >= 0 && idx[j] < x; j--){ pos[j + 1] = pos[j]; idx[j + 1] = idx[j]; }
    pos[j + 1] = p;
    idx[j + 1] = x;
  }
  for(uint8_t i = 0; i < n; i++){
    parse_edit_key(o, pos[i], &k);
    apply_edit_key(o, &k);
  }
  ledger_record(o, "edits-done", ruleuid, entry);
  ledger_drop(o, "edits-refused", ruleuid);
  return true;
}
