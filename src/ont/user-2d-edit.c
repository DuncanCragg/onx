#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"
#include "para-merge.h"

#define EDIT_RULE_MAX_PROPS 8
#define PARA_INTENT_MAX_PROPS 8
#define EDIT_KEYPATH_LEN 48
#define EDIT_RULE_LEN 256

typedef struct {
  char* words[MAX_LIST_SIZE];
  uint16_t n;
} ui_words;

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

static bool para_words_to_property(object* o, char* key, const ui_words* words) {
  char text[MAX_OBJ_TEXT_LEN];
  size_t used = 0;
  text[0] = 0;
  for(uint16_t i = 0; i < words->n; i++) {
    size_t len = strlen(words->words[i]);
    size_t sep = i? 1: 0;
    if(used + sep + len + 1 > sizeof(text)) return false;
    if(sep) text[used++] = ' ';
    memcpy(text + used, words->words[i], len);
    used += len;
    text[used] = 0;
  }
  if(object_property_set(o, key, text[0]? text: 0)) return true;
  if(object_property_length(o, key) != words->n) return false;
  for(uint16_t i = 0; i < words->n; i++) {
    char* have = object_property_get_n(o, key, i + 1);
    if(!have || strcmp(have, words->words[i])) return false;
  }
  return true;
}

typedef enum {
  PARA_SET_TEXT,
  PARA_PREPEND_TEXT,
  PARA_APPEND_TEXT,
  PARA_INSERT_TEXT,
  PARA_DELETE_TEXT,
  PARA_DELETE_EXPECTING_TEXT
} para_text_operation;

static bool para_words_from_text(ui_words* words, const char* text,
                                 char* storage, size_t storage_size) {
  if(!edit_format(storage, storage_size, "%s", text? text: "")) return false;
  words->n = 0;
  char* save = 0;
  for(char* token = strtok_r(storage, " ", &save); token;
      token = strtok_r(0, " ", &save)) {
    if(words->n == MAX_LIST_SIZE) return false;
    words->words[words->n++] = token;
  }
  return true;
}

static bool para_words_append(ui_words* to, const ui_words* from,
                              uint16_t start, uint16_t count) {
  if((uint32_t)to->n + count > MAX_LIST_SIZE || start + count > from->n)
    return false;
  for(uint16_t i = 0; i < count; i++) to->words[to->n++] = from->words[start + i];
  return true;
}

static bool para_words_append_property(ui_words* to, object* from,
                                       uint16_t start, uint16_t count) {
  if((uint32_t)to->n + count > MAX_LIST_SIZE ||
     (uint32_t)start + count > object_property_length(from, "text")) return false;
  for(uint16_t i = 0; i < count; i++) {
    char* word = object_property_get_n(from, "text", start + i + 1);
    if(!word) return false;
    to->words[to->n++] = word;
  }
  return true;
}

/* Paragraph editing changes the desired sequence directly. No ONR keypaths or
   rule expressions are constructed for semantic paragraph requests. */
