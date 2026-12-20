#include <limits.h>
#include <string.h>

#include <onn.h>
#include <ont.h>

#include "para-merge.h"

/* Keep sequence workspaces out of the embedded evaluator stack;
   para_sequence_merge3 uses static scratch too. */
static struct {
  para_sequence base, desired, current, merged;
} para_request_work;

static bool commit_para_sequence(object* shadow, void* context) {
  const para_sequence* merged = context;
  if(!object_property_set_values(shadow, "text", merged->words, merged->n))
    return false;
  /* The paragraph itself is the acknowledgement. Mark only a real change. */
  return object_property_set(shadow, "edit-done", "true");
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
   the paragraph advances base-text to the accepted state. This lets the same
   intent UID carry subsequent edits without a sender-side operation queue or
   a target-side acknowledgement ledger. */
static bool evaluate_para_edit_intent(object* o) {
  if(!para_intent_targets(o)) return true;

  char* intent_uid = object_property(o, "Alerted:UID");
  if(!is_uid(intent_uid)) return true;
  object* intent = onn_get_from_cache(intent_uid);
  if(!intent) return true;

  para_sequence* base = &para_request_work.base;
  para_sequence* desired = &para_request_work.desired;
  para_sequence* current = &para_request_work.current;
  para_sequence* merged = &para_request_work.merged;
  if(!para_sequence_from_property(base, intent, "base-text") ||
     !para_sequence_from_property(desired, intent, "text") ||
     !para_sequence_from_property(current, o, "text")) return true;

  if(para_sequence_merge3(base, desired, current, merged) != PARA_MERGE_OK)
    return true; /* a conflict leaves both target and intent base untouched */

  if(!para_sequence_equal(merged, current))
    (void)object_transaction(o, commit_para_sequence, merged);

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
  if(!o || !object_property_contains(o, "is", "para")) return true;
  (void)object_transaction(o, finish_para_edit, 0);
  return true;
}
