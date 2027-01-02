#include <stdio.h>
#include <string.h>

#include <lib/tests.h>
#include <onn.h>
#include <onn-test.h>
#include <onr.h>
#include <ont.h>

#include "user/user-2d-internal.h"
#include "para-merge.h"
#include "test-helpers.h"


typedef enum {
  PARA_TEST_APPEND,
  PARA_TEST_INSERT,
  PARA_TEST_DELETE_THIS,
  PARA_TEST_SET,
  PARA_TEST_CHANGE_INT,
  PARA_TEST_TARGET_UPDATE,
  PARA_TEST_INTENT_REALERT,
  PARA_TEST_PROPERTY_SET,
  PARA_TEST_APPEND_AND_VIEW,
  PARA_TEST_VIEW_RECONCILE,
  PARA_TEST_RETRY_THROTTLE,
  PARA_TEST_REBASE_SETUP,
  PARA_TEST_SETUP_CONFLICT,
  PARA_TEST_SETUP_LOCAL_CONFLICT,
  PARA_TEST_SET_VIEWING
} para_test_action_type;

typedef struct {
  para_test_action_type type;
  char* uid;
  uint16_t index;
  char* value;
  char* expected;
  char* target_type;
  char* key;
  int number;
} para_test_action;

typedef struct {
  char* text;
  char* version;
} para_test_target_update;

typedef struct {
  char* path;
  char* value;
} para_test_property_update;

static object* test_user=0;
static object* current_user=0;

/* stands in for user-2d.c, which the tests don't link */
object* user(void){ return current_user? current_user: test_user; }

static object* para_test_driver=0;
static char para_test_driver_uid[MAX_UID_LEN];
static para_text_view* para_test_view_result=0;
static int32_t para_test_rebase_intent_version=0;

static object* new_para_intent(char* target_uid, const char* base,
                               const char* desired);


static int para_test_retry_delta_a=0;
static int para_test_retry_delta_b=0;
static object* para_test_local_conflict=0;

static object* test_para_edit_intent_lookup(char* target_uid) {
  char path[MAX_UID_LEN + 48];
  if(!snprintf_ok(path,sizeof(path),"responses:para-edit-%s",target_uid)){
    return 0;
  }
  char* uid=test_user? object_property(test_user,path): 0;
  return uid? onn_test_get_object(uid): 0;
}

static bool apply_para_test_target_update(object* shadow, void* context){
  const para_test_target_update* update=context;
  return object_property_set(shadow,"text",update->text) &&
         object_property_set(shadow,"ver-edit",update->version);
}

static bool repeat_para_intent_notify(object* shadow, void* context){
  return object_property_setwise_insert(shadow,"Notifying",(char*)context);
}

static bool apply_para_test_property_update(object* shadow, void* context){
  const para_test_property_update* update=context;
  return object_property_set(shadow,update->path,update->value);
}

static bool set_test_user_viewing(object* shadow, void* context){
  return object_property_set(shadow,"viewing",(char*)context);
}

typedef struct {
  char* key;
  char* uid;
} para_test_response_mapping;

static bool set_para_test_response_mapping(object* shadow, void* context){
  const para_test_response_mapping* mapping=context;
  return object_property_set(shadow,mapping->key,mapping->uid);
}

typedef struct {
  char* target_uid;
  char path[MAX_PATH_LEN];
  bool created;
  bool owner_edit_succeeded;
} para_test_response_abort_request;

static bool evaluate_para_test_response_abort(object* shadow, void* context){
  para_test_response_abort_request* request=context;
  if(!request) return true;
  request->created=get_or_make_response_path(
    shadow,request->target_uid,"rollback-test-","rollback test response",
    true,request->path,sizeof(request->path));
  if(!request->created) return false;
  request->owner_edit_succeeded=
    object_property_set(shadow,"rollback-marker","temporary")!=
    OBJECT_EDIT_FAILED;
  return false;
}

/* Simulate UI events from an evaluator. These handlers transact other
   observed objects, just as the real user evaluator does. */
static bool evaluate_para_test_driver(object* shadow, void* context){
  const para_test_action* action=context;
  if(!action) return true;
  current_user=shadow;

  switch(action->type){
    case PARA_TEST_APPEND:
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_append(shadow,"edit-target",action->value);
      break;
    case PARA_TEST_APPEND_AND_VIEW:
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_append(shadow,"edit-target",action->value);
      /* Capture the optimistic view before the queued target notification is
         dispatched by the next ONN loop. */
      para_test_view_result=para_text_view_of("viewing");
      break;
    case PARA_TEST_INSERT:
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_insert(shadow,"edit-target",action->index,action->value);
      break;
    case PARA_TEST_DELETE_THIS:
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_delete_this(shadow,"edit-target",action->index,action->expected);
      break;
    case PARA_TEST_SET:
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_set(shadow,"edit-target",action->value);
      break;
    case PARA_TEST_CHANGE_INT:
      tests_assert(object_property_set(shadow, "edit-target", action->uid),
                   "generic change test links to its target");
      change_set_int(shadow, "edit-target", action->target_type,
                   action->key, action->number);
      break;
    case PARA_TEST_TARGET_UPDATE: {
      object* target=onn_test_get_object(action->uid);
      para_test_target_update update={action->value,action->expected};
      tests_assert(object_transaction(target,apply_para_test_target_update,&update)!=
                   OBJECT_TRANSACTION_FAILED,
                   "test target update runs inside an evaluator transaction");
      break;
    }
    case PARA_TEST_INTENT_REALERT: {
      object* intent=onn_test_get_object(action->uid);
      tests_assert(object_transaction(intent,repeat_para_intent_notify,action->value)==
                   OBJECT_TRANSACTION_CHANGED,
                   "intent re-alert runs inside an evaluator transaction");
      break;
    }
    case PARA_TEST_PROPERTY_SET: {
      object* target=onn_test_get_object(action->uid);
      para_test_property_update update={action->key,action->value};
      tests_assert(object_transaction(target,apply_para_test_property_update,&update)!=
                   OBJECT_TRANSACTION_FAILED,
                   "test property edit runs inside an evaluator transaction");
      break;
    }
    case PARA_TEST_VIEW_RECONCILE:
      para_text_view_maintain("viewing");
      para_test_view_result=para_text_view_of("viewing");
      break;
    case PARA_TEST_REBASE_SETUP: {
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to its target");
      para_edit_insert(shadow,"edit-target",action->index,action->value);
      object* target=onn_test_get_object(action->uid);
      para_test_target_update update={"the wild fat cat sat on me","2"};
      tests_assert(object_transaction(target,apply_para_test_target_update,&update)!=
                   OBJECT_TRANSACTION_FAILED,
                   "test target update runs inside an evaluator transaction");
      object* intent=test_para_edit_intent_lookup(action->uid);
      para_test_rebase_intent_version=object_property_int32(intent,"Ver");
      para_text_view_maintain("viewing");
      para_test_view_result=para_text_view_of("viewing");
      break;
    }
    case PARA_TEST_RETRY_THROTTLE: {
      tests_assert(object_property_set(shadow,"edit-target",action->uid),
                   "paragraph edit driver links to first retry target");
      para_edit_append(shadow,"edit-target","x");
      tests_assert(object_property_set(shadow,"edit-target",action->value),
                   "paragraph edit driver links to second retry target");
      para_edit_append(shadow,"edit-target","y");
      object* a=test_para_edit_intent_lookup(action->uid);
      object* b=test_para_edit_intent_lookup(action->value);
      int a0=object_property_int32(a,"notify-ping");
      int b0=object_property_int32(b,"notify-ping");
      for(int i=0;i<20;i++){
        tests_assert(object_transaction(shadow,set_test_user_viewing,action->uid)!=
                     OBJECT_TRANSACTION_FAILED,"select first retry target");
        para_text_view_maintain("viewing");
        tests_assert(object_transaction(shadow,set_test_user_viewing,action->value)!=
                     OBJECT_TRANSACTION_FAILED,"select second retry target");
        para_text_view_maintain("viewing");
      }
      para_test_retry_delta_a=object_property_int32(a,"notify-ping")-a0;
      para_test_retry_delta_b=object_property_int32(b,"notify-ping")-b0;
      break;
    }
    case PARA_TEST_SETUP_CONFLICT:
      /* Deliver this intent before creating the competing local one. */
      (void)new_para_intent(action->uid,"the cat sat","the dog sat");
      break;
    case PARA_TEST_SETUP_LOCAL_CONFLICT: {
      object* local=object_new(0,0,"para edit");
      if(!local) break;
      object_property_set(local,"target-uid",action->uid);
      object_property_set(local,"base-ver-edit","1");
      object_property_set(local,"base-text","the cat sat");
      object_property_set(local,"text","the fox sat");
      if(!object_property_setwise_insert(local,"Notifying",action->uid)) break;
      if(!object_set_sub_of(local,useruid) || !object_activate(local)) break;
      char key[MAX_UID_LEN+32];
      char local_uid[MAX_UID_LEN];
      if(!snprintf_ok(key,sizeof(key),"para-edit-%s",action->uid)) break;
      snprintf(local_uid,sizeof(local_uid),"%s",object_property(local,"UID"));
      para_test_response_mapping mapping={key,local_uid};
      if(object_transaction_linked(shadow,"responses",
                                    set_para_test_response_mapping,&mapping)==
         OBJECT_TRANSACTION_FAILED) break;
      para_test_local_conflict=local;
      break;
    }
    case PARA_TEST_SET_VIEWING:
      tests_assert(object_property_set(shadow,"viewing",action->uid),
                   "test user changes its viewed paragraph");
      break;
  }
  current_user=0;
  return true;
}