static bool para_apply_ui_edit(object* request, para_text_operation operation,
                               uint16_t index, const char* value,
                               const char* expected) {
  ui_words incoming = {0}, result = {0};
  char incoming_storage[EDIT_RULE_LEN];
  uint16_t current_n = object_property_length(request, "text");

  if((operation == PARA_SET_TEXT || operation == PARA_PREPEND_TEXT ||
      operation == PARA_APPEND_TEXT || operation == PARA_INSERT_TEXT ||
      operation == PARA_DELETE_EXPECTING_TEXT) &&
     !para_words_from_text(&incoming,
       operation == PARA_DELETE_EXPECTING_TEXT? expected: value,
       incoming_storage, sizeof(incoming_storage))) return false;

  switch(operation) {
    case PARA_SET_TEXT:
      if(!para_words_append(&result, &incoming, 0, incoming.n)) return false;
      break;

    case PARA_PREPEND_TEXT:
      if(!para_words_append(&result, &incoming, 0, incoming.n) ||
         !para_words_append_property(&result, request, 0, current_n)) return false;
      break;

    case PARA_APPEND_TEXT:
      if(!para_words_append_property(&result, request, 0, current_n) ||
         !para_words_append(&result, &incoming, 0, incoming.n)) return false;
      break;

    case PARA_INSERT_TEXT: {
      uint16_t at = index? index - 1: 0;
      if(at > current_n) at = current_n;
      if(!para_words_append_property(&result, request, 0, at) ||
         !para_words_append(&result, &incoming, 0, incoming.n) ||
         !para_words_append_property(&result, request, at, current_n - at)) return false;
      break;
    }

    case PARA_DELETE_TEXT: {
      if(!index) break; /* index zero deletes the whole sequence */
      if(index > current_n) return false;
      uint16_t at = index - 1;
      if(!para_words_append_property(&result, request, 0, at) ||
         !para_words_append_property(&result, request, at + 1,
                                    current_n - at - 1)) return false;
      break;
    }

    case PARA_DELETE_EXPECTING_TEXT: {
      if(!index || index > current_n || !incoming.n ||
         index - 1 + incoming.n > current_n) return false;
      uint16_t at = index - 1;
      for(uint16_t i = 0; i < incoming.n; i++) {
        char* have = object_property_get_n(request, "text", at + i + 1);
        if(!have || strcmp(have, incoming.words[i])) return false;
      }
      if(!para_words_append_property(&result, request, 0, at) ||
         !para_words_append_property(&result, request, at + incoming.n,
                                    current_n - at - incoming.n)) return false;
      break;
    }
  }

  return para_words_to_property(request, "text", &result);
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

static bool para_sequence_equal_properties(object* o, const char* a, const char* b) {
  uint16_t na = object_property_length(o, (char*)a);
  uint16_t nb = object_property_length(o, (char*)b);
  if(na != nb) return false;
  for(uint16_t i = 1; i <= na; i++) {
    char* av = object_property_get_n(o, (char*)a, i);
    char* bv = object_property_get_n(o, (char*)b, i);
    if(!av || !bv || strcmp(av, bv)) return false;
  }
  return true;
}

static bool para_sequences_equal_between(object* a, const char* a_key,
                                         object* b, const char* b_key) {
  uint16_t na = object_property_length(a, (char*)a_key);
  uint16_t nb = object_property_length(b, (char*)b_key);
  if(na != nb) return false;
  for(uint16_t i = 1; i <= na; i++) {
    char* av = object_property_get_n(a, (char*)a_key, i);
    char* bv = object_property_get_n(b, (char*)b_key, i);
    if(!av || !bv || strcmp(av, bv)) return false;
  }
  return true;
}

static bool para_copy_property_sequence(object* from, const char* from_key,
                                        object* to, const char* to_key) {
  char text[MAX_OBJ_TEXT_LEN];
  size_t used = 0;
  uint16_t n = object_property_length(from, (char*)from_key);
  text[0] = 0;
  for(uint16_t i = 1; i <= n; i++) {
    char* word = object_property_get_n(from, (char*)from_key, i);
    if(!word) return false;
    size_t len = strlen(word), sep = i > 1? 1: 0;
    if(used + sep + len + 1 > sizeof(text)) return false;
    if(sep) text[used++] = ' ';
    memcpy(text + used, word, len);
    used += len;
    text[used] = 0;
  }
  if(object_property_set(to, (char*)to_key, text[0]? text: 0)) return true;
  return para_sequences_equal_between(from, from_key, to, to_key);
}

static bool para_reset_base(object* request, object* target, char* target_uid) {
  if(!para_copy_property_sequence(target, "text", request, "base-text")) return false;
  if(!para_copy_property_sequence(target, "text", request, "text")) return false;
  char* version = object_property(target, "ver-edit");
  if(!version) version = "1";
  if(!object_property_set(request, "base-ver-edit", version)) {
    char* have = object_property(request, "base-ver-edit");
    if(!have || strcmp(have, version)) return false;
  }
  return object_property_set(request, "target-uid", target_uid) ||
         (object_property(request, "target-uid") &&
          !strcmp(object_property(request, "target-uid"), target_uid));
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


#define PARA_INTENT_RETRY_MS 2000

static struct {
  para_sequence base, desired, current, merged;
  char current_text[MAX_OBJ_TEXT_LEN];
  char merged_text[MAX_OBJ_TEXT_LEN];
} para_intent_work;

static char para_retry_target_uid[MAX_UID_LEN];
static char para_retry_target_version[32];
static uint32_t para_retry_at_ms;

static bool para_sequence_from_property(para_sequence* seq, object* o,
                                        const char* key) {
  seq->n = object_property_length(o, (char*)key);
  if(seq->n > PARA_MERGE_MAX) return false;
  for(uint16_t i = 0; i < seq->n; i++) {
    char* word = object_property_get_n(o, (char*)key, i + 1);
    if(!word) return false;
    seq->words[i] = word;
  }
  return true;
}

static bool para_sequence_to_text(const para_sequence* seq, char* out,
                                  size_t out_size) {
  size_t used = 0;
  if(!out_size) return false;
  out[0] = 0;
  for(uint16_t i = 0; i < seq->n; i++) {
    const char* word = seq->words[i];
    size_t len = strlen(word), sep = i? 1: 0;
    if(used + sep + len + 1 > out_size) return false;
    if(sep) out[used++] = ' ';
    memcpy(out + used, word, len);
    used += len;
    out[used] = 0;
  }
  return true;
}

static bool para_property_matches_text(object* o, const char* key,
                                        const char* wanted) {
  uint16_t n = object_property_length(o, (char*)key);
  const char* at = wanted? wanted: "";
  for(uint16_t i = 1; i <= n; i++) {
    char* have = object_property_get_n(o, (char*)key, i);
    if(!have || !*at) return false;
    const char* end = strchr(at, ' ');
    size_t len = end? (size_t)(end - at): strlen(at);
    if(strlen(have) != len || strncmp(have, at, len)) return false;
    at = end? end + 1: at + len;
  }
  return !*at;
}

static bool para_set_property_text(object* o, const char* key,
                                   const char* text) {
  if(object_property_set(o, (char*)key, (char*)(text && *text? text: 0)))
    return true;
  return para_property_matches_text(o, key, text);
}

static bool para_retry_due(char* target_uid, const char* target_version) {
  uint32_t now = (uint32_t)time_ms();
  if(strcmp(para_retry_target_uid, target_uid) ||
     strcmp(para_retry_target_version, target_version))
    return true;
  return (uint32_t)(now - para_retry_at_ms) >= PARA_INTENT_RETRY_MS;
}

static void para_retry_record(char* target_uid, const char* target_version) {
  snprintf(para_retry_target_uid, sizeof(para_retry_target_uid), "%s", target_uid);
  snprintf(para_retry_target_version, sizeof(para_retry_target_version), "%s",
           target_version);
  para_retry_at_ms = (uint32_t)time_ms();
}

static void para_request_begin_update(object* request, char* target_uid) {
  if(object_property_contains(request, "Notifying", target_uid))
    object_property_remove(request, "Notifying", target_uid);
}

static void para_request_restore_pending_notify(object* request,
                                                char* target_uid) {
  if(!para_sequence_equal_properties(request, "base-text", "text") &&
     !object_property_contains(request, "Notifying", target_uid))
    object_property_add(request, "Notifying", target_uid);
}

static bool para_request_send(object* request, char* target_uid,
                              const char* target_version) {
  uint32_t ping = (uint32_t)object_property_int32(request, "onr-ping") + 1;
  if(!ping) ping = 1;
  if(!object_property_set_fmt(request, "onr-ping", "%lu", (unsigned long)ping))
    return false;
  if(!object_property_add(request, "Notifying", target_uid) &&
     !object_property_contains(request, "Notifying", target_uid)) return false;
  para_retry_record(target_uid, target_version);
  return true;
}

static bool para_request_finish_update(object* request, char* target_uid,
                                       object* target) {
  if(para_sequence_equal_properties(request, "base-text", "text")) {
    para_request_begin_update(request, target_uid);
    return true;
  }
  char* version = object_property(target, "ver-edit");
  if(!version) version = "1";
  return para_request_send(request, target_uid, version);
}

/* Reconcile the UI-owned intent against the paragraph currently visible here.
   The paragraph is the acknowledgement: a satisfied merge retires the local
   pending state; otherwise the intent is rebased and, when requested, pinged. */
static bool para_reconcile_intent(char* target_uid, object* target,
                                  object* request, bool send) {
  if(!target_uid || !target || !request ||
     !object_property(request, "base-ver-edit")) return true;

  para_sequence* base = &para_intent_work.base;
  para_sequence* desired = &para_intent_work.desired;
  para_sequence* current = &para_intent_work.current;
  para_sequence* merged = &para_intent_work.merged;
  if(!para_sequence_from_property(base, request, "base-text") ||
     !para_sequence_from_property(desired, request, "text") ||
     !para_sequence_from_property(current, target, "text")) return true;

  para_merge_result result = para_sequence_merge3(base, desired, current, merged);
  char* version = object_property(target, "ver-edit");
  if(!version) version = "1";

  if(!para_sequence_to_text(current, para_intent_work.current_text,
                            sizeof(para_intent_work.current_text))) return true;

  if(result == PARA_MERGE_OK && para_sequence_equal(merged, current)) {
    /* The visible paragraph already evidences the requested change. Retire
       the local intent and its subscription; no acknowledgement travels back. */
    para_request_begin_update(request, target_uid);
    if(!para_set_property_text(request, "base-text",
                               para_intent_work.current_text) ||
       !para_set_property_text(request, "text", para_intent_work.current_text) ||
       !set_or_same(request, "base-ver-edit", version)) {
      para_request_restore_pending_notify(request, target_uid);
      return true;
    }
    return false;
  }

  if(result == PARA_MERGE_OK && !para_sequence_equal(base, current)) {
    /* Preserve the user's edit while moving its base to the newly visible
       paragraph. Serialize both sequences before changing the old base: the
       merged words may still point into that base's property storage. */
    if(!para_sequence_to_text(merged, para_intent_work.merged_text,
                              sizeof(para_intent_work.merged_text))) return true;
    para_request_begin_update(request, target_uid);
    if(!para_set_property_text(request, "base-text",
                               para_intent_work.current_text) ||
       !para_set_property_text(request, "text", para_intent_work.merged_text) ||
       !set_or_same(request, "base-ver-edit", version)) {
      para_request_restore_pending_notify(request, target_uid);
      return true;
    }
    if(send && !para_request_send(request, target_uid, version))
      para_request_restore_pending_notify(request, target_uid);
    return true;
  }

  if(send && para_retry_due(target_uid, version)) {
    /* No paragraph evidence yet (lost request or unresolved conflict).
       Re-ping at a bounded rate, or immediately when the visible version moves. */
    para_request_begin_update(request, target_uid);
    if(!para_request_send(request, target_uid, version))
      para_request_restore_pending_notify(request, target_uid);
  }
  return true;
}

static bool generic_edit_rule_type(object* target, char* out, size_t out_size) {
  /* The first is-token is the target's primary object type. The ONR matcher
     treats the rule's type tokens as a subset of the target's is tokens. */
  char* type = object_property_get_n(target, "is", 1);
  return type && edit_format(out, out_size, "%s edit rule", type);
}

static void submit_generic_edit(char* target_uid, object* target,
                                char* keypath, char* operation) {
  char type[EDIT_KEYPATH_LEN];
  if(!generic_edit_rule_type(target, type, sizeof(type))) return;
  object* request = response_for(target_uid, "edit-rule-", type,
                                 EDIT_RULE_MAX_PROPS, true);
  if(!request) return;

  if(object_property_contains(request, "Notifying", target_uid))
    object_property_remove(request, "Notifying", target_uid);

  char* primary_type = object_property_get_n(target, "is", 1);
  if(!object_property_set(request, "is", type) &&
     (!primary_type || !object_property_contains(request, "is", primary_type) ||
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

static bool is_para_text_target(char* target_uid, const char* key,
                                object** target_out) {
  if(!target_uid || !key || strcmp(key, "text")) return false;
  object* target = onn_get_from_cache(target_uid);
  if(target_out) *target_out = target;
  return target && object_property_contains(target, "is", "para");
}

static void submit_para_edit(char* target_uid, object* target,
                             para_text_operation operation, uint16_t index,
                             const char* value, const char* expected) {
  object* request = response_for(target_uid, "para-edit-intent-",
                                 "para edit intent", PARA_INTENT_MAX_PROPS, true);
  if(!request) return;

  para_reconcile_intent(target_uid, target, request, false);
  para_request_begin_update(request, target_uid);
  bool fresh = !object_property(request, "base-ver-edit") ||
               para_sequence_equal_properties(request, "base-text", "text");
  if(fresh && !para_reset_base(request, target, target_uid)) {
    para_request_restore_pending_notify(request, target_uid);
    return;
  }
  if(!para_apply_ui_edit(request, operation, index, value, expected)) {
    para_request_restore_pending_notify(request, target_uid);
    return;
  }

  if(!para_request_finish_update(request, target_uid, target))
    para_request_restore_pending_notify(request, target_uid);
}

static void submit_edit_rule(char* target_uid, char* keypath, char* operation) {
  object* target = onn_get_from_cache(target_uid);
  if(target) submit_generic_edit(target_uid, target, keypath, operation);
}

void edit_set(char* target_uid, char* key, char* val) {
  if(!target_uid || !key || !val) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_SET_TEXT, 0, val, 0);
    return;
  }
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s", escaped)) return;
  submit_edit_rule(target_uid, key, rule);
}

void edit_set_int(char* target_uid, char* key, int val) {
  char number[16];
  snprintf(number, sizeof(number), "%d", val);
  edit_set(target_uid, key, number);
}

void edit_list_prepend(char* target_uid, char* key, char* val) {
  if(!target_uid || !key || !val) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_PREPEND_TEXT, 0, val, 0);
    return;
  }
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s @.", escaped)) return;
  submit_edit_rule(target_uid, key, rule);
}

void edit_list_append(char* target_uid, char* key, char* val) {
  if(!target_uid || !key || !val) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_APPEND_TEXT, 0, val, 0);
    return;
  }
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> @. %s", escaped)) return;
  submit_edit_rule(target_uid, key, rule);
}

