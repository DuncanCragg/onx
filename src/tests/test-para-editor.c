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
  tests_assert_equal(object_property(rule, "text:2"), "@.",
                     "wire rule carries the append operation");

  char original_rule_uid[MAX_UID_LEN];
  snprintf(original_rule_uid, sizeof(original_rule_uid), "%s", rule_uid);
  edit_list_append(target_uid, "text", "dog");
  tests_assert_equal(object_property(responses, rule_key), original_rule_uid,
                     "subsequent edits reuse the same transmitted rule object");
  tests_assert_equal(object_property(rule, "onr-ping"), "2",
                     "each change to the mutable rule advances onr-ping");
  tests_assert_equal(object_property(rule, "text:4"), "dog",
                     "the mutable rule contains the latest combined intent");

  onn_loop();
  tests_assert_equal(object_property(para, "text:4"), "rug",
                     "paragraph applies the single mutable wire rule");
  tests_assert_equal(object_property(para, "text:5"), "dog",
                     "paragraph applies the latest combined edit too");
  tests_assert_equal(object_property(para, "ver-edit"), "2",
                     "paragraph wrap-up advances ver-edit");
  tests_assert(!object_property(para, "edit-done"),
               "paragraph wrap-up consumes edit-done");

  edit_flush();
  tests_assert(!object_property(rule, "uid-match"),
               "a stale wire rule is disabled when target ver-edit advances");
  tests_assert(!object_property_contains(rule, "Notifying", target_uid),
               "a disabled wire rule stops notifying the target");
  tests_assert(object_property(intent, "text"),
               "disabling the wire rule leaves the local intent intact");
  tests_assert_equal(object_property(intent, "base-ver-edit"), "1",
                     "disabling the wire rule does not rebase or discard its base");

  edit_list_append(target_uid, "text", "newer");
  tests_assert_equal(object_property(intent, "text:5"), "newer",
                     "edits made after staleness continue to accumulate in intent");
  edit_flush();
  tests_assert(!object_property(rule, "uid-match"),
               "a stale rule is not silently reactivated before rebase");
}
