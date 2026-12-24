#include <stdio.h>
#include <string.h>

#include <lib/tests.h>
#include <onn.h>
#include <onr.h>
#include <ont.h>

#include "user-2d-internal.h"
#include "para-merge.h"


typedef enum {
  PARA_TEST_APPEND,
  PARA_TEST_INSERT,
  PARA_TEST_DELETE_THIS,
  PARA_TEST_SET,
  PARA_TEST_EDIT_INT,
  PARA_TEST_TARGET_UPDATE,
  PARA_TEST_INTENT_REALERT,
  PARA_TEST_PROPERTY_SET,
  PARA_TEST_APPEND_AND_VIEW,
  PARA_TEST_VIEW_RECONCILE,
  PARA_TEST_RETRY_THROTTLE,
  PARA_TEST_REBASE_SETUP,
  PARA_TEST_SETUP_CONFLICT,
  PARA_TEST_SETUP_LOCAL_CONFLICT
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
  bool append;
} para_test_property_update;

static object* para_test_driver=0;
static char para_test_driver_uid[MAX_UID_LEN];
static para_text_view* para_test_view_result=0;
static int32_t para_test_rebase_intent_version=0;

static object* new_para_intent(char* target_uid, const char* base,
                               const char* desired);

static bool tests_assert_property_values_equal(object* n, char* path,
                                                char* expected,
                                                const char* fail_message){
  char buffer[MAX_OBJ_TEXT_LEN];
  return tests_assert_equal(object_property_values_into(n,path,buffer,sizeof(buffer)),
                            expected,fail_message);
}

static int para_test_retry_delta_a=0;
static int para_test_retry_delta_b=0;
static object* para_test_local_conflict=0;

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
  object_edit_result result=update->append?
    object_property_add(shadow,update->path,update->value):
    object_property_set(shadow,update->path,update->value);
  return result!=OBJECT_EDIT_FAILED;
}

typedef struct {
  char* path;
  char* value;
  object_edit_result result;
} para_test_setwise_update;

static bool apply_para_test_setwise_update(object* shadow, void* context){
  para_test_setwise_update* update=context;
  update->result=object_property_setwise_insert(shadow,update->path,update->value);
  return update->result!=OBJECT_EDIT_FAILED;
}

static object_transaction_result test_setwise_insert(
    object* target, char* path, char* value, object_edit_result* edit_result){
  para_test_setwise_update update={path,value,OBJECT_EDIT_FAILED};
  object_transaction_result result=object_transaction(
    target,apply_para_test_setwise_update,&update);
  if(edit_result) *edit_result=update.result;
  return result;
}

static bool test_update_para_property(object* target, char* path,
                                      char* value, bool append){
  para_test_property_update update={path,value,append};
  return object_transaction(target,apply_para_test_property_update,&update)!=
         OBJECT_TRANSACTION_FAILED;
}

static bool test_update_para_target(object* target, char* text, char* version){
  para_test_target_update update={text,version};
  return object_transaction(target,apply_para_test_target_update,&update)!=
         OBJECT_TRANSACTION_FAILED;
}

static bool set_test_user_viewing(object* shadow, void* context){
  return object_property_set(shadow,"viewing",(char*)context);
}

static bool test_set_user_viewing(char* uid){
  return object_transaction(user,set_test_user_viewing,uid)!=
         OBJECT_TRANSACTION_FAILED;
}

typedef struct {
  char* key;
  char* uid;
} para_test_response_mapping;

static bool set_para_test_response_mapping(object* shadow, void* context){
  const para_test_response_mapping* mapping=context;
  return object_property_set(shadow,mapping->key,mapping->uid);
}

/* Simulate UI events from an evaluator. These handlers transact other
   observed objects, just as the real user evaluator does. */
