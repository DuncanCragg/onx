#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <onx/mem.h>
#include <lib/lib.h>

#include <onn.h>
#include <onr.h>

#define RULE_KEY_LEN       96
#define RULE_PATH_LEN      MAX_PATH_LEN
#define RULE_MAX_MATCHES   256 /* cap one rule scan's positions array */

typedef struct {
  char     list[RULE_KEY_LEN * 2]; /* escaped target property path */
  char     values[RULE_PATH_LEN];  /* path to this key on the rule object */
  uint16_t index;                  /* zero means an unindexed property */
  uint16_t len;
  uint16_t arrow;
  uint16_t atdot;
} rule_key;

static bool sym(const char* token, const char* s) {
  return token && !strcmp(token, s);
}

static bool starts_with(const char* s, const char* prefix) {
  return s && prefix && !strncmp(s, prefix, strlen(prefix));
}

static char* rule_token(object* o, rule_key* k, uint16_t n) {
  return object_property_get_n(o, k->values, n);
}

static bool is_metadata_match_key(const char* key) {
  size_t n = key? strlen(key): 0;
  return n > 6 && !strcmp(key + n - 6, "-match");
}

static bool is_reserved_rule_key(const char* key) {
  return !strcmp(key, "is")       || !strcmp(key, "when") ||
         !strcmp(key, "Rules")    || !strcmp(key, "Rule") ||
         is_metadata_match_key(key) || starts_with(key, "onr-");
}

static bool rule_is_applicable(object* target, char* rulepath) {

  char ispath[MAX_PATH_LEN];
  if(!snprintf_ok(ispath,sizeof(ispath),"%sis",rulepath)) return false;

  if(!object_property_contains(target, ispath, "rule")) return false;

  uint16_t n = object_property_length(target, ispath);
  bool has_target_type = false;
  for(uint16_t i = 1; i <= n; i++) {
    char* type = object_property_get_n(target, ispath, i);
    /* "edit" and "rule" identify this as an ONR editing request; they are
       not target object types. The remaining is-tokens are subset-matched,
       so "bcs edit rule" applies to both "bcs" and "amazing bcs" targets. */
    if(!type || !strcmp(type, "rule") || !strcmp(type, "edit")) continue;
    has_target_type = true;
    if(!object_property_contains(target, "is", type)) return false;
  }
  return has_target_type;
}

/* Build the one shared representation of a rule property, regardless of
   whether the rule arrived through Rules:n: or Alerted:. */
static bool parse_rule_key(object* rule, char* rulepath, uint16_t pos,
                           rule_key* k) {

  char key[RULE_KEY_LEN];
  const char* raw = object_property_key(rule, rulepath, pos);
  if(!raw) return false;

  int key_len = snprintf(key, sizeof(key), "%s", raw);
  if(key_len < 0 || (size_t)key_len >= sizeof(key)) return false;
  if(is_reserved_rule_key(key)) return false;

  /* A final numeric :N addresses one position in a list. Colons which are
     part of the actual property name remain escaped in the ONN path. */
  k->index = 0;
  char* colon = strrchr(key, ':');
  if(colon && colon[1] && strspn(colon + 1, "0123456789") == strlen(colon + 1)) {
    unsigned long index = strtoul(colon + 1, 0, 10);
    if(!index || index > UINT16_MAX) return false;
    k->index = (uint16_t)index;
    *colon = 0;
  }

  /* Escape literal colons in the target property name. */
  size_t out = 0;
  for(size_t i = 0; key[i]; i++) {
    if(key[i] == ':') k->list[out++] = '\\';
    k->list[out++] = key[i];
  }
  k->list[out] = 0;

  char keyesc[RULE_KEY_LEN * 2];
  out = 0;
  for(size_t i = 0; raw[i]; i++) {
    if(raw[i] == ':') keyesc[out++] = '\\';
    keyesc[out++] = raw[i];
  }
  keyesc[out] = 0;
  int path_len = snprintf(k->values, sizeof(k->values), "%s%s", rulepath, keyesc);
  if(path_len < 0 || (size_t)path_len >= sizeof(k->values)) return false;

  k->len = object_property_length(rule, k->values);
  k->arrow = 0;
  k->atdot = 0;
  for(uint16_t i = 1; i <= k->len; i++) {
    char* token = rule_token(rule, k, i);
    if(!k->arrow) {
      if(sym(token, "=>")) k->arrow = i;
    }
    else if(sym(token, "@.")) {
      k->atdot = i;
      break;
    }
  }
  return k->len > 0;
}

