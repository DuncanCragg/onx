
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <lib/tests.h>

#include <onx/log.h>
#include <onx/time.h>
#include <lib/items.h>

#include <onr.h>
#include <ont.h>

#include "test-helpers.h"

// Test mutations are dispatched by an evaluator so observed objects are always
// edited transactionally, just as production request handlers edit rule objects.
typedef enum {
  RULE_TEST_SET,
  RULE_TEST_ADD,
  RULE_TEST_REMOVE,
  RULE_TEST_INSERT
} rule_test_edit_kind;

typedef struct {
  object* target;
  char* path;
  char* value;
  rule_test_edit_kind kind;
  object_edit_result result;
} rule_test_edit;

static char rule_test_driver_uid[MAX_UID_LEN];
static bool rule_test_driver_ready=false;
#define RULE_TEST_MAX_PENDING_EDITS 64
static rule_test_edit rule_test_pending_edits[RULE_TEST_MAX_PENDING_EDITS];
static size_t rule_test_pending_count=0;
static bool rule_test_driver_scheduled=false;
static object* rule_test_guard_rule=0;
static object* rule_test_guard_target=0;

static bool apply_rule_test_edit(object* shadow, void* context){
  rule_test_edit* edit=context;
  switch(edit->kind){
    case RULE_TEST_SET:
      edit->result=object_property_set(shadow,edit->path,edit->value);
      break;
    case RULE_TEST_ADD:
      edit->result=object_property_add(shadow,edit->path,edit->value);
      break;
    case RULE_TEST_REMOVE:
      edit->result=object_property_remove(shadow,edit->path,edit->value);
      break;
    case RULE_TEST_INSERT:
      edit->result=object_property_insert(shadow,edit->path,edit->value);
      break;
  }
  return edit->result!=OBJECT_EDIT_FAILED;
}

static bool evaluate_rule_test_driver(object* shadow, void* context){
  (void)shadow;
  (void)context;
  size_t count=rule_test_pending_count;
  bool refresh_guard=false;
  for(size_t i=0;i<count;i++){
    rule_test_edit* edit=&rule_test_pending_edits[i];
    if(edit->target==rule_test_guard_target ||
       (edit->target==rule_test_guard_rule &&
        strcmp(edit->path,"Notifying") &&
        strcmp(edit->path,"onr-ping") &&
        strcmp(edit->path,"uid-match") &&
        strcmp(edit->path,"ver-match"))){
      refresh_guard=true;
      break;
    }
  }
  rule_test_pending_count=0;
  rule_test_driver_scheduled=false;

  for(size_t i=0;i<count;i++){
    rule_test_edit* edit=&rule_test_pending_edits[i];
    if(object_transaction(edit->target,apply_rule_test_edit,edit)==
       OBJECT_TRANSACTION_FAILED){
      log_write("rule test transaction failed for %s %s\n",
                object_property(edit->target,"UID"),edit->path);
    }
  }
  if(refresh_guard && rule_test_guard_rule && rule_test_guard_target){
    object_property_set(rule_test_guard_rule,"ver-match",
                        object_property(rule_test_guard_target,"Ver"));
  }
  return true;
}

static void init_rule_test_driver(void){
  if(rule_test_driver_ready) return;
  onn_set_evaluators("eval_rule_test_driver",evaluate_rule_test_driver,0);
  object* driver=object_new(0,"eval_rule_test_driver","rule test driver");
  if(!driver) return;
  snprintf(rule_test_driver_uid,sizeof(rule_test_driver_uid),"%s",
           object_property(driver,"UID"));
  rule_test_driver_ready=true;
}

static object_edit_result rule_test_mutate(object* target, char* path,
                                           char* value,
                                           rule_test_edit_kind kind){
  init_rule_test_driver();
  if(!rule_test_driver_ready || !target) return OBJECT_EDIT_FAILED;
  if(rule_test_pending_count>=RULE_TEST_MAX_PENDING_EDITS){
    return OBJECT_EDIT_FAILED;
  }
  rule_test_pending_edits[rule_test_pending_count++]=
    (rule_test_edit){target,path,value,kind,OBJECT_EDIT_FAILED};
  if(!rule_test_driver_scheduled){
    rule_test_driver_scheduled=true;
    onn_run_evaluators(rule_test_driver_uid,0);
  }
  /* The queued mutation is applied on the next onn_loop(), allowing several
     rule fields to be updated before their target evaluator is notified. */
  return OBJECT_EDIT_CHANGED;
}

static object_edit_result test_property_set(object* target,char* path,char* value){
  return rule_test_mutate(target,path,value,RULE_TEST_SET);
}

static object_edit_result test_property_add(object* target,char* path,char* value){
  return rule_test_mutate(target,path,value,RULE_TEST_ADD);
}

static object_edit_result test_property_remove(object* target,char* path,char* value){
  return rule_test_mutate(target,path,value,RULE_TEST_REMOVE);
}

static object_edit_result test_property_insert(object* target,char* path,char* value){
  return rule_test_mutate(target,path,value,RULE_TEST_INSERT);
}

static void rule_test_set_alerted_guards(object* rule,object* target){
  rule_test_guard_rule=rule;
  rule_test_guard_target=target;
  if(!rule || !target) return;
  object_property_set(rule,"uid-match",object_property(target,"UID"));
  object_property_set(rule,"ver-match",object_property(target,"Ver"));
}

