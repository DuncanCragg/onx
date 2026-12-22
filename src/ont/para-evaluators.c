#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <onn.h>
#include <ont.h>

#include "para-merge.h"

/* Keep sequence workspaces out of the embedded evaluator stack;
   para_sequence_merge3 uses static scratch too. */
static struct {
  para_sequence base, desired, current, merged;
} para_request_work;

typedef struct {
  const para_sequence* merged;
  bool apply_text;
  char* receipt_path;
  char* receipt_value;
} para_intent_commit;

static bool commit_para_intent(object* shadow, void* context) {
  const para_intent_commit* update = context;
  if(update->apply_text &&
     (!object_property_set_values(shadow, "text",
                                  update->merged->words, update->merged->n) ||
      !object_property_set(shadow, "edit-done", "true")))
    return false;
  return object_property_set(shadow, update->receipt_path,
                             update->receipt_value);
}

static void record_para_intent(object* target, para_sequence* merged,
                               bool apply_text, char* receipt_path,
                               char* fingerprint, const char* status) {
  char receipt_value[48];
  int n = snprintf(receipt_value, sizeof(receipt_value),
                   "%s %s", fingerprint, status);
  if(n < 0 || (size_t)n >= sizeof(receipt_value)) return;

  para_intent_commit update = {
    .merged = merged,
    .apply_text = apply_text,
    .receipt_path = receipt_path,
    .receipt_value = receipt_value
  };
  (void)object_transaction(target, commit_para_intent, &update);
}

static bool para_intent_targets(object* o) {
  char* uid = object_property(o, "UID");
  char* target_uid = object_property(o, "Alerted:target-uid");
  return uid && target_uid && !strcmp(uid, target_uid) &&
         object_property_contains(o, "is", "para") &&
         object_property_contains(o, "Alerted:is", "para") &&
         object_property_contains(o, "Alerted:is", "edit") &&
         object_property_contains(o, "Alerted:is", "intent");
}

/* A para edit intent is a mutable semantic request. Its base-text is a
   checkpoint, not an immutable historical snapshot: after a successful merge
   the origin advances its own base. The target records the last content
   fingerprint per intent UID, so notification pings cannot replay an
   already-accepted or already-rejected version of the request. */
static bool evaluate_para_edit_intent(object* o) {
  if(!para_intent_targets(o)) return true;

  char* intent_uid = object_property(o, "Alerted:UID");
  if(!is_uid(intent_uid)) return true;
  object* intent = onn_get_from_cache(intent_uid);
  if(!intent) return true;

  char fingerprint[17];
  snprintf(fingerprint, sizeof(fingerprint), "%016llx",
           (unsigned long long)para_intent_fingerprint(intent));

  char receipt_path[MAX_PATH_LEN];
  if(!para_intent_receipt_path(intent_uid, receipt_path, sizeof(receipt_path)))
    return true;

  char* previous_receipt = object_property_peek(o, receipt_path);
  if(previous_receipt && strlen(previous_receipt) > 16 &&
     previous_receipt[16] == ' ' &&
     !strncmp(previous_receipt, fingerprint, 16))
    return true; /* duplicate delivery, including transport-only re-pings */

  para_sequence* base = &para_request_work.base;
  para_sequence* desired = &para_request_work.desired;
  para_sequence* current = &para_request_work.current;
  para_sequence* merged = &para_request_work.merged;

  if(!para_sequence_from_property(base, intent, "base-text") ||
     !para_sequence_from_property(desired, intent, "text") ||
     !para_sequence_from_property(current, o, "text")) {
    record_para_intent(o, merged, false, receipt_path, fingerprint, "limit");
    return true;
  }

  para_merge_result result = para_sequence_merge3(base, desired, current, merged);
  if(result == PARA_MERGE_CONFLICT) {
    record_para_intent(o, merged, false, receipt_path, fingerprint, "conflict");
    return true;
  }
  if(result == PARA_MERGE_LIMIT) {
    record_para_intent(o, merged, false, receipt_path, fingerprint, "limit");
    return true;
  }

  bool changed = !para_sequence_equal(merged, current);
  record_para_intent(o, merged, changed, receipt_path, fingerprint, "accepted");
  return true;
}

bool evaluate_para_requests(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;
  return evaluate_para_edit_intent(o);
}

static bool finish_para_edit(object* shadow, void* context) {
  (void)context;
  bool edit_done = object_property_contains(shadow, "edit-done", "true");
  int32_t version = object_property_int32(shadow, "ver-edit");
  if(version < 1) version = 1;
  if(edit_done) {
    if(version == INT32_MAX) return false;
    version++;
  }
  if(!object_property_set_fmt(shadow, "ver-edit", "%ld", (long)version))
    return false;
  if(edit_done && !object_property_set(shadow, "edit-done", 0))
    return false;
  return true;
}

bool evaluate_para_wrapup(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para") ||
     !object_property_contains(o, "edit-done", "true")) return true;
  (void)object_transaction(o, finish_para_edit, 0);
  return true;
}