void edit_list_insert(char* target_uid, char* key, uint16_t index, char* val) {
  if(!target_uid || !key || !val) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_INSERT_TEXT, index, val, 0);
    return;
  }
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(val, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "=> %s @.", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, keypath, rule);
}

void edit_delete(char* target_uid, char* key, uint16_t index) {
  if(!target_uid || !key) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_DELETE_TEXT, index, 0, 0);
    return;
  }
  char keypath[EDIT_KEYPATH_LEN];
  if(!edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, keypath, "=>");
}

void edit_delete_expecting(char* target_uid, char* key, uint16_t index, char* expected) {
  if(!target_uid || !key || !expected) return;
  object* target = 0;
  if(is_para_text_target(target_uid, key, &target)) {
    submit_para_edit(target_uid, target, PARA_DELETE_EXPECTING_TEXT,
                     index, 0, expected);
    return;
  }
  char escaped[EDIT_RULE_LEN], rule[EDIT_RULE_LEN], keypath[EDIT_KEYPATH_LEN];
  if(!edit_escape_tokens(expected, escaped, sizeof(escaped)) ||
     !edit_format(rule, sizeof(rule), "%s =>", escaped) ||
     !edit_keypath(keypath, key, index)) return;
  submit_edit_rule(target_uid, keypath, rule);
}