static void run_para_test_action(para_test_action action){
  onn_run_evaluators(para_test_driver_uid,&action);
  onn_loop();
}

static void set_para_test_viewing(char* uid){
  run_para_test_action((para_test_action){.type=PARA_TEST_SET_VIEWING,.uid=uid});
}


static void run_para_intent_age_tests(void) {
  object* target = object_new(0, 0, "para version target");
  object* intent = object_new(0, 0, "para version edit");
  tests_assert(object_property_set(target, "ver-edit", "33"),
               "version target starts at 33");
  tests_assert(object_property_set(intent, "base-ver-edit", "33"),
               "intent records base version 33");
  tests_assert_equal_num(para_intent_version_age(target, intent), 0,
                         "an intent based on the current version has age zero");

  tests_assert(object_property_set(target, "ver-edit", "34"),
               "version target advances once");
  tests_assert_equal_num(para_intent_version_age(target, intent), 1,
                         "one intervening paragraph edit is within the freshness window");

  tests_assert(object_property_set(target, "ver-edit", "35"),
               "version target advances twice");
  tests_assert_equal_num(para_intent_version_age(target, intent), 2,
                         "two intervening paragraph edits put the intent outside the window");

  tests_assert(object_property_set(intent, "base-ver-edit", "36"),
               "future intent base can be represented");
  tests_assert_equal_num(para_intent_version_age(target, intent), -1,
                         "an intent based on a future version is invalid");

  object* unversioned_target = object_new(0, 0, "unversioned para target");
  object* unversioned_intent = object_new(0, 0, "para version edit");
  char unversioned_target_uid[MAX_UID_LEN], unversioned_intent_uid[MAX_UID_LEN];
  snprintf(unversioned_target_uid, sizeof(unversioned_target_uid), "%s",
           object_property(unversioned_target, "UID"));
  snprintf(unversioned_intent_uid, sizeof(unversioned_intent_uid), "%s",
           object_property(unversioned_intent, "UID"));
  tests_assert(object_property_set(unversioned_intent, "base-ver-edit", "1"),
               "intent records base version one");
  tests_assert_equal_num(para_intent_version_age(unversioned_target, unversioned_intent), -1,
                         "a paragraph without ver-edit has an invalid semantic version");
  tests_assert(object_property_set(unversioned_target, "intent", unversioned_intent_uid),
               "unversioned target links to its intent");
  tests_assert_equal_num(para_intent_version_age_at_path(unversioned_target, "intent"), -1,
                         "linked intent age rejects a target without ver-edit");
  tests_assert(tests_has_notify(unversioned_intent, unversioned_target_uid),
               "linked intent age still observes the intent");

  /* The linked-path variant reads the same intent without retrieving its
     object pointer, and establishes the usual Notify observation. */
  object* linked_target = object_new(0, 0, "linked para version target");
  char linked_target_uid[MAX_UID_LEN], intent_uid[MAX_UID_LEN];
  snprintf(linked_target_uid, sizeof(linked_target_uid), "%s",
           object_property(linked_target, "UID"));
  snprintf(intent_uid, sizeof(intent_uid), "%s", object_property(intent, "UID"));
  tests_assert(object_property_set(linked_target, "ver-edit", "34"),
               "linked version target starts one version ahead");
  tests_assert(object_property_set(intent, "base-ver-edit", "33"),
               "linked intent base is set before it is observed");
  tests_assert(object_property_set(linked_target, "intent", intent_uid),
               "linked version target points to the intent");
  tests_assert_equal_num(para_intent_version_age_at_path(linked_target, "intent"), 1,
                         "linked intent age is read through its path");
  tests_assert(tests_has_notify(intent, linked_target_uid),
               "linked intent age read observes the intent");

  object* target_holder = object_new(0, 0, "linked paragraph target holder");
  object* target_reader = object_new(0, 0, "linked paragraph target reader");
  char target_holder_uid[MAX_UID_LEN], target_reader_uid[MAX_UID_LEN];
  snprintf(target_holder_uid, sizeof(target_holder_uid), "%s",
           object_property(target_holder, "UID"));
  snprintf(target_reader_uid, sizeof(target_reader_uid), "%s",
           object_property(target_reader, "UID"));
  tests_assert(object_property_set(target_holder, "target", linked_target_uid),
               "target holder links to the paragraph");
  tests_assert(object_property_set(target_holder, "unversioned-target",
                                   unversioned_target_uid),
               "target holder links to a paragraph without ver-edit");
  tests_assert(object_property_set(target_reader, "holder", target_holder_uid),
               "target reader links to the holder");
  tests_assert_equal_num(para_intent_version_age_at_target_path(
                           target_reader, "holder:target", intent), 1,
                         "paragraph version age can read through a nested linked path");
  tests_assert(tests_has_notify(target_holder, target_reader_uid),
               "nested target read observes its intermediate object");
  tests_assert(tests_has_notify(linked_target, target_reader_uid),
               "nested target read observes the paragraph");

  tests_assert_equal_num(para_intent_version_age_at_target_path(
                           target_reader, "holder:unversioned-target", unversioned_intent), -1,
                         "linked target version read rejects missing ver-edit");
  tests_assert(tests_has_notify(unversioned_target, target_reader_uid),
               "unversioned paragraph version read observes its target");

  char overlong_target_path[MAX_PATH_LEN];
  memset(overlong_target_path, 'x', sizeof(overlong_target_path) - 1);
  overlong_target_path[sizeof(overlong_target_path) - 1] = 0;
  tests_assert_equal_num(para_intent_version_age_at_target_path(
                           target_reader, overlong_target_path, unversioned_intent), -1,
                         "linked version path rejects an overlong appended property");
}