static void rule_test_loop(void){
  bool driver_was_scheduled=rule_test_driver_scheduled;
  onn_loop();
  if(driver_was_scheduled) onn_loop();
}

// ---------------------------------------------------------------------------------

static void send_edit(object* edit, char* key, char* rule){
  test_property_set(edit, key, rule);
  rule_test_loop();
  test_property_set(edit, key, 0);
  rule_test_loop();
}

void run_evaluate_change_rule_tests() {

  log_write("------change rule tests-----\n");

  onn_set_evaluators("eval_onr_rule", evaluate_onr_rule, 0);
  onn_set_evaluators("eval_changeable", evaluate_onr_rule, 0);

  object* message_target=object_new(0, "eval_changeable", "message");
  char* message_uid=object_property(message_target, "UID");
  object* message_rule=object_new(0, 0, "message change rule");
  rule_test_set_alerted_guards(message_rule,message_target);
  tests_assert(!object_property(message_target,"text"),
               "new message starts without a text property");
  test_property_set(message_rule,"text","=> @. mango");
  rule_test_loop();
  test_property_add(message_rule,"Notifying",message_uid);
  rule_test_loop();
  tests_assert_equal(object_property(message_target,"text"),"mango",
                     "eval_changeable applies an empty-LHS @. edit to a new message");
  rule_test_set_alerted_guards(0,0);

  object* target=object_new(0, "eval_onr_rule", "fruit tracker");
  char* targetuid=object_property(target, "UID");

  object* edit=object_new(0, 0, "fruit tracker rule");
  rule_test_set_alerted_guards(edit,target);
  test_property_add(edit, "Notifying", targetuid);

  // ----- set and append --------------

  test_property_set(edit, "fruits", "=> mango orange fig");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "mango",
                     "evaluate_onr_rule set fruits to 'mango orange fig'");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule set fruits to 'mango orange fig'");
  tests_assert_equal(object_property(target, "fruits:3"), "fig",
                     "evaluate_onr_rule set fruits to 'mango orange fig'");

  test_property_set(edit, "fruits", "=> mango");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits"), "mango",
                     "evaluate_onr_rule set fruits to 'mango'");

  test_property_set(edit, "fruits", "=> @. orange");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "mango",
                     "evaluate_onr_rule set fruits to 'mango orange'");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule set fruits to 'mango orange'");

  test_property_set(edit, "fruits", "=> @. fig banana tangerine");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "mango",
                     "evaluate_onr_rule set fruits to 'mango orange fig banana tangerine'");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule set fruits to 'mango orange fig banana tangerine'");
  tests_assert_equal(object_property(target, "fruits:3"), "fig",
                     "evaluate_onr_rule set fruits to 'mango orange fig banana tangerine'");
  tests_assert_equal(object_property(target, "fruits:4"), "banana",
                     "evaluate_onr_rule set fruits to 'mango orange fig banana tangerine'");
  tests_assert_equal(object_property(target, "fruits:5"), "tangerine",
                     "evaluate_onr_rule set fruits to 'mango orange fig banana tangerine'");

  test_property_set(edit, "fruits", 0);

  // ----- delete from list -------

  test_property_set(edit, "fruits\\:3", "=>");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "mango",
                     "evaluate_onr_rule deletes middle item: 'fig'");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule deletes middle item: 'fig'");
  tests_assert_equal(object_property(target, "fruits:3"), "banana",
                     "evaluate_onr_rule deletes middle item: 'fig'");
  tests_assert_equal(object_property(target, "fruits:4"), "tangerine",
                     "evaluate_onr_rule deletes middle item: 'fig'");
  test_property_set(edit, "fruits\\:3", 0);

  test_property_set(edit, "fruits\\:1", "=>");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "orange",
                     "evaluate_onr_rule deletes first item 'mango'");
  tests_assert_equal(object_property(target, "fruits:2"), "banana",
                     "evaluate_onr_rule deletes first item 'mango'");
  tests_assert_equal(object_property(target, "fruits:3"), "tangerine",
                     "evaluate_onr_rule deletes first item 'mango'");
  test_property_set(edit, "fruits\\:1", 0);

  test_property_set(edit, "fruits\\:3", "=>");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "orange",
                     "evaluate_onr_rule deletes last item 'tangerine'");
  tests_assert_equal(object_property(target, "fruits:2"), "banana",
                     "evaluate_onr_rule deletes last item 'tangerine'");
  tests_assert_equal_num(object_property_length(target, "fruits"), 2,
                     "evaluate_onr_rule fruits is len 2");
  test_property_set(edit, "fruits\\:3", 0);

  test_property_set(edit, "fruits", "=>");
  rule_test_loop();
  tests_assert(         !object_property(       target, "fruits"),
                     "evaluate_onr_rule deletes all fruit");
  tests_assert_equal_num(object_property_length(target, "fruits"), 0,
                     "evaluate_onr_rule fruits is len 2");
  test_property_set(edit, "fruits", 0);

  test_property_set(edit, "text", "=> @. banana");
  rule_test_loop();
  tests_assert_equal(object_property(target, "text"), "banana",
                     "empty-LHS @. creates an absent property");

  test_property_set(edit, "text", 0);
  rule_test_loop();
  // ----- set in list -------

  test_property_set(edit, "fruits", "=> mango @. banana");
  rule_test_loop();
  test_property_set(edit, "fruits", "=> fig orange @. papaya apple");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "fig",
                     "evaluate_onr_rule sets fruits:1 to fig");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule sets fruits:2 to orange");
  tests_assert_equal(object_property(target, "fruits:3"), "mango",
                     "evaluate_onr_rule sets fruits:3 to mango");
  tests_assert_equal(object_property(target, "fruits:4"), "banana",
                     "evaluate_onr_rule sets fruits:4 to banana");
  tests_assert_equal(object_property(target, "fruits:5"), "papaya",
                     "evaluate_onr_rule sets fruits:5 to papaya");
  tests_assert_equal(object_property(target, "fruits:6"), "apple",
                     "evaluate_onr_rule sets fruits:6 to apple");

  test_property_set(edit, "fruits", 0);

  test_property_set(edit, "fruits\\:1", "=> potato");
  test_property_set(edit, "fruits\\:3", "=>");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "potato",
                     "evaluate_onr_rule sets fruits:1 to potato");
  tests_assert_equal(object_property(target, "fruits:2"), "orange",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal(object_property(target, "fruits:3"), "banana",
                     "evaluate_onr_rule has deleted mango");
  tests_assert_equal(object_property(target, "fruits:4"), "papaya",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal(object_property(target, "fruits:5"), "apple",
                     "evaluate_onr_rule leaves value");
  test_property_set(edit, "fruits\\:1", 0);
  test_property_set(edit, "fruits\\:3", 0);

  // ----- prepend in list -------

  test_property_set(edit, "fruits", "=> tangerine @.");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "tangerine",
                     "evaluate_onr_rule set fruits to 'tangerine potato ...'");
  tests_assert_equal(object_property(target, "fruits:2"), "potato",
                     "evaluate_onr_rule set fruits to 'tangerine potato ...'");

  test_property_set(edit, "fruits", "=> grapes @.");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "grapes",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:2"), "tangerine",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:3"), "potato",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:4"), "orange",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:5"), "banana",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:6"), "papaya",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert_equal(object_property(target, "fruits:7"), "apple",
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");
  tests_assert(     !object_property(target, "fruits:8"),
                     "evaluate_onr_rule set fruits to 'grapes tangerine potato orange banana papaya apple'");

  test_property_set(edit, "fruits", 0);

  // ----- insert in list -------

  test_property_set(edit, "fruits\\:3", "=> carrot swedes");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "grapes",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal(object_property(target, "fruits:2"), "tangerine",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal(object_property(target, "fruits:3"), "carrot",
                     "evaluate_onr_rule replaces banana with carrot");
  tests_assert_equal(object_property(target, "fruits:4"), "swedes",
                     "evaluate_onr_rule inserts swedes");
  tests_assert_equal(object_property(target, "fruits:5"), "orange",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal(object_property(target, "fruits:6"), "banana",
                     "evaluate_onr_rule leaves value");
  tests_assert_equal_num(object_property_length(target, "fruits"), 8,
                     "evaluate_onr_rule fruits is len 8");
  test_property_set(edit, "fruits\\:3", 0);

  test_property_set(edit, "fruits\\:1", "=> sprouts broccoli cabbage");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:1"), "sprouts",
                     "evaluate_onr_rule replaces grapes with veg");
  tests_assert_equal(object_property(target, "fruits:2"), "broccoli",
                     "evaluate_onr_rule replaces grapes with veg");
  tests_assert_equal(object_property(target, "fruits:3"), "cabbage",
                     "evaluate_onr_rule replaces grapes with veg");
  tests_assert_equal(object_property(target, "fruits:4"), "tangerine",
                     "evaluate_onr_rule leaves 2nd");
  tests_assert_equal_num(object_property_length(target, "fruits"), 10,
                     "evaluate_onr_rule fruits is len 10");
  test_property_set(edit, "fruits\\:1", 0);

  test_property_set(edit, "fruits\\:11", "=> peas courgette");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:10"), "apple",
                     "evaluate_onr_rule can append multi to size+1");
  tests_assert_equal(object_property(target, "fruits:11"), "peas",
                     "evaluate_onr_rule can append multi to size+1");
  tests_assert_equal(object_property(target, "fruits:12"), "courgette",
                     "evaluate_onr_rule can append multi to size+1");
  tests_assert_equal_num(object_property_length(target, "fruits"), 12,
                     "evaluate_onr_rule fruits is len 12");
  test_property_set(edit, "fruits\\:11", 0);

  test_property_set(edit, "fruits\\:12", "=> turnip beans");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:11"), "peas",
                     "evaluate_onr_rule can append multi on last/size");
  tests_assert_equal(object_property(target, "fruits:12"), "turnip",
                     "evaluate_onr_rule can append multi on last/size");
  tests_assert_equal(object_property(target, "fruits:13"), "beans",
                     "evaluate_onr_rule can append multi on last/size");
  tests_assert_equal_num(object_property_length(target, "fruits"), 13,
                     "evaluate_onr_rule fruits is len 13");
  test_property_set(edit, "fruits\\:12", 0);

  test_property_set(edit, "fruits\\:15", "=> gravy");
  rule_test_loop();
  tests_assert_equal_num(object_property_length(target, "fruits"), 13,
                     "evaluate_onr_rule can't append on size+2");
  test_property_set(edit, "fruits\\:15", 0);

  test_property_set(edit, "fruits\\:12", "=> cranberry gravy @. mustard tartare");
  rule_test_loop();
  tests_assert_equal(object_property(target, "fruits:11"), "peas",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:12"), "cranberry",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:13"), "gravy",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:14"), "turnip",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:15"), "mustard",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:16"), "tartare",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal(object_property(target, "fruits:17"), "beans",
                     "evaluate_onr_rule indexed prepend and append");
  tests_assert_equal_num(object_property_length(target, "fruits"), 17,
                     "evaluate_onr_rule fruits is len 17");
  test_property_set(edit, "fruits\\:12", 0);

  // ----- expected state, # and *, all-or-none, coordinates and escapes -----

  object* target2 = object_new(0, "eval_onr_rule", "fruit tracker");
  char target2uid[128];
  snprintf(target2uid, 128, "%s", object_property(target2, "UID"));

  object* edit2 = object_new(0, 0, "fruit tracker rule");
  rule_test_set_alerted_guards(edit2,target2);
  test_property_add(edit2, "Notifying", target2uid);

  send_edit(edit2, "fruits", "=> grapes pear plum");
  send_edit(edit2, "fruits\\:2", "pear => kiwi");
  tests_assert_equal(object_property(target2, "fruits:2"), "kiwi",
                     "expected 'pear' is there: replaced with kiwi");
  send_edit(edit2, "fruits\\:2", "pear => lime");
  tests_assert_equal(object_property(target2, "fruits:2"), "kiwi",
                     "expected 'pear' isn't there: left alone");
  send_edit(edit2, "fruits\\:2", "kiwi plum => lemon");
  tests_assert_equal(object_property(target2, "fruits:2"), "lemon",
                     "two expected items replaced by one");
  tests_assert_equal_num(object_property_length(target2, "fruits"), 2,
                     "fruits is len 2");
  send_edit(edit2, "fruits", "grapes lemon => melon");
  tests_assert_equal(object_property(target2, "fruits"), "melon",
                     "whole expected value replaced");
  send_edit(edit2, "fruits\\:1", "melon =>");
  tests_assert(     !object_property(target2, "fruits"),
                     "expected item deleted");

  send_edit(edit2, "fruits", "# => grapes");
  tests_assert_equal(object_property(target2, "fruits"), "grapes",
                     "# sets an absent property");
  send_edit(edit2, "fruits", "# => pear");
  tests_assert_equal(object_property(target2, "fruits"), "grapes",
                     "# leaves a present property alone");
  send_edit(edit2, "fruits\\:2", "# => pear");
  tests_assert_equal(object_property(target2, "fruits:2"), "pear",
                     "# at size+1 appends");
  send_edit(edit2, "fruits\\:2", "# => plum");
  tests_assert_equal(object_property(target2, "fruits:2"), "pear",
                     "# at an occupied index is refused");
  send_edit(edit2, "fruits\\:5", "# => fig");
  tests_assert_equal_num(object_property_length(target2, "fruits"), 2,
                     "# past size+1 is refused");
  send_edit(edit2, "fruits\\:1", "* => apple");
  tests_assert_equal(object_property(target2, "fruits:1"), "apple",
                     "* replaces any present value");
  send_edit(edit2, "fruits", "* => #");
  tests_assert(     !object_property(target2, "fruits"),
                     "* => # deletes a present property");

  send_edit(edit2, "fruits", "=> a b c");
  test_property_set(edit2, "fruits\\:1", "a => x");
  test_property_set(edit2, "fruits\\:3", "zzz => y");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "a",
                     "all-or-none: nothing applied while one key doesn't hold");
  test_property_set(edit2, "fruits\\:3", "c => y");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "x",
                     "all-or-none: both applied once both hold");
  tests_assert_equal(object_property(target2, "fruits:2"), "b",
                     "all-or-none: leaves the rest");
  tests_assert_equal(object_property(target2, "fruits:3"), "y",
                     "all-or-none: both applied once both hold");
  test_property_set(edit2, "fruits\\:1", 0);
  test_property_set(edit2, "fruits\\:3", 0);

  send_edit(edit2, "fruits", "=> p q r s");
  test_property_set(edit2, "fruits\\:2", "=>");
  test_property_set(edit2, "fruits\\:4", "=> t @.");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:2"), "r",
                     "first RHS deletes q");
  tests_assert_equal(object_property(target2, "fruits:3"), "s",
                     "later RHS sees the list after q was deleted");
  tests_assert_equal(object_property(target2, "fruits:4"), "t",
                     "later RHS appends t at the current end");
  test_property_set(edit2, "fruits\\:2", 0);
  test_property_set(edit2, "fruits\\:4", 0);

  // ----- independent, non-mergeable edits to the same list -------

  send_edit(edit2, "fruits", "=> a b c d e f");

  test_property_set(edit2, "fruits\\:3", "=> x @.");
  test_property_set(edit2, "fruits\\:1", "=> y @.");
  rule_test_loop();

  tests_assert_equal(object_property(target2, "fruits:1"), "y", "independent edits: insertion at 1");
  tests_assert_equal(object_property(target2, "fruits:2"), "a", "independent edits: preserves a");
  tests_assert_equal(object_property(target2, "fruits:3"), "b", "independent edits: preserves b");
  tests_assert_equal(object_property(target2, "fruits:4"), "x", "independent edits: insertion at 3");
  tests_assert_equal(object_property(target2, "fruits:5"), "c", "independent edits: preserves c");
  tests_assert_equal(object_property(target2, "fruits:6"), "d", "independent edits: preserves d");
  tests_assert_equal_num(object_property_length(target2, "fruits"), 8, "independent edits: both insertions applied");

  test_property_set(edit2, "fruits\\:1", 0);
  test_property_set(edit2, "fruits\\:3", 0);

  // ---------

  rule_test_loop();

  send_edit(edit2, "fruits", "=> \\=> \\# \\\\x \\*");
  tests_assert_equal(object_property(target2, "fruits:1"), "=>",
                     "\\=> is the word =>");
  tests_assert_equal(object_property(target2, "fruits:2"), "#",
                     "\\# is the word #");
  tests_assert_equal(object_property(target2, "fruits:3"), "\\x",
                     "\\\\x is \\x");
  tests_assert_equal(object_property(target2, "fruits:4"), "*",
                     "\\* is the word *");
  send_edit(edit2, "fruits\\:2", "\\# => bang");
  tests_assert_equal(object_property(target2, "fruits:2"), "bang",
                     "an escaped expected token matches literally");

  test_property_set(edit2, "fruits", "=> one two");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "one",
                     "unindexed RHS replaces the complete property");

  /* ver-match makes a notifying request one-shot without an edit ledger. */
  test_property_set(edit2, "fruits", 0);
  char target2ver[32];
  snprintf(target2ver, sizeof(target2ver), "%s", object_property(target2, "Ver"));
  object_property_set(edit2, "ver-match", target2ver);
  test_property_set(edit2, "fruits", "=> @. three");
  rule_test_loop();
  tests_assert_equal_num(object_property_length(target2, "fruits"), 3,
                         "unindexed @. appends to the current list");
  test_property_set(edit2, "onr-ping", "1");
  rule_test_loop();
  tests_assert_equal_num(object_property_length(target2, "fruits"), 3,
                         "stale ver-match prevents replay without a ledger");
  test_property_set(edit2, "fruits", 0);
  object_property_set(edit2, "ver-match", 0);

  test_property_set(edit2, "fruits\\:1", "zzz => yyy");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "one",
                     "a non-matching LHS changes nothing");
  test_property_set(target2, "fruits:1", "zzz");
  test_property_set(edit2, "onr-ping", "2");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "yyy",
                     "a later notification retries a rule whose LHS now matches");
  test_property_set(edit2, "fruits\\:1", 0);

  test_property_set(edit2, "uid-match", "uid-not-this-target");
  test_property_set(edit2, "fruits", "=> inert");
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits:1"), "yyy",
                     "a mismatched uid-match prevents application");
  test_property_set(edit2, "uid-match", target2uid);
  rule_test_loop();
  tests_assert_equal(object_property(target2, "fruits"), "inert",
                     "restoring uid-match makes the rule applicable");
  test_property_set(edit2, "fruits", 0);

  /* edit-target is no longer a delivery alias: only uid-match identifies
     the recipient of a notifying rule. */
  object* legacy_target = object_new(0, "eval_onr_rule", "fruit tracker");
  char legacy_target_uid[128];
  snprintf(legacy_target_uid, sizeof(legacy_target_uid), "%s",
           object_property(legacy_target, "UID"));
  object* legacy_edit = object_new(0, 0, "fruit tracker rule");
  test_property_add(legacy_edit, "Notifying", legacy_target_uid);
  test_property_set(legacy_edit, "edit-target", legacy_target_uid);
  send_edit(legacy_edit, "fruits", "=> legacy");
  tests_assert(!object_property(legacy_target, "fruits"),
               "edit-target alone does not identify a notifying rule recipient");

  rule_test_loop(); time_delay_ms(150);

  // ----- a failed LHS can be retried by a later onr-ping -----

  object* target3 = object_new(0, "eval_onr_rule", "fruit tracker");
  char target3uid[128];
  snprintf(target3uid, sizeof(target3uid), "%s", object_property(target3, "UID"));

  object* edit3 = object_new(0, 0, "fruit tracker rule");
  rule_test_set_alerted_guards(edit3,target3);
  test_property_add(edit3, "Notifying", target3uid);

  send_edit(edit3, "fruits", "=> grapes pear");
  test_property_set(edit3, "fruits\\:1", "kiwi => lime");
  rule_test_loop();
  tests_assert_equal(object_property(target3, "fruits:1"), "grapes",
                     "a failed LHS leaves the target unchanged");
  test_property_set(target3, "fruits:1", "kiwi");
  test_property_set(edit3, "onr-ping", "1");
  rule_test_loop();
  tests_assert_equal(object_property(target3, "fruits:1"), "lime",
                     "a later ping applies the now-matching rule");

  rule_test_loop(); time_delay_ms(150);

  // ----- target-type change rules and mandatory optimistic locking -----

  object* bcs_target = object_new(0, "eval_onr_rule", "amazing bcs");
  char bcs_uid[MAX_UID_LEN];
  snprintf(bcs_uid, sizeof(bcs_uid), "%s", object_property(bcs_target, "UID"));
  test_property_set(bcs_target, "brightness", "128");
  rule_test_loop();

  object* bcs_rule = object_new(0, 0, "bcs change rule");
  rule_test_set_alerted_guards(bcs_rule,bcs_target);
  test_property_set(bcs_rule, "brightness", "128 => 220");
  test_property_add(bcs_rule, "Notifying", bcs_uid);
  rule_test_loop();
  tests_assert_equal(object_property(bcs_target, "brightness"), "220",
                     "bcs change rule matches a target with additional is-tags");
  rule_test_set_alerted_guards(0,0);

  test_property_remove(bcs_rule, "Notifying", bcs_uid);
  test_property_set(bcs_target, "brightness", "128");
  test_property_add(bcs_rule, "Notifying", bcs_uid);
  rule_test_loop();
  tests_assert_equal(object_property(bcs_target, "brightness"), "128",
                     "stale ver-match prevents a second application");

  object* unguarded_target = object_new(0, "eval_onr_rule", "bcs");
  char unguarded_uid[MAX_UID_LEN];
  snprintf(unguarded_uid, sizeof(unguarded_uid), "%s",
           object_property(unguarded_target, "UID"));
  test_property_set(unguarded_target, "brightness", "128");
  object* unguarded_rule = object_new(0, 0, "bcs change rule");
  test_property_set(unguarded_rule, "uid-match", unguarded_uid);
  test_property_set(unguarded_rule, "brightness", "128 => 220");
  test_property_add(unguarded_rule, "Notifying", unguarded_uid);
  rule_test_loop();
  tests_assert_equal(object_property(unguarded_target, "brightness"), "128",
                     "change rule without ver-match is not applied");

}

