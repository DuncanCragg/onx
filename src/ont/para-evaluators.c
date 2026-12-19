#include <stdio.h>
#include <string.h>

#include <onn.h>
#include <ont.h>

#include "para-merge.h"

/* Keep sequence workspaces out of the embedded evaluator stack;
   para_sequence_merge3 uses static scratch too. */
static struct {
  para_sequence base, desired, current, merged;
  char text[MAX_OBJ_TEXT_LEN];
} para_request_work;

static bool para_sequence_from_property(para_sequence* seq, object* o,
                                        const char* path) {
  seq->n = object_property_length(o, (char*)path);
  if(seq->n > PARA_MERGE_MAX) return false;
  for(uint16_t i = 0; i < seq->n; i++) {
    char* word = object_property_get_n(o, (char*)path, i + 1);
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
  const char* at = wanted;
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

  char* text = para_request_work.text;
  if(!para_sequence_to_text(merged, text, sizeof(para_request_work.text))) return true;

  bool target_changes = !para_sequence_equal(merged, current);
  if(target_changes) {
    if(!object_property_set(o, "text", text[0]? text: 0) &&
       !para_property_matches_text(o, "text", text)) return true;
    /* The paragraph itself is the acknowledgement. Mark a real semantic
       change for the wrap-up evaluator; never write back into the intent. */
    object_property_set(o, "edit-done", "true");
  }
  return true;
}

bool evaluate_para_requests(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;
  return evaluate_para_edit_intent(o);
}

bool evaluate_para_wrapup(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;

  /* Older persisted paragraphs also acquire their initial semantic version
     the next time they pass through the evaluator chain. */
  if(!object_property(o, "ver-edit"))
    object_property_set(o, "ver-edit", "1");

  if(!object_property_contains(o, "edit-done", "true")) return true;

  int32_t version = object_property_int32(o, "ver-edit");
  if(version < 1) version = 1;
  if(!object_property_set_fmt(o, "ver-edit", "%ld", (long)version + 1))
    return false;

  /* edit-done is an evaluator-internal marker. Remove it before observers
     can receive the resulting paragraph state. */
  object_property_set(o, "edit-done", 0);
  return true;
}
