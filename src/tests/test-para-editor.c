#include <stdio.h>
#include <string.h>

#include <lib/tests.h>
#include <onn.h>
#include <onr.h>
#include <ont.h>

#include "user-2d-internal.h"

void run_para_editor_tests(void) {
  log_write("------paragraph editor protocol tests-----\n");

  onn_set_evaluators("eval_para_editor_test", evaluate_para_begin,
                     evaluate_onr_rule, evaluate_para_wrapup, 0);

  object* para = object_new(0, "eval_para_editor_test", "para editable", 12);
  char target_uid[MAX_UID_LEN];
  snprintf(target_uid, sizeof(target_uid), "%s", object_property(para, "UID"));
  object_property_set(para, "text", "cat => mat");
  onn_run_evaluators(target_uid, 0);
  onn_loop();

  tests_assert_equal(object_property(para, "ver-edit"), "1",
                     "paragraph editor starts from ver-edit 1");

  user = object_new(0, 0, "user", 12);
  useruid = object_property(user, "UID");
  responses = object_new(0, 0, "user responses", 32);
  object_property_set(user, "viewing", target_uid);

  edit_list_append(target_uid, "text", "rug");

  char intent_key[MAX_UID_LEN + 24];
  char rule_key[MAX_UID_LEN + 24];
  snprintf(intent_key, sizeof(intent_key), "edit-intent-%s", target_uid);
  snprintf(rule_key, sizeof(rule_key), "edit-rule-%s", target_uid);
  char intent_uid[MAX_UID_LEN], rule_uid[MAX_UID_LEN];
  snprintf(intent_uid, sizeof(intent_uid), "%s", object_property(responses, intent_key));
  snprintf(rule_uid, sizeof(rule_uid), "%s", object_property(responses, rule_key));
  object* intent = onn_get_from_cache(intent_uid);
  object* rule = onn_get_from_cache(rule_uid);

  tests_assert(intent && rule, "paragraph edit creates a separate intent and wire rule");
  tests_assert_equal(object_property(intent, "base-ver-edit"), "1",
                     "intent retains its original semantic version");
  tests_assert_equal(object_property(intent, "base-text"), "cat",
                     "intent retains first base token");
  tests_assert_equal(object_property(intent, "base-text:2"), "=>",
                     "intent retains second base token");
  tests_assert_equal(object_property(intent, "base-text:3"), "mat",
                     "intent retains third base token");
  tests_assert_equal(object_property(rule, "uid-match"), target_uid,
                     "wire rule targets the paragraph through uid-match");
  tests_assert_equal(object_property(rule, "ver-edit"), "1",
                     "wire rule carries an ordinary ver-edit condition");
  tests_assert_equal(object_property(rule, "onr-ping"), "1",
                     "wire rule uses onr-ping for its initial notification");
  tests_assert_equal(object_property_get_n(rule, "text\\:4", 1), "#",
                     "wire append is guarded by an absent end slot");
  tests_assert_equal(object_property_get_n(rule, "text\\:4", 2), "=>",
                     "wire append uses an ordinary indexed ONR condition");
  tests_assert_equal(object_property_get_n(rule, "text\\:4", 3), "rug",
                     "wire append carries the new token");

  char original_rule_uid[MAX_UID_LEN];
  snprintf(original_rule_uid, sizeof(original_rule_uid), "%s", rule_uid);
  edit_list_append(target_uid, "text", "dog");
  tests_assert_equal(object_property(responses, rule_key), original_rule_uid,
                     "subsequent edits reuse the same transmitted rule object");
  tests_assert_equal(object_property(rule, "onr-ping"), "2",
                     "a further slider/edit action re-pings the unchanged operation");
  tests_assert_equal(object_property_get_n(rule, "text\\:4", 3), "rug",
                     "the outstanding rule remains the first appended token");

  onn_loop();
  tests_assert_equal(object_property(para, "text:4"), "rug",
                     "paragraph applies the one outstanding wire operation");
  tests_assert_equal(object_property(para, "ver-edit"), "2",
                     "paragraph wrap-up advances ver-edit for the first operation");
  tests_assert(!object_property(para, "edit-done"),
               "paragraph wrap-up consumes edit-done");

  edit_flush();
  tests_assert_equal(object_property(rule, "uid-match"), target_uid,
                     "the next local operation is sent after the first lands");
  tests_assert_equal(object_property(rule, "ver-edit"), "2",
                     "the next operation uses the new semantic version");
  tests_assert_equal(object_property(rule, "onr-ping"), "3",
                     "sending the next operation advances the ping");
  tests_assert_equal(object_property_get_n(rule, "text\\:5", 3), "dog",
                     "the next wire operation contains the latest combined intent");
  edit_flush();
  tests_assert_equal(object_property(rule, "onr-ping"), "3",
                     "an active in-flight operation is not needlessly pinged again");
  onn_loop();
  tests_assert_equal(object_property(para, "text:5"), "dog",
                     "the second paragraph operation is applied");
  tests_assert_equal(object_property(para, "ver-edit"), "3",
                     "the second substantial edit advances ver-edit again");
  edit_flush();
  tests_assert(!object_property(rule, "uid-match"),
               "the intent retires after both operations are applied");

  edit_list_append(target_uid, "text", "newer");
  tests_assert_equal(object_property(intent, "base-ver-edit"), "3",
                     "a new edit after satisfaction starts from the current version");
  tests_assert_equal(object_property(rule, "ver-edit"), "3",
                     "the reused wire rule carries the current semantic version");
  tests_assert_equal(object_property(rule, "onr-ping"), "4",
                     "reusing the wire rule advances its ping");
  onn_loop();
  tests_assert_equal(object_property(para, "text:6"), "newer",
                     "a new edit after satisfaction is applied");
  tests_assert_equal(object_property(para, "ver-edit"), "4",
                     "the next substantial edit advances ver-edit again");
  edit_flush();
  tests_assert(!object_property(rule, "uid-match"),
               "the final satisfied intent retires");

  /* A disjoint remote edit is retained while the user's append is rebased. */
  object* disjoint = object_new(0, "eval_para_editor_test", "para editable", 12);
  char disjoint_uid[MAX_UID_LEN];
  snprintf(disjoint_uid, sizeof(disjoint_uid), "%s", object_property(disjoint, "UID"));
  object_property_set(disjoint, "text", "red cat sat");
  onn_run_evaluators(disjoint_uid, 0); onn_loop();
  edit_list_append(disjoint_uid, "text", "local");
  char disjoint_rule_key[MAX_UID_LEN + 24];
  snprintf(disjoint_rule_key, sizeof(disjoint_rule_key), "edit-rule-%s", disjoint_uid);
  object* disjoint_rule = onn_get_from_cache(object_property(responses, disjoint_rule_key));
  object_property_set(disjoint, "text:1", "blue");
  object_property_set(disjoint, "ver-edit", "2");
  edit_flush();
  tests_assert_equal(object_property(disjoint_rule, "uid-match"), disjoint_uid,
                     "a non-overlapping remote edit reactivates the rule on the new base");
  tests_assert_equal(object_property(disjoint_rule, "ver-edit"), "2",
                     "the rebased rule matches the latest ver-edit");
  tests_assert_equal(object_property_get_n(disjoint_rule, "text\\:4", 1), "#",
                     "the regenerated append requires an absent end slot");
  tests_assert_equal(object_property_get_n(disjoint_rule, "text\\:4", 3), "local",
                     "the regenerated operation carries the local token");
  onn_loop();
  tests_assert_equal(object_property(disjoint, "text:1"), "blue",
                     "the remote prefix edit survives rebase");
  tests_assert_equal(object_property(disjoint, "text:4"), "local",
                     "the user's non-overlapping append is applied");
  tests_assert_equal(object_property(disjoint, "ver-edit"), "3",
                     "a rebased edit advances the paragraph version");
  edit_flush();
  tests_assert(!object_property(disjoint_rule, "uid-match"),
               "the rebased intent is cleared after it lands");

  /* Multiple rebased changes to one list are sent one per version. Each later
     deletion is re-anchored after the preceding deletion has landed. */
  object* multi = object_new(0, "eval_para_editor_test", "para editable", 12);
  char multi_uid[MAX_UID_LEN];
  snprintf(multi_uid, sizeof(multi_uid), "%s", object_property(multi, "UID"));
  object_property_set(multi, "text", "a b c d");
  onn_run_evaluators(multi_uid, 0); onn_loop();
  edit_delete_expecting(multi_uid, "text", 2, "b");
  edit_delete_expecting(multi_uid, "text", 3, "d");
  object_property_set(multi, "text:1", "A");
  object_property_set(multi, "ver-edit", "2");
  edit_flush();
  char multi_rule_key[MAX_UID_LEN + 24];
  snprintf(multi_rule_key, sizeof(multi_rule_key), "edit-rule-%s", multi_uid);
  object* multi_rule = onn_get_from_cache(object_property(responses, multi_rule_key));
  tests_assert(object_property_length(multi_rule, "text\\:2"),
               "the first wire rule carries only the first pending deletion");
  tests_assert(!object_property_length(multi_rule, "text\\:3"),
               "later deletions remain local until the first one lands");
  onn_loop();
  tests_assert_equal(object_property_get_n(multi, "text", 1), "A",
                     "the first step keeps the remote replacement");
  tests_assert_equal(object_property_get_n(multi, "text", 2), "c",
                     "the first step applies the first local deletion");
  tests_assert_equal_num(object_property_length(multi, "text"), 3,
                         "the second local deletion is still pending");
  edit_flush();
  tests_assert(object_property_length(multi_rule, "text\\:3"),
               "the next delta is re-anchored after the first version bump");
  onn_loop();
  tests_assert_equal(object_property_get_n(multi, "text", 1), "A",
                     "the second step keeps the remote replacement");
  tests_assert_equal(object_property_get_n(multi, "text", 2), "c",
                     "the second step applies the remaining local deletion");
  tests_assert_equal_num(object_property_length(multi, "text"), 2,
                         "one-at-a-time rebasing leaves no shifted deletion behind");
  edit_flush();

  /* An overlapping remote replacement is not overwritten and the original
     intent remains available for later UI conflict handling. */
  object* conflict = object_new(0, "eval_para_editor_test", "para editable", 12);
  char conflict_uid[MAX_UID_LEN];
  snprintf(conflict_uid, sizeof(conflict_uid), "%s", object_property(conflict, "UID"));
  object_property_set(conflict, "text", "cat sat");
  onn_run_evaluators(conflict_uid, 0); onn_loop();
  edit_delete_expecting(conflict_uid, "text", 1, "cat");
  char conflict_intent_key[MAX_UID_LEN + 24], conflict_rule_key[MAX_UID_LEN + 24];
  snprintf(conflict_intent_key, sizeof(conflict_intent_key), "edit-intent-%s", conflict_uid);
  snprintf(conflict_rule_key, sizeof(conflict_rule_key), "edit-rule-%s", conflict_uid);
  object* conflict_intent = onn_get_from_cache(object_property(responses, conflict_intent_key));
  object* conflict_rule = onn_get_from_cache(object_property(responses, conflict_rule_key));
  object_property_set(conflict, "text:1", "dog");
  object_property_set(conflict, "ver-edit", "2");
  edit_flush();
  tests_assert(!object_property(conflict_rule, "uid-match"),
               "an overlapping conflict leaves the wire rule disabled");
  tests_assert_equal(object_property(conflict, "text:1"), "dog",
                     "a conflicting remote edit is never overwritten");
  tests_assert_equal(object_property(conflict_intent, "base-ver-edit"), "1",
                     "a conflict retains the original intent base");
  tests_assert_equal(object_property(conflict_intent, "checkpoint-ver-edit"), "2",
                     "the conflict checkpoint advances without changing its original base");
  tests_assert(object_property_length(conflict_intent, "text\\:1"),
               "a conflict retains the user's original edit operation");

  /* A scalar property change made remotely to the exact desired value is done. */
  object* satisfied = object_new(0, "eval_para_editor_test", "para editable", 12);
  char satisfied_uid[MAX_UID_LEN];
  snprintf(satisfied_uid, sizeof(satisfied_uid), "%s", object_property(satisfied, "UID"));
  object_property_set(satisfied, "title", "old");
  onn_run_evaluators(satisfied_uid, 0); onn_loop();
  edit_set(satisfied_uid, "title", "new");
  char satisfied_intent_key[MAX_UID_LEN + 24], satisfied_rule_key[MAX_UID_LEN + 24];
  snprintf(satisfied_intent_key, sizeof(satisfied_intent_key), "edit-intent-%s", satisfied_uid);
  snprintf(satisfied_rule_key, sizeof(satisfied_rule_key), "edit-rule-%s", satisfied_uid);
  object* satisfied_intent = onn_get_from_cache(object_property(responses, satisfied_intent_key));
  object* satisfied_rule = onn_get_from_cache(object_property(responses, satisfied_rule_key));
  object_property_set(satisfied, "title", "new");
  object_property_set(satisfied, "ver-edit", "2");
  edit_flush();
  tests_assert(!object_property(satisfied_rule, "uid-match"),
               "an already-satisfied scalar edit is not retransmitted");
  tests_assert(!object_property(satisfied_intent, "base-ver-edit"),
               "an already-satisfied scalar intent is cleared");

  /* Non-paragraph objects use the same one-rule/one-intent protocol. Their
     ONN Ver checkpoint is local bookkeeping, never a ver-match condition. */
  object* list = object_new(0, "eval_para_editor_test", "list editable", 16);
  char list_uid[MAX_UID_LEN];
  snprintf(list_uid, sizeof(list_uid), "%s", object_property(list, "UID"));
  object_property_set(list, "list", "a b");
  onn_run_evaluators(list_uid, 0); onn_loop();
  char list_base_ver[MAX_UID_LEN];
  snprintf(list_base_ver, sizeof(list_base_ver), "%s", object_property(list, "Ver"));
  edit_list_append(list_uid, "list", "c");

  char list_intent_key[MAX_UID_LEN + 24], list_rule_key[MAX_UID_LEN + 24];
  snprintf(list_intent_key, sizeof(list_intent_key), "edit-intent-%s", list_uid);
  snprintf(list_rule_key, sizeof(list_rule_key), "edit-rule-%s", list_uid);
  object* list_intent = onn_get_from_cache(object_property(responses, list_intent_key));
  object* list_rule = onn_get_from_cache(object_property(responses, list_rule_key));
  tests_assert(list_intent && list_rule,
               "non-paragraph edit creates one intent and one wire rule");
  tests_assert_equal(object_property(list_intent, "base-Ver"), list_base_ver,
                     "non-paragraph intent checkpoints ONN Ver locally");
  tests_assert_equal(object_property(list_rule, "uid-match"), list_uid,
                     "non-paragraph wire rule targets the object by UID");
  tests_assert(!object_property(list_rule, "ver-match") &&
               !object_property(list_rule, "ver-edit") &&
               !object_property(list_rule, "edit-done"),
               "non-paragraph rules have no special version or wrap-up conditions");
  tests_assert_equal(object_property_get_n(list_rule, "list\\:3", 1), "#",
                     "non-paragraph append has an absent-slot guard");
  tests_assert_equal(object_property_get_n(list_rule, "list\\:3", 3), "c",
                     "non-paragraph append carries its desired value");

  /* A noisy unrelated property change advances ONN Ver, but not the edit.
     The snapshot check should merely advance base-Ver and leave the same wire
     rule active without another ping. */
  char original_list_rule_uid[MAX_UID_LEN];
  snprintf(original_list_rule_uid, sizeof(original_list_rule_uid), "%s",
           object_property(list_rule, "UID"));
  char original_ping[16];
  snprintf(original_ping, sizeof(original_ping), "%s", object_property(list_rule, "onr-ping"));
  object_property_set(list, "title", "an unrelated title");
  char unrelated_ver[MAX_UID_LEN];
  snprintf(unrelated_ver, sizeof(unrelated_ver), "%s", object_property(list, "Ver"));
  edit_flush();
  tests_assert_equal(object_property(responses, list_rule_key), original_list_rule_uid,
                     "an unrelated update reuses the same wire rule");
  tests_assert_equal(object_property(list_intent, "base-Ver"), unrelated_ver,
                     "an unrelated update advances only the local Ver checkpoint");
  tests_assert_equal(object_property(list_rule, "onr-ping"), original_ping,
                     "an unrelated update does not ping the unchanged operation again");
  onn_loop();
  tests_assert_equal(object_property_get_n(list, "list", 3), "c",
                     "the pending non-paragraph operation applies after unrelated Ver noise");
  edit_flush();
  tests_assert(!object_property(list_rule, "uid-match"),
               "a satisfied non-paragraph rule is disabled");
  tests_assert(!object_property(list_intent, "base-Ver"),
               "a satisfied non-paragraph intent releases its base version");

  /* A same-property remote edit is merged rather than overwritten. */
  object* remote_list = object_new(0, "eval_para_editor_test", "list editable", 16);
  char remote_uid[MAX_UID_LEN];
  snprintf(remote_uid, sizeof(remote_uid), "%s", object_property(remote_list, "UID"));
  object_property_set(remote_list, "list", "a b");
  onn_run_evaluators(remote_uid, 0); onn_loop();
  edit_list_append(remote_uid, "list", "local");
  object_property_set(remote_list, "list:1", "remote");
  edit_flush();
  char remote_rule_key[MAX_UID_LEN + 24];
  snprintf(remote_rule_key, sizeof(remote_rule_key), "edit-rule-%s", remote_uid);
  object* remote_rule = onn_get_from_cache(object_property(responses, remote_rule_key));
  tests_assert(object_property(remote_rule, "uid-match") != 0,
               "a disjoint non-paragraph change reactivates the single rule");
  tests_assert_equal(object_property_get_n(remote_rule, "list\\:3", 1), "#",
                     "a rebased non-paragraph append is guarded at the new end");
  onn_loop();
  tests_assert_equal(object_property_get_n(remote_list, "list", 1), "remote",
                     "a non-paragraph rebase preserves the remote update");
  tests_assert_equal(object_property_get_n(remote_list, "list", 3), "local",
                     "a non-paragraph rebase applies the local append");
  edit_flush();
  tests_assert(!object_property(remote_rule, "uid-match"),
               "a rebased non-paragraph intent is retired when satisfied");

  /* An overlapping non-paragraph edit is left disabled and retained locally. */
  object* conflict_list = object_new(0, "eval_para_editor_test", "list editable", 16);
  char conflict_list_uid[MAX_UID_LEN];
  snprintf(conflict_list_uid, sizeof(conflict_list_uid), "%s", object_property(conflict_list, "UID"));
  object_property_set(conflict_list, "list", "a b");
  onn_run_evaluators(conflict_list_uid, 0); onn_loop();
  edit_delete_expecting(conflict_list_uid, "list", 1, "a");
  object_property_set(conflict_list, "list:1", "remote");
  edit_flush();
  char conflict_list_intent_key[MAX_UID_LEN + 24], conflict_list_rule_key[MAX_UID_LEN + 24];
  snprintf(conflict_list_intent_key, sizeof(conflict_list_intent_key), "edit-intent-%s", conflict_list_uid);
  snprintf(conflict_list_rule_key, sizeof(conflict_list_rule_key), "edit-rule-%s", conflict_list_uid);
  object* conflict_list_intent = onn_get_from_cache(object_property(responses, conflict_list_intent_key));
  object* conflict_list_rule = onn_get_from_cache(object_property(responses, conflict_list_rule_key));
  tests_assert(!object_property(conflict_list_rule, "uid-match"),
               "an overlapping non-paragraph edit disables the wire rule");
  tests_assert_equal(object_property_get_n(conflict_list, "list", 1), "remote",
                     "an overlapping non-paragraph edit does not overwrite remote data");
  tests_assert(object_property_length(conflict_list_intent, "list\\:1"),
               "an overlapping non-paragraph edit retains the local intent");


  /* Multi-property BCS editing must let independent controls progress even
     when another control has been changed remotely. */
  object* bcs = object_new(0, "eval_para_editor_test", "bcs editable", 16);
  char bcs_uid[MAX_UID_LEN];
  snprintf(bcs_uid, sizeof(bcs_uid), "%s", object_property(bcs, "UID"));
  object_property_set(bcs, "brightness", "213");
  object_property_set(bcs, "colour", "32");
  object_property_set(bcs, "softness", "52");
  onn_run_evaluators(bcs_uid, 0); onn_loop();

  edit_set_int(bcs_uid, "colour", 106);
  edit_set_int(bcs_uid, "colour", 113);
  edit_set_int(bcs_uid, "brightness", 79);
  edit_set_int(bcs_uid, "softness", 153);

  char bcs_intent_key[MAX_UID_LEN + 24], bcs_rule_key[MAX_UID_LEN + 24];
  snprintf(bcs_intent_key, sizeof(bcs_intent_key), "edit-intent-%s", bcs_uid);
  snprintf(bcs_rule_key, sizeof(bcs_rule_key), "edit-rule-%s", bcs_uid);
  object* bcs_intent = onn_get_from_cache(object_property(responses, bcs_intent_key));
  object* bcs_rule = onn_get_from_cache(object_property(responses, bcs_rule_key));

  /* Simulate the other device changing two sliders while this device still
     wants all three values. Brightness remains independent and should send. */
  object_property_set(bcs, "colour", "220");
  object_property_set(bcs, "softness", "210");
  edit_flush();

  tests_assert_equal(object_property(bcs_rule, "uid-match"), bcs_uid,
                     "a safe BCS property keeps the shared wire rule active");
  tests_assert(object_property_length(bcs_rule, "brightness\\:1"),
               "the non-conflicting brightness edit is transmitted");
  tests_assert(!object_property_length(bcs_rule, "colour\\:1") &&
               !object_property_length(bcs_rule, "softness\\:1"),
               "conflicting colour and softness edits are withheld from the wire");
  tests_assert(object_property_is(bcs_intent, "base-saved-colour", "conflict") &&
               object_property_is(bcs_intent, "base-saved-softness", "conflict"),
               "each overlapping BCS property is independently marked conflicted");

  onn_loop();
  tests_assert_equal(object_property(bcs, "brightness"), "79",
                     "the independent brightness edit is applied");
  tests_assert_equal(object_property(bcs, "colour"), "220",
                     "the remote colour value is preserved");
  tests_assert_equal(object_property(bcs, "softness"), "210",
                     "the remote softness value is preserved");
  edit_flush();
  tests_assert(!object_property(bcs_rule, "uid-match"),
               "the rule is disabled when only conflicting BCS edits remain");
  tests_assert(!object_property_length(bcs_intent, "brightness\\:1"),
               "an applied BCS property is retired from the intent");
  tests_assert((object_property_length(bcs_intent, "colour\\:1") ||
                object_property_contains(bcs_intent, "colour", "=>")) &&
               (object_property_length(bcs_intent, "softness\\:1") ||
                object_property_contains(bcs_intent, "softness", "=>")),
               "conflicting BCS intentions remain available locally");

  /* A later remote value which matches the user's intent satisfies that
     property independently, without requiring the other conflict to resolve. */
  object_property_set(bcs, "colour", "113");
  edit_flush();
  tests_assert(!object_property_length(bcs_intent, "colour\\:1"),
               "a remotely satisfied BCS colour intention is retired");
  tests_assert(object_property_length(bcs_intent, "softness\\:1") ||
               object_property_contains(bcs_intent, "softness", "=>"),
               "the unresolved softness intention remains");

  object_property_set(bcs, "softness", "153");
  edit_flush();
  tests_assert(!object_property_length(bcs_intent, "softness\\:1"),
               "a remotely satisfied BCS softness intention is retired");
  tests_assert(!object_property(bcs_intent, "base-Ver"),
               "the BCS intent is released when every property is satisfied");

  /* Rapid slider movements must not replace the one operation already in
     flight. Coalesce all later values locally until that operation is observed. */
  object* inflight = object_new(0, "eval_para_editor_test", "bcs editable", 16);
  char inflight_uid[MAX_UID_LEN];
  snprintf(inflight_uid, sizeof(inflight_uid), "%s", object_property(inflight, "UID"));
  object_property_set(inflight, "colour", "36");
  onn_run_evaluators(inflight_uid, 0); onn_loop();
  edit_set_int(inflight_uid, "colour", 124);
  char inflight_intent_key[MAX_UID_LEN + 24], inflight_rule_key[MAX_UID_LEN + 24];
  snprintf(inflight_intent_key, sizeof(inflight_intent_key), "edit-intent-%s", inflight_uid);
  snprintf(inflight_rule_key, sizeof(inflight_rule_key), "edit-rule-%s", inflight_uid);
  object* inflight_intent = onn_get_from_cache(object_property(responses, inflight_intent_key));
  object* inflight_rule = onn_get_from_cache(object_property(responses, inflight_rule_key));
  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 1), "36",
                     "the first slider request is guarded by the original value");
  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 3), "124",
                     "the first slider request carries its outgoing value");
  uint16_t first_flight_size = object_property_length(inflight_intent, "onr-inflight");
  int slider_values[] = {75, 72, 70, 63, 57, 49, 41, 35, 32, 29,
                         33, 45, 66, 75, 76, 78, 5};
  for(uint8_t i = 0; i < sizeof(slider_values)/sizeof(slider_values[0]); i++)
    edit_set_int(inflight_uid, "colour", slider_values[i]);

  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 1), "36",
                     "later slider movements do not replace an outstanding guard");
  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 3), "124",
                     "the in-flight wire operation remains immutable");
  tests_assert_equal_num(object_property_length(inflight_intent, "onr-inflight"),
                         first_flight_size,
                         "rapid slider movement retains one snapshot instead of evicting old ones");

  /* The original request arrives after more than sixteen later UI values have
     been entered. Detect it and send only the latest desired value from there. */
  object_property_set(inflight, "colour", "124");
  edit_flush();
  tests_assert_equal(object_property(inflight_rule, "uid-match"), inflight_uid,
                     "a delayed first request is recognised as our own progress");
  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 1), "124",
                     "the next request is guarded by the observed intermediate value");
  tests_assert_equal(object_property_get_n(inflight_rule, "colour\\:1", 3), "5",
                     "the next request carries the latest slider intention");
  tests_assert_equal(object_property(inflight_intent, "base-colour"), "124",
                     "the local base advances to the observed request result");
  onn_loop();
  tests_assert_equal(object_property(inflight, "colour"), "5",
                     "the target reaches the latest slider value after coalescing");
  edit_flush();
  tests_assert(!object_property(inflight_rule, "uid-match"),
               "the mutable rule retires after the latest slider value lands");
  tests_assert(!object_property_length(inflight_intent, "colour\\:1"),
               "the completed slider intention is removed");
  tests_assert(!object_property_length(inflight_intent, "onr-inflight"),
               "completed slider edits release their in-flight snapshot");

}
