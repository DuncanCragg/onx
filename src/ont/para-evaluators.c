#include <stdint.h>
#include <string.h>

#include <onn.h>
#include <ont.h>

#include "para-merge.h"


static bool para_edit_targets(object* o) {
  char* uid = object_property(o, "UID");
  char* target_uid = object_property(o, "Alerted:target-uid");
  if(!uid || !target_uid || strcmp(uid, target_uid)) {
    return false;
  }
  if(!object_property_contains(o, "type", "para")) {
    return false;
  }
  if(!object_property_contains(o, "Alerted:type", "para")) {
    return false;
  }
  return object_property_contains(o, "Alerted:type", "edit");
}

static bool para_edit_is_authorised(object* o) {
  char* target_owner = object_get_owner(o);
  char* request_owner = object_property(o, "Alerted:Owner");
  if(!is_uid(target_owner) || !is_uid(request_owner)) {
    return false;
  }
  if(!strcmp(target_owner, request_owner)) {
    return true;
  }
  return object_property_contains(o, "type", "editable");
}

/* Apply a notifying paragraph intent to the locally owned paragraph. ONN
   forwards ALERTED notifications for remote targets through ONP, and its
   evaluator dispatcher rejects remote replicas. The declared base may be at
   most one accepted edit behind, but the three-way merge is still required:
   the version window admits concurrent requests, not unconditional writes.
   Re-delivery after acceptance is a no-op; later text changes make the old
   intent ineligible.

   Every accepted text change advances ver-edit in this evaluator transaction.
   Other text writers, including ONR rules, must advance ver-edit in their own
   transaction. If either update fails, returning false makes ONN discard this
   evaluator's transaction. */
bool evaluate_para_requests(object* o, void* d) {
  (void)d;
  if(!o || !para_edit_targets(o)) return true;
  if(!para_edit_is_authorised(o)) return true;

  /* Alerted is ONN's reference to the object that raised this evaluation.
     Read the intent through that path rather than resolving its UID via cache. */
  int32_t age = para_intent_version_age_at_path(o, "Alerted");
  if(age < 0 || age > PARA_INTENT_MAX_AGE) return true;

  para_sequence_workspace* work = para_sequence_work();
  para_sequence* base = &work->base;
  para_sequence* desired = &work->desired;
  para_sequence* current = &work->current;
  para_sequence* merged = &work->merged;

  if(!para_sequence_from_property(base, o, "Alerted:base-text")) return true;
  if(!para_sequence_from_property(desired, o, "Alerted:text")) return true;
  if(!para_sequence_from_property(current, o, "text")) return true;

  para_merge_result result = para_sequence_merge3(base, desired, current, merged);
  if(result != PARA_MERGE_OK || para_sequence_equal(merged, current)){
    return true;
  }

  object_edit_result edit=
    object_property_set_values(o, "text", merged->words, merged->n);
  if(edit == OBJECT_EDIT_FAILED) return false;
  if(edit == OBJECT_EDIT_UNCHANGED) return true;

  int32_t version = object_property_int32(o, "ver-edit");
  if(version < 1 || version == INT32_MAX) return false;
  return object_property_set_fmt(o, "ver-edit", "%ld", (long)(version+1))
         != OBJECT_EDIT_FAILED;
}
