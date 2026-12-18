#include <string.h>

#include <onn.h>
#include <ont.h>

/* Paragraph semantic edit versions are deliberately independent of ONN's
   general Ver metadata, which can change for unrelated reasons. An edit rule
   carries ver-edit as an ordinary LHS condition and sets edit-done on success.
   This begin/wrap-up pair makes that signal paragraph-specific rather than
   adding special behaviour to the generic ONR rule engine. */
bool evaluate_para_begin(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;

  /* Older persisted paragraphs may not have acquired an edit version yet. */
  if(!object_property(o, "ver-edit"))
    object_property_set(o, "ver-edit", "1");

  return true;
}

bool evaluate_para_wrapup(object* o, void* d) {
  if(!o || !object_property_contains(o, "is", "para")) return true;
  if(!object_property_is(o, "edit-done", "true")) return true;

  int32_t version = object_property_int32(o, "ver-edit");
  if(version < 1) version = 1;

  /* Leave the marker in place if the version update fails, so a later
     evaluator run can retry rather than silently losing the signal. */
  if(!object_property_set_fmt(o, "ver-edit", "%ld", (long)version + 1))
    return true;

  object_property_set(o, "edit-done", 0);
  return true;
}