static uint16_t lhs_count(rule_key* k) {
  return k->arrow? k->arrow - 1: k->len;
}

static uint16_t rhs_count(rule_key* k) {
  if(!k->arrow) return 0;
  return k->len - k->arrow - (k->atdot? 1: 0);
}

typedef struct {
  char**   values;  /* RHS values in order, with @. removed */
  char*    storage; /* copies of @property references */
  uint16_t count;
  uint16_t before; /* values before @., or count when there is no @. */
} resolved_rhs;

static void resolved_rhs_free(resolved_rhs* rhs) {
  if(rhs->values) mem_free(rhs->values);
  if(rhs->storage) mem_free(rhs->storage);
  *rhs = (resolved_rhs){0};
}

static bool resolve_rhs_values(object* target, object* rule, rule_key* k,
                               resolved_rhs* rhs) {
  *rhs = (resolved_rhs){0};
  rhs->count = rhs_count(k);
  rhs->before = k->atdot? k->atdot - k->arrow - 1: rhs->count;
  if(!rhs->count) return true;

  /* Resolve references against the state at this RHS step. The small first
     pass sizes storage; a preceding RHS may have created the referenced value. */
  size_t storage_size = 0;
  for(uint16_t i = k->arrow + 1; i <= k->len; i++) {
    if(i == k->atdot) continue;
    char* raw = rule_token(rule, k, i);
    if(!raw) return false;
    if(raw[0] == '@' && raw[1] && !sym(raw, "@.")) {
      char* value = object_property(target, raw + 1);
      if(!value) return false;
      size_t n = strlen(value) + 1;
      if(storage_size + n > MAX_OBJ_TEXT_LEN) return false;
      storage_size += n;
    }
  }

  rhs->values = mem_alloc(rhs->count * sizeof(char*));
  if(storage_size) rhs->storage = mem_alloc(storage_size);
  if(!rhs->values || (storage_size && !rhs->storage)) {
    resolved_rhs_free(rhs);
    return false;
  }

  size_t used = 0;
  uint16_t out = 0;
  for(uint16_t i = k->arrow + 1; i <= k->len; i++) {
    if(i == k->atdot) continue;
    char* raw = rule_token(rule, k, i);

    if(raw[0] == '\\') {
      rhs->values[out++] = raw + 1;
    }
    else if(raw[0] == '@' && raw[1] && !sym(raw, "@.")) {
      char* value = object_property(target, raw + 1);
      if(!value) { resolved_rhs_free(rhs); return false; }
      size_t n = strlen(value) + 1;
      memcpy(rhs->storage + used, value, n);
      rhs->values[out++] = rhs->storage + used;
      used += n;
    }
    else {
      rhs->values[out++] = raw;
    }
  }
  return out == rhs->count;
}

static bool rhs_deletes(object* rule, rule_key* k, resolved_rhs* rhs) {
  if(!rhs->count) return !k->atdot;
  if(rhs->count != 1 || k->atdot) return false;
  return sym(rule_token(rule, k, k->arrow + 1), "#");
}

static bool expects_absent(object* rule, rule_key* k) {
  return lhs_count(k) == 1 && sym(rule_token(rule, k, 1), "#");
}

static bool expects_any(object* rule, rule_key* k) {
  return lhs_count(k) == 1 && sym(rule_token(rule, k, 1), "*");
}

static bool token_matches(const char* have, const char* want) {
  if(sym(want, "*")) return have != 0;
  if(want && want[0] == '\\') want++;
  return have && want && !strcmp(have, want);
}

static bool sequence_matches_at(object* target, char* list, rule_key* k,
                                 uint16_t start) {
  uint16_t n = lhs_count(k);
  for(uint16_t i = 0; i < n; i++) {
    char* have = object_property_get_n(target, list, start + i);
    char* want = rule_token(target, k, i + 1);
    if(!token_matches(have, want)) return false;
  }
  return true;
}

/* Check an ordinary property condition. Unindexed LHS sequences are searched
   anywhere in the value list; indexed keys are anchored at their stated index. */