static void run_para_merge_unit_tests(void) {
  para_sequence base = { .words = {"a", "b", "a", "b"}, .n = 4 };
  para_sequence desired = { .words = {"a", "b", "a", "x"}, .n = 4 };
  para_sequence current = { .words = {"a", "q", "a", "b"}, .n = 4 };
  para_sequence merged = {0};

  tests_assert_equal_num(para_sequence_merge3(&base, &desired, &current, &merged),
                         PARA_MERGE_OK,
                         "repeated words permit disjoint paragraph changes");
  para_sequence repeated_expected = {
    .words = {"a", "q", "a", "x"}, .n = 4
  };
  tests_assert(para_sequence_equal(&merged, &repeated_expected),
               "repeated-word merge preserves both intended changes");

  para_sequence insert_base = { .words = {"cat", "sat"}, .n = 2 };
  para_sequence insert_desired = { .words = {"cat", "quick", "sat"}, .n = 3 };
  para_sequence insert_current = { .words = {"cat", "quiet", "sat"}, .n = 3 };
  tests_assert_equal_num(para_sequence_merge3(&insert_base, &insert_desired,
                                               &insert_current, &merged),
                         PARA_MERGE_OK,
                         "concurrent insertions at one anchor are retained");
  para_sequence insert_expected = {
    .words = {"cat", "quiet", "quick", "sat"}, .n = 4
  };
  tests_assert(para_sequence_equal(&merged, &insert_expected),
               "same-anchor insertions retain remote-first ordering");

  para_sequence conflict_base = { .words = {"the", "cat", "sat"}, .n = 3 };
  para_sequence conflict_desired = { .words = {"the", "dog", "sat"}, .n = 3 };
  para_sequence conflict_current = { .words = {"the", "fox", "sat"}, .n = 3 };
  tests_assert_equal_num(para_sequence_merge3(&conflict_base, &conflict_desired,
                                               &conflict_current, &merged),
                         PARA_MERGE_CONFLICT,
                         "overlapping paragraph replacements conflict");

  para_sequence satisfied_current = { .words = {"the", "dog", "sat"}, .n = 3 };
  tests_assert_equal_num(para_sequence_merge3(&conflict_base, &conflict_desired,
                                               &satisfied_current, &merged),
                         PARA_MERGE_OK,
                         "an already-satisfied paragraph intention merges cleanly");
  tests_assert(para_sequence_equal(&merged, &satisfied_current),
               "already-satisfied merge produces the current sequence");

  para_sequence prefix_base = {
    .words = {"the", "fat", "cat", "sat", "on", "me"}, .n = 6
  };
  para_sequence prefix_desired = {
    .words = {"the", "fat", "cat", "sat", "on", "my", "rug"}, .n = 7
  };
  para_sequence prefix_current = {
    .words = {"the", "fat", "cat", "sat", "on", "my", "rug", "ooo"}, .n = 8
  };
  tests_assert_equal_num(para_sequence_merge3(&prefix_base, &prefix_desired,
                                               &prefix_current, &merged),
                         PARA_MERGE_OK,
                         "a remote append after the desired replacement satisfies the intent");
  tests_assert(para_sequence_equal(&merged, &prefix_current),
               "prefix-satisfied merge retains the remote trailing words");

  para_sequence suffix_base = {
    .words = {"my", "fat", "cat", "sat", "on", "my", "bamboo", "chair"}, .n = 8
  };
  para_sequence suffix_desired = {
    .words = {"my", "fat", "cat", "sat", "on", "my", "bamboo", "chair",
              "in", "the", "corner"}, .n = 11
  };
  para_sequence suffix_current = {
    .words = {"my", "fat", "cat", "sat", "on", "my", "bamboo", "chair",
              "in", "the", "garden", "in", "the", "corner"}, .n = 14
  };
  tests_assert_equal_num(para_sequence_merge3(&suffix_base, &suffix_desired,
                                               &suffix_current, &merged),
                         PARA_MERGE_OK,
                         "remote insertion ending with the local insertion satisfies it");
  tests_assert(para_sequence_equal(&merged, &suffix_current),
               "suffix-satisfied merge does not duplicate the local trailing words");

  para_sequence suffix_reverse_desired = {
    .words = {"my", "fat", "cat", "sat", "on", "my", "bamboo", "chair",
              "in", "the", "garden", "in", "the", "corner"}, .n = 14
  };
  para_sequence suffix_reverse_current = {
    .words = {"my", "fat", "cat", "sat", "on", "my", "bamboo", "chair",
              "in", "the", "corner"}, .n = 11
  };
  tests_assert_equal_num(para_sequence_merge3(&suffix_base,
                                               &suffix_reverse_desired,
                                               &suffix_reverse_current, &merged),
                         PARA_MERGE_OK,
                         "local insertion ending with the remote insertion subsumes it");
  tests_assert(para_sequence_equal(&merged, &suffix_reverse_desired),
               "reverse suffix overlap preserves the longer local insertion");
  para_sequence anchor_desired = {
    .words = {"the", "wild", "crazy", "fat", "cat", "sat", "on", "me"}, .n = 8
  };
  para_sequence anchor_current = {
    .words = {"the", "wild", "fat", "cat", "sat", "on", "me"}, .n = 7
  };
  tests_assert_equal_num(para_sequence_merge3(&prefix_base, &anchor_desired,
                                               &anchor_current, &merged),
                         PARA_MERGE_OK,
                         "a local insertion extends a remote insertion at the same anchor");
  tests_assert(para_sequence_equal(&merged, &anchor_desired),
               "same-anchor remote prefix is not duplicated in the merged paragraph");
}

static object* new_para(const char* text, char* uid_out) {
  object* para = object_new(0, "eval_para_editor_test", "para editable");
  snprintf(uid_out, MAX_UID_LEN, "%s", object_property(para, "UID"));
  object_property_set(para, "ver-edit", "1");
  object_property_set(para, "text", (char*)text);
  onn_run_evaluators(uid_out, 0);
  onn_loop();
  return para;
}

static object* new_para_intent_at(char* target_uid,
                                  const char* base_version,
                                  const char* base,
                                  const char* desired) {
  object* intent = object_new(0, 0, "para edit");
  if(!intent) return 0;
  object_property_set(intent, "target-uid", target_uid);
  object_property_set(intent, "base-ver-edit", (char*)base_version);
  object_property_set(intent, "base-text", (char*)base);
  object_property_set(intent, "text", (char*)desired);
  object_property_setwise_insert(intent, "Notifying", target_uid);
  if(!object_set_sub_of(intent,useruid) || !object_activate(intent)) return 0;
  return intent;
}

static object* new_para_intent(char* target_uid, const char* base,
                               const char* desired) {
  return new_para_intent_at(target_uid, "1", base, desired);
}