static object* paragraph_request(char* target_uid) {
  return response_for(target_uid, "para-edit-intent-", "para edit intent",
                      PARA_INTENT_MAX_PROPS, false);
}

uint32_t edit_pending_stamp(char* target_uid) {
  object* request = target_uid? paragraph_request(target_uid): 0;
  return request? (uint32_t)object_property_int32(request, "Ver"): 0;
}

static para_text_view the_para_view;

para_text_view* para_text_view_of(char* path) {
  char* target_uid = object_property(user, path);
  object* request = target_uid? paragraph_request(target_uid): 0;
  object* target = target_uid? onn_get_from_cache(target_uid): 0;
  if(request && target) para_reconcile_intent(target_uid, target, request, true);
  bool pending = request &&
                 !para_sequence_equal_properties(request, "base-text", "text");
  uint16_t n = pending? object_property_length(request, "text"):
                       object_pathpair_length(user, path, "text");
  if(n > PARA_VIEW_MAX) n = PARA_VIEW_MAX;
  the_para_view.n = n;
  the_para_view.logical = n;
  the_para_view.pending = pending;
  return &the_para_view;
}

char* para_text_view_word(para_text_view* view, char* path, uint16_t index) {
  if(!view || !index || index > view->n) return 0;
  if(view->pending) {
    char* target_uid = object_property(user, path);
    object* request = target_uid? paragraph_request(target_uid): 0;
    return request? object_property_get_n(request, "text", index): 0;
  }
  return object_pathpair_get_n(user, path, "text", index);
}

char* para_text_view_logical_word(para_text_view* view, char* path,
                                  uint16_t index) {
  return para_text_view_word(view, path, index);
}
