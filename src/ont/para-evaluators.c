#include <stdint.h>
#include <string.h>

#include <onn.h>
#include <ont.h>
#include <onr.h>

#include "para-merge.h"


static bool para_intent_targets(object* o) {
  char* uid = object_property(o, "UID");
  char* target_uid = object_property(o, "Alerted:target-uid");
  return uid && target_uid && !strcmp(uid, target_uid) &&
         object_property_contains(o, "is", "para") &&
         object_property_contains(o, "Alerted:is", "para") &&
         object_property_contains(o, "Alerted:is", "edit") &&
         object_property_contains(o, "Alerted:is", "intent");
}

/* A paragraph intent is eligible while its declared base is at most one
   accepted paragraph edit behind. The merge is deliberately still required:
   the version window admits a concurrent request, not an unconditional write.

   Re-delivery after this intent was accepted sees the resulting paragraph as
   current, so the three-way merge is a no-op. Any subsequent text change moves
   ver-edit far enough ahead to make this old intent ineligible. */
static bool evaluate_para_edit_intent(object* o) {
  /* A device may hold a remote replica of this paragraph. Its local intent
     notification must not apply an edit before the authoritative device has
     received it. Only the owning device evaluates intents. */
  if(!para_intent_targets(o) || !object_is_local(o)) return true;

  char* intent_uid = object_property(o, "Alerted:UID");
  if(!is_uid(intent_uid)) return true;
  object* intent = onn_get_from_cache(intent_uid);
  if(!intent) return true;

  int32_t age = para_intent_version_age(o, intent);
  if(age < 0 || age > PARA_INTENT_MAX_AGE) return true;

  para_sequence_workspace* work = para_sequence_work();
  para_sequence* base = &work->base;
  para_sequence* desired = &work->desired;
  para_sequence* current = &work->current;
  para_sequence* merged = &work->merged;

  if(!para_sequence_from_property(base, intent, "base-text") ||
     !para_sequence_from_property(desired, intent, "text") ||
     !para_sequence_from_property(current, o, "text"))
    return true;

  para_merge_result result = para_sequence_merge3(base, desired, current, merged);
  if(result != PARA_MERGE_OK || para_sequence_equal(merged, current))
    return true;

  /* The paragraph request savepoint owns the complete edit finalisation.
     Text and edit-done are staged together here; the callback then advances
     ver-edit and clears the marker before any of this merges outward. */
  if(!object_property_set_values(o, "text", merged->words, merged->n) ||
     !object_property_set(o, "edit-done", "true"))
    return false;
  return true;
}

/* Semantic-version invariant:
   Every mutation of a paragraph's text must advance ver-edit in the same
   object transaction. The freshness window in para_intent_version_age()
   relies on this: a text writer that bypasses this finalisation path must
   maintain ver-edit itself, atomically with the text change. Never write
   paragraph text without also advancing its semantic edit version. */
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

static bool apply_para_requests_transaction(object* shadow, void* context){
  (void)context;
  if(!evaluate_para_edit_intent(shadow)) return false;
  if(object_property_contains(shadow, "edit-done", "true"))
    return finish_para_edit(shadow, 0);
  return true;
}

bool evaluate_para_requests(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;

  /* The evaluator dispatcher already owns an outer transaction. This nested
     transaction is the savepoint for the complete intent operation: applying
     text, advancing ver-edit and clearing edit-done must all succeed together.
     The savepoint merges into the dispatcher shadow, so ONN still commits,
     persists and notifies the paragraph only once. */
  return object_transaction(o, apply_para_requests_transaction, 0)!=
         OBJECT_TRANSACTION_FAILED;
}


static bool apply_para_rules_and_finish(object* shadow, void* context){
  if(!evaluate_onr_rule(shadow,context)) return false;
  if(object_property_contains(shadow,"edit-done","true"))
    return finish_para_edit(shadow,0);
  return true;
}

bool evaluate_para_rules(object* o, void* d) {
  if(!o || !object_property_contains(o,"is","para")) return true;

  /* ONR rules normally run directly on the evaluator shadow. Paragraphs need
     one additional savepoint so the rule RHS changes and their ver-edit
     finalisation either all merge or all roll back. This observing savepoint
     preserves the ONR engine's @reference subscriptions while its conditions
     and RHS references are read. Per-rule savepoints inside evaluate_onr_rule()
     remain ordinary side-effect-free savepoints. The paragraph is still
     persisted and notified only once by the enclosing evaluator transaction. */
  return object_transaction_observing(o,apply_para_rules_and_finish,d)!=
         OBJECT_TRANSACTION_FAILED;
}