void run_evaluate_onr_rule_tests() {

  log_write("------ONR rule tests-----\n");

  onn_set_evaluators("eval_onr_rule", evaluate_onr_rule, 0);

  {

  log_write("------owner authorisation applies to list rules-----\n");

  object* list_target=object_new(0,"eval_onr_rule","list");
  char list_target_uid[MAX_UID_LEN],foreign_rule_text[MAX_OBJ_TEXT_LEN];
  snprintf(list_target_uid,sizeof(list_target_uid),"%s",object_property(list_target,"UID"));
  snprintf(foreign_rule_text,sizeof(foreign_rule_text),
           "UID: uid-foreign-list-rule Ver: 1 Owner: uid-other-owner type: list rule injected: => unauthorised");
  object* foreign_list_rule=object_new_from(foreign_rule_text);
  object* owned_list_rule=object_new(0,0,"list rule");
  char* owned_list_rule_uid=object_property(owned_list_rule,"UID");
  test_property_set(owned_list_rule,"items","=> accepted");
  test_property_add(list_target,"Rules",object_property(foreign_list_rule,"UID"));
  test_property_add(list_target,"Rules",owned_list_rule_uid);
  rule_test_loop();
  onn_run_evaluators(list_target_uid,0);
  rule_test_loop();
  tests_assert(!object_property(list_target,"injected"),
               "a foreign-owned list rule is rejected");
  tests_assert_equal(object_property(list_target,"items"),"accepted",
                     "an owner-authorised attached list rule needs no UID or Ver guards");

  object* alerted_list_target=object_new(0,"eval_onr_rule","list");
  char alerted_list_uid[MAX_UID_LEN],alerted_list_ver[32],alerted_rule_text[MAX_OBJ_TEXT_LEN];
  snprintf(alerted_list_uid,sizeof(alerted_list_uid),"%s",object_property(alerted_list_target,"UID"));
  snprintf(alerted_list_ver,sizeof(alerted_list_ver),"%s",object_property(alerted_list_target,"Ver"));
  snprintf(alerted_rule_text,sizeof(alerted_rule_text),
           "UID: uid-foreign-notifying-list-rule Ver: 1 Owner: uid-other-owner type: list rule uid-match: %s ver-match: %s injected: => unauthorised",
           alerted_list_uid,alerted_list_ver);
  object* foreign_notifying_rule=object_new_from(alerted_rule_text);
  tests_assert(foreign_notifying_rule!=0,"foreign notifying list rule is created");
  tests_assert(object_property_add(foreign_notifying_rule,"Notifying",alerted_list_uid),
               "foreign notifying list rule subscribes its target");
  tests_assert(tests_has_notify(foreign_notifying_rule,alerted_list_uid),
               "foreign notifying list rule has its target subscription");
  rule_test_loop();
  tests_assert(!object_property(alerted_list_target,"injected"),
               "foreign-owned notifying list rule is rejected with matching UID and Ver");

  object* uid_guard_target=object_new(0,"eval_onr_rule","list");
  char uid_guard_target_uid[MAX_UID_LEN];
  snprintf(uid_guard_target_uid,sizeof(uid_guard_target_uid),"%s",
           object_property(uid_guard_target,"UID"));
  object* uid_guard_rule=object_new(0,0,"list rule");
  object_property_set(uid_guard_rule,"uid-match","uid-not-this-target");
  object_property_set(uid_guard_rule,"ver-match",object_property(uid_guard_target,"Ver"));
  object_property_set(uid_guard_rule,"injected","=> wrong recipient");
  tests_assert(object_property_add(uid_guard_rule,"Notifying",uid_guard_target_uid),
               "Alerted list rule with mismatched UID is attached to its notification");
  tests_assert(tests_has_notify(uid_guard_rule,uid_guard_target_uid),
               "Alerted list rule with mismatched UID has its notification");
  rule_test_loop();
  tests_assert(!object_property(uid_guard_target,"injected"),
               "Alerted list rule does not run when uid-match names another object");

  log_write("------basic token rewrite test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule, "UID");

  test_property_set(rule,"x","20 => 30");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");

  test_property_set(target, "Rules", ruleuid);
  test_property_set(target, "x", "20");

  onn_run_evaluators(targetuid, 0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"30",
                    "20 rewrites to 30");

  test_property_set(rule,"x","99 => 40");

  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"30",
                    "not 20 (99) doesn't rewrite to 40");

  test_property_set(rule,"x","30 => 40");

  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"40",
                    "that 30 now rewrites to 40");

  } /* ---------------- */ {

  log_write("------Cyrus sequence rewrite and RHS ordering test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule, "UID");
  test_property_set(rule,"text","b => d");
  test_property_set(rule,"x","20 => 30");
  test_property_set(rule,"y","=> @x");
  test_property_set(rule,"onr-ping","1");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");
  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"text","a b c a b c");
  test_property_set(target,"x","20");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"text:1"),"a",
                     "sequence rewrite preserves first prefix");
  tests_assert_equal(object_property(target,"text:2"),"d",
                     "b => d rewrites the first occurrence");
  tests_assert_equal(object_property(target,"text:4"),"a",
                     "sequence rewrite preserves second prefix");
  tests_assert_equal(object_property(target,"text:5"),"d",
                     "b => d rewrites every occurrence");
  tests_assert_equal(object_property(target,"x"),"30",
                     "earlier RHS rewrites x");
  tests_assert_equal(object_property(target,"y"),"30",
                     "later RHS reference observes the rewritten x");
  tests_assert(!object_property(target,"onr-ping"),
               "onr-* rule properties are administrative, not target conditions");

  object* splice_rule=object_new(0,0,"onr test rule");
  char* splice_rule_uid=object_property(splice_rule,"UID");
  test_property_set(splice_rule,"text","b => left @. right");
  object* splice_target=object_new(0,"eval_onr_rule","onr test");
  char* splice_target_uid=object_property(splice_target,"UID");
  test_property_set(splice_target,"Rules",splice_rule_uid);
  test_property_set(splice_target,"text","a b c a b c");
  onn_run_evaluators(splice_target_uid,0);
  rule_test_loop();
  tests_assert_equal(object_property(splice_target,"text:2"),"left",
                     "@. inserts before a sequence match");
  tests_assert_equal(object_property(splice_target,"text:3"),"b",
                     "@. preserves the matched sequence");
  tests_assert_equal(object_property(splice_target,"text:4"),"right",
                     "@. inserts after a sequence match");
  tests_assert_equal(object_property(splice_target,"text:7"),"left",
                     "@. handles a second sequence match");
  tests_assert_equal(object_property(splice_target,"text:9"),"right",
                     "@. keeps the right insertion after the second match");

  object* wildcard_rule=object_new(0,0,"onr test rule");
  char* wildcard_rule_uid=object_property(wildcard_rule,"UID");
  test_property_set(wildcard_rule,"text","* => before @. after");
  object* wildcard_target=object_new(0,"eval_onr_rule","onr test");
  char* wildcard_target_uid=object_property(wildcard_target,"UID");
  test_property_set(wildcard_target,"text","one two three");
  test_property_set(wildcard_target,"Rules",wildcard_rule_uid);
  rule_test_loop();
  onn_run_evaluators(wildcard_target_uid,0);
  rule_test_loop();
  tests_assert_equal(object_property(wildcard_target,"text:1"),"before",
                     "wildcard @. inserts before the whole property");
  tests_assert_equal(object_property(wildcard_target,"text:2"),"one",
                     "wildcard @. preserves the whole property");
  tests_assert_equal(object_property(wildcard_target,"text:5"),"after",
                     "wildcard @. inserts after the whole property");
  tests_assert_property_values_equal(wildcard_target,"text",
                     "before one two three after",
                     "wildcard @. preserves and surrounds the complete property");

  test_property_set(splice_rule,"text","two => @.");
  test_property_set(splice_target,"text","one two three");
  rule_test_loop();
  tests_assert_equal(object_property(splice_target,"text:2"),"two",
                     "an empty @. RHS preserves its match");
  tests_assert_equal_num(object_property_length(splice_target,"text"),3,
                         "an empty @. RHS does not delete the property");

  /* A later RHS may refer to a value created by an earlier RHS. */
  object* ordered_rule=object_new(0,0,"onr test rule");
  char* ordered_rule_uid=object_property(ordered_rule,"UID");
  test_property_set(ordered_rule,"x","=> created");
  test_property_set(ordered_rule,"y","=> @x");
  object* ordered_target=object_new(0,"eval_onr_rule","onr test");
  char* ordered_target_uid=object_property(ordered_target,"UID");
  test_property_set(ordered_target,"Rules",ordered_rule_uid);
  onn_run_evaluators(ordered_target_uid,0);
  rule_test_loop();
  tests_assert_equal(object_property(ordered_target,"x"),"created",
                     "an earlier RHS creates a value");
  tests_assert_equal(object_property(ordered_target,"y"),"created",
                     "a later RHS can reference a value created earlier in the rule");

  } /* ---------------- */ {

  log_write("------attached rule runs after target Ver changes-----\n");

  object* stable_rule=object_new(0,0,"onr test rule");
  char* stable_rule_uid=object_property(stable_rule,"UID");
  test_property_set(stable_rule,"x","20 => 30");
  object* stable_target=object_new(0,"eval_onr_rule","onr test");
  char* stable_target_uid=object_property(stable_target,"UID");
  test_property_set(stable_target,"Rules",stable_rule_uid);
  rule_test_loop();

  int32_t stable_target_version=object_property_int32(stable_target,"Ver");
  test_property_set(stable_target,"marker","one");
  rule_test_loop();
  test_property_set(stable_target,"marker","two");
  rule_test_loop();
  test_property_set(stable_target,"marker","three");
  rule_test_loop();
  tests_assert_equal_num(object_property_int32(stable_target,"Ver"),
                         stable_target_version+3,
                         "attached target Ver advances several times");

  test_property_set(stable_target,"x","20");
  rule_test_loop();
  onn_run_evaluators(stable_target_uid,0);
  rule_test_loop();
  tests_assert_equal(object_property(stable_target,"x"),"30",
                     "attached rule still runs after target Ver has changed several times");

  } /* ---------------- */ {

  log_write("------peer observation test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  test_property_set(rule,"y","=> @peer:x");

  object* peer=object_new(0,0,"peer");
  char* peeruid=object_property(peer,"UID");

  test_property_set(peer,"x","20");

  object* observer=object_new(0,"eval_onr_rule","onr test");
  char* observeruid=object_property(observer,"UID");

  test_property_set(observer,"Rules",ruleuid);
  test_property_set(observer,"peer", peeruid);

  onn_run_evaluators(observeruid,0);
  rule_test_loop();

  tests_assert_equal(object_property(observer,"y"),"20",
                     "observer reads peer x=20 and sets own y to 20");

  test_property_set(peer,"x","30");
  rule_test_loop();

  tests_assert_equal(object_property(observer,"y"),"30",
                     "observer reacts to peer x changing to 30");

  } /* ---------------- */ {

  log_write("------multiple condition test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  /* rewrite condition deliberately first, failing condition second */
  test_property_set(rule,"x","20 => 30");
  test_property_set(rule,"state","ready");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");

  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"x","20");
  test_property_set(target,"state","blocked");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"20",
                     "x not rewritten while state condition fails");

  test_property_set(target,"state","ready");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"30",
                     "x rewritten once all conditions match");

  } /* ---------------- */ {

  log_write("------all-or-none with two rewrites test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  test_property_set(rule,"x","20 => 30");
  test_property_set(rule,"y","5 => 6");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");

  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"x","20");
  test_property_set(target,"y","7");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"20",
                     "x not rewritten when y's rewrite condition fails");
  tests_assert_equal(object_property(target,"y"),"7",
                     "y left alone when it doesn't match");

  test_property_set(target,"y","5");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"30",
                     "both rewrites commit: x");
  tests_assert_equal(object_property(target,"y"),"6",
                     "both rewrites commit: y");

  } /* ---------------- */ {

  log_write("------absent (#) and present (*) conditions test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  test_property_set(rule,"x","20 => 30");
  test_property_set(rule,"flag","#");
  test_property_set(rule,"owner","*");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");

  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"x","20");
  test_property_set(target,"flag","on");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"20",
                     "flag present and owner absent: no rewrite");

  test_property_set(target,"flag",0);

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"20",
                     "flag now absent but owner still absent: no rewrite");

  test_property_set(target,"owner","bob");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"x"),"30",
                     "flag absent and owner present: rewrite");

  } /* ---------------- */ {

  log_write("------# and * on the left of a rewrite test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  test_property_set(rule,"mode","# => auto");
  test_property_set(rule,"tmp","* => #");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");

  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"tmp","junk");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"mode"),"auto",
                     "# => auto sets an absent property");
  tests_assert(     !object_property(target,"tmp"),
                     "* => # deletes a present property");

  test_property_set(target,"mode","manual");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"mode"),"manual",
                     "# => auto leaves a present property alone");

  } /* ---------------- */ {

  log_write("------atomic RHS transaction test-----\n");

  object* rule=object_new(0,0,"onr test rule");
  char* ruleuid=object_property(rule,"UID");

  /* The first RHS edit succeeds on the shadow. The second fails while
     resolving @missing, so neither edit may reach the live target. */
  test_property_set(rule,"first","old => changed");
  test_property_set(rule,"second","=> @missing");

  object* target=object_new(0,"eval_onr_rule","onr test");
  char* targetuid=object_property(target,"UID");
  test_property_set(target,"Rules",ruleuid);
  test_property_set(target,"first","old");
  rule_test_loop();

  int32_t before_abort=object_property_int32(target,"Ver");
  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"first"),"old",
                     "failed later RHS operation rolls back earlier RHS edit");
  tests_assert(!object_property(target,"second"),
               "failed RHS leaves later property absent");
  tests_assert_equal_num(object_property_int32(target,"Ver"),before_abort,
                         "failed multi-property RHS does not increment Ver");

  /* Supply the missing reference and retry. Both RHS edits should now commit
     as one transaction and therefore increment Ver exactly once. */
  test_property_set(target,"missing","resolved");
  rule_test_loop();
  int32_t before_commit=object_property_int32(target,"Ver");

  onn_run_evaluators(targetuid,0);
  rule_test_loop();

  tests_assert_equal(object_property(target,"first"),"changed",
                     "successful multi-property RHS commits its first edit");
  tests_assert_equal(object_property(target,"second"),"resolved",
                     "successful multi-property RHS resolves later reference");
  tests_assert_equal_num(object_property_int32(target,"Ver"),before_commit+1,
                         "successful multi-property RHS increments Ver once");


  }
}





