static bool property_condition_matches(object* target, object* rule,
                                       rule_key* k) {
  uint16_t len = object_property_length(target, k->list);
  uint16_t n = lhs_count(k);

  if(k->index) {
    if(expects_absent(rule, k)) return k->index == len + 1;
    if(!n) return k->index <= len + 1;
    if(expects_any(rule, k)) return k->index <= len;
    if(k->index + n - 1 > len) return false;
    return sequence_matches_at(target, k->list, k, k->index);
  }

  if(expects_absent(rule, k)) return len == 0;
  if(!n) return true; /* => RHS: no LHS condition */
  if(expects_any(rule, k)) return len != 0;
  if(n > len) return false;

  for(uint16_t at = 1; at + n - 1 <= len; at++)
    if(sequence_matches_at(target, k->list, k, at)) return true;
  return false;
}

static bool metadata_condition_matches(object* target, char* rulepath,
                                       const char* key) {
  char rule_value_path[MAX_PATH_LEN];
  if(!snprintf_ok(rule_value_path,sizeof(rule_value_path),"%s%s",rulepath,key)) return false;
  if(object_property_length(target, rule_value_path) != 1) return false;
  char* wanted = object_property_get_n(target, rule_value_path, 1);
  if(!wanted) return false;

  /* Rule keys use a lower-case metadata name plus '-match'. Map that name
     back to ONN's capitalised metadata spelling; UID is the all-caps case. */
  size_t n = strlen(key) - 6;
  if(!n || n >= MAX_PATH_LEN) return false;
  char metadata_key[MAX_PATH_LEN];
  memcpy(metadata_key, key, n);
  metadata_key[n] = 0;
  if(!strcmp(metadata_key, "uid")) snprintf(metadata_key, sizeof(metadata_key), "UID");
  else metadata_key[0] = (char)toupper((unsigned char)metadata_key[0]);

  char* have = object_property(target, metadata_key);
  return have && !strcmp(have, wanted);
}

/* First pass: every LHS and metadata condition must match before any RHS runs. */
static bool rule_is_edit_rule(object* target, char* rulepath) {
  char ispath[MAX_PATH_LEN];
  snprintf(ispath, sizeof(ispath), "%sis", rulepath);
  return object_property_contains(target, ispath, "edit") &&
         object_property_contains(target, ispath, "rule");
}

static bool has_single_metadata_match(object* target, char* rulepath,
                                      const char* key) {
  char path[MAX_PATH_LEN];
  int n = snprintf(path, sizeof(path), "%s%s", rulepath, key);
  return n > 0 && (size_t)n < sizeof(path) &&
         object_property_length(target, path) == 1;
}

static bool scan_rule_conditions(object* target, char* rulepath) {

  if(!rule_is_applicable(target, rulepath)) return false;

  /* Generic edit rules are compare-and-set requests. Both metadata guards are
     mandatory; semantic response types such as "para edit intent" are handled
     by their target evaluator and deliberately omit ver-match. */
  if(rule_is_edit_rule(target, rulepath) &&
     (!has_single_metadata_match(target, rulepath, "uid-match") ||
      !has_single_metadata_match(target, rulepath, "ver-match"))) return false;

  int16_t size = object_property_size(target, rulepath);
  rule_key k;

  for(int16_t i = 1; i <= size; i++) {
    char* key = object_property_key(target, rulepath, i);
    if(!key || starts_with(key, "onr-")) continue;
    if(is_metadata_match_key(key)) {
      if(!metadata_condition_matches(target, rulepath, key)) return false;
      continue;
    }
    if(is_reserved_rule_key(key)) continue;
    if(!parse_rule_key(target, rulepath, (uint16_t)i, &k)) return false;
    if(!property_condition_matches(target, target, &k)) return false;

  }
  return true;
}

static bool insert_at(object* target, char* list, uint16_t at, char* token) {
  uint16_t len = object_property_length(target, list);
  if(at <= 1) return object_property_insert(target, list, token);
  if(at > len) return object_property_add(target, list, token);

  char path[MAX_PATH_LEN];
  int n = snprintf(path, sizeof(path), "%s:%u", list, at);
  if(n < 0 || (size_t)n >= sizeof(path)) return false;
  return object_property_insert(target, path, token);
}

static bool delete_at(object* target, char* list, uint16_t at) {
  char path[MAX_PATH_LEN];
  int n = snprintf(path, sizeof(path), "%s:%u", list, at);
  if(n < 0 || (size_t)n >= sizeof(path)) return false;
  return object_property_set(target, path, 0);
}

static bool replace_at(object* target, char* list, uint16_t at,
                       uint16_t gone, char** replacement, uint16_t nreplacement) {
  for(uint16_t i = 0; i < gone; i++)
    if(!delete_at(target, list, at)) return false;
  for(uint16_t i = nreplacement; i > 0; i--)
    if(!insert_at(target, list, at, replacement[i - 1])) return false;
  return true;
}

