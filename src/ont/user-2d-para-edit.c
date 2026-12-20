#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"
#include "para-merge.h"

#define EDIT_RULE_LEN 256

typedef enum {
  PARA_SET_TEXT,
  PARA_PREPEND_TEXT,
  PARA_APPEND_TEXT,
  PARA_INSERT_TEXT,
  PARA_DELETE_TEXT,
  PARA_DELETE_EXPECTING_TEXT
} para_text_operation;

static bool para_sequence_from_text(para_sequence* sequence, const char* text,
                                    char* storage, size_t storage_size) {
  if(!sequence || !vsnprintf_ok(storage, storage_size, "%s", text? text: ""))
    return false;
  sequence->n = 0;
  char* save = 0;
  for(char* token = strtok_r(storage, " \t\n\r\f\v", &save); token;
      token = strtok_r(0, " \t\n\r\f\v", &save)) {
    if(sequence->n == PARA_MERGE_MAX) return false;
    sequence->words[sequence->n++] = token;
  }
  return true;
}

static bool para_sequence_append(para_sequence* to, const para_sequence* from,
                                 uint16_t start, uint16_t count) {
  if((uint32_t)start + count > from->n ||
     (uint32_t)to->n + count > PARA_MERGE_MAX) return false;
  for(uint16_t i = 0; i < count; i++)
    to->words[to->n++] = from->words[start + i];
  return true;
}

/* Paragraph editing changes the desired sequence directly. No ONR keypaths or
   rule expressions are constructed for semantic paragraph requests. */
static bool para_apply_ui_edit(object* request, para_text_operation operation,
                               uint16_t index, const char* value,
                               const char* expected) {
  para_sequence current = {0}, incoming = {0}, result = {0};
  char incoming_storage[EDIT_RULE_LEN];
  if(!para_sequence_from_property(&current, request, "text")) return false;

  if((operation == PARA_SET_TEXT || operation == PARA_PREPEND_TEXT ||
      operation == PARA_APPEND_TEXT || operation == PARA_INSERT_TEXT ||
      operation == PARA_DELETE_EXPECTING_TEXT) &&
     !para_sequence_from_text(&incoming,
       operation == PARA_DELETE_EXPECTING_TEXT? expected: value,
       incoming_storage, sizeof(incoming_storage))) return false;

  switch(operation) {
    case PARA_SET_TEXT:
      if(!para_sequence_append(&result, &incoming, 0, incoming.n)) return false;
      break;

    case PARA_PREPEND_TEXT:
      if(!para_sequence_append(&result, &incoming, 0, incoming.n) ||
         !para_sequence_append(&result, &current, 0, current.n)) return false;
      break;

    case PARA_APPEND_TEXT:
      if(!para_sequence_append(&result, &current, 0, current.n) ||
         !para_sequence_append(&result, &incoming, 0, incoming.n)) return false;
      break;

    case PARA_INSERT_TEXT: {
      uint16_t at = index? index - 1: 0;
      if(at > current.n) at = current.n;
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &incoming, 0, incoming.n) ||
         !para_sequence_append(&result, &current, at, current.n - at)) return false;
      break;
    }

    case PARA_DELETE_TEXT: {
      if(!index) break; /* index zero deletes the whole sequence */
      if(index > current.n) return false;
      uint16_t at = index - 1;
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &current, at + 1,
                               current.n - at - 1)) return false;
      break;
    }

    case PARA_DELETE_EXPECTING_TEXT: {
      if(!index || index > current.n || !incoming.n ||
         (uint32_t)index - 1 + incoming.n > current.n) return false;
      uint16_t at = index - 1;
      for(uint16_t i = 0; i < incoming.n; i++)
        if(strcmp(current.words[at + i], incoming.words[i])) return false;
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &current, at + incoming.n,
                               current.n - at - incoming.n)) return false;
      break;
    }
  }

  return object_property_set_values(request, "text", result.words, result.n);
}

typedef struct {
  const para_sequence* text;
  const char* version;
  const char* target_uid;
} para_reset_context;

static bool reset_para_intent(object* shadow, void* context) {
  const para_reset_context* reset = context;
  return object_property_set_values(shadow, "base-text",
                                    reset->text->words, reset->text->n) &&
         object_property_set_values(shadow, "text",
                                    reset->text->words, reset->text->n) &&
         object_property_set(shadow, "base-ver-edit", (char*)reset->version) &&
         object_property_set(shadow, "target-uid", (char*)reset->target_uid);
}

static bool para_reset_base(object* request, object* target, char* target_uid) {
  para_sequence text = {0};
  if(!para_sequence_from_property(&text, target, "text")) return false;
  char* version = object_property(target, "ver-edit");
  if(!version) version = "1";
  para_reset_context reset = { &text, version, target_uid };
  return object_transaction(request, reset_para_intent, &reset) !=
         OBJECT_TRANSACTION_FAILED;
}

#define PARA_INTENT_RETRY_MS 2000

static struct {
  para_sequence base, desired, current, merged;
} para_intent_work;

static char para_retry_target_uid[MAX_UID_LEN];
static char para_retry_target_version[32];
static uint32_t para_retry_at_ms;

typedef struct {
  const para_sequence* base;
  const para_sequence* desired;
  const char* version;
} para_intent_update;