static bool evaluate_para_test_driver(object* shadow, void* context){
  (void)shadow;
  const para_test_action* action=context;
  if(!action) return true;

  switch(action->type){
    case PARA_TEST_APPEND:
      para_edit_append(action->uid,action->value);
      break;
    case PARA_TEST_APPEND_AND_VIEW:
      para_edit_append(action->uid,action->value);
      /* Capture the optimistic view before the queued target notification is
         dispatched by the next ONN loop. */
      para_test_view_result=para_text_view_of("viewing");
      break;
    case PARA_TEST_INSERT:
      para_edit_insert(action->uid,action->index,action->value);
      break;
    case PARA_TEST_DELETE_THIS:
      para_edit_delete_this(action->uid,action->index,action->expected);
      break;
    case PARA_TEST_SET:
      para_edit_set(action->uid,action->value);
      break;
    case PARA_TEST_EDIT_INT:
      edit_set_int(action->uid,action->target_type,action->key,action->number);
      break;
    case PARA_TEST_TARGET_UPDATE: {
      object* target=onn_get_from_cache(action->uid);
      para_test_target_update update={action->value,action->expected};
      tests_assert(object_transaction(target,apply_para_test_target_update,&update)!=
                   OBJECT_TRANSACTION_FAILED,
                   "test target update runs inside an evaluator transaction");
      break;
    }
    case PARA_TEST_INTENT_REALERT: {
      object* intent=onn_get_from_cache(action->uid);
      tests_assert(object_transaction(intent,repeat_para_intent_notify,action->value)==
                   OBJECT_TRANSACTION_CHANGED,
                   "intent re-alert runs inside an evaluator transaction");
      break;
    }
    case PARA_TEST_PROPERTY_SET: {
      object* target=onn_get_from_cache(action->uid);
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
      para_edit_insert(action->uid,action->index,action->value);
      object* target=onn_get_from_cache(action->uid);
      para_test_target_update update={"the wild fat cat sat on me","2"};
      tests_assert(object_transaction(target,apply_para_test_target_update,&update)!=
                   OBJECT_TRANSACTION_FAILED,
                   "test target update runs inside an evaluator transaction");
      object* intent=para_edit_intent_for(action->uid);
      para_test_rebase_intent_version=object_property_int32(intent,"Ver");
      para_text_view_maintain("viewing");
      para_test_view_result=para_text_view_of("viewing");
      break;
    }
    case PARA_TEST_RETRY_THROTTLE: {
      para_edit_append(action->uid,"x");
      para_edit_append(action->value,"y");
      object* a=para_edit_intent_for(action->uid);
      object* b=para_edit_intent_for(action->value);
      int a0=object_property_int32(a,"notify-ping");
      int b0=object_property_int32(b,"notify-ping");
      for(int i=0;i<20;i++){
        tests_assert(object_transaction(user,set_test_user_viewing,action->uid)!=
                     OBJECT_TRANSACTION_FAILED,"select first retry target");
        para_text_view_maintain("viewing");
        tests_assert(object_transaction(user,set_test_user_viewing,action->value)!=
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
      object* local=object_new(0,0,"para edit intent");
      if(!local || !object_mark_helper(local)) break;
      object_property_set(local,"target-uid",action->uid);
      object_property_set(local,"base-ver-edit","1");
      object_property_set(local,"base-text","the cat sat");
      object_property_set(local,"text","the fox sat");
      if(!object_property_setwise_insert(local,"Notifying",action->uid)) break;
      char key[MAX_UID_LEN+32];
      char local_uid[MAX_UID_LEN];
      if(!snprintf_ok(key,sizeof(key),"para-edit-intent-%s",action->uid)) break;
      snprintf(local_uid,sizeof(local_uid),"%s",object_property(local,"UID"));
      para_test_response_mapping mapping={key,local_uid};
      if(object_transaction(responses,set_para_test_response_mapping,&mapping)==
         OBJECT_TRANSACTION_FAILED) break;
      para_test_local_conflict=local;
      break;
    }
  }
  return true;
}

static bool evaluate_para_test_peer(object* shadow, void* context){
  return object_property_set(shadow,"x",(char*)context);
}

static void run_para_test_action(para_test_action action){
  onn_run_evaluators(para_test_driver_uid,&action);
  onn_loop();
}

/* A single onn_loop() scans the notification slots only once. Evaluators can
   enqueue work into an earlier slot, so tests that require delivery to
   quiescence must explicitly drain the queue. */
static void drain_para_test_onn(void){
  for(unsigned int i=0;i<64;i++){
    onn_loop();
    if(!onn_has_pending_evaluator_work()) return;
  }
  tests_assert(false,"paragraph test ONN queue did not become idle");
}

static void run_para_intent_age_tests(void) {
  object* target = object_new(0, 0, "para version target");
  object* intent = object_new(0, 0, "para version intent");
  tests_assert(test_update_para_property(target,"ver-edit","33",false),
               "version target starts at 33 through a transaction");
  tests_assert(test_update_para_property(intent,"base-ver-edit","33",false),
               "intent records base version 33 through a transaction");
  tests_assert_equal_num(para_intent_version_age(target, intent), 0,
                         "an intent based on the current version has age zero");

  tests_assert(test_update_para_property(target,"ver-edit","34",false),
               "version target advances once through a transaction");
  tests_assert_equal_num(para_intent_version_age(target, intent), 1,
                         "one intervening paragraph edit is within the freshness window");

  tests_assert(test_update_para_property(target,"ver-edit","35",false),
               "version target advances twice through a transaction");
  tests_assert_equal_num(para_intent_version_age(target, intent), 2,
                         "two intervening paragraph edits put the intent outside the window");

  tests_assert(test_update_para_property(intent,"base-ver-edit","36",false),
               "future intent base can be represented through a transaction");
  tests_assert_equal_num(para_intent_version_age(target, intent), -1,
                         "an intent based on a future version is invalid");

  object* legacy_target = object_new(0, 0, "legacy para version target");
  tests_assert(test_update_para_property(intent,"base-ver-edit","1",false),
               "legacy intent records the default base version through a transaction");
  tests_assert_equal_num(para_intent_version_age(legacy_target, intent), 0,
                         "a paragraph without ver-edit defaults to version one");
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
  if(!para) return 0;
  snprintf(uid_out, MAX_UID_LEN, "%s", object_property(para, "UID"));
  para_test_target_update update={(char*)text,"1"};
  if(object_transaction(para,apply_para_test_target_update,&update)==
     OBJECT_TRANSACTION_FAILED) return 0;
  onn_run_evaluators(uid_out, 0);
  onn_loop();
  return para;
}

static object* new_para_intent_at(char* target_uid,
                                  const char* base_version,
                                  const char* base,
                                  const char* desired) {
  object* intent = object_new(0, 0, "para edit intent");
  if(!intent || !object_mark_helper(intent)) return 0;
  object_property_set(intent, "target-uid", target_uid);
  object_property_set(intent, "base-ver-edit", (char*)base_version);
  object_property_set(intent, "base-text", (char*)base);
  object_property_set(intent, "text", (char*)desired);
  object_property_setwise_insert(intent, "Notifying", target_uid);
  return intent;
}

static object* new_para_intent(char* target_uid, const char* base,
                               const char* desired) {
  return new_para_intent_at(target_uid, "1", base, desired);
}

/* Notifying is ONN metadata; inspect its serialised Notify header in tests. */
static bool has_notify(object* o, char* target_uid) {
  char text[MAX_OBJ_TEXT_LEN], marker[MAX_UID_LEN + 16];
  object_to_text(o, text, sizeof(text), OBJECT_TO_TEXT_PERSIST);
  snprintf(marker, sizeof(marker), "Notify: %s", target_uid);
  return strstr(text, marker) != 0;
}

void run_para_editor_tests(void) {
  log_write("------paragraph edit intent tests-----\n");
  run_para_merge_unit_tests();
  run_para_intent_age_tests();

  onn_set_evaluators("eval_para_editor_test", evaluate_para_requests,
                     evaluate_para_rules, 0);
  onn_set_evaluators("eval_onr_rule", evaluate_onr_rule, 0);
  onn_set_evaluators("eval_para_test_driver", evaluate_para_test_driver, 0);
  onn_set_evaluators("eval_para_test_peer", evaluate_para_test_peer, 0);

  para_test_driver=object_new(0,"eval_para_test_driver","para editor test driver");
  snprintf(para_test_driver_uid,sizeof(para_test_driver_uid),"%s",
           object_property(para_test_driver,"UID"));

  user = object_new(0, 0, "user");
  useruid = object_property(user, "UID");
  responses = object_new(0, 0, "user responses");
  tests_assert(object_mark_helper(responses),
               "response map fixture is registered as an ONN helper");

  object* setwise_test = object_new(0, 0, "setwise test");
  tests_assert_equal_num(object_property_set(setwise_test,"Tags","direct"),
                         OBJECT_EDIT_FAILED,
                         "ordinary unobserved objects reject direct writes");
  tests_assert(!object_mark_helper(setwise_test),
               "ordinary object types cannot acquire helper privileges");
  tests_assert(test_update_para_property(setwise_test,"Tags","one",false),
               "set-wise test object starts with one list value");
  object_edit_result setwise_edit_result=OBJECT_EDIT_FAILED;
  tests_assert_equal_num(test_setwise_insert(setwise_test,"Tags","two",
                                             &setwise_edit_result),
                         OBJECT_TRANSACTION_CHANGED,
                         "set-wise insertion uses an ordinary-object transaction");
  tests_assert_equal_num(setwise_edit_result,OBJECT_EDIT_CHANGED,
                         "set-wise insertion reports a successful new value");
  int32_t setwise_version=object_property_int32(setwise_test, "Ver");
  tests_assert_equal_num(test_setwise_insert(setwise_test,"Tags","two",
                                             &setwise_edit_result),
                         OBJECT_TRANSACTION_UNCHANGED,
                         "duplicate set-wise insertion is an unchanged transaction");
  tests_assert_equal_num(setwise_edit_result,OBJECT_EDIT_UNCHANGED,
                         "duplicate set-wise insertion still reports success");
  tests_assert_equal_num(object_property_length(setwise_test, "Tags"), 2,
                         "ordinary set-wise insertion does not duplicate values");
  tests_assert_equal_num(object_property_int32(setwise_test, "Ver"),
                         setwise_version,
                         "duplicate set-wise insertion leaves Ver unchanged");

  /* Paragraph rule evaluation runs inside a read-observing savepoint. The
     @reference must still subscribe the paragraph to the linked peer. */
  object* peer=object_new(0,"eval_para_test_peer","peer");
  char peer_uid[MAX_UID_LEN], observed_para_uid[MAX_UID_LEN];
  snprintf(peer_uid,sizeof(peer_uid),"%s",object_property(peer,"UID"));
  tests_assert(test_update_para_property(peer,"x","20",false),
               "initialise linked peer value through a transaction");
  tests_assert(test_update_para_property(peer,"words","the dog sat",false),
               "initialise linked peer text through a transaction");
  object* observed_para=new_para("cat sat",observed_para_uid);
  object* reference_rule=object_new(0,0,"onr test rule");
  char reference_rule_uid[MAX_UID_LEN];
  snprintf(reference_rule_uid,sizeof(reference_rule_uid),"%s",
           object_property(reference_rule,"UID"));
  tests_assert(test_update_para_property(reference_rule,"copied","=> @peer:x",false),
               "initialise paragraph reference rule through a transaction");
  object* text_rule=object_new(0,0,"onr test rule");
  char text_rule_uid[MAX_UID_LEN];
  snprintf(text_rule_uid,sizeof(text_rule_uid),"%s",
           object_property(text_rule,"UID"));
  tests_assert(test_update_para_property(text_rule,"text","cat sat => @peer:words",false),
               "initialise paragraph text rule through a transaction");
  tests_assert(test_update_para_property(text_rule,"edit-done","=> true",false),
               "mark paragraph text rule for semantic version finalisation");
  tests_assert(test_update_para_property(observed_para,"peer",peer_uid,false),
               "link paragraph to reference peer through a transaction");
  tests_assert(test_update_para_property(observed_para,"Rules",reference_rule_uid,false),
               "attach reference rule through a transaction");
  tests_assert(test_update_para_property(observed_para,"Rules",text_rule_uid,true),
               "attach text rule through a transaction");
  onn_run_evaluators(observed_para_uid,0);
  drain_para_test_onn();
  tests_assert_equal(object_property(observed_para,"copied"),"20",
                     "paragraph rule resolves linked peer reference");
  tests_assert_equal(object_property_get_n(observed_para,"text",1),"the",
                     "paragraph text rule applies the linked words");
  tests_assert_equal_num(object_property_int32(observed_para,"ver-edit"),2,
                         "paragraph text rule advances ver-edit in the same commit");
  onn_run_evaluators(peer_uid,"30");
  drain_para_test_onn();
  tests_assert_equal(object_property(observed_para,"copied"),"30",
                     "paragraph re-evaluates when its linked peer changes");

  char para_uid[MAX_UID_LEN];
  object* para = new_para("cat sat mat", para_uid);
  tests_assert(test_set_user_viewing(para_uid),"select paragraph through the user transaction");
  tests_assert_equal(object_property(para, "ver-edit"), "1",
                     "paragraph starts with ver-edit 1");

  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND_AND_VIEW,.uid=para_uid,.value="rug"});
  char intent_key[MAX_UID_LEN + 32];
  snprintf(intent_key, sizeof(intent_key), "para-edit-intent-%s", para_uid);
  object* intent = onn_get_from_cache(object_property(responses, intent_key));
  tests_assert(intent != 0, "paragraph edit creates a semantic intent object");
  tests_assert(has_notify(intent, para_uid),
               "submitted paragraph intent subscribes its target");
  tests_assert(object_property_contains(intent, "is", "para") &&
               object_property_contains(intent, "is", "edit") &&
               object_property_contains(intent, "is", "intent"),
               "paragraph request type is para edit intent");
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
  tests_assert(!object_property(para, "edit-done"),
               "wrap-up removes the transient edit marker");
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
  tests_assert(test_set_user_viewing(rebase_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_REBASE_SETUP,
    .uid=rebase_uid,.index=2,.value="wild crazy"});
  char rebase_key[MAX_UID_LEN + 32];
  snprintf(rebase_key, sizeof(rebase_key), "para-edit-intent-%s", rebase_uid);
  object* rebase_intent = onn_get_from_cache(object_property(responses, rebase_key));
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
  drain_para_test_onn();
  tests_assert_property_values_equal(rebase, "text", "the wild crazy fat cat sat on me",
                     "target applies the rebased intent without duplicating its prefix");

  /* If the paragraph already shows the requested edit, the originator retires
     the pending edit but retains the subscription for later edits on this UID. */
  char satisfied_uid[MAX_UID_LEN];
  object* satisfied = new_para("the fat cat sat on me", satisfied_uid);
  tests_assert(test_set_user_viewing(satisfied_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_INSERT,.uid=satisfied_uid,.index=2,.value="wild"});
  char satisfied_key[MAX_UID_LEN + 32];
  snprintf(satisfied_key, sizeof(satisfied_key), "para-edit-intent-%s", satisfied_uid);
  object* satisfied_intent = onn_get_from_cache(object_property(responses, satisfied_key));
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
  tests_assert(has_notify(satisfied_intent, satisfied_uid),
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
  drain_para_test_onn();
  char replay_uid[MAX_UID_LEN];
  object* replay = new_para("cat sat mat", replay_uid);
  object* replay_intent = new_para_intent(replay_uid,
    "cat sat mat", "cat sat mat rug");
  drain_para_test_onn();
  tests_assert_property_values_equal(replay, "text", "cat sat mat rug",
                     "initial immutable intent is accepted");
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(replay_intent,"UID"),.value=replay_uid});
  drain_para_test_onn();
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
  tests_assert(test_set_user_viewing(superseded_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=superseded_uid,.value="rug"});
  drain_para_test_onn();
  tests_assert_property_values_equal(superseded, "text", "cat sat mat rug",
                     "first edit intent is accepted");
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,
    .uid=superseded_uid,.value="cat sat mat",.expected="7"});
  tests_assert(test_set_user_viewing(superseded_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_VIEW_RECONCILE});
  view = para_test_view_result;
  object* superseded_intent = para_edit_intent_for(superseded_uid);
  tests_assert(view->pending && !view->error,
               "an older compatible intent remains pending for automatic rebase");
  tests_assert_equal(object_property(superseded_intent,"base-ver-edit"),"7",
                     "automatic rebase advances the intent's semantic base version");
  tests_assert_property_values_equal(superseded_intent,"base-text","cat sat mat",
                     "automatic rebase uses the latest visible paragraph as its base");
  tests_assert_property_values_equal(superseded_intent,"text","cat sat mat rug",
                     "automatic rebase preserves the outstanding desired edit");
  drain_para_test_onn();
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
  drain_para_test_onn();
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
  drain_para_test_onn();
  object* reverse_insert = new_para_intent(reverse_disjoint_uid, "cat sat mat",
                                           "cat quickly sat mat");
  drain_para_test_onn();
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
  drain_para_test_onn();
  object* immutable_other = new_para_intent(immutable_retry_uid, "cat sat mat",
                                            "cat sat rug");
  drain_para_test_onn();
  tests_assert_property_values_equal(immutable_retry_target, "text",
                                     "cat quickly sat rug",
                     "separate immutable edits are both accepted from one base");
  run_para_test_action((para_test_action){.type=PARA_TEST_TARGET_UPDATE,
    .uid=immutable_retry_uid,.value="cat sat rug",.expected="4"});
  run_para_test_action((para_test_action){.type=PARA_TEST_INTENT_REALERT,
    .uid=object_property(immutable_original,"UID"),.value=immutable_retry_uid});
  drain_para_test_onn();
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
  drain_para_test_onn();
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
    drain_para_test_onn();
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
  drain_para_test_onn();
  tests_assert_property_values_equal(immutable_retry_target,"text","cat sat rug",
                     "an aged immutable retry cannot bypass the freshness window");
  object* immutable_retry_again = new_para_intent_at(immutable_retry_uid,"6",
    "cat sat rug","cat quickly sat rug");
  drain_para_test_onn();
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
  tests_assert(test_set_user_viewing(visible_conflict_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_SETUP_CONFLICT,
    .uid=visible_conflict_uid});
  drain_para_test_onn();
  run_para_test_action((para_test_action){.type=PARA_TEST_SETUP_LOCAL_CONFLICT,
    .uid=visible_conflict_uid});
  drain_para_test_onn();
  view = para_text_view_of("viewing");
  tests_assert(para_test_local_conflict!=0,
               "local paragraph intent fixture was created");
  tests_assert(view->pending && view->conflict,
               "an overlapping remote edit is surfaced as a visible conflict");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=visible_conflict_uid,.value="again"});
  drain_para_test_onn();
  tests_assert_property_values_equal(visible_conflict, "text", "the dog sat again",
                     "a new explicit edit resolves conflict from current target text");

  /* An over-age intent is ignored even when its desired text happens
     to be present already; it cannot mutate or advance the target. */
  char prefix_uid[MAX_UID_LEN];
  object* prefix = new_para("the fat cat sat on me", prefix_uid);
  tests_assert(test_update_para_target(prefix,"the fat cat sat on my rug ooo","7"),
               "set aged paragraph fixture through one transaction");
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
  tests_assert(!object_property(prefix, "edit-done"),
               "already-satisfied intent does not leave an edit marker");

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
  tests_assert(test_set_user_viewing(oversized_uid),"select paragraph through the user transaction");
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
  tests_assert(test_set_user_viewing(long_input_uid),"select paragraph through the user transaction");
  run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
    .uid=long_input_uid,.value=oversized_word});
  view = para_text_view_of("viewing");
  tests_assert(view->error,
               "an overlong incoming word is reported in the view");
  tests_assert_property_values_equal(long_input, "text", "short text",
                     "overlong incoming word does not partially alter the paragraph");

  /* A disconnected sender must not treat its remote replica as the
     authoritative paragraph. The intent remains pending until the owner
     processes it and syncs the changed paragraph back. */
  object* offline_para=object_new_from(
    "UID: uid-para-offline-target Ver: 1 Devices: uid-offline-owner Eval: eval_para_editor_test is: para editable ver-edit: 1 text: cat sat mat");
  tests_assert(offline_para && object_is_remote(offline_para),
               "offline paragraph fixture is a remote replica");

  object* remote_intent=object_new_from(
    "UID: uid-remote-edit-intent Ver: 1 Devices: uid-offline-owner is: para edit intent");
  tests_assert(remote_intent && object_is_remote(remote_intent) &&
               !object_mark_helper(remote_intent),
               "remote edit intents cannot grant themselves helper privileges");
  if(offline_para) {
    tests_assert(test_set_user_viewing("uid-para-offline-target"),"select offline paragraph through the user transaction");
    run_para_test_action((para_test_action){.type=PARA_TEST_APPEND,
      .uid="uid-para-offline-target",.value="rug"});
    object* offline_intent=para_edit_intent_for("uid-para-offline-target");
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

  /* Generic edits use target-type edit rules with mandatory ONN metadata
     compare-and-set guards. */
  char bcs_uid[MAX_UID_LEN];
  object* bcs = object_new(0, "eval_onr_rule", "bcs editable");
  snprintf(bcs_uid, sizeof(bcs_uid), "%s", object_property(bcs, "UID"));
  tests_assert(test_update_para_property(bcs,"colour","128",false),
               "initialise BCS target through a transaction");
  char bcs_ver[MAX_UID_LEN];
  snprintf(bcs_ver, sizeof(bcs_ver), "%s", object_property(bcs, "Ver"));
  int32_t responses_version = object_property_int32(responses, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_EDIT_INT,.uid=bcs_uid,
    .target_type="bcs",.key="colour",.number=111});

  char rule_key[MAX_UID_LEN + 24];
  snprintf(rule_key, sizeof(rule_key), "edit-rule-%s", bcs_uid);
  object* bcs_rule = onn_get_from_cache(object_property(responses, rule_key));
  tests_assert(bcs_rule != 0, "generic edit creates a rule response");
  tests_assert_equal_num(object_property_int32(responses, "Ver"),
                         responses_version + 1,
                         "response index creation commits once");
  tests_assert_equal_num(object_property_int32(bcs_rule, "Ver"), 2,
                         "multi-field edit-rule request commits once");
  tests_assert(object_property_contains(bcs_rule, "is", "bcs") &&
               object_property_contains(bcs_rule, "is", "edit") &&
               object_property_contains(bcs_rule, "is", "rule"),
               "generic BCS request type is bcs edit rule");
  tests_assert_equal(object_property(bcs_rule, "uid-match"), bcs_uid,
                     "generic edit rule matches target UID metadata");
  tests_assert_equal(object_property(bcs_rule, "ver-match"), bcs_ver,
                     "generic edit rule matches target Ver metadata");
  tests_assert_equal(object_property(bcs_rule, "onr-ping"), "1",
                     "generic edit rule retains its ONR ping field");
  tests_assert(has_notify(bcs_rule, bcs_uid),
               "generic edit rule subscribes its target");
  onn_loop();
  tests_assert_equal(object_property(bcs, "colour"), "111",
                     "generic BCS edit rule applies with matching version");

  /* A later simple edit uses the new target Ver and therefore becomes a new
     compare-and-set request, rather than replaying the old one. */
  int32_t bcs_rule_version = object_property_int32(bcs_rule, "Ver");
  run_para_test_action((para_test_action){.type=PARA_TEST_EDIT_INT,.uid=bcs_uid,
    .target_type="bcs",.key="colour",.number=55});
  tests_assert_equal_num(object_property_int32(bcs_rule, "Ver"),
                         bcs_rule_version + 1,
                         "reused edit-rule request commits atomically");
  onn_loop();
  tests_assert_equal(object_property(bcs, "colour"), "55",
                     "a new simple edit uses the latest target version");
  tests_assert_equal(object_property(bcs_rule, "onr-ping"), "2",
                     "a reused edit rule advances its ONR ping");
  tests_assert(has_notify(bcs_rule, bcs_uid),
               "a reused edit rule has its target subscription");

  /* A bcs edit rule matches the bcs type token even when another is-token
     precedes it on the target ("amazing bcs"). */
  char amazing_uid[MAX_UID_LEN];
  object* amazing_bcs = object_new(0, "eval_onr_rule", "amazing bcs");
  snprintf(amazing_uid, sizeof(amazing_uid), "%s", object_property(amazing_bcs, "UID"));
  tests_assert(test_update_para_property(amazing_bcs,"colour","128",false),
               "initialise amazing BCS target through a transaction");

  object* typed_rule = object_new(0, 0, "bcs edit rule");
  char typed_rule_uid[MAX_UID_LEN];
  snprintf(typed_rule_uid, sizeof(typed_rule_uid), "%s", object_property(typed_rule, "UID"));
  tests_assert(test_update_para_property(typed_rule,"uid-match",amazing_uid,false),
               "initialise typed rule UID guard through a transaction");
  tests_assert(test_update_para_property(typed_rule,"colour","128 => 111",false),
               "initialise typed rule RHS through a transaction");
  tests_assert(test_update_para_property(amazing_bcs,"Rules",typed_rule_uid,false),
               "attach typed rule through a target transaction");
  char amazing_ver[MAX_UID_LEN];
  snprintf(amazing_ver, sizeof(amazing_ver), "%s", object_property(amazing_bcs, "Ver"));
  tests_assert(test_update_para_property(typed_rule,"ver-match",amazing_ver,false),
               "set typed rule version through a transaction");
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "bcs edit rule matches the bcs token in amazing bcs");

  object* unguarded_rule = object_new(0, 0, "bcs edit rule");
  char unguarded_uid[MAX_UID_LEN];
  snprintf(unguarded_uid, sizeof(unguarded_uid), "%s", object_property(unguarded_rule, "UID"));
  tests_assert(test_update_para_property(unguarded_rule,"uid-match",amazing_uid,false),
               "initialise unguarded rule UID through a transaction");
  tests_assert(test_update_para_property(unguarded_rule,"colour","111 => 99",false),
               "initialise unguarded rule RHS through a transaction");
  tests_assert(test_update_para_property(amazing_bcs,"Rules",unguarded_uid,true),
               "attach unguarded rule through a target transaction");
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "generic edit rule without ver-match is rejected");

  /* A stale compare-and-set rule must not apply, even when its property LHS
     still matches. Refreshing ver-match makes the same operation applicable. */
  object* stale_rule = object_new(0, 0, "bcs edit rule");
  char stale_rule_uid[MAX_UID_LEN];
  snprintf(stale_rule_uid, sizeof(stale_rule_uid), "%s", object_property(stale_rule, "UID"));
  tests_assert(test_update_para_property(stale_rule,"uid-match",amazing_uid,false),
               "initialise stale rule UID through a transaction");
  tests_assert(test_update_para_property(stale_rule,"colour","111 => 55",false),
               "initialise stale rule RHS through a transaction");
  char stale_ver[MAX_UID_LEN];
  snprintf(stale_ver, sizeof(stale_ver), "%s", object_property(amazing_bcs, "Ver"));
  tests_assert(test_update_para_property(stale_rule,"ver-match",stale_ver,false),
               "initialise stale rule version through a transaction");
  tests_assert(test_update_para_property(amazing_bcs,"Rules",stale_rule_uid,true),
               "attach stale rule through a target transaction");
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "111",
                     "stale generic edit rule is rejected by ver-match");

  snprintf(amazing_ver, sizeof(amazing_ver), "%s", object_property(amazing_bcs, "Ver"));
  run_para_test_action((para_test_action){.type=PARA_TEST_PROPERTY_SET,
    .uid=object_property(stale_rule,"UID"),.value=amazing_ver,.key="ver-match"});
  onn_run_evaluators(amazing_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(amazing_bcs, "colour"), "55",
                     "generic edit rule applies after refreshing ver-match");
  /* Attached paragraph rules carry edit-done as an RHS marker. Multiple
     rules may run, but wrap-up advances the semantic version only once. */
  char rule_para_uid[MAX_UID_LEN];
  object* rule_para = new_para("the cat sat", rule_para_uid);
  tests_assert(test_update_para_property(rule_para,"title","old",false),
               "initialise paragraph title through a transaction");

  object* title_rule = object_new(0, 0, "para rule");
  tests_assert(test_update_para_property(title_rule,"title","old => new",false),
               "initialise title rule through a transaction");
  tests_assert(test_update_para_property(title_rule,"edit-done","=> true",false),
               "initialise title rule marker through a transaction");
  tests_assert(test_update_para_property(rule_para,"Rules",object_property(title_rule,"UID"),true),
               "attach title rule through a paragraph transaction");

  object* text_rule = object_new(0, 0, "para rule");
  tests_assert(test_update_para_property(text_rule,"text","the cat => the dog",false),
               "initialise text rule through a transaction");
  tests_assert(test_update_para_property(text_rule,"edit-done","=> true",false),
               "initialise text rule marker through a transaction");
  tests_assert(test_update_para_property(rule_para,"Rules",object_property(text_rule,"UID"),true),
               "attach text rule through a paragraph transaction");

  onn_run_evaluators(rule_para_uid, 0);
  onn_loop();
  tests_assert_equal(object_property(rule_para, "title"), "new",
                     "attached paragraph rule changes the title");
  tests_assert_property_values_equal(rule_para, "text", "the dog sat",
                     "attached paragraph rule changes the text");
  tests_assert_equal(object_property(rule_para, "ver-edit"), "2",
                     "multiple attached rules advance ver-edit only once");
  tests_assert(!object_property(rule_para, "edit-done"),
               "attached-rule marker is removed before observers see the paragraph");

  /* Alerted paragraph edit rules have the same marker, plus their ONN guards. */
  char alerted_para_uid[MAX_UID_LEN];
  object* alerted_para = new_para("the dog sat", alerted_para_uid);
  object* alerted_rule = object_new(0, 0, "para edit rule");
  tests_assert(test_update_para_property(alerted_rule,"uid-match",alerted_para_uid,false),
               "initialise alerted rule UID through a transaction");
  tests_assert(test_update_para_property(alerted_rule,"ver-match",object_property(alerted_para,"Ver"),false),
               "initialise alerted rule version through a transaction");
  tests_assert(test_update_para_property(alerted_rule,"text","the dog => the fox",false),
               "initialise alerted rule RHS through a transaction");
  tests_assert(test_update_para_property(alerted_rule,"edit-done","=> true",false),
               "initialise alerted rule marker through a transaction");
  tests_assert(test_update_para_property(alerted_rule,"Notifying",alerted_para_uid,true),
               "subscribe alerted rule through a transaction");
  onn_loop();
  tests_assert_property_values_equal(alerted_para, "text", "the fox sat",
                     "Alerted paragraph rule changes the text");
  tests_assert_equal(object_property(alerted_para, "ver-edit"), "2",
                     "Alerted paragraph rule advances ver-edit");
  tests_assert(!object_property(alerted_para, "edit-done"),
               "Alerted-rule marker is removed before observers see the paragraph");

}