static bool apply_indexed_rule_key(object* target, object* rule,
                                   rule_key* k, resolved_rhs* rhs) {
  uint16_t len = object_property_length(target, k->list);
  uint16_t nexp = lhs_count(k);
  bool absent = expects_absent(rule, k);
  bool deleting = rhs_deletes(rule, k, rhs);
  uint16_t gone = (nexp && !absent)? nexp: 1;

  if(deleting) {
    if(!absent && k->index <= len)
      for(uint16_t i = 0; i < gone; i++)
        if(!delete_at(target, k->list, k->index)) return false;
    return true;
  }

  if(!k->atdot) {
    if(!absent && k->index <= len)
      for(uint16_t i = 0; i < gone; i++)
        if(!delete_at(target, k->list, k->index)) return false;
    for(uint16_t i = rhs->count; i > 0; i--)
      if(!insert_at(target, k->list, k->index, rhs->values[i - 1])) return false;
    return true;
  }

  /* @. keeps the matched value(s), inserting the left side before and the
     right side after. With an empty list it simply inserts all RHS tokens. */
  if(!len) {
    for(uint16_t i = 0; i < rhs->count; i++)
      if(!object_property_add(target, k->list, rhs->values[i])) return false;
    return true;
  }
  for(uint16_t i = rhs->before; i > 0; i--)
    if(!insert_at(target, k->list, k->index, rhs->values[i - 1])) return false;
  uint16_t after = k->index + rhs->before +
                   ((nexp && !absent)? nexp: (absent? 0: 1));
  for(uint16_t i = rhs->before; i < rhs->count; i++)
    if(!insert_at(target, k->list, after++, rhs->values[i])) return false;
  return true;
}

static uint16_t find_unindexed_matches(object* target, object* rule,
                                       rule_key* k,
                                       uint16_t* positions) {
  uint16_t len = object_property_length(target, k->list);
  uint16_t n = lhs_count(k);
  if(expects_absent(rule, k)) {
    positions[0] = 1;
    return len == 0? 1: 0;
  }
  if(expects_any(rule, k)) {
    if(!len) return 0;
    positions[0] = 1;
    return 1; /* wildcard addresses the complete property */
  }
  if(!n) return 0;

  uint16_t found = 0;
  for(uint16_t at = 1; at + n - 1 <= len && found < RULE_MAX_MATCHES;) {
    if(sequence_matches_at(target, k->list, k, at)) {
      positions[found++] = at;
      at += n; /* leftmost, non-overlapping matches */
    }
    else at++;
  }
  return found;
}

static bool apply_unindexed_rule_key(object* target, object* rule,
                                     rule_key* k, resolved_rhs* rhs) {
  uint16_t nexp = lhs_count(k);
  bool deleting = rhs_deletes(rule, k, rhs);

  if(!nexp) {
    if(!k->atdot) {
      if(!object_property_set(target, k->list, 0)) return false;
      if(!deleting)
        for(uint16_t i = 0; i < rhs->count; i++)
          if(!object_property_add(target, k->list, rhs->values[i])) return false;
      return true;
    }
    /* No LHS: @. means insert preceding values before the current list and
       following values after it. */
    for(uint16_t i = rhs->before; i > 0; i--)
      if(!object_property_insert(target, k->list, rhs->values[i - 1])) return false;
    for(uint16_t i = rhs->before; i < rhs->count; i++)
      if(!object_property_add(target, k->list, rhs->values[i])) return false;
    return true;
  }

  uint16_t positions[RULE_MAX_MATCHES];
  uint16_t found = find_unindexed_matches(target, rule, k, positions);
  if(!found) return true;

  bool wildcard = expects_any(rule, k);
  for(uint16_t m = found; m > 0; m--) {
    uint16_t at = positions[m - 1];
    uint16_t gone = wildcard? object_property_length(target, k->list): nexp;

    if(k->atdot && wildcard) {
      /* A single unindexed '*' addresses the whole property. @. keeps that
         property intact, with the left and right RHS values around it. */
      for(uint16_t i = rhs->before; i > 0; i--)
        if(!insert_at(target, k->list, 1, rhs->values[i - 1])) return false;
      for(uint16_t i = rhs->before; i < rhs->count; i++)
        if(!object_property_add(target, k->list, rhs->values[i])) return false;
    }
    else if(k->atdot) {
      for(uint16_t i = rhs->before; i > 0; i--)
        if(!insert_at(target, k->list, at, rhs->values[i - 1])) return false;
      uint16_t after = at + rhs->before + gone;
      for(uint16_t i = rhs->before; i < rhs->count; i++)
        if(!insert_at(target, k->list, after++, rhs->values[i])) return false;
    }
    else {
      if(!replace_at(target, k->list, at, gone,
                     rhs->values, deleting? 0: rhs->count)) return false;
    }
  }
  return true;
}