static bool update_para_intent(object* shadow, void* context) {
  const para_intent_update* update = context;
  return object_property_set_values(shadow, "base-text",
                                    update->base->words, update->base->n) &&
         object_property_set_values(shadow, "text",
                                    update->desired->words, update->desired->n) &&
         object_property_set(shadow, "base-ver-edit", (char*)update->version);
}

static bool para_update_intent(object* request, const para_sequence* base,
                               const para_sequence* desired,
                               const char* version) {
  para_intent_update update = { base, desired, version };
  return object_transaction(request, update_para_intent, &update) !=
         OBJECT_TRANSACTION_FAILED;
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

static void para_request_send(object* request, char* target_uid,
                              const char* target_version) {
  uint32_t ping = (uint32_t)object_property_int32(request, "notify-ping") + 1;
  if(!ping) ping = 1;
  if(!object_property_set_fmt(request, "notify-ping", "%lu", (unsigned long)ping))
    return;
  para_retry_record(target_uid, target_version);
}

static void para_request_finish_update(object* request, char* target_uid,
                                       object* target) {
  if(object_property_sequences_equal(request, "base-text", "text")) return;
  char* version = object_property(target, "ver-edit");
  if(!version) version = "1";
  para_request_send(request, target_uid, version);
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

  if(result == PARA_MERGE_OK && para_sequence_equal(merged, current)) {
    /* The visible paragraph evidences the requested change. Retire the
       pending edit but retain the subscription for later edits on this UID. */
    if(!para_update_intent(request, current, current, version)) return true;
    return false;
  }

  if(result == PARA_MERGE_OK && !para_sequence_equal(base, current)) {
    /* Preserve the user's edit while advancing its base to the visible state. */
    if(!para_update_intent(request, current, merged, version)) return true;
    if(send) para_request_send(request, target_uid, version);
    return true;
  }

  if(send && para_retry_due(target_uid, version)) {
    /* No paragraph evidence yet (lost request or unresolved conflict).
       Re-ping at a bounded rate, or immediately when the visible version moves. */
    para_request_send(request, target_uid, version);
  }
  return true;
}

static void submit_para_edit(char* target_uid,
                             para_text_operation operation, uint16_t index,
                             const char* value, const char* expected) {

  object* target = target_uid? onn_get_from_cache(target_uid): 0;
  if(!target) return;
  object* request = get_or_make_response_for(target_uid,
                                            "para-edit-intent-",
                                            "para edit intent",
                                             true);
  if(!request) return;

  para_reconcile_intent(target_uid, target, request, false);

  bool fresh = !object_property(request, "base-ver-edit") ||
               object_property_sequences_equal(request, "base-text", "text");
  if(fresh && !para_reset_base(request, target, target_uid)) return;
  if(!para_apply_ui_edit(request, operation, index, value, expected)) return;

  para_request_finish_update(request, target_uid, target);
}

void para_edit_set(char* target_uid, char* val) {
  if(!target_uid || !val) return;
  submit_para_edit(target_uid, PARA_SET_TEXT, 0, val, 0);
}

void para_edit_prepend(char* target_uid, char* val) {
  if(!target_uid || !val) return;
  submit_para_edit(target_uid, PARA_PREPEND_TEXT, 0, val, 0);
}

void para_edit_append(char* target_uid, char* val) {
  if(!target_uid || !val) return;
  submit_para_edit(target_uid, PARA_APPEND_TEXT, 0, val, 0);
}

void para_edit_insert(char* target_uid, uint16_t index, char* val) {
  if(!target_uid || !val) return;
  submit_para_edit(target_uid, PARA_INSERT_TEXT, index, val, 0);
}

void para_edit_delete_at(char* target_uid, uint16_t index) {
  if(!target_uid) return;
  submit_para_edit(target_uid, PARA_DELETE_TEXT, index, 0, 0);
}

void para_edit_delete_this(char* target_uid, uint16_t index, char* val) {
  if(!target_uid || !val) return;
  submit_para_edit(target_uid, PARA_DELETE_EXPECTING_TEXT, index, 0, val);
}

object* para_edit_intent_for(char* target_uid) {
  return get_or_make_response_for(target_uid,
                                 "para-edit-intent-",
                                 "para edit intent",
                                  false);
}

static para_text_view the_para_view;

para_text_view* para_text_view_of(char* path) {
  char* target_uid = object_property(user, path);
  object* request = target_uid? para_edit_intent_for(target_uid): 0;
  object* target = target_uid? onn_get_from_cache(target_uid): 0;
  if(request && target) para_reconcile_intent(target_uid, target, request, true);
  bool pending = request &&
                 !object_property_sequences_equal(request, "base-text", "text");
  uint16_t n = pending? object_property_length(request, "text"):
                        object_pathpair_length(user, path, "text");
  if(n > PARA_VIEW_MAX) n = PARA_VIEW_MAX;
  the_para_view.n = n;
  the_para_view.pending = pending;
  return &the_para_view;
}

char* para_text_view_word(para_text_view* view, char* path, uint16_t index) {
  if(!view || !index || index > view->n) return 0;
  if(view->pending) {
    char* target_uid = object_property(user, path);
    object* request = target_uid? para_edit_intent_for(target_uid): 0;
    return request? object_property_get_n(request, "text", index): 0;
  }
  return object_pathpair_get_n(user, path, "text", index);
}