void run_para_editor_tests(void) {
  log_write("------paragraph edit intent tests-----\n");
  run_para_merge_unit_tests();
  run_para_intent_age_tests();

  onn_set_evaluators("eval_para_editor_test", evaluate_para_requests,
                     evaluate_onr_rule, 0);
  onn_set_evaluators("eval_onr_rule", evaluate_onr_rule, 0);
  onn_set_evaluators("eval_para_test_driver", evaluate_para_test_driver, 0);

  test_user = object_new(0,"eval_para_test_driver","user");
  para_test_driver=test_user;
  snprintf(para_test_driver_uid,sizeof(para_test_driver_uid),"%s",
           object_property(para_test_driver,"UID"));
  useruid = object_property(test_user, "UID");
  object* responses = object_new(0, 0, "user responses");
  char* responses_uid=object_property(responses,"UID");
  tests_assert(object_set_sub_of(responses,useruid),
               "response registry is owned by the test user");
  tests_assert(object_property_set(test_user,"responses",responses_uid),
               "test user links to its response registry");
  tests_assert(object_activate(responses),
               "response registry enters the live phase");

  onn_set_evaluators("eval_para_test_response_abort",
                     evaluate_para_test_response_abort,0);
  object* rollback_owner=object_new(
    0,"eval_para_test_response_abort","response rollback owner");
  object* rollback_registry=object_new(0,0,"user responses");
  object* rollback_target=object_new(0,0,"response target");
  tests_assert(rollback_owner && rollback_registry && rollback_target,
               "response rollback fixtures are created");
  if(!rollback_owner || !rollback_registry || !rollback_target) return;
  char rollback_owner_uid[MAX_UID_LEN];
  snprintf(rollback_owner_uid,sizeof(rollback_owner_uid),"%s",
           object_property(rollback_owner,"UID"));
  char* rollback_target_uid=object_property(rollback_target,"UID");
  tests_assert(object_set_sub_of(rollback_registry,rollback_owner_uid),
               "response rollback registry has its owner");
  tests_assert(object_property_set(
                 rollback_owner,"responses",
                 object_property(rollback_registry,"UID")),
               "response rollback owner links its registry");
  tests_assert(object_activate(rollback_registry) &&
               object_activate(rollback_target) &&
               object_activate(rollback_owner),
               "response rollback fixtures enter the live phase");
  tests_drain_onn();

  para_test_response_abort_request abort_request={
    .target_uid=rollback_target_uid
  };
  onn_run_evaluators(rollback_owner_uid,&abort_request);
  tests_drain_onn();
  tests_assert(abort_request.created,
               "response helper publication and registry mapping complete before owner abort");
  tests_assert(abort_request.owner_edit_succeeded,
               "owner evaluator made a transaction-local edit before aborting");
  tests_assert(!object_property(rollback_owner,"rollback-marker"),
               "owner evaluator abort discards its own transaction changes");
  char* rollback_response_uid=abort_request.created?
    object_property(rollback_owner,abort_request.path):0;
  tests_assert(rollback_response_uid!=0,
               "response registry mapping survives owner evaluator abort");
  if(rollback_response_uid){
    object* rollback_response=onn_test_get_object(rollback_response_uid);
    tests_assert(rollback_response && object_is_live(rollback_response),
                 "published response helper survives owner evaluator abort");
    tests_assert_equal(object_get_sub_of(rollback_response),rollback_owner_uid,
                       "surviving response helper retains its owner");
    char reused_path[MAX_PATH_LEN];
    tests_assert(get_or_make_response_path(
                   rollback_owner,rollback_target_uid,"rollback-test-",
                   "rollback test response",true,reused_path,
                   sizeof(reused_path)),
                 "later evaluation can reuse the surviving response helper");
    tests_assert_equal(reused_path,abort_request.path,
                       "reused response helper keeps the same registry path");
    tests_assert_equal(object_property(rollback_owner,reused_path),
                       rollback_response_uid,
                       "reused response path still identifies the published helper");
  }

  object* setwise_test = object_new(0, 0, "setwise test");
  tests_assert(object_property_set(setwise_test, "Tags", "one"),
               "set-wise test object starts with one list value");
  tests_assert(object_property_setwise_insert(setwise_test, "Tags", "two"),
               "set-wise insertion reports a successful new value");
  int32_t setwise_version=object_property_int32(setwise_test, "Ver");
  tests_assert(object_property_setwise_insert(setwise_test, "Tags", "two"),
               "duplicate set-wise insertion still reports success");
  tests_assert_equal_num(object_property_length(setwise_test, "Tags"), 2,
                         "ordinary set-wise insertion does not duplicate values");
  tests_assert_equal_num(object_property_int32(setwise_test, "Ver"),
                         setwise_version,
                         "duplicate set-wise insertion leaves Ver unchanged");

  char para_uid[MAX_UID_LEN];
  object* para = new_para("cat sat mat", para_uid);
  object_property_set(test_user, "viewing", para_uid);
  tests_assert(object_activate(test_user),
               "test user enters the live phase");
  tests_drain_onn();
  tests_assert_equal(object_property(para, "ver-edit"), "1",
                     "paragraph starts with ver-edit 1");

  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND_AND_VIEW,.uid=para_uid,.value="rug"});
  tests_assert(tests_has_notify(para, useruid),
               "paragraph edit and view observe their linked target through the owning user");
  char intent_key[MAX_UID_LEN + 32];
  snprintf(intent_key, sizeof(intent_key), "para-edit-%s", para_uid);
  object* intent = onn_test_get_object(object_property(responses, intent_key));
  tests_assert(intent != 0, "paragraph edit creates a semantic intent object");
  tests_assert(tests_has_notify(responses,useruid),
               "response registry is observed through the user's linked path");
  tests_assert(tests_has_notify(intent,useruid),
               "response helper is observed through the registry's linked path");
  tests_assert(tests_has_notify(intent, para_uid),
               "submitted paragraph intent subscribes its target");
  tests_assert(object_property_contains(intent, "type", "para") &&
               object_property_contains(intent, "type", "edit"),
               "paragraph request type is para edit");
  tests_assert_equal(object_property(intent, "target-uid"), para_uid,
                     "semantic request identifies its target with target-uid");
  tests_assert(!object_property(intent, "uid-match"),
               "semantic intent does not misuse ONR metadata matching");
  tests_assert_equal(object_property(intent, "base-ver-edit"), "1",
                     "intent records the paragraph semantic base version");
  tests_assert_property_values_equal(intent, "base-text", "cat sat mat",
                     "intent records the original paragraph text");
  tests_assert_property_values_equal(intent, "text", "cat sat mat rug",
                     "intent records the desired paragraph text");
  tests_assert_equal(object_property(intent, "notify-ping"), "1",
                     "paragraph intent uses its own notification ping");
  int32_t target_object_version = object_property_int32(para, "Ver");
  para_text_view* view = para_test_view_result;
  tests_assert_equal_num(view->n, 4,
                         "pending paragraph view uses desired text");
  tests_assert(view->pending, "pending paragraph view is marked as pending");
  tests_assert_equal(para_text_view_word(view, "viewing", 4), "rug",
                     "pending paragraph view exposes the desired final word");

  onn_loop();
  tests_assert_property_values_equal(para, "text", "cat sat mat rug",
                     "paragraph target applies the semantic intent");
  tests_assert(!object_property(para, "para-intent-receipts"),
               "target does not accumulate per-intent receipt history");
  tests_assert_equal_num(object_property_int32(para, "Ver"),
                         target_object_version + 1,
                         "paragraph text and semantic version commit together once");
  tests_assert_equal(object_property(para, "ver-edit"), "2",
                     "paragraph increments ver-edit once after applying intent");

  tests_assert_property_values_equal(intent, "base-text", "cat sat mat",
                     "target does not write back into the origin-owned intent");
  int32_t intent_version_before_read = object_property_int32(intent, "Ver");
  for(int i=0;i<5;i++) view = para_text_view_of("viewing");
  tests_assert_equal_num(object_property_int32(intent, "Ver"),intent_version_before_read,
                         "paragraph view accessor does not reconcile or mutate intent state");
  tests_assert(view->pending,
               "read-only view leaves the unacknowledged local intent pending");
  run_para_test_action((para_test_action){.type=PARA_TEST_VIEW_RECONCILE});
  view = para_test_view_result;
  tests_assert(!view->pending,
               "originating UI reconciles its intent from the changed paragraph");
  tests_assert_property_values_equal(intent, "base-text", "cat sat mat rug",
                     "originating UI advances its local intent base");
  tests_assert_property_values_equal(intent, "text", "cat sat mat rug",
                     "originating UI retires the satisfied desired text");
  tests_assert_equal(object_property(intent, "base-ver-edit"), "2",
                     "originating UI records the visible semantic version");

  /* Re-adding the existing subscription forces a notification without
     changing Ver. */
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(intent,"UID"),.value=para_uid});
  onn_loop();
  tests_assert_equal(object_property(para, "ver-edit"), "2",
                     "redelivering a completed intent does not increment ver-edit");

  /* The same mutable intent can carry a subsequent edit from its accepted base.
     Desired text and its notification ping are separate atomic helper updates. */
  int32_t intent_version = object_property_int32(intent, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,.uid=para_uid,.value="dog"});
  tests_assert_equal_num(object_property_int32(intent, "Ver"), intent_version + 2,
                         "paragraph intent edit and ping each commit once");
  tests_assert_property_values_equal(intent, "base-text", "cat sat mat rug",
                     "a later edit starts from the last accepted paragraph state");
  tests_assert_property_values_equal(intent, "text", "cat sat mat rug dog",
                     "a later edit updates desired text directly");
  onn_loop();
  tests_assert_property_values_equal(para, "text", "cat sat mat rug dog",
                     "the target applies a later edit on the same intent");
  tests_assert_equal(object_property(para, "ver-edit"), "3",
                     "a later substantial edit advances ver-edit once");
  run_para_test_action((para_test_action){.type=PARA_TEST_INSERT,.uid=para_uid,.index=2,.value="quick"});
  tests_assert_property_values_equal(intent, "text", "cat quick sat mat rug dog",
                     "paragraph insertion updates desired text directly");
  run_para_test_action((para_test_action){.type=PARA_TEST_DELETE_THIS,.uid=para_uid,.index=2,.expected="quick"});
  tests_assert_property_values_equal(intent, "text", "cat sat mat rug dog",
                     "paragraph deletion updates desired text directly");
  onn_loop();
  tests_assert_property_values_equal(para, "text", "cat sat mat rug dog",
                     "target accepts direct insert/delete intent updates");

  /* The originator rebases its own intent when the visible paragraph has
     independently acquired a prefix of the requested same-anchor insertion. */
  char rebase_uid[MAX_UID_LEN];
  object* rebase = new_para("the fat cat sat on me", rebase_uid);
  set_para_test_viewing(rebase_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_REBASE_SETUP,
    .uid=rebase_uid,.index=2,.value="wild crazy"});
  char rebase_key[MAX_UID_LEN + 32];
  snprintf(rebase_key, sizeof(rebase_key), "para-edit-%s", rebase_uid);
  object* rebase_intent = onn_test_get_object(object_property(responses, rebase_key));
  int32_t rebase_intent_version = para_test_rebase_intent_version;
  view = para_test_view_result;
  tests_assert_equal_num(object_property_int32(rebase_intent, "Ver"),
                         rebase_intent_version + 2,
                         "intent rebase and notification ping are separate single commits");
  tests_assert(view->pending,
               "an unsatisfied local intent remains pending after reconciliation");
  tests_assert_property_values_equal(rebase_intent, "base-text", "the wild fat cat sat on me",
                     "originator rebases its intent to the visible paragraph");
  tests_assert_property_values_equal(rebase_intent, "text", "the wild crazy fat cat sat on me",
                     "originator preserves the complete desired insertion");
  tests_drain_onn();
  tests_assert_property_values_equal(rebase, "text", "the wild crazy fat cat sat on me",
                     "target applies the rebased intent without duplicating its prefix");

  /* If the paragraph already shows the requested edit, the originator retires
     the pending edit but retains the subscription for later edits on this UID. */
  char satisfied_uid[MAX_UID_LEN];
  object* satisfied = new_para("the fat cat sat on me", satisfied_uid);
  set_para_test_viewing(satisfied_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_INSERT,.uid=satisfied_uid,.index=2,.value="wild"});
  char satisfied_key[MAX_UID_LEN + 32];
  snprintf(satisfied_key, sizeof(satisfied_key), "para-edit-%s", satisfied_uid);
  object* satisfied_intent = onn_test_get_object(object_property(responses, satisfied_key));
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,.uid=satisfied_uid,
    .value="the wild fat cat sat on me",.expected="2"});
  int32_t satisfied_intent_version = object_property_int32(satisfied_intent, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_VIEW_RECONCILE});
  view = para_test_view_result;
  tests_assert_equal_num(object_property_int32(satisfied_intent, "Ver"),
                         satisfied_intent_version + 1,
                         "satisfied intent retirement is one atomic update");
  tests_assert(!view->pending,
               "visible paragraph state retires an already-satisfied local intent");
  tests_assert_property_values_equal(satisfied_intent, "base-text", "the wild fat cat sat on me",
                     "satisfied intent base follows the visible paragraph");
  tests_assert_property_values_equal(satisfied_intent, "text", "the wild fat cat sat on me",
                     "satisfied intent desired text follows the visible paragraph");
  tests_assert(tests_has_notify(satisfied_intent, satisfied_uid),
               "satisfied local intent retains its target subscription");

  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,.uid=satisfied_uid,.value="again"});
  onn_loop();
  tests_assert_property_values_equal(satisfied, "text", "the wild fat cat sat on me again",
                     "a retained subscription delivers a later edit");

  /* Alternating between two pending paragraphs must not defeat retry throttling. */
  char retry_a_uid[MAX_UID_LEN], retry_b_uid[MAX_UID_LEN];
  object* retry_a = new_para("one two three", retry_a_uid);
  object* retry_b = new_para("four five six", retry_b_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_RETRY_THROTTLE,
    .uid=retry_a_uid,.value=retry_b_uid});
  tests_assert_equal_num(para_test_retry_delta_a,0,
                         "drawing one pending paragraph does not bypass its retry throttle");
  tests_assert_equal_num(para_test_retry_delta_b,0,
                         "drawing another pending paragraph does not bypass the first throttle");
  (void)retry_a; (void)retry_b;

  /* Re-deliver an immutable intent after its first application. There is no
     origin-side reconciler in this fixture to retire it before the replay. */
  tests_drain_onn();
  char replay_uid[MAX_UID_LEN];
  object* replay = new_para("cat sat mat", replay_uid);
  object* replay_intent = new_para_intent(replay_uid,
    "cat sat mat", "cat sat mat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(replay, "text", "cat sat mat rug",
                     "initial immutable intent is accepted");
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(replay_intent,"UID"),.value=replay_uid});
  tests_drain_onn();
  tests_assert_property_values_equal(replay, "text", "cat sat mat rug",
                     "re-delivery at age one does not duplicate an accepted insertion");
  tests_assert_equal(object_property(replay, "ver-edit"), "2",
                     "a no-op re-delivery does not advance ver-edit");

  /* A completed intent must not resurrect its edit after a later deliberate
     removal on the target. Notification pings do not create a new intent. */
  char stale_uid[MAX_UID_LEN];
  object* stale = new_para("cat sat mat", stale_uid);
  object* stale_intent = new_para_intent(stale_uid,"cat sat mat","cat sat mat rug");
  onn_loop();
  tests_assert_property_values_equal(stale, "text", "cat sat mat rug",
                     "initial stale-intent delivery is accepted");
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,.uid=stale_uid,
    .value="cat sat mat",.expected="3"});
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(stale_intent,"UID"),.value=stale_uid});
  tests_assert_property_values_equal(stale, "text", "cat sat mat",
                     "re-alerting an already-accepted intent does not resurrect removed text");
  tests_assert_equal(object_property(stale,"ver-edit"),"3",
                     "duplicate intent delivery does not advance the paragraph version");

  /* A compatible intent outside the target's N=1 window is rebased and
     retried from the latest visible paragraph rather than abandoned. */
  char superseded_uid[MAX_UID_LEN];
  object* superseded = new_para("cat sat mat",superseded_uid);
  set_para_test_viewing(superseded_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=superseded_uid,.value="rug"});
  tests_drain_onn();
  tests_assert_property_values_equal(superseded, "text", "cat sat mat rug",
                     "first edit intent is accepted");
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,
    .uid=superseded_uid,.value="cat sat mat",.expected="7"});
  set_para_test_viewing(superseded_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_VIEW_RECONCILE});
  view = para_test_view_result;
  object* superseded_intent = test_para_edit_intent_lookup(superseded_uid);
  tests_assert(view->pending && !view->error,
               "an older compatible intent remains pending for automatic rebase");
  tests_assert_equal(object_property(superseded_intent,"base-ver-edit"),"7",
                     "automatic rebase advances the intent's semantic base version");
  tests_assert_property_values_equal(superseded_intent,"base-text","cat sat mat",
                     "automatic rebase uses the latest visible paragraph as its base");
  tests_assert_property_values_equal(superseded_intent,"text","cat sat mat rug",
                     "automatic rebase preserves the outstanding desired edit");
  tests_drain_onn();
  tests_assert_property_values_equal(superseded, "text", "cat sat mat rug",
                     "the rebased intent is accepted by the target");
  tests_assert_equal(object_property(superseded,"ver-edit"),"8",
                     "the rebased retry advances the semantic version once");
  run_para_test_action((para_test_action){.type=PARA_TEST_VIEW_RECONCILE});
  view = para_test_view_result;
  tests_assert(!view->pending && !view->error,
               "observing the retried result retires the local intent");

  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=superseded_uid,.value="hat"});
  tests_drain_onn();
  tests_assert_property_values_equal(superseded, "text", "cat sat mat rug hat",
                     "a subsequent edit starts from the newly accepted state");

  /* Two independent users edit disjoint parts from the same original base. */
  char disjoint_uid[MAX_UID_LEN];
  object* disjoint = new_para("cat sat mat", disjoint_uid);
  object* insert_intent = new_para_intent(disjoint_uid, "cat sat mat",
                                          "cat quickly sat mat");
  onn_loop();
  object* replace_intent = new_para_intent(disjoint_uid, "cat sat mat",
                                           "cat sat rug");
  onn_loop();
  tests_assert_property_values_equal(disjoint, "text", "cat quickly sat rug",
                     "target merges independent intents from separate users");
  tests_assert_property_values_equal(insert_intent, "base-text", "cat sat mat",
                     "target does not rewrite the first origin-owned intent");
  tests_assert_property_values_equal(replace_intent, "base-text", "cat sat mat",
                     "target does not rewrite the second origin-owned intent");
  tests_assert_equal(object_property(disjoint, "ver-edit"), "3",
                     "each accepted independent intent advances ver-edit once");

  /* Reverse delivery order produces the same merged result. These are separate
     immutable intent objects; neither the target nor the other intent rewrites
     either object's original base or desired text. */
  char reverse_disjoint_uid[MAX_UID_LEN];
  object* reverse_disjoint = new_para("cat sat mat", reverse_disjoint_uid);
  object* reverse_replace = new_para_intent(reverse_disjoint_uid, "cat sat mat",
                                            "cat sat rug");
  tests_drain_onn();
  object* reverse_insert = new_para_intent(reverse_disjoint_uid, "cat sat mat",
                                           "cat quickly sat mat");
  tests_drain_onn();
  tests_assert_property_values_equal(reverse_disjoint, "text", "cat quickly sat rug",
                     "independent immutable intents merge in reverse delivery order");
  tests_assert_property_values_equal(reverse_replace, "text", "cat sat rug",
                     "target leaves the first immutable desired text unchanged");
  tests_assert_property_values_equal(reverse_insert, "text", "cat quickly sat mat",
                     "target leaves the second immutable desired text unchanged");

  /* An immutable logical intent is retried by creating a new immutable delivery
     object against the current paragraph. The old attempt remains untouched. */
  char immutable_retry_uid[MAX_UID_LEN];
  object* immutable_retry_target = new_para("cat sat mat", immutable_retry_uid);
  object* immutable_original = new_para_intent(immutable_retry_uid, "cat sat mat",
                                               "cat quickly sat mat");
  tests_drain_onn();
  object* immutable_other = new_para_intent(immutable_retry_uid, "cat sat mat",
                                            "cat sat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(immutable_retry_target, "text",
                                     "cat quickly sat rug",
                     "separate immutable edits are both accepted from one base");
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,
    .uid=immutable_retry_uid,.value="cat sat rug",.expected="4"});
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(immutable_original,"UID"),.value=immutable_retry_uid});
  tests_drain_onn();
  tests_assert_property_values_equal(immutable_retry_target, "text", "cat sat rug",
                     "the old immutable attempt is rejected after it ages out");
  tests_assert_equal(object_property(immutable_original,"base-ver-edit"),"1",
                     "rebasing never mutates the original immutable base version");
  tests_assert_property_values_equal(immutable_original,"text","cat quickly sat mat",
                     "rebasing never mutates the original immutable desired text");
  tests_assert_property_values_equal(immutable_other,"text","cat sat rug",
                     "the competing immutable intent also remains unchanged");
  tests_assert_equal(object_property(immutable_other,"base-ver-edit"),"1",
                     "the competing immutable intent retains its original version");

  object* immutable_retry = new_para_intent_at(immutable_retry_uid,"4",
    "cat sat rug","cat quickly sat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(immutable_retry_target,"text",
                                     "cat quickly sat rug",
                     "a new immutable attempt reapplies the original edit on the latest base");
  tests_assert_equal(object_property(immutable_retry,"base-ver-edit"),"4",
                     "the new immutable attempt records the latest semantic version");
  tests_assert_property_values_equal(immutable_retry,"base-text","cat sat rug",
                     "the target leaves the new immutable retry base unchanged");
  tests_assert_property_values_equal(immutable_retry,"text","cat quickly sat rug",
                     "the target leaves the new immutable retry desired text unchanged");
  tests_assert_equal(object_property(immutable_original,"base-ver-edit"),"1",
                     "the original immutable attempt remains unchanged after retry");
  int32_t immutable_retry_version=object_property_int32(immutable_retry_target,"ver-edit");
  for(int i=0;i<5;i++){
    run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
      .uid=object_property(immutable_retry,"UID"),.value=immutable_retry_uid});
    tests_drain_onn();
  }
  tests_assert_equal_num(object_property_int32(immutable_retry_target,"ver-edit"),
                         immutable_retry_version,
                     "repeatedly re-delivering an immutable retry is harmless within N=1");

  /* The same immutable logical edit can be retried again after a later
     reversion, using another new delivery object based on that newer state. */
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,
    .uid=immutable_retry_uid,.value="cat sat rug",.expected="6"});
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(immutable_retry,"UID"),.value=immutable_retry_uid});
  tests_drain_onn();
  tests_assert_property_values_equal(immutable_retry_target,"text","cat sat rug",
                     "an aged immutable retry cannot bypass the freshness window");
  object* immutable_retry_again = new_para_intent_at(immutable_retry_uid,"6",
    "cat sat rug","cat quickly sat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(immutable_retry_target,"text",
                                     "cat quickly sat rug",
                     "a second immutable attempt reapplies the edit after reversion");
  tests_assert_equal(object_property(immutable_retry_again,"base-ver-edit"),"6",
                     "each immutable retry carries its own fresh semantic base");
  tests_assert_property_values_equal(immutable_retry_again,"text","cat quickly sat rug",
                     "the second immutable retry remains unchanged after acceptance");
  tests_assert_equal(object_property(immutable_retry,"base-ver-edit"),"4",
                     "creating another retry leaves the previous attempt immutable");

  /* Concurrent edits to the same word conflict; the target keeps the first. */
  char conflict_uid[MAX_UID_LEN];
  object* conflict = new_para("the cat sat", conflict_uid);
  object* first = new_para_intent(conflict_uid, "the cat sat", "the dog sat");
  onn_loop();
  object* second = new_para_intent(conflict_uid, "the cat sat", "the fox sat");
  int32_t conflict_object_version = object_property_int32(conflict, "Ver");
  onn_loop();
  tests_assert_equal_num(object_property_int32(conflict, "Ver"), conflict_object_version,
                         "a conflicting intent leaves the target unchanged");
  tests_assert_equal(object_property(conflict, "ver-edit"), "2",
                     "conflict does not advance the semantic paragraph version");
  tests_assert_property_values_equal(conflict, "text", "the dog sat",
                     "overlapping paragraph intent does not overwrite the first edit");
  tests_assert_property_values_equal(second, "base-text", "the cat sat",
                     "conflicting intent retains its original base");
  tests_assert_property_values_equal(second, "text", "the fox sat",
                     "conflicting intent retains the user's desired text");
  tests_assert_property_values_equal(first, "base-text", "the cat sat",
                     "target leaves the first origin-owned intent unchanged");

  /* The UI's own intent is explicitly marked conflicted when another user's
     overlapping edit arrives first. The next explicit edit starts from the
     actual target state instead of silently retrying the old desired text. */
  char visible_conflict_uid[MAX_UID_LEN];
  object* visible_conflict = new_para("the cat sat", visible_conflict_uid);
  set_para_test_viewing(visible_conflict_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_SETUP_CONFLICT,
    .uid=visible_conflict_uid});
  tests_drain_onn();
  run_para_test_action((para_test_action){.type=PARA_TEST_SETUP_LOCAL_CONFLICT,
    .uid=visible_conflict_uid});
  tests_drain_onn();
  view = para_text_view_of("viewing");
  tests_assert(para_test_local_conflict!=0,
               "local paragraph intent fixture was created");
  tests_assert(view->pending && view->conflict,
               "an overlapping remote edit is surfaced as a visible conflict");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=visible_conflict_uid,.value="again"});
  tests_drain_onn();
  tests_assert_property_values_equal(visible_conflict, "text", "the dog sat again",
                     "a new explicit edit resolves conflict from current target text");

  /* An over-age intent is ignored even when its desired text happens
     to be present already; it cannot mutate or advance the target. */
  char prefix_uid[MAX_UID_LEN];
  object* prefix = new_para("the fat cat sat on me", prefix_uid);
  object_property_set(prefix, "text", "the fat cat sat on my rug ooo");
  object_property_set(prefix, "ver-edit", "7");
  object* prefix_intent = new_para_intent(prefix_uid,
    "the fat cat sat on me", "the fat cat sat on my rug");
  int32_t prefix_object_version = object_property_int32(prefix, "Ver");
  onn_loop();
  tests_assert_equal_num(object_property_int32(prefix, "Ver"), prefix_object_version,
                         "over-age satisfied intent leaves the target unchanged");
  tests_assert_property_values_equal(prefix, "text", "the fat cat sat on my rug ooo",
                     "prefix-satisfied intent preserves the target's later append");
  tests_assert_property_values_equal(prefix_intent, "base-text", "the fat cat sat on me",
                     "target leaves the origin-owned base untouched");
  tests_assert_property_values_equal(prefix_intent, "text", "the fat cat sat on my rug",
                     "target leaves the user's desired text untouched");
  tests_assert_equal(object_property(prefix, "ver-edit"), "7",
                     "already-satisfied paragraph state does not increment its version");

  /* Empty text is represented as an absent property throughout the intent,
     merge and commit path. */
  char empty_uid[MAX_UID_LEN];
  object* empty = new_para("remove me", empty_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_SET,.uid=empty_uid,.value=""});
  onn_loop();
  tests_assert_equal_num(object_property_length(empty, "text"), 0,
                         "empty desired paragraph removes its text property");
  tests_assert_equal(object_property(empty, "ver-edit"), "2",
                     "empty paragraph edit advances the semantic version");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,.uid=empty_uid,.value="restored"});
  onn_loop();
  tests_assert_property_values_equal(empty, "text", "restored",
                     "paragraph editing can append after an empty sequence");

  /* Bounded sequence/input limits are reported to the view instead of
     silently dropping the edit. */
  static char oversized_paragraph[4096];
  oversized_paragraph[0]=0;
  for(int i=0;i<300;i++) strcat(oversized_paragraph,"w ");
  char oversized_uid[MAX_UID_LEN];
  object* oversized = new_para(oversized_paragraph,oversized_uid);
  set_para_test_viewing(oversized_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=oversized_uid,.value="extra"});
  view = para_text_view_of("viewing");
  tests_assert(view->error && !view->pending,
               "an over-limit paragraph edit is reported in the view");
  tests_assert_equal_num(object_property_length(oversized,"text"),300,
                         "over-limit paragraph edit leaves original text intact");

  static char oversized_word[320];
  memset(oversized_word,'x',sizeof(oversized_word)-1);
  oversized_word[sizeof(oversized_word)-1]=0;
  char long_input_uid[MAX_UID_LEN];
  object* long_input = new_para("short text",long_input_uid);
  set_para_test_viewing(long_input_uid);
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=long_input_uid,.value=oversized_word});
  view = para_text_view_of("viewing");
  tests_assert(view->error,
               "an overlong incoming word is reported in the view");
  tests_assert_property_values_equal(long_input, "text", "short text",
                     "overlong incoming word does not partially alter the paragraph");

  /* A disconnected sender has only a remote paragraph replica. Eval is
     synthetic here (ONP records omit it), making accidental local evaluation
     observable. ONN must hand the intent to ONP for the owner and leave it
     pending on this device until the owner's updated paragraph comes back. */
  object* offline_para=object_new_from(
    "UID: uid-para-offline-target Ver: 1 Owner: uid-offline-owner Devices: uid-offline-owner Eval: eval_para_editor_test type: para editable ver-edit: 1 text: cat sat mat");
  tests_assert(offline_para && object_is_remote(offline_para),
               "offline paragraph fixture is a remote replica");
  if(offline_para) {
    set_para_test_viewing("uid-para-offline-target");
    run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
      .uid="uid-para-offline-target",.value="rug"});
    object* offline_intent=test_para_edit_intent_lookup("uid-para-offline-target");
    tests_assert(offline_intent!=0,"offline edit creates a local intent");
    if(offline_intent) {
      tests_assert_equal_num(para_intent_version_age(offline_para, offline_intent), 0,
                             "remote replica reports the intent's current base age");
      view=para_text_view_of("viewing");
      tests_assert(view->pending,
                   "offline remote edit remains visibly pending");
      tests_assert_property_values_equal(offline_para, "text", "cat sat mat",
        "sending device does not optimistically alter its remote paragraph replica");
    }
  }

  /* Generic edits use target-type change rules with mandatory ONN metadata
     compare-and-set guards. */
  char bcs_uid[MAX_UID_LEN];
  object* bcs = object_new(0, "eval_onr_rule", "bcs changeable");
  snprintf(bcs_uid, sizeof(bcs_uid), "%s", object_property(bcs, "UID"));
  object_property_set(bcs, "colour", "128");
  char bcs_ver[MAX_UID_LEN];
  snprintf(bcs_ver, sizeof(bcs_ver), "%s", object_property(bcs, "Ver"));
  int32_t responses_version = object_property_int32(responses, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_CHANGE_INT,.uid=bcs_uid,
    .target_type="bcs",.key="colour",.number=111});

  char rule_key[MAX_UID_LEN + 24];
  snprintf(rule_key, sizeof(rule_key), "change-rule-%s", bcs_uid);
  object* bcs_rule = onn_test_get_object(object_property(responses, rule_key));
  tests_assert(bcs_rule != 0, "generic change creates a rule response");
  tests_assert_equal_num(object_property_int32(responses, "Ver"),
                         responses_version + 1,
                         "response index creation commits once");
  tests_assert_equal_num(object_property_int32(bcs_rule, "Ver"), 2,
                         "multi-field change-rule request commits once");
  tests_assert(object_property_contains(bcs_rule, "type", "bcs") &&
               object_property_contains(bcs_rule, "type", "change") &&
               object_property_contains(bcs_rule, "type", "rule"),
               "generic BCS request type is bcs change rule");
  tests_assert_equal(object_property(bcs_rule, "uid-match"), bcs_uid,
                     "generic change rule matches target UID metadata");
  tests_assert_equal(object_property(bcs_rule, "ver-match"), bcs_ver,
                     "generic change rule matches target Ver metadata");
  tests_assert_equal(object_property(bcs_rule, "onr-ping"), "1",
                     "generic change rule retains its ONR ping field");
  tests_assert(tests_has_notify(bcs_rule, bcs_uid),
               "generic change rule subscribes its target");
  tests_assert(tests_has_notify(bcs, para_test_driver_uid),
               "generic change target is observed through the test driver's linked path");
  onn_loop();
  tests_assert_equal(object_property(bcs, "colour"), "111",
                     "generic BCS change rule applies with matching version");

  object* foreign_changeable_bcs = object_new_from(
    "UID: uid-bcs-foreign-changeable Ver: 1 Owner: uid-other-owner Eval: eval_onr_rule type: bcs changeable colour: 128");
  tests_assert(foreign_changeable_bcs && object_activate(foreign_changeable_bcs),
               "foreign-owned changeable BCS is hosted locally");
  char foreign_changeable_uid[MAX_UID_LEN];
  snprintf(foreign_changeable_uid, sizeof(foreign_changeable_uid), "%s",
           object_property(foreign_changeable_bcs, "UID"));
  run_para_test_action((para_test_action){ .type = PARA_TEST_CHANGE_INT,
    .uid = foreign_changeable_uid, .target_type = "bcs", .key = "colour", .number = 111});
  onn_loop();
  tests_assert_equal(object_property(foreign_changeable_bcs, "colour"), "111",
                     "a non-owner can change a changeable object");
  char foreign_rule_key[MAX_UID_LEN + 32];
  snprintf(foreign_rule_key, sizeof(foreign_rule_key),
           "change-rule-%s", foreign_changeable_uid);
  object* foreign_change_rule = onn_test_get_object(
    object_property(responses, foreign_rule_key));
  tests_assert_equal(object_get_owner(foreign_change_rule),
                     object_get_owner(test_user),
                     "change rule carries its requester's object owner");

  object* foreign_closed_bcs = object_new_from(
    "UID: uid-bcs-foreign-closed Ver: 1 Owner: uid-other-owner Eval: eval_onr_rule type: bcs colour: 128");
  tests_assert(foreign_closed_bcs && object_activate(foreign_closed_bcs),
               "foreign-owned non-changeable BCS is hosted locally");
  char foreign_closed_uid[MAX_UID_LEN];
  snprintf(foreign_closed_uid, sizeof(foreign_closed_uid), "%s",
           object_property(foreign_closed_bcs, "UID"));
  run_para_test_action((para_test_action){ .type = PARA_TEST_CHANGE_INT,
    .uid = foreign_closed_uid, .target_type = "bcs", .key = "colour", .number = 111});
  onn_loop();
  tests_assert_equal(object_property(foreign_closed_bcs, "colour"), "128",
                     "a non-owner cannot change an object without changeable");

  object* owner_only_bcs = object_new(0, "eval_onr_rule", "bcs");
  char owner_only_bcs_uid[MAX_UID_LEN];
  snprintf(owner_only_bcs_uid, sizeof(owner_only_bcs_uid), "%s",
           object_property(owner_only_bcs, "UID"));
  object_property_set(owner_only_bcs, "colour", "128");
  run_para_test_action((para_test_action){ .type = PARA_TEST_CHANGE_INT,
    .uid = owner_only_bcs_uid, .target_type = "bcs", .key = "colour", .number = 111});
  onn_loop();
  tests_assert_equal(object_property(owner_only_bcs, "colour"), "111",
                     "an owner can change an object without changeable");

  object* owner_only_para = object_new(0, "eval_para_editor_test", "para");
  object_property_set(owner_only_para, "ver-edit", "1");
  object_property_set(owner_only_para, "text", "cat sat mat");
  tests_assert(owner_only_para && object_activate(owner_only_para),
               "owner-only paragraph is hosted locally");
  char owner_only_para_uid[MAX_UID_LEN];
  snprintf(owner_only_para_uid, sizeof(owner_only_para_uid), "%s",
           object_property(owner_only_para, "UID"));
  (void)new_para_intent(owner_only_para_uid, "cat sat mat", "cat sat mat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(owner_only_para, "text", "cat sat mat rug",
                     "an owner can edit a paragraph without editable");

  object* foreign_editable_para = object_new_from(
    "UID: uid-para-foreign-editable Ver: 1 Owner: uid-other-owner Eval: eval_para_editor_test type: para editable ver-edit: 1 text: cat sat mat");
  tests_assert(foreign_editable_para && object_activate(foreign_editable_para),
               "foreign-owned editable paragraph is hosted locally");
  (void)new_para_intent("uid-para-foreign-editable", "cat sat mat", "cat sat mat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(foreign_editable_para, "text", "cat sat mat rug",
                     "a non-owner can submit a para edit to an editable paragraph");

  object* foreign_closed_para = object_new_from(
    "UID: uid-para-foreign-closed Ver: 1 Owner: uid-other-owner Eval: eval_para_editor_test type: para ver-edit: 1 text: cat sat mat");
  tests_assert(foreign_closed_para && object_activate(foreign_closed_para),
               "foreign-owned non-editable paragraph is hosted locally");
  (void)new_para_intent("uid-para-foreign-closed", "cat sat mat", "cat sat mat rug");
  tests_drain_onn();
  tests_assert_property_values_equal(foreign_closed_para, "text", "cat sat mat",
                     "a non-owner cannot submit a para edit to a non-editable paragraph");

  /* A later simple edit uses the new target Ver and therefore becomes a new
     compare-and-set request, rather than replaying the old one. */
  int32_t bcs_rule_version = object_property_int32(bcs_rule, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_CHANGE_INT,.uid=bcs_uid,
    .target_type="bcs",.key="colour",.number=55});
  tests_assert_equal_num(object_property_int32(bcs_rule, "Ver"),
                         bcs_rule_version + 1,
                         "reused change-rule request commits atomically");
  onn_loop();
  tests_assert_equal(object_property(bcs, "colour"), "55",
                     "a new simple edit uses the latest target version");
  tests_assert_equal(object_property(bcs_rule, "onr-ping"), "2",
                     "a reused change rule advances its ONR ping");
  tests_assert(tests_has_notify(bcs_rule, bcs_uid),
               "a reused change rule has its target subscription");

  /* A bcs change rule matches the bcs type token even when another is-token
     precedes it on the target ("amazing bcs"). */
  char amazing_uid[MAX_UID_LEN];
  object* amazing_bcs = object_new(0, "eval_onr_rule", "amazing bcs");
  snprintf(amazing_uid, sizeof(amazing_uid), "%s", object_property(amazing_bcs, "UID"));
  object_property_set(amazing_bcs, "colour", "128");

  object* typed_rule = object_new(0, 0, "bcs change rule");
  char typed_rule_uid[MAX_UID_LEN];
  snprintf(typed_rule_uid, sizeof(typed_rule_uid), "%s", object_property(typed_rule, "UID"));
  object_property_set(typed_rule, "uid-match", amazing_uid);
  object_property_set(typed_rule, "colour", "128 => 111");
  object_property_set(amazing_bcs, "Rules", typed_rule_uid);
  char amazing_ver[MAX_UID_LEN];
  snprintf(amazing_ver, sizeof(amazing_ver), "%s", object_property(amazing_bcs, "Ver"));
  object_property_set(typed_rule, "ver-match", amazing_ver);
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "bcs change rule matches the bcs token in amazing bcs");

  object* unguarded_rule = object_new(0, 0, "bcs change rule");
  char unguarded_uid[MAX_UID_LEN];
  snprintf(unguarded_uid, sizeof(unguarded_uid), "%s", object_property(unguarded_rule, "UID"));
  object_property_set(unguarded_rule, "uid-match", amazing_uid);
  object_property_set(unguarded_rule, "colour", "111 => 99");
  object_property_add(amazing_bcs, "Rules", unguarded_uid);
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "generic change rule without ver-match is rejected");

  /* A stale compare-and-set rule must not apply, even when its property LHS
     still matches. Refreshing ver-match makes the same operation applicable. */
  object* stale_rule = object_new(0, 0, "bcs change rule");
  char stale_rule_uid[MAX_UID_LEN];
  snprintf(stale_rule_uid, sizeof(stale_rule_uid), "%s", object_property(stale_rule, "UID"));
  object_property_set(stale_rule, "uid-match", amazing_uid);
  object_property_set(stale_rule, "colour", "111 => 55");
  char stale_ver[MAX_UID_LEN];
  snprintf(stale_ver, sizeof(stale_ver), "%s", object_property(amazing_bcs, "Ver"));
  object_property_set(stale_rule, "ver-match", stale_ver);
  object_property_add(amazing_bcs, "Rules", stale_rule_uid);
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "stale generic change rule is rejected by ver-match");

  snprintf(amazing_ver, sizeof(amazing_ver), "%s", object_property(amazing_bcs, "Ver"));
  run_para_test_action((para_test_action){.type=PARA_TEST_PROPERTY_SET,
    .uid=object_property(stale_rule,"UID"),.value=amazing_ver,.key="ver-match"});
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "55",
                     "generic change rule applies after refreshing ver-match");
  /* A rule that changes paragraph text also updates ver-edit in the same
     rule RHS. Separate attached rules can still change unrelated properties. */
  char rule_para_uid[MAX_UID_LEN];
  object* rule_para = new_para("the cat sat", rule_para_uid);
  object_property_set(rule_para, "title", "old");

  object* title_rule = object_new(0, 0, "para rule");
  object_property_set(title_rule, "title", "old => new");
  object_property_add(rule_para, "Rules", object_property(title_rule, "UID"));

  object* text_rule = object_new(0, 0, "para rule");
  object_property_set(text_rule, "text", "the cat => the dog");
  object_property_set(text_rule, "ver-edit", "1 => 2");
  object_property_add(rule_para, "Rules", object_property(text_rule, "UID"));

  object_property_set(title_rule, "uid-match", rule_para_uid);
  object_property_set(title_rule, "ver-match", object_property(rule_para, "Ver"));
  object_property_set(text_rule, "uid-match", rule_para_uid);
  object_property_set(text_rule, "ver-match", object_property(rule_para, "Ver"));

  int32_t rule_para_version_before=object_property_int32(rule_para,"Ver");
  onn_run_evaluators(rule_para_uid, 0);
  tests_drain_onn();
  tests_assert_equal(object_property(rule_para, "title"), "new",
                     "attached paragraph rule changes the title");
  tests_assert_property_values_equal(rule_para, "text", "the dog sat",
                     "attached paragraph rule changes the text");
  tests_assert_equal(object_property(rule_para, "ver-edit"), "2",
                     "the text-changing rule advances ver-edit with the text");
  tests_assert_equal_num(object_property_int32(rule_para,"Ver"),
                         rule_para_version_before+1,
                         "all ONR rule changes commit in one evaluator transaction");

  /* Alerted paragraph change rules update text and ver-edit together, with
     their ONN compare-and-set guards. */
  char alerted_para_uid[MAX_UID_LEN];
  object* alerted_para = new_para("the dog sat", alerted_para_uid);
  object* alerted_rule = object_new(0, 0, "para change rule");
  object_property_set(alerted_rule, "uid-match", alerted_para_uid);
  object_property_set(alerted_rule, "ver-match", object_property(alerted_para, "Ver"));
  object_property_set(alerted_rule, "text", "the dog => the fox");
  object_property_set(alerted_rule, "ver-edit", "1 => 2");
  object_property_add(alerted_rule, "Notifying", alerted_para_uid);
  onn_loop();
  tests_assert_property_values_equal(alerted_para, "text", "the fox sat",
                     "Alerted paragraph rule changes the text");
  tests_assert_equal(object_property(alerted_para, "ver-edit"), "2",
                     "Alerted paragraph rule advances ver-edit");
  /* Linked RHS reads observe their targets from inside the per-rule savepoint. */
  char reference_para_uid[MAX_UID_LEN];
  object* reference_para=new_para("reference target",reference_para_uid);
  object* peer=object_new(0,0,"para rule peer");
  char peer_uid[MAX_UID_LEN];
  snprintf(peer_uid,sizeof(peer_uid),"%s",object_property(peer,"UID"));
  object_property_set(peer,"x","20");
  object* reference_rule=object_new(0,0,"para rule");
  char reference_rule_uid[MAX_UID_LEN];
  snprintf(reference_rule_uid,sizeof(reference_rule_uid),"%s",
           object_property(reference_rule,"UID"));
  object_property_set(reference_rule,"y","=> @peer:x");
  object_property_set(reference_para,"peer",peer_uid);
  object_property_add(reference_para,"Rules",reference_rule_uid);
  object_property_set(reference_rule,"uid-match",reference_para_uid);
  object_property_set(reference_rule,"ver-match",object_property(reference_para,"Ver"));
  onn_run_evaluators(reference_para_uid,0);
  tests_drain_onn();
  tests_assert_equal(object_property(reference_para,"y"),"20",
                     "paragraph rule resolves a linked RHS reference");
  object_property_set(reference_rule,"ver-match",object_property(reference_para,"Ver"));
  run_para_test_action((para_test_action){.type=PARA_TEST_PROPERTY_SET,
    .uid=peer_uid,.key="x",.value="30"});
  tests_drain_onn();
  tests_assert_equal(object_property(reference_para,"y"),"30",
                     "paragraph rule retains its linked-object subscription");

  /* If the semantic version cannot advance, the intent edit must roll back. */
  char overflow_intent_uid[MAX_UID_LEN];
  object* overflow_intent_para=new_para("the cat sat",overflow_intent_uid);
  tests_assert(object_property_set(overflow_intent_para,"ver-edit","2147483647"),
               "intent overflow fixture reaches maximum semantic version");
  (void)new_para_intent_at(overflow_intent_uid,"2147483647",
                           "the cat sat","the dog sat");
  tests_drain_onn();
  tests_assert_property_values_equal(overflow_intent_para,"text","the cat sat",
                     "failed semantic-version update rolls back the text change");
  tests_assert_equal(object_property(overflow_intent_para,"ver-edit"),"2147483647",
                     "failed semantic-version update preserves the old version");

  /* ONR's per-rule savepoint keeps a paragraph's text and semantic version
     together when a later RHS operation in the same rule fails. */
  char failed_rule_para_uid[MAX_UID_LEN];
  object* failed_rule_para=new_para("the cat sat",failed_rule_para_uid);
  object* failed_rule=object_new(0,0,"para rule");
  object_property_set(failed_rule_para,"peer",peer_uid);
  object_property_set(failed_rule,"text","the cat => the dog");
  object_property_set(failed_rule,"ver-edit","1 => 2");
  object_property_set(failed_rule,"source-copy","=> @peer:x");
  object_property_set(failed_rule,"failure","=> @missing");
  object_property_add(failed_rule_para,"Rules",object_property(failed_rule,"UID"));
  object_property_set(failed_rule,"uid-match",failed_rule_para_uid);
  object_property_set(failed_rule,"ver-match",object_property(failed_rule_para,"Ver"));
  onn_run_evaluators(failed_rule_para_uid,0);
  tests_drain_onn();
  tests_assert_property_values_equal(failed_rule_para,"text","the cat sat",
                     "failed rule rolls back its paragraph text edit");
  tests_assert_equal(object_property(failed_rule_para,"ver-edit"),"1",
                     "failed rule also rolls back its semantic version update");
  tests_assert(tests_has_notify(peer, failed_rule_para_uid),
               "linked read observation survives its rule savepoint rollback");

}