/* Second pass: RHS properties execute in their stored property order. Each
   operation sees the state left by earlier RHS operations in this rule. */
static bool apply_rule_rhs(object* target, char* rulepath) {
  int16_t size = object_property_size(target, rulepath);
  if(size < 0) return false;
  rule_key k;

  for(int16_t i = 1; i <= size; i++) {
    char* key = object_property_key(target, rulepath, i);
    if(!key || starts_with(key, "onr-") || is_reserved_rule_key(key)) continue;
    if(!parse_rule_key(target, rulepath, (uint16_t)i, &k)) return false;
    if(!k.arrow) continue;

    resolved_rhs rhs;
    if(!resolve_rhs_values(target, target, &k, &rhs)) return false;
    bool ok = k.index? apply_indexed_rule_key(target, target, &k, &rhs):
                       apply_unindexed_rule_key(target, target, &k, &rhs);
    resolved_rhs_free(&rhs);
    if(!ok) return false;
  }
  return true;
}

/* RHS @references historically observe linked objects as they are read.
   Do those reads against the live target before entering the side-effect-free
   shadow, so peer changes continue to re-evaluate this rule. Missing values
   are not errors here: an earlier RHS may create them before a later read. */
static void observe_rhs_references(object* target, char* rulepath) {
  int16_t size = object_property_size(target, rulepath);
  if(size < 0) return;

  rule_key k;
  for(int16_t i = 1; i <= size; i++) {
    char* key = object_property_key(target, rulepath, i);
    if(!key || starts_with(key, "onr-") || is_reserved_rule_key(key)) continue;
    if(!parse_rule_key(target, rulepath, (uint16_t)i, &k) || !k.arrow) continue;

    for(uint16_t j = k.arrow + 1; j <= k.len; j++) {
      if(j == k.atdot) continue;
      char* raw = rule_token(target, &k, j);
      if(raw && raw[0] == '@' && raw[1] && !sym(raw, "@."))
        (void)object_property(target, raw + 1);
    }
  }
}

typedef struct {
  char* rulepath;
} rule_rhs_context;

static bool apply_rule_rhs_transaction(object* shadow, void* data) {
  rule_rhs_context* context = (rule_rhs_context*)data;
  return context && context->rulepath &&
         apply_rule_rhs(shadow, context->rulepath);
}

static void evaluate_rule(object* target, char* rulepath) {
  if(!scan_rule_conditions(target, rulepath)) return;

  /* Preserve read-side observations for linked RHS references before entering
     the shadow, where property reads deliberately suppress external effects. */
  observe_rhs_references(target, rulepath);

  /* This is a nested transaction on the target's current transaction
     shadow. It is a savepoint for this one rule: a failed later RHS operation
     discards the rule's earlier RHS edits, while a successful rule merges into
     its parent shadow. Persistence and notification still happen only once,
     when ONN commits the outer evaluator transaction. */
  rule_rhs_context context = { .rulepath = rulepath };
  (void)object_transaction(target, apply_rule_rhs_transaction, &context);
}

static bool alerted_rule_targets_object(object* o) {
  char* uid = object_property(o, "UID");
  char* match = object_property(o, "Alerted:uid-match");
  return uid && match && !strcmp(uid, match);
}

bool evaluate_onr_rule(object* o, void* d) {

  /* A notifying rule is exposed temporarily as Alerted:. uid-match is the
     sole recipient guard; edit-target is ordinary data, not a delivery key. */
  if(object_property_contains(o, "Alerted:is", "rule") &&
     alerted_rule_targets_object(o)) {
    evaluate_rule(o, "Alerted:");
  }

  /* Locally attached/shared rules use exactly the same rule language. */
  uint16_t n = object_property_length(o, "Rules");
  for(uint16_t i = 1; i <= n; i++) {
    char* uid = object_property_get_n(o, "Rules", i);
    if(!is_uid(uid)) continue;
    char rulepath[MAX_PATH_LEN];
    snprintf(rulepath, sizeof(rulepath), "Rules:%u:", i);
    evaluate_rule(o, rulepath);
  }

  return true;
}
