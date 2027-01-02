
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include <lib/lib.h>
#include <onx/log.h>
#include <onx/time.h>

#include <onn.h>
#include <onn-test.h>
#include <onp.h>

#include <lib/tests.h>
#include "test-helpers.h"

extern void onn_recv_object(object* n);

// ---------------------------------------------------------------------------------

#define TEXTBUFFLEN 256
char textbuff[TEXTBUFFLEN];

uint8_t evaluate_setup_called=0;
void* evaluate_setup_data=0;
static int activation_data_marker;

bool evaluate_setup(object* n1, void* d) {
  evaluate_setup_called++;
  if(d) evaluate_setup_data=d;
  return true;
}

static bool set_owner_in_transaction(object* shadow, void* context) {
  return object_property_set(shadow, "Owner", (char*)context) != OBJECT_EDIT_FAILED;
}

static bool set_owner_values_in_transaction(object* shadow, void* context) {
  const char* values[] = { (char*)context };
  return object_property_set_values(shadow, "Owner", values, 1) != OBJECT_EDIT_FAILED;
}

static bool copy_owner_in_transaction(object* shadow, void* context) {
  (void)context;
  return object_property_copy(shadow, "UID", "Owner") != OBJECT_EDIT_FAILED;
}

void test_object_set_up() {

  object* nr=object_new(0, 0, "random uid");
  char* random_uid_1 = object_property(nr, "UID");
  nr=object_new(0, 0, "random uid");
  char* random_uid_2 = object_property(nr, "UID");

  tests_assert(      strlen(random_uid_1)==23,                "UID generation returns long string");
  tests_assert(      strlen(random_uid_2)==23,                "UID generation returns long string");
  tests_assert(      strcmp(random_uid_1, random_uid_2),      "UID generation creates unique UIDs");

  tests_assert(      object_property_length(  nr, "type")==2,           "property 'type' is a list of 2 items");
  tests_assert_equal(object_property(         nr, "type"), "random",    "pull off 1st value in list" );
  tests_assert(      object_property_contains(nr, "type",    "random"), "object_new parses 'type' first list item" );
  tests_assert(      object_property_contains(nr, "type",    "uid"   ), "object_new parses 'type' first list item" );
  tests_assert_equal(object_property(         nr, "type:1"), "random",  "object_new parses 'type' first list item" );
  tests_assert_equal(object_property_get_n(   nr, "type", 1),"random",  "object_new parses 'type' first list item passing index" );
  tests_assert(      object_property_is(      nr, "type:1",  "random"), "object_new parses 'type' first list item" );
  tests_assert(      object_property_is(      nr, "type:2",  "uid"),    "object_new parses 'type' second list item" );
  tests_assert(     !object_property(         nr, "type:1:"),           "cannot end in :" );
  tests_assert(     !object_property_is(      nr, "type:2:",  "uid"),   "cannot end in :" );

  onn_set_evaluators("eval_test_setup", evaluate_setup, 0);
  object* n1=object_new("uid-1", "eval_test_setup", "setup");
  // UID: uid-1  type: setup
  tests_assert(      n1,                                     "object_new created an object");
  char* local_device_owner = object_get_owner(onn_device_object);
  tests_assert(is_uid(local_device_owner), "local device has an Owner identity");
  tests_assert_equal(object_get_owner(n1), local_device_owner,
                     "new local objects are owned by the local device");
  tests_assert_equal(object_property(n1, "Owner"), local_device_owner,
                     "Owner is exposed through ONN metadata access");
  bool owner_in_property_map=false;
  for(uint16_t i=1; i<=object_property_size(n1, ":"); i++){
    char* key=object_property_key(n1, ":", i);
    if(key && !strcmp(key,"Owner")) owner_in_property_map=true;
  }
  tests_assert(!owner_in_property_map,
               "Owner is stored outside the ordinary property map");
  tests_assert_equal_num(object_property_set(n1, "Owner", "uid-other-owner"),
                         OBJECT_EDIT_FAILED,
                         "ordinary property writes cannot replace Owner");
  tests_assert_equal_num(object_transaction(n1, set_owner_in_transaction,
                                             "uid-other-owner"),
                         OBJECT_TRANSACTION_FAILED,
                         "evaluator transactions cannot change Owner");
  tests_assert(     !object_is_live(n1),                      "new local object starts in construction state");
  tests_assert(      onn_test_get_object("uid-1")==n1,        "onn_test_get_object can find uid-1");
  tests_assert(     !onn_test_get_object("uid-2"),            "onn_test_get_object can't find uid-2");

  tests_assert(      object_property_is(    n1, "UID", "uid-1"),  "object_new saves uid as a (virtual) property");
  char owner_text[MAX_OBJ_TEXT_LEN];
  object_to_text(n1, owner_text, sizeof(owner_text), OBJECT_TO_TEXT_NETWORK);
  object* owner_replica = object_from_text(owner_text, true);
  tests_assert(owner_replica && object_is_remote(owner_replica),
               "network text retains the object's remote host metadata");
  tests_assert_equal(object_get_owner(owner_replica), local_device_owner,
                     "Owner is retained in the network representation");
  object_free(owner_replica);
  tests_assert_equal(object_property(       n1, "type"), "setup",   "object_property returns 'type'" );
  tests_assert(      object_property_is(    n1, "type",  "setup"),  "object_property_is says 'type' is 'setup'");
  tests_assert_equal_num(object_property_length(n1, "type"), 1,     "property 'type' is a single value");

                    object_property_set(           n1, "state", "good");
  tests_assert(     !object_is_live(n1),                      "initial property edits do not activate an object");

  object* n_data=object_new(0, "eval_test_setup", "setup");
  tests_assert(      n_data!=0,                               "object for initial evaluator data is created");
  tests_assert(      object_activate_with_data(n_data,&activation_data_marker),
                     "activation can supply initial evaluator data");
  tests_assert(      object_activate_with_data(n_data,&activation_data_marker),
                     "repeated activation queues the same evaluator request only once");
  tests_assert(      object_property_is(            n1, "state", "good"), "object_property_is says 'state' is 'good'");
  tests_assert(      object_property_values_equal(n1, "state", "state:1"),
                     "a single value and its first indexed path compare equal");
  tests_assert(      object_property_contains(      n1, "state", "good"), "object_property_contains says it is 'good'");
  tests_assert(      object_property_length(        n1, "state")==1,      "property 'state' is a single value");
  tests_assert(      object_property_length(        n1, "banana")==0,     "property 'banana' is empty");
  tests_assert(      object_property_size(          n1, "state")== -1,    "property 'state' is not a properties");
  // UID: uid-1  type: setup  state: good
                    object_property_add(           n1, "state", "mostly");
  tests_assert(     !object_property_is(            n1, "state", "good"),   "object_property_is says 'state' is not all 'good'");
  tests_assert(      object_property_contains(      n1, "state", "good"),   "object_property_contains says it is 'good'");
  tests_assert(      object_property_contains(      n1, "state", "mostly"), "object_property_contains says it is 'mostly'");

                        object_property_set(   n1, "number", "2147483647");
  tests_assert_equal_num(object_property_int32( n1, "number"), 2147483647, "object_property_int32() parses numbers: 2147483647");
                        object_property_set(   n1, "number", "000");
  tests_assert_equal_num(object_property_int32( n1, "number"), 000,        "object_property_int32() parses numbers: 000");
                        object_property_set(   n1, "number", "-2147483648");
  tests_assert_equal_num(object_property_int32( n1, "number"), -2147483648,"object_property_int32() parses numbers: -2147483648");
                        object_property_set(   n1, "number", "-2147483648.0~%");
  tests_assert_equal_num(object_property_int32( n1, "number"), -2147483648,"object_property_int32() parses numbers: -2147483648.0~%");
                        object_property_set(   n1, "number", "2.87654321");
  tests_assert_equal_num(object_property_int32( n1, "number"), 2,          "object_property_int32() parses numbers: '2.87654321'");

                        object_property_set(   n1, "number", "!");
  tests_assert_equal_num(object_property_int32( n1, "number"), 0,          "object_property_int32() parses numbers not '!'");
                        object_property_set(   n1, "number", "876543218765432187654321");
  tests_assert_equal_num(object_property_int32( n1, "number"), 0,          "object_property_int32() parses numbers not '876543218765432187654321'");
                        object_property_set(   n1, "number", 0);
  tests_assert_equal_num(object_property_int32( n1, "number"), 0,          "object_property_int32() parses numbers not nothing there");

  tests_assert_equal_num(object_property_length(  n1, "state"), 2,   "property 'state' is now a list of two");
  tests_assert_equal_num(object_property_size(    n1, "state"),  -1, "property 'state' is not a properties");
  // UID: uid-1  type: setup  state: good mostly
  tests_assert(          object_property_add(     n1, "1", "a"),  "can add new property");
  tests_assert_equal_num(object_property_length(  n1, "1"), 1,    "property '1' is a single value");
  tests_assert(          object_property_size(    n1, "1")== -1,  "not a properties");
  // UID: uid-1  type: setup  state: good mostly  1: a
  tests_assert_equal(object_property(         n1, "1:1"), "a",  "1st value in list can be found by path-indexing and is 'a'");
  tests_assert(     !object_property(         n1, "1:1:"),      "cannot end in :");
  tests_assert(     !object_property(         n1, "1:2"),       "2nd value in list by path index is null");
  tests_assert(     !object_property(         n1, "1:0"),       "0th value in list by path index is null");
  tests_assert_equal(object_property_get_n(   n1, "1", 1), "a", "1st value in list can be found by index and is 'a'");
  tests_assert(     !object_property_get_n(   n1, "1", 2),      "2nd value in list by index is null");
  tests_assert(     !object_property_get_n(   n1, "1", 0),      "0th value in list by index is null");
  tests_assert(     !object_property_val(     n1, "1", 1),      "1st value in list can't be found by indexing which is for properties only");

  tests_assert(      object_property_add(     n1, "1", "b"),    "can add another");
  tests_assert(      object_property_length(  n1, "1")==2,      "property '1' is now a list of two");
  tests_assert(      object_property_size(    n1, "1")== -1,    "not a properties");
  tests_assert(     !object_property_val(     n1, "1", 2),      "2nd value in list by index is null");
  tests_assert(     !object_property(         n1, "1:0"),       "0th value in list is null");
  tests_assert_equal(object_property(         n1, "1:1"), "a",  "1st value in list is 'a'");
  tests_assert_equal(object_property(         n1, "1:2"), "b",  "2nd value in list is 'b'");
  tests_assert(     !object_property(         n1, "1:1:"),      "cannot end in :");
  tests_assert(     !object_property(         n1, "1:2:"),      "cannot end in :'");
  tests_assert(     !object_property(         n1, "1:3"),       "3rd value in list is null");
  tests_assert(     !object_property_get_n(   n1, "1", 0),      "0th value in list is null");
  tests_assert_equal(object_property_get_n(   n1, "1", 1), "a", "1st value in list is 'a'");
  tests_assert_equal(object_property_get_n(   n1, "1", 2), "b", "2nd value in list is 'b'");
  tests_assert(     !object_property_get_n(   n1, "1:", 1),     "cannot end in :");
  tests_assert(     !object_property_get_n(   n1, "1:", 2),     "cannot end in :");
  tests_assert(     !object_property_get_n(   n1, "1", 3),      "3rd value in list is null");
  tests_assert(     !object_property(         n1, "1:four"),    "four-th value in list is null");
  // UID: uid-1  type: setup  state: good mostly  1: a b
  tests_assert(      object_property_add(     n1, "1", "c"),    "can add a third to existing list");
  tests_assert(      object_property_length(  n1, "1")==3,      "three items in the list");
  tests_assert(     !object_property_val(     n1, "1", 3),      "3rd value in list by index is null");
  tests_assert_equal(object_property(         n1, "1:1"), "a",  "1st value in list is 'a'");
  tests_assert_equal(object_property(         n1, "1:2"), "b",  "2nd value in list is 'b'");
  tests_assert_equal(object_property(         n1, "1:3"), "c",  "3rd value in list is 'c'");
  tests_assert(     !object_property(         n1, "1:4"),       "4th value in list is null");
  // UID: uid-1  type: setup  state: good mostly  1: a b c
  tests_assert_equal_num(object_property_set(n1, "1:2", "B"), OBJECT_EDIT_CHANGED,
                         "setting a list item reports Changed");
  tests_assert_equal(object_property(         n1, "1:2"), "B",  "2nd value in list is 'B'");
  int32_t list_version = object_property_int32(n1, "Ver");
  tests_assert_equal_num(object_property_set(n1, "1:2", "B"), OBJECT_EDIT_UNCHANGED,
                         "setting a list item to its current value reports Unchanged");
  tests_assert_equal_num(object_property_set_n(n1, "1", 2, "B"), OBJECT_EDIT_UNCHANGED,
                         "indexed setter reports Unchanged for the current value");
  tests_assert_equal_num(object_property_int32(n1, "Ver"), list_version,
                         "unchanged indexed sets do not increment Ver");
  tests_assert(     !object_property_set(     n1, "1:4", "X"),  "can't set 4th value in list");
  // UID: uid-1  type: setup  state: good mostly  1: a B c
  tests_assert(      object_property_set(     n1, "1:2", ""),   "can set 2nd value in list to empty to delete");
  tests_assert(      object_property_length(  n1, "1")==2,      "now two items in the list");
  // UID: uid-1  type: setup  state: good mostly  1: a c
  tests_assert(      object_property_set(     n1, "1:2", 0),    "can set 2nd value in list to null to delete");
  tests_assert(      object_property_length(  n1, "1")==1,      "now one item in the list");
  tests_assert_equal(object_property(         n1, "1"), "a",    "property '1' is 'a'");
  // UID: uid-1  type: setup  state: good mostly  1: a

  tests_assert(      object_property_add(     n1, "1", "x"),    "can add another");
  tests_assert(      object_property_add(     n1, "1", "x"),    "can add another");
  // UID: uid-1  type: setup  state: good mostly  1: a x x
  tests_assert(      object_property_insert(  n1, "1", "y"),    "can insert another");
  // UID: uid-1  type: setup  state: good mostly  1: y a x x
  list_version = object_property_int32(n1, "Ver");
  tests_assert_equal_num(object_property_remove(n1, "1:1", "z"), OBJECT_EDIT_UNCHANGED,
                         "removing a non-matching value succeeds unchanged");
  tests_assert_equal_num(object_property_int32(n1, "Ver"), list_version,
                         "an unchanged remove does not increment Ver");
  tests_assert(      object_property_remove(  n1, "1:1", "y"),  "can delete 1st value in list if match");
  // UID: uid-1  type: setup  state: good mostly  1: a x x
  tests_assert(      object_property_remove(  n1, "1", "x"),    "can delete value in list due to match");
  // UID: uid-1  type: setup  state: good mostly  1: a x
  tests_assert(      object_property_remove(  n1, "1:2", "x"),  "can delete 2nd value in list if match");
  // UID: uid-1  type: setup  state: good mostly  1: a

  tests_assert(      object_property_length(  n1, "1")==1,      "one property left");
  tests_assert_equal(object_property(         n1, "1:1"), "a",  "it's 'a'");

  tests_assert(      object_property_set(     n1, "1:1", ""),   "can set 1st value in 'list' to empty to delete");
  tests_assert(      object_property_length(  n1, "1")==0,      "now no property");
  tests_assert(     !object_property(         n1, "1"),         "now no such property");
  // UID: uid-1  type: setup  state: good mostly
  tests_assert(      object_property_set(     n1, "1", "a"),    "can set property back");
  tests_assert(      object_property_add(     n1, "1", "c"),    "and another");
  // UID: uid-1  type: setup  state: good mostly  1: a c
  tests_assert(      object_property_set(     n1, "2", "ok"),   "can set 2 more properties");
  tests_assert(      object_property_length(  n1, "2")==1,      "property '1' is a value");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok
  tests_assert(      object_property_set(    n1, "3", "not ok"), "can set a third additional property");
  tests_assert(      object_property_set(    n1, "4", "not ok"), "can set a fourth additional property");
  tests_assert_equal_num(object_property_length(n1, "3"), 2, "third additional property stores both words");
  tests_assert_equal(object_property_get_n(n1, "3", 1), "not", "third additional property starts with 'not'");
  tests_assert_equal(object_property_get_n(n1, "3", 2), "ok", "third additional property ends with 'ok'");
  tests_assert_equal_num(object_property_length(n1, "4"), 2, "fourth additional property stores both words");
  tests_assert_equal(object_property_get_n(n1, "4", 1), "not", "fourth additional property starts with 'not'");
  tests_assert_equal(object_property_get_n(n1, "4", 2), "ok", "fourth additional property ends with 'ok'");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok  3: not ok  4: not ok
  tests_assert(     !object_property(         n1, "5"),       "missing property returns null");
  tests_assert(      object_property_is(      n1, "5", ""),   "missing property is empty");
  tests_assert(      object_property_contains(n1, "5", ""),   "missing property is empty");
  tests_assert(     !object_property_length(  n1, "5"),       "missing property is not a value");
  // UID: uid-1  type: setup  state: good mostly  1: a c    2: ok
  tests_assert(      object_property_append(  n1, "1", "e"), "add another using append macro");
  tests_assert_equal(object_property(         n1, "1:1"), "a",  "1st is a");
  tests_assert_equal(object_property(         n1, "1:2"), "c",  "2nd is c");
  tests_assert_equal(object_property(         n1, "1:3"), "e",  "3rd is e");
  // UID: uid-1  type: setup  state: good mostly  1: a c e  2: ok
  tests_assert(      object_property_set(     n1, "1:3", 0),      "delete 'e'");
  tests_assert(     !object_property(         n1, "1:3"),         "3rd is not e");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok
  tests_assert(      object_property_append(  n1, "2", "mate"),   "add another using append macro");
  tests_assert_equal(object_property(         n1, "2:2"), "mate", "2nd is mate");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok mate
  tests_assert(      object_property_length(  n1, "2")==2,        "2 els");
  tests_assert(      object_property_set(     n1, "2", 0),        "can delete whole list");
  tests_assert(      object_property_length(  n1, "2")==0,        "check empty");
  // UID: uid-1  type: setup  state: good mostly  1: a c
  tests_assert(      object_property_prepend( n1, "2", "mate"),   "can prepend to list using prepend macro");
  tests_assert_equal(object_property(         n1, "2:1"), "mate", "1st is mate");
  tests_assert(      object_property_length(  n1, "2")==1,        "1 el");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: mate
  tests_assert(      object_property_insert(  n1, "2", "ok"),     "can insert (prepend) into list");
  tests_assert_equal(object_property(         n1, "2:1"), "ok",   "1st is now 'ok'");
  tests_assert(      object_property_length(  n1, "2")==2,        "2 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok mate
  tests_assert(      object_property_insert(  n1, "2", "well"),   "can insert (prepend) into list");
  tests_assert_equal(object_property(         n1, "2:1"), "well", "1st is now 'well'");
  tests_assert_equal(object_property(         n1, "2:2"), "ok",   "2nd is now 'ok'");
  tests_assert_equal(object_property(         n1, "2:3"), "mate", "3rd is now 'mate'");
  tests_assert(      object_property_length(  n1, "2")==3,        "3 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: well ok mate
  tests_assert(      object_property_insert(  n1, "2:2",  "that's"),"can do indexed insert");
  tests_assert_equal(object_property(         n1, "2:1"), "well",   "1st is 'well'");
  tests_assert_equal(object_property(         n1, "2:2"), "that's", "2nd is now 'thats'");
  tests_assert_equal(object_property(         n1, "2:3"), "ok",     "3rd is now 'ok'");
  tests_assert_equal(object_property(         n1, "2:4"), "mate",   "4th is now 'mate'");
  tests_assert(      object_property_length(  n1, "2")==4,          "4 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: well that's ok mate
  tests_assert(      object_property_insert(  n1, "2:1",  "so"),    "can do indexed insert @1");
  tests_assert_equal(object_property(         n1, "2:1"), "so",     "1st is 'so'");
  tests_assert_equal(object_property(         n1, "2:2"), "well",   "2nd is now 'well'");
  tests_assert(      object_property_length(  n1, "2")==5,          "5 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: so well that's ok mate
  tests_assert(      object_property_insert(  n1, "2:6",  "innit"), "can do indexed insert @ end");
  tests_assert_equal(object_property(         n1, "2:5"), "mate",   "5th is 'mate'");
  tests_assert_equal(object_property(         n1, "2:6"), "innit",  "6th is now 'innit'");
  tests_assert(      object_property_length(  n1, "2")==6,          "6 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: so well that's ok mate innit
  tests_assert(     !object_property_insert(  n1, "2:8", "yeah?"),  "can't do indexed insert @ end +1");
  tests_assert(     !object_property(         n1, "2:8"),           "no 8th el");
  tests_assert(      object_property_length(  n1, "2")==6,          "6 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: so well that's ok mate innit
  tests_assert(      object_property_append(  n1, "2:2",  "hmmm"),   "can do indexed append");
  tests_assert_equal(object_property(         n1, "2:1"), "so",      "1st is 'so'");
  tests_assert_equal(object_property(         n1, "2:2"), "well",    "2nd is 'well'");
  tests_assert_equal(object_property(         n1, "2:3"), "hmmm",    "3rd is now 'hmmm'");
  tests_assert_equal(object_property(         n1, "2:4"), "that\'s", "4th is now 'that\'s'");
  tests_assert(      object_property_length(  n1, "2")==7,           "7 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: so well hmmm that's ok mate innit
  tests_assert(      object_property_append(  n1, "2:7",  "bruv"),   "can do indexed append @ end");
  tests_assert_equal(object_property(         n1, "2:6"), "mate",    "6th is 'mate'");
  tests_assert_equal(object_property(         n1, "2:7"), "innit",   "7th is 'innit'");
  tests_assert_equal(object_property(         n1, "2:8"), "bruv",    "8th is now 'bruv'");
  tests_assert(      object_property_length(  n1, "2")==8,           "8 els");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: so well hmmm that's ok mate innit bruv
  tests_assert(      object_property_set(     n1, "2", ""),   "can set property to empty");
  tests_assert(     !object_property(         n1, "2"),       "empty property returns null");
  tests_assert(      object_property_is(      n1, "2", 0),    "empty property is empty");
  tests_assert(      object_property_contains(n1, "2", 0),    "empty property is empty");
  tests_assert(     !object_property_length(  n1, "2"),       "empty property is not a value");
  tests_assert(      object_property_set(     n1, "2", "ok"), "can set empty property back");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok
  tests_assert(      object_property_set(     n1, "2", 0),    "can set property to null");
  tests_assert(     !object_property(         n1, "2"),       "empty property returns null");
  tests_assert(      object_property_is(      n1, "2", ""),   "empty property is empty");
  tests_assert(      object_property_contains(n1, "2", 0),    "empty property is empty");
  tests_assert(     !object_property_length(  n1, "2"),       "empty property is not a value");
  // UID: uid-1  type: setup  state: good mostly  1: a c
  tests_assert(      object_property_set(     n1, "2", "ok m8"), "can set property to two items");
  tests_assert(      object_property_contains(n1, "2", "ok"),    "can get 'ok' back");
  tests_assert(      object_property_contains(n1, "2", "m8"),    "can get 'm8' back");
  tests_assert(      object_property_length(  n1, "2")==2,       "property '2' is a list of two");
  tests_assert(      object_property_is(      n1, "2:1", "ok"),  "list items are correct");
  tests_assert(      object_property_is(      n1, "2:2", "m8"),  "list items are correct");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok m8
  tests_assert(      object_property_size(    n1, ":")==6,       "there are six properties after dynamic growth");
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok m8
  tests_assert_equal(object_property_key(     n1, ":", 1), "type",    "key of 1st item is 'type'");
  tests_assert_equal(object_property_val(     n1, ":", 1), "setup", "val of 1st item is 'setup'");
  tests_assert_equal(object_property_key(     n1, ":", 2), "state", "key of 2nd item is 'state'");
  tests_assert(     !object_property_val(     n1, ":", 2),          "val of 2nd item is not just a value");
  tests_assert_equal(object_property_key(     n1, ":", 3), "1",     "key of 3rd item is '1'");
  tests_assert(     !object_property_val(     n1, ":", 3),          "val of 3rd item is not just a value");
  tests_assert_equal(object_property_key(     n1, ":", 4), "3",     "key of 4th item is '3' after re-insertion");
  tests_assert(     !object_property_val(     n1, ":", 4),          "val of 4th item is not just a value");
  tests_assert_equal(object_property_key(     n1, ":", 5), "4",     "key of 5th item is '4'");
  tests_assert_equal(object_property_key(     n1, ":", 6), "2",     "key of 6th item is '2' after re-insertion");
  tests_assert(     !object_property_key(     n1, ":", 7),          "key of 7th item is 0");
  tests_assert(     !object_property_val(     n1, ":", 7),          "val of 7th item is 0");
  tests_assert(     !object_property_key(     n1, ":", 0),          "key of 0th item is 0");
  tests_assert(     !object_property_val(     n1, ":", 0),          "val of 0th item is 0");

  object* nv=object_new("uid-6", "eval_test_setup", "varargs");
  tests_assert(      object_property_set(     nv, "v", "x"),                  "can set val");
  tests_assert(      object_property_add(     nv, "v", "y"),                  "can add val");
  tests_assert(      object_property_set_list(nv, "v", "a", "b", 0),          "can set two vals using varargs");
  tests_assert(      object_property_length(  nv, "v")==2,                    "property 'v' is a list of two");
  tests_assert(      object_property_is(      nv, "v:1", "a"),                "list items are correct");
  tests_assert(      object_property_is(      nv, "v:2", "b"),                "list items are correct");
  tests_assert(      object_property_add_list(nv, "v", "c", "d", 0),          "can add two more vals using varargs");
  tests_assert(      object_property_length(  nv, "v")==4,                    "property 'v' is a list of two");
  tests_assert(      object_property_is(      nv, "v:3", "c"),                "list items are correct");
  tests_assert(      object_property_is(      nv, "v:4", "d"),                "list items are correct");
  tests_assert(      object_property_add_list(nv, "w", "e", "f", 0),          "can add two more vals using varargs");
  tests_assert(      object_property_length(  nv, "w")==2,                    "property 'v' is a list of two");
  tests_assert(      object_property_is(      nv, "w:1", "e"),                "list items are correct");
  tests_assert(      object_property_is(      nv, "w:2", "f"),                "list items are correct");
  tests_assert(      object_property_set_fmt( nv, "x", "(%c) [%d]", '*', 20), "can add two vals using varargs and format");
  tests_assert(      object_property_length(  nv, "x")==2,                    "property 'x' is a list of two");
  tests_assert(      object_property_is(      nv, "x:1", "(*)"),              "list items are correct");
  tests_assert(      object_property_is(      nv, "x:2", "[20]"),             "list items are correct");
  // { UID: uid-6  Eval: eval_test_setup  type: varargs  v: a b c d  w: e f  x: (*) [20] }
  tests_assert(      object_property_set_n(   nv, "w", 1, "E"),          "can set 1st el in list");
  tests_assert(      object_property_is(      nv, "w:1", "E"),           "list items are correct");
  tests_assert(      object_property_set_n(   nv, "v", 3, "C"),          "can set 3rd el in list");
  tests_assert(      object_property_is(      nv, "v:3", "C"),           "list items are correct");
  tests_assert(      object_property_set_n(   nv, "v", 3, ""),           "can set 3rd el in list to empty to delete");
  tests_assert(      object_property_is(      nv, "v:3", "d"),           "list items are correct");
  tests_assert(      object_property_set_n(   nv, "v", 1, 0),            "can set 1st el in list to null to delete");
  tests_assert(      object_property_is(      nv, "v:1", "b"),           "list items are correct");
  tests_assert(      object_property_is(      nv, "v:2", "d"),           "list items are correct");
  tests_assert(     !object_property_set_n(   nv, "v", 3, "C"),          "can't set 3rd el in list");
  tests_assert(      object_property_set_n(   nv, "v", 1, ""),           "can delete 1st el in list");
  tests_assert(      object_property_is(      nv, "v:1", "d"),           "list items are correct");
  tests_assert(      object_property_is(      nv, "v", "d"),             "non-list items are correct");
  tests_assert(     !object_property_set_n(   nv, "v", 2, "c"),          "can't set 2nd el in non-list");
  tests_assert_equal_num(object_property_set_n(nv, "v", 2, 0), OBJECT_EDIT_UNCHANGED,
                         "deleting a missing index in a single value succeeds unchanged");
  tests_assert(     !object_property_set(     nv, "v:2", "c"),           "can't set 2nd el in non-list");
  tests_assert_equal_num(object_property_set(nv, "v:2", 0), OBJECT_EDIT_UNCHANGED,
                         "deleting a missing nested index in a single value succeeds unchanged");
  tests_assert(     !object_property_get_n(   nv, "v", 2),               "can't get 2nd el in non-list");
  tests_assert(     !object_property(         nv, "v:2"),                "can't get 2nd el in non-list");
  // { UID: uid-6 Eval: eval_test_setup type: varargs v: d w: E f x: 10 20 }

  tests_assert(      object_activate(n1),                     "local object can be explicitly activated");
  tests_assert(      object_is_live(n1),                      "explicit activation enters the live phase");
  tests_assert(      object_activate(n1),                     "object activation is idempotent");
}

// ---------------------------------------------------------------------------------

typedef struct {
  char* device_uid;
} test_device_update;

static bool evaluate_test_incoming_device(object* shadow, void* context){
  test_device_update* update=(test_device_update*)context;
  return update && is_uid(update->device_uid) &&
         object_property_setwise_insert(shadow,"Notifying",
                                         update->device_uid)!=OBJECT_EDIT_FAILED;
}

void test_device() {

  log_write("------device behaviour tests-----\n");

  object* nd=onn_device_object;
  tests_assert(!!nd,                                             "device object is set");
  tests_assert(object_is_live(nd),                               "local device object is live");
  tests_assert(object_property_contains(nd, "type", "device"),     "it's a device");

  onn_set_evaluators("eval_test_incoming_device",
                     evaluate_test_incoming_device,0);
  object* incoming=object_new(0,"eval_test_incoming_device","device");
  tests_assert(!!incoming,"incoming device object is created");
  if(!incoming) return;

  char incoming_uid[MAX_UID_LEN];
  snprintf(incoming_uid,sizeof(incoming_uid),"%s",object_property(incoming,"UID"));
  test_device_update update={object_property(onn_device_object,"UID")};
  tests_assert(object_activate_with_data(incoming,&update),
               "incoming device evaluator is activated");
  tests_drain_onn();

  tests_assert_equal(object_property(onn_device_object,"peers"),incoming_uid,
                     "device evaluator adds incoming device to peers");
}

// ---------------------------------------------------------------------------------

#define TEST_PROPERTY_UPDATE_TAG 0xa7
#define TEST_PROPERTY_SET 1
#define TEST_PROPERTY_ADD 2

typedef struct {
  uint8_t mode;
  char* path;
  char* value;
} test_property_action;

typedef struct {
  uint8_t tag;
  uint8_t count;
  test_property_action actions[2];
} test_property_update;

static bool apply_test_property_update(object* n, void* data){
  if(!data || ((uint8_t*)data)[0]!=TEST_PROPERTY_UPDATE_TAG) return true;
  test_property_update* update=(test_property_update*)data;
  if(update->count>2) return false;
  for(uint8_t i=0;i<update->count;i++){
    test_property_action* action=&update->actions[i];
    object_edit_result result=action->mode==TEST_PROPERTY_ADD?
      object_property_add(n,action->path,action->value):
      object_property_set(n,action->path,action->value);
    if(result==OBJECT_EDIT_FAILED) return false;
  }
  return true;
}

static void run_test_property_update(char* uid, test_property_update* update){
  onn_run_evaluators(uid,update);
  tests_drain_onn();
}

typedef struct {
  object* target;
  test_property_update* update;
} test_property_update_request;

static bool apply_test_property_update_to_target(object* shadow, void* context){
  (void)shadow;
  test_property_update_request* request=context;
  return request && request->target && request->update &&
         object_transaction(request->target,apply_test_property_update,
                            request->update)!=OBJECT_TRANSACTION_FAILED;
}

static bool evaluate_test_property_update_driver(object* shadow, void* context){
  (void)shadow;
  return apply_test_property_update_to_target(shadow,context);
}

static void run_test_property_update_from_evaluator(object* target,
                                                    test_property_update* update){
  static object* driver=0;
  static char driver_uid[MAX_UID_LEN];
  if(!driver){
    onn_set_evaluators("eval_test_property_update_driver",
                       evaluate_test_property_update_driver,0);
    driver=object_new(0,"eval_test_property_update_driver",
                      "test property update driver");
    if(!driver) return;
    snprintf(driver_uid,sizeof(driver_uid),"%s",object_property(driver,"UID"));
  }

  test_property_update_request request={target,update};
  onn_run_evaluators(driver_uid,&request);
  tests_drain_onn();
}

uint8_t evaluate_local_state_n2_called=0;

bool evaluate_local_state_n2(object* n2, void* d) {
  (void)n2;
  (void)d;
  evaluate_local_state_n2_called++;
  return true;
}

uint8_t evaluate_local_state_n3_called=0;

#include <lib/items.h>

bool evaluate_local_state_n3(object* n3, void* d) {

  evaluate_local_state_n3_called++;
  // UID: uid-1  type: setup  state: good mostly  1: a c  2: ok m8
  // UID: uid-2  type: local-state  state: good
  // UID: uid-3  type: local-state  n2: uid-2  self: uid-3  n*: uid-1 uid-2 uid-3 uid-4 uid-5
  tests_assert(     !object_property(         n3, "type:foo"),                     "can't find type:foo");
  tests_assert_equal(object_property(         n3, "n2"), "uid-2",                "can see UID of local object immediately: n2");
  tests_assert(     !object_property(         n3, "n2:"),                        "cannot end in :");
  tests_assert_equal(object_property(         n3, "n2:1"), "uid-2",              "can see UID of local object immediately: n2:1");
  tests_assert(     !object_property(         n3, "n2:1:"),                      "cannot end in :");
  tests_assert_equal(object_property(         n3, "n2:UID"), "uid-2",            "can see UID of local object immediately: n2:UID");
  tests_assert_equal(object_property(         n3, "n2:1:UID"), "uid-2",          "can see UID of local object immediately: n2:1:UID");
  tests_assert_equal(object_property(         n3, "n2:type"),   "local-state",     "can see 'type' of local object immediately");
  tests_assert_equal(object_property(         n3, "n2:state"), "good",           "can see state prop of local object immediately");
  tests_assert(     !object_property(         n3, "n2:foo"),                     "can't find n2:foo");
  tests_assert_equal(object_property(         n3, "self:UID"), "uid-3",          "can see through link to self");
  tests_assert(      object_property_length(  n3, "self:n2")==1,                 "property 'n2' is a value (uid)");
  tests_assert(      object_property_length(  n3, "self:n2:")==1,                "property 'n2:' is a properties with length 1");
  tests_assert_equal(object_property(         n3, "self:n2"), "uid-2",           "property 'n2' is uid-2");
  tests_assert(      object_property_size(    n3, "self:n2")==-1,                "property 'n2' is not a properties");
  tests_assert(      object_property_size(    n3, "self:n2:")==3,                "property 'n2:' is a properties with length 3");
  tests_assert_equal(object_property_val(     n3, "self:n2:", 1), "local-state", "value of n2 first item is 'local-state'");
  tests_assert(     !object_property_val(     n3, "self:n2",  2),                "value of n2 second item is not found without :");
  tests_assert_equal(object_property_val(     n3, "self:n2:", 2), "good",        "value of n2 second item is 'good'");
  tests_assert_equal(object_property_val(     n3, "self:n2:", 3), "uid-1",       "value of n2 third item is uid-1");
  tests_assert(     !object_property_val(     n3, "self:n2:", 4),                "value of n2 third item is null");
  tests_assert(      object_property_size(    n3, "self:self:n2:")==3,           "there are three properties at n3:n2:");
  tests_assert(      object_property_length(  n3, "n*")==5,                      "property 'n*' is a list of 5 values/uids");
  tests_assert(      object_property_length(  n3, "n*:")==0,                     "cannot end in :");
//tests_assert_equal(object_property(         n3, "n*:UID"), "uid-1 uid-2..",    "n*:UID is uid-1 uid-2.. (one day)");
  tests_assert_equal(object_property(         n3, "n*:1:UID"), "uid-1",          "n*:1:UID is uid-1");
  tests_assert_equal(object_property(         n3, "n*:2:UID"), "uid-2",          "n*:2:UID is uid-2");
  tests_assert_equal(object_property(         n3, "n*:3:UID"), "uid-3",          "n*:3:UID is uid-3");
  tests_assert_equal(object_property(         n3, "n*:1"), "uid-1",              "n*:1 is uid-1");
  tests_assert(     !object_property(         n3, "n*:1:"),                      "cannot end in :");
  tests_assert_equal(object_property(         n3, "n*:2"), "uid-2",              "n*:2 is uid-2");
  tests_assert_equal(object_property(         n3, "n*:3"), "uid-3",              "n*:3 is uid-3");
  tests_assert_equal(object_property(         n3, "n*:4"), "uid-4",              "n*:4 is uid-4");
  tests_assert_equal(object_property_get_n(   n3, "n*", 1), "uid-1",             "n*,1 is uid-1");
  tests_assert_equal(object_property_get_n(   n3, "n*", 2), "uid-2",             "n*,2 is uid-2");
  tests_assert_equal(object_property_key(     n3, ":", 2), "n2",                 "key of 2nd item is 'n2'");
  tests_assert_equal(object_property_val(     n3, ":", 2), "uid-2",              "val of 1st item is 'uid-2'");
  tests_assert_equal(object_property_key(     n3, "n2:", 1), "type",               "key of 1st item in n2 is 'type'");
  tests_assert_equal(object_property_val(     n3, "n2:", 1), "local-state",      "val of 1st item in n2 is 'local-state'");
  tests_assert_equal(object_property_key(     n3, "n2:", 2), "state",            "key of 2nd item in n2 is 'state'");
  tests_assert_equal(object_property_val(     n3, "n2:", 2), "good",             "val of 2nd item in n2 is 'good'");
  tests_assert_equal(object_property_key(     n3, "self:self:n2:", 2), "state",  "key of 2nd item in n2 is 'state', via self");
  tests_assert_equal(object_property_val(     n3, "self:n2:", 2), "good",        "val of 2nd item in n2 is 'good', via self");
  tests_assert_equal(object_property(         n3, "self"), "uid-3",              "can see self as string when it's all uids");
  tests_assert_equal(object_property(         n3, "n2"), "uid-2",                "can see n2 as string when it's all uids");
  tests_assert_equal(object_property(         n3, "n*"), "uid-1",                "can see n* as 1st val, even though it's a list");
//tests_assert_equal(object_property(         n3, "n*:type"), "setup",             "can see n*:type as 1st link's val");
  tests_assert_equal(object_property(         n3, "n*:1:type"), "setup",           "can see n*:1:type anyway");
//tests_assert_equal(object_property(         n3, "n*:state"), "good",           "can see n*:state as 1st link's val");
  tests_assert_equal(object_property(         n3, "n*:1:state"), "good",         "can see n*:1:state anyway");
  tests_assert_equal(object_property(         n3, "n*:1:state:2"), "mostly",     "can see n* as 1st val, even though it's a list");
  tests_assert_equal(object_property(         n3, "n2:n1:state"), "good",        "can see through n2 to n1, getting 1st in list");
  tests_assert_equal(object_property(         n3, "n2:n1:state:1"), "good",      "can see through n2 to n1");
  tests_assert_equal(object_property(         n3, "n2:n1:state:2"), "mostly",    "can see through n2 to n1");

/*
{ UID: uid-3 type: local-state   n2: uid-2   self: uid-3   n*: uid-1 uid-2 uid-3 uid-4 uid-5 }
{ UID: uid-2 type: local-state   state: good          n1: uid-1 }
{ UID: uid-1 type: setup         state: good mostly   1: a c 2: ok m8 }
*/
  tests_assert_equal(    object_pathpair(         n3, "n2:n1", "state:1"),  "good",    "can see through n2 to n1 using pathpair");
  tests_assert(          object_pathpair_is(      n3, "n2:n1", "state:2",   "mostly"), "can see through n2 to n1 using pathpair and _is");
  tests_assert(          object_pathpair_contains(n3, "n2:n1", "state",     "mostly"), "can see through n2 to n1 using pathpair and _contains");
  tests_assert_equal_num(object_pathpair_length(  n3, "n2:n1", "state"),    2,         "pathpair length is 2");
  tests_assert_equal(    object_pathpair_get_n(   n3, "n2:n1", "state", 1), "good",    "can see through n2 to n1 using pathpair");
  tests_assert_equal(    object_pathpair_get_n(   n3, "n2:n1", "state", 2), "mostly",  "can see through n2 to n1 using pathpair");

  char built_path[MAX_PATH_LEN];
  tests_assert(object_pathpair_build(built_path, sizeof(built_path),"Alerted:","type"),
               "ONN builds a path pair after a trailing separator");
  tests_assert_equal(built_path,"Alerted:type",
                     "path pair builder does not duplicate a trailing separator");
  tests_assert(object_pathpair_build(built_path, sizeof(built_path),"name\\:","child"),
               "ONN appends after an escaped trailing colon");
  tests_assert_equal(built_path,"name\\::child",
                     "path pair builder distinguishes escaped colons from separators");
  tests_assert(object_pathpair_build(built_path, sizeof(built_path),"Rules:7","name\\:with\\:colons"),
               "ONN builds a path pair");
  tests_assert_equal(built_path,"Rules:7:name\\:with\\:colons",
                     "path pair builder preserves escaped key segments");
  tests_assert(object_path_index_build(built_path, sizeof(built_path),"viewing:list",3),
               "ONN appends an index to a path");
  tests_assert_equal(built_path,"viewing:list:3",
                     "indexed path builder adds an unescaped index delimiter");
  tests_assert(object_path_index_build(built_path, sizeof(built_path),"name\\:",2),
               "ONN appends an index after an escaped trailing colon");
  tests_assert_equal(built_path,"name\\::2",
                     "indexed path builder preserves a literal trailing colon");
  tests_assert(object_path_index_link_build(built_path, sizeof(built_path),"Rules",3),
               "ONN builds the path to an indexed linked object");
  tests_assert_equal(built_path,"Rules:3:",
                     "indexed linked-object path ends at the object");
  tests_assert(object_path_index_link_build(built_path, sizeof(built_path),"Rules:",3),
               "ONN builds from a path with a trailing separator");
  tests_assert_equal(built_path,"Rules:3:",
                     "indexed linked-object path does not duplicate its separator");
  char escaped_key[64];
  tests_assert(object_path_key_escape(escaped_key, sizeof(escaped_key),"name:with:colons"),
               "ONN escapes a property key");
  tests_assert_equal(escaped_key,"name\\:with\\:colons",
                     "property key escaping prefixes every literal colon");
  tests_assert(object_property_set_key_index(n3, "items", 3, "stored")==
               OBJECT_EDIT_CHANGED,
               "ONN sets a rule property with an indexed key");
  tests_assert_equal(object_property(n3, "items\\:3"),"stored",
                     "indexed rule property remains one literal property key");
  tests_assert_equal_num(object_property_length(n3, "items"),0,
                         "indexed rule property does not mutate a list value");
  tests_assert(object_property_set_key_index(n3, "part:one", 2, "indexed")==
               OBJECT_EDIT_CHANGED,
               "ONN sets a rule property with a colon in its key");
  tests_assert_equal(object_property(n3, "part\\:one\\:2"),"indexed",
                     "ONN escapes both literal and index colons");
  tests_assert(object_property_set_key_index(n3, "part:one", 0, "plain")==
               OBJECT_EDIT_CHANGED,
               "ONN sets an unindexed rule property with a colon in its key");
  tests_assert_equal(object_property(n3, "part\\:one"),"plain",
                     "unindexed rule property key is escaped as one component");
  tests_assert(object_path_index_build(built_path, sizeof(built_path),"items",2) &&
               object_path_key_escape(escaped_key, sizeof(escaped_key),built_path),
               "ONN can encode an indexed property key for an ONR rule");
  tests_assert_equal(escaped_key,"items\\:2",
                     "indexed rule key keeps its numeric suffix inside one property key");
  tests_assert(!object_pathpair_build(built_path, 4,"viewing","list"),
               "path pair builder rejects an undersized output buffer");
  tests_assert(!object_path_index_build(built_path, sizeof(built_path),"items",0),
               "indexed path builder rejects index zero");
  tests_assert(!object_path_index_link_build(built_path, sizeof(built_path),"Rules",0),
               "indexed linked-object path builder rejects index zero");
  tests_assert(!object_path_key_escape(escaped_key,4,"name:with:colons"),
               "property key escaping rejects an undersized output buffer");

  char overlong_path[MAX_PATH_LEN + 1];
  memset(overlong_path, 'x', sizeof(overlong_path) - 1);
  overlong_path[sizeof(overlong_path) - 1] = 0;
  tests_assert(!object_pathpair(n3, 0, "state"),
               "pathpair scalar read rejects a null first path");
  tests_assert(!object_pathpair(n3, "n2:n1", 0),
               "pathpair scalar read rejects a null second path");
  tests_assert(!object_pathpair(n3, overlong_path, "state"),
               "pathpair scalar read rejects an overlong combined path");
  tests_assert_equal_num(object_pathpair_int32(n3, overlong_path, "state"), 0,
                         "pathpair integer read rejects an overlong combined path");
  tests_assert_equal_num(object_pathpair_length(n3, overlong_path, "state"), 0,
                         "pathpair length read rejects an overlong combined path");
  tests_assert(!object_pathpair_get_n(n3, overlong_path, "state", 1),
               "pathpair indexed read rejects an overlong combined path");
  tests_assert(!object_pathpair_is(n3, overlong_path, "state", "good"),
               "pathpair equality read rejects an overlong combined path");
  tests_assert(!object_pathpair_contains(n3, overlong_path, "state", "good"),
               "pathpair contains read rejects an overlong combined path");
  return true;
}

void test_local_state() {

  onn_set_evaluators("eval_local_state_n2", evaluate_local_state_n2,
                     apply_test_property_update, 0);
  onn_set_evaluators("eval_local_state_n3", evaluate_local_state_n3, 0);
  // UID: uid-2  type: local-state
  // UID: uid-3  type: local-state
  object* n2=object_new("uid-2", "eval_local_state_n2", "local-state");
  object* n3=object_new("uid-3", "eval_local_state_n3", "local-state");
  tests_assert(      onn_test_get_object("uid-2")==n2,   "onn_test_get_object can find uid-2");
  tests_assert_equal_num(object_property_int32(  n2, "Ver"), 1,     "version 1");
  tests_assert(      onn_test_get_object("uid-3")==n3,   "onn_test_get_object can find uid-3");
  // UID: uid-2  type: local-state  state: ok
  tests_assert(          object_property_set(    n2, "state", "OK"),    "can add 'state' = OK");
  tests_assert_equal_num(object_property_int32(  n2, "Ver"), 2,         "version 2");
  int32_t n2_version = object_property_int32(n2, "Ver");
  tests_assert_equal_num(object_property_set(n2, "state", "OK"), OBJECT_EDIT_UNCHANGED,
                         "re-setting a single value to the same value succeeds unchanged");
  tests_assert_equal_num(object_property_int32(n2, "Ver"), n2_version,
                         "an unchanged single value set does not increment Ver");
  tests_assert_equal_num(object_property_set(n2, "state", "OK OK"), OBJECT_EDIT_CHANGED,
                         "setting a different value reports Changed");
  tests_assert_equal_num(object_property_int32(  n2, "Ver"), 3,         "version 3");
  n2_version = object_property_int32(n2, "Ver");
  tests_assert_equal_num(object_property_set(n2, "state", "OK OK"), OBJECT_EDIT_UNCHANGED,
                         "re-setting a list to the same contents succeeds unchanged");
  tests_assert_equal_num(object_property_int32(n2, "Ver"), n2_version,
                         "an unchanged list set does not increment Ver");
  tests_assert(          object_property_set(    n2, "state", "ok"),    "can change 'state' to 'ok'");
  tests_assert_equal_num(object_property_int32(  n2, "Ver"), 4,         "version 4");
  tests_assert(          object_property_set(    n2, "n1",    "uid-1"), "can add 'n1'");
  tests_assert_equal_num(object_property_int32(  n2, "Ver"), 5,         "version 5");
  // UID: uid-3  type: local-state  n2: uid-2  self: uid-3
  tests_assert(      object_property_set(    n3, "n2",    "uid-2"), "can add 'n2'");
  tests_assert(      object_property_set(    n3, "self",  "uid-3"), "can add 'self'");
  // UID: uid-3  type: local-state  n2: uid-2  self: uid-3  n* uid-1 uid-2 uid-3 uid-4
  tests_assert(      object_property_set(    n3, "n*", "uid-1"),    "can set uid-1 in n*");
  tests_assert(      object_property_add(    n3, "n*", "uid-2"),    "can add uid-2 to n*");
  tests_assert(      object_property_add(    n3, "n*", "uid-3"),    "can add uid-3 to n*");
  tests_assert(     !object_property_add(    n3, "n*", ""),         "can't add empty to n*");
  tests_assert(     !object_property_add(    n3, "n*", 0),          "can't add empty to n*");
  tests_assert(      object_property_add(    n3, "n*", "uid-4"),    "can add uid-4 to n*");
  tests_assert(      object_property_add(    n3, "n*", "uid-5"),    "can add uid-5 to n*");
//tests_assert(     !object_property_add(    n3, "n*", "uid-6"),    "can't add uid-6 to n*");
  tests_assert(      object_property_length( n3, "n*")==5,          "there are 5 items in n*");
  tests_assert_equal(object_property(        n3, "n*:1"), "uid-1",  "n*:1 is uid-1");
  tests_assert_equal(object_property(        n3, "n*:2"), "uid-2",  "n*:2 is uid-2");
  tests_assert_equal(object_property_get_n(  n3, "n*", 3), "uid-3", "n*:3 is uid-3");
  tests_assert_equal(object_property_get_n(  n3, "n*", 4), "uid-4", "n*:4 is uid-4");
  tests_assert_equal(object_property_get_n(  n3, "n*", 5), "uid-5", "n*:5 is uid-5");
  // UID: uid-2  type: local-state  state: good
  tests_assert_equal(object_property(        n3, "n2:state"), "ok", "can see through n2 to uid-2's state");
  test_property_update update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"state","good"}}};
  run_test_property_update("uid-2",&update);
  tests_assert_equal(object_property(n2,"state"),"good",
                     "observed object changes through its evaluator transaction");
}

// ---------------------------------------------------------------------------------

uint8_t pre_evaluate_n2_called=0;

bool pre_evaluate_n2(object* n2, void* args) {
  pre_evaluate_n2_called++;
  if(pre_evaluate_n2_called==1){
    tests_assert_equal((char*)args, "arguments", "pre-evaluator gets passed the arguments");
    tests_assert_equal(object_property(n2, "state"), "good",  "can see state");
  }
  return true;
}

uint8_t evaluate_local_notify_n2_called=0;

bool evaluate_local_notify_n2(object* n2, void* args) {
  evaluate_local_notify_n2_called++;
  if(evaluate_local_notify_n2_called==1){
    tests_assert_equal((char*)args, "arguments", "evaluator gets passed the arguments");
    object_property_set(n2, "state", "better:");
    object_property_set(n2, "state", "better:");
    object_property_set(n2, "state", "better:");
  }
  return true;
}

uint8_t post_evaluate_n2_called=0;

bool post_evaluate_n2(object* n2, void* args) {
  post_evaluate_n2_called++;
  if(post_evaluate_n2_called==1){
    tests_assert_equal((char*)args, "arguments", "post-evaluator gets passed the arguments");
    tests_assert_equal(object_property(n2, "state"), "better:",  "can see evaluator's state update");
  }
  return true;
}

uint8_t evaluate_local_notify_n3_called=0;

bool evaluate_local_notify_n3(object* n3, void* d) {

  evaluate_local_notify_n3_called++;

  int i=1;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(n3, "Alerted"),                  "uid-2",   "1: n3/uid-3 can see that it was uid-2 update that triggered eval");
    tests_assert_equal(object_property(n3, "Alerted:UID"),              "uid-2",   "1: n3/uid-3 can see that it was uid-2 update that triggered eval");
    tests_assert_equal(object_property(n3, "Alerted:state"),            "better:", "1: n3/uid-3 can see state update 1");
    tests_assert_equal(object_property(n3, "n2:state"),                 "better:", "1: n3/uid-3 can see state update 2");
  }
  i++;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(n3, "Alerted"),                  "uid-3",   "2: n3/uid-3 can see that it was itself that triggered eval");
  }
  i++;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(n3, "Alerted"),                  "uid-3",   "3: n3/uid-3 can see that it was itself that triggered eval");
    tests_assert_equal(object_property(n3, "Alerted:UID"),              "uid-3",   "3: n3/uid-3 can see that it was itself that triggered eval");
    tests_assert_equal(object_property(n3, "Alerted:Alerted:n2:state"), "better:", "3: n3/uid-3 can see through itself");
    tests_assert_equal(object_property(n3, "Alerted:type:1"),             "local",   "3: n3/uid-3 can see state update through itself 1");
    tests_assert_equal(object_property(n3, "Alerted:type:2"),             "state",   "3: n3/uid-3 can see state update through itself 2");
  }
  i++;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(   n3, "Alerted"),               "uid-2",   "4: n3/uid-3 can see that it was uid-2 update that triggered eval");
    tests_assert_equal(object_property(   n3, "Alerted:UID"),           "uid-2",   "4: n3/uid-3 can see that it was uid-2 update that triggered eval");
    tests_assert_equal(object_property(   n3, "Alerted:n5"),            "uid-5",   "4: n3/uid-3 can see state update");
  }
  i++;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(         n3, "Alerted"),         "uid-1",   "5: n3/uid-3 can see that it was uid-1 update that triggered eval");
    tests_assert_equal(object_property(         n3, "Alerted:UID"),     "uid-1",   "5: n3/uid-3 can see that it was uid-1 update that triggered eval");
    tests_assert_equal(object_property(         n3, "Alerted:state:1"), "good:",   "5: n3/uid-3 can see state update 3");
    tests_assert_equal(object_property(         n3, "Alerted:state:2"), "good",    "5: n3/uid-3 can see state update 4");
    tests_assert_equal(object_property(         n3, "n2:n1:state:1"),   "good:",   "5: n3/uid-3 can see state update 5");
    tests_assert_equal(object_property(         n3, "n2:n1:state:2"),   "good",    "5: n3/uid-3 can see state update 5");
  }
  i++;
  if(evaluate_local_notify_n3_called==i){
    tests_assert_equal(object_property(         n3, "Alerted"),         "uid-1",   "6: n3/uid-3 can see that it was uid-1 update that triggered eval");
    tests_assert_equal(object_property(         n3, "Alerted:UID"),     "uid-1",   "6: n3/uid-3 can see that it was uid-1 update that triggered eval");
    tests_assert_equal(object_property(         n3, "Alerted:state:1"), ":better", "6: n3/uid-3 can see the state update");
    tests_assert_equal(object_property(         n3, "Alerted:state:2"), "better:", "6: n3/uid-3 can see the state update");
    tests_assert_equal(object_property(         n3, "n2:n1:state:1"),   ":better", "6: n3/uid-3 can see the state update");
    tests_assert_equal(object_property(         n3, "n2:n1:state:2"),   "better:", "6: n3/uid-3 can see the state update");
  }
  return true;
}

static uint8_t remote_replica_evaluator_called=0;

static bool evaluate_remote_replica_test(object* o, void* data) {
  (void)o;
  (void)data;
  remote_replica_evaluator_called++;
  return true;
}

void test_remote_object() {

  object* n2=onn_test_get_object("uid-2");
  test_property_update update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"n5","uid-5"}}};
  /* This is fixture setup, not a request to run uid-2's evaluator. */
  run_test_property_update_from_evaluator(n2,&update);

  object* n3=onn_test_get_object("uid-3");

  tests_assert_equal(object_property(n2, "n5:UID"),   "uid-5", "n2: n5:UID is uid-5 from shell");
  tests_assert_equal(object_property(n3, "n*:5:UID"), "uid-5", "n3: n*:5:UID is uid-5 from shell");

  tests_assert(     !object_property(n2, "n5:x"),   "n2: n5:x is null");
  tests_assert(     !object_property(n3, "n*:5:x"), "n3: n*:5:x is null");

  object* n5=onn_test_get_object("uid-5");
  tests_assert(n5 && object_is_live(n5),"remote shells enter the live phase when created");
  char* n5text="UID: uid-5 Ver: 0 Devices: shell Notify: uid-2 uid-3";

  tests_assert_equal(object_to_text(n5,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), n5text, "converts remote shell uid-5 to correct text");

  /* A newer remote object replaces properties/version and merges Devices and
     Notify metadata. Use inert subscriber UIDs so this fixture does not perturb
     the evaluator-notification tests which follow. */
  object* merge_target=object_new_from(
    "UID: uid-merge-test Ver: 0 Devices: shell Notify: uid-observer-a uid-observer-b");
  tests_assert(merge_target!=0,"creates a remote shell for metadata merge testing");
  tests_assert(merge_target && object_is_live(merge_target),
               "parsed remote shells are live before receiving an update");
  if(merge_target){
    char* update_text="UID: uid-merge-test Ver: 1 Owner: uid-remote-owner Devices: uid-x Notify: uid-observer-b uid-observer-c type: remote state: updated";
    object* incoming=object_from_text(update_text,true);
    tests_assert(incoming!=0,"builds a newer remote object update");
    if(incoming){
      onn_recv_object(incoming);
      tests_assert_equal(object_property(merge_target,"Ver"),"1",
                         "accepts the newer remote object version");
      tests_assert_equal(object_property(merge_target,"Devices"),"uid-x",
                         "replaces the remote Devices metadata");
      tests_assert_equal(object_property(merge_target,"state"),"updated",
                         "replaces remote object properties");
      tests_assert_equal(object_get_owner(merge_target),"uid-remote-owner",
                         "updates the remote Owner metadata");
      tests_assert(object_is_live(merge_target),
                   "received remote updates leave their replica live");
      char merged_text[MAX_OBJ_TEXT_LEN];
      object_to_text(merge_target,merged_text,sizeof(merged_text),OBJECT_TO_TEXT_PERSIST);
      tests_assert(strstr(merged_text,
                          "Notify: uid-observer-a uid-observer-b uid-observer-c")!=0,
                   "merges remote Notify metadata without losing existing subscribers");
      tests_drain_onn(); /* discard the deliberately inert observer notifications */

      object* ownerless=object_from_text(
        "UID: uid-merge-test Ver: 2 Devices: uid-x type: remote state: ownerless",true);
      tests_assert(ownerless!=0,"builds a remote update without an Owner");
      onn_recv_object(ownerless);
      tests_assert_equal(object_property(merge_target,"Ver"),"1",
                         "rejects a remote update without an Owner");
    }
  }

  /* Eval is not carried in ONP object records. Even if a remote replica has
     a stale or synthetic evaluator assignment, ONN must not execute it here. */
  onn_set_evaluators("eval_remote_replica_test",
                     evaluate_remote_replica_test, 0);
  object* remote_with_eval=object_new_from(
    "UID: uid-remote-evaluator-guard Ver: 1 Devices: uid-remote-owner Eval: eval_remote_replica_test type: test replica");
  tests_assert(remote_with_eval && object_is_remote(remote_with_eval),
               "remote evaluator fixture is recognised as a remote replica");
  tests_assert(remote_with_eval && object_is_live(remote_with_eval),
               "remote replicas are live when parsed");
  if(remote_with_eval) {
    char network_text[MAX_OBJ_TEXT_LEN];
    object_to_text(remote_with_eval,network_text,sizeof(network_text),
                   OBJECT_TO_TEXT_NETWORK);
    tests_assert(!strstr(network_text," Eval:"),
                 "ONP object records do not transmit evaluator assignments");
    onn_run_evaluators("uid-remote-evaluator-guard", 0);
    tests_drain_onn();
  }
  tests_assert_equal_num(remote_replica_evaluator_called, 0,
                         "ONN does not run an evaluator on a remote replica");
}

void test_local_notify() {

  object* n2=onn_test_get_object("uid-2");
  object* n3=onn_test_get_object("uid-3");

  tests_assert_equal(object_property(n3, "n2"      ), "uid-2",   "uid-3 links to uid-2");
  tests_assert_equal(object_property(n3, "n2:state"), "good",    "can still see through link");

  onn_set_evaluators("eval_local_notify_n2", pre_evaluate_n2,
                     evaluate_local_notify_n2, post_evaluate_n2,
                     apply_test_property_update, 0);
  onn_set_evaluators("eval_local_notify_n3", evaluate_local_notify_n3, 0);
  object_set_evaluator(n2, "eval_local_notify_n2");
  object_set_evaluator(n3, "eval_local_notify_n3");

  onn_run_evaluators("uid-2", "arguments");

  onn_loop();

  tests_assert_equal(object_property(n2, "state"), "better:",  "can see state update 6");

  test_property_update update={TEST_PROPERTY_UPDATE_TAG,2,
    {{TEST_PROPERTY_ADD,"Notifying","uid-2"},
     {TEST_PROPERTY_SET,"state","changed"}}};
  run_test_property_update_from_evaluator(n3,&update);
}

// ---------------------------------------------------------------------------------

void test_to_text() {

  object* n1=onn_test_get_object("uid-1");
  object* n2=onn_test_get_object("uid-2");
  object* n3=onn_test_get_object("uid-3");
  object* n4=onn_test_get_object("uid-4");

  char n1text[512], n2text[512], n3text[512], n4text[512];
  snprintf(n1text,sizeof(n1text),
           "UID: uid-1 Ver: 45 Owner: %s Eval: eval_remote_notify_n1 Notify: uid-3 type: setup state: good mostly 1: a c 3: not ok 4: not ok 2: ok m8",
           object_get_owner(n1));
  snprintf(n2text,sizeof(n2text),
           "UID: uid-2 Ver: 7 Owner: %s Eval: eval_remote_notify_n2 Notify: uid-3 type: local-state state: better\\: n1: uid-1",
           object_get_owner(n2));
  snprintf(n3text,sizeof(n3text),
           "UID: uid-3 Ver: 10 Owner: %s Eval: eval_local_notify_n3 Notify: uid-3 uid-2 uid-4 type: local state n2: uid-2 self: uid-3 n*: uid-1 uid-2 uid-3 uid-4 uid-5 state: changed",
           object_get_owner(n3));
  snprintf(n4text,sizeof(n4text),
           "UID: uid-4 Ver: 322 Owner: %s Eval: eval_remote_notify_n4 Notify: uid-1 uid-2 type: remote state ab: m\\: :c:d\\: n n3: uid-3 x:y: a :z:q\\: b last: one state: good",
           object_get_owner(n4));

  tests_assert_equal(object_to_text(n1,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), n1text, "converts uid-1 to correct text");
  tests_assert_equal(object_to_text(n2,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), n2text, "converts uid-2 to correct text");
  tests_assert_equal(object_to_text(n3,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), n3text, "converts uid-3 to correct text");
  tests_assert_equal(object_to_text(n4,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), n4text, "converts uid-4 to correct text");
}

// ---------------------------------------------------------------------------------

uint8_t evaluate_remote_notify_n1_called=0;

bool evaluate_remote_notify_n1(object* n1, void* d) {
  evaluate_remote_notify_n1_called++;
  return true;
}

uint8_t evaluate_remote_notify_n2_called=0;

bool evaluate_remote_notify_n2(object* n2, void* d) {
  evaluate_remote_notify_n2_called++;
  return true;
}

uint8_t evaluate_remote_notify_n4_called=0;

bool evaluate_remote_notify_n4(object* n4, void* d) {
  evaluate_remote_notify_n4_called++;
  return true;
}

void test_from_text() {

  tests_assert(     !find_unescaped_colon("abc"),                 "no colon if no colon");
  tests_assert_equal(find_unescaped_colon(":abc"),        ":abc", "found colon at start");
  tests_assert_equal(find_unescaped_colon("a:bc"),         ":bc", "found colon");
  tests_assert_equal(find_unescaped_colon("ab:c"),          ":c", "found colon");
  tests_assert_equal(find_unescaped_colon("abc:"),           ":", "found colon at end");
  tests_assert_equal(find_unescaped_colon("a:b:c"),       ":b:c", "found first colon");
  tests_assert_equal(find_unescaped_colon("a\\:b:c"),       ":c", "found first unescaped colon");
  tests_assert_equal(find_unescaped_colon("a\\::bc"),      ":bc", "found first unescaped colon");
  tests_assert_equal(find_unescaped_colon("a:b\\:c"),   ":b\\:c", "found first colon not the unescaped one");
  tests_assert(     !find_unescaped_colon("a\\:b\\:c"),           "no colon if all escaped");

  char banana_rem[] = "banana";
  tests_assert_equal(remove_char_in_place(banana_rem, 'a'), "bnn", "can remove all of a given char");

  char all_removed[] = "xxxxx";
  tests_assert_equal(remove_char_in_place(all_removed, 'x'), "", "can remove every character including the terminator-adjacent one");

  char single_removed[] = "x";
  tests_assert_equal(remove_char_in_place(single_removed, 'x'), "", "can remove the only character in a string");

  char banana_rep[] = "banana";
  tests_assert_equal(replace_char_in_place(banana_rep, "nb", 'm'), "mamama", "can replace all of a given char set");

  char banana_pre[32]; memcpy(banana_pre, "banana", strlen("banana")+1);
  tests_assert_equal(prefix_char_in_place(banana_pre, 'a', 'n'), "baanaana", "can prefix all of a given char");

  tests_assert_equal_num(num_tokens("   aaaa b\t c\n"), 3, "found 3 tokens");
  tests_assert_equal_num(num_tokens("a bbbb c"),        3, "found 3 tokens");
  tests_assert_equal_num(num_tokens("a   ccc"),         2, "found 2 tokens");
  tests_assert_equal_num(num_tokens("a b "),            2, "found 2 tokens");
  tests_assert_equal_num(num_tokens(" a b"),            2, "found 2 tokens");
  tests_assert_equal_num(num_tokens("a  "),             1, "found 1 tokens");
  tests_assert_equal_num(num_tokens("  "),              0, "found 0 tokens");
  tests_assert_equal_num(num_tokens(" "),               0, "found 0 tokens");
  tests_assert_equal_num(num_tokens(""),                0, "found 0 tokens");
  tests_assert_equal_num(num_tokens(0),                 0, "found 0 tokens");

  tests_assert(string_is_blank(0),     "null string is blank");
  tests_assert(string_is_blank(""),    "empty string is blank");
  tests_assert(string_is_blank(" "),   "single space string is blank");
  tests_assert(string_is_blank("  "),  "2 space string is blank");
  tests_assert(string_is_blank("\n "), "newline/space string is blank");

  tests_assert(!string_is_blank("."),     "string is not blank");
  tests_assert(!string_is_blank(" . "),   "string is not blank");
  tests_assert(!string_is_blank(" . \n"), "string is not blank");
  tests_assert(!string_is_blank("\n . "), "string is not blank");

  object* n1=onn_test_get_object("uid-1");
  object* n2=onn_test_get_object("uid-2");
  object* n3=onn_test_get_object("uid-3");
  onn_set_evaluators("eval_remote_notify_n1", evaluate_remote_notify_n1, 0);
  onn_set_evaluators("eval_remote_notify_n2", evaluate_remote_notify_n2,
                     apply_test_property_update, 0);
  onn_set_evaluators("eval_remote_notify_n4", evaluate_remote_notify_n4, 0);
  object_set_evaluator(n1, "eval_remote_notify_n1");
  object_set_evaluator(n2, "eval_remote_notify_n2");

  char* text=" UID:   uid-4 Ver: 321  Eval:  eval_remote_notify_n4 Notify: uid-1   uid-2   type: remote  state ab: m\\: :c:d\\:  n n3: uid-3 x:y:  a :z:q\\:  b  last: one\n";
  object* n4=object_new_from(text);
  tests_assert(!!n4, "input text was parsed into an object 1");
  if(!n4) return;
  tests_assert(!object_is_live(n4),
               "locally parsed text remains in construction until activated");

  object* parsed_owner=object_from_text(
    "UID: uid-parsed-owner Ver: 1 Owner: uid-owner-parsed type: test",true);
  tests_assert(parsed_owner!=0,"parses Owner with the other ONN metadata");
  tests_assert_equal(object_get_owner(parsed_owner),"uid-owner-parsed",
                     "Owner is retained as ONN metadata");
  object_free(parsed_owner);

  object* invalid_owner=object_from_text(
    "UID: uid-invalid-owner Ver: 1 Owner: not-a-uid type: test",true);
  tests_assert(invalid_owner!=0,"parses an object with an invalid Owner value");
  tests_assert(!object_get_owner(invalid_owner),
               "object_get_owner returns null for an invalid Owner");
  object_free(invalid_owner);

  tests_assert_equal(    object_property(         n4, "UID"), "uid-4",     "object_new_from parses uid");
  tests_assert_equal_num(object_property_int32(   n4, "Ver"), 321,         "object_new_from parses version");
  tests_assert(          object_property_contains(n4, "type", "remote"),     "object_new_from parses type");
  tests_assert(          object_property_contains(n4, "type", "state"),      "object_new_from parses is");
  tests_assert_equal(    object_property(         n4, "type:1"), "remote",   "object_new_from parses 'type' first list item" );
  tests_assert_equal(    object_property(         n4, "type:2"), "state",    "object_new_from parses 'type' second list item" );
  tests_assert_equal(    object_property(         n4, "n3"), "uid-3",      "object_new_from parses n3");
  tests_assert_equal(    object_property(         n4, "ab:1"), "m:",       "object_new_from parses all the escaped colons");
  tests_assert_equal(    object_property(         n4, "ab:2"), ":c:d:",    "object_new_from parses all the escaped colons");
  tests_assert_equal(    object_property(         n4, "ab:3"), "n",        "object_new_from parses all the escaped colons");
  tests_assert_equal(    object_property(         n4, "x\\:y:1"), "a",     "object_new_from parses all the escaped colons");
  tests_assert_equal(    object_property(         n4, "x\\:y:2"), ":z:q:", "object_new_from parses all the escaped colons");
  tests_assert_equal(    object_property(         n4, "x\\:y:3"), "b",     "object_new_from parses all the escaped colons");

  tests_assert_equal(object_property_key(     n4, ":", 4),             "x:y",   "key of 4th item is 'x:y'");
  char keyesc[64];
  tests_assert_equal(object_property_key_esc( n4, ":", 4, keyesc, 64), "x\\:y", "key of 4th item escaped is 'x\\:y'");

  tests_assert_equal(object_property(         n4, "last"), "one",      "object_new_from parses last one as single value without newline");

  char property_values[32];
  tests_assert_equal(object_property_values_into(n4,"type",property_values, sizeof(property_values)),
                     "remote state",
                     "caller-buffer property values copies a list");
  tests_assert_equal(object_property_values_into(n4,"last",property_values, sizeof(property_values)),
                     "one",
                     "caller-buffer property values copies a scalar");
  char property_values_small[4];
  tests_assert(!object_property_values_into(n4,"type",property_values_small, sizeof(property_values_small)),
               "caller-buffer property values rejects insufficient space");
  tests_assert_equal(property_values_small,"",
                     "insufficient property-values buffer remains empty");

  char totext[TEXTBUFFLEN];
  snprintf(totext,sizeof(totext),
           "UID: uid-4 Ver: 321 Owner: %s Eval: eval_remote_notify_n4 Notify: uid-1 uid-2 type: remote state ab: m\\: :c:d\\: n n3: uid-3 x:y: a :z:q\\: b last: one",
           object_get_owner(n4));
  tests_assert_equal(object_to_text(n4,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), totext,
                     "gives same text back from reconstruction 1");

  onn_set_evaluators("eval_remote_notify_n4", apply_test_property_update, 0);
  test_property_update n4_update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"state","good"}}};
  run_test_property_update("uid-4",&n4_update);
  onn_set_evaluators("eval_remote_notify_n4", evaluate_remote_notify_n4, 0);

  tests_assert_equal(object_property(       n4, "n3:type"), "local-state",   "object_new_from traverses n3:type" );
  tests_assert_equal(object_property(       n4, "state"), "good",          "object_new_from creates usable object");

  test_property_update n3_update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"type","local state"}}};
  run_test_property_update_from_evaluator(n3,&n3_update);

  text="UID: uid-nx Ver: 543 Cache: keep-active Devices: uid-x Notify: uid-1 uid-2 type: remote state n3: uid-3";
  object* nx=object_new_from(text);  // note object_new_from isn't meant for parsing remote object text!

  tests_assert(!!nx, "input text was parsed into an object 2");
  if(!nx) return;

  char* nxuid=object_property(nx, "UID");

  tests_assert(      is_local("uid-4"),                   "n4 is local");
  tests_assert(     !is_local(nxuid),                     "nx is remote");
  tests_assert_equal(object_get_cache(nx), "keep-active", "nx is Cache: keep-active");

  tests_assert_equal(object_to_text(nx,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), text, "gives same text back from reconstruction 2");

  text="type: remote state n3: uid-3";
  object* nb=object_new_from(text);
  char* nbuid=object_property(nb, "UID");
  char fulltext[256];
  snprintf(fulltext, sizeof(fulltext), "UID: %s Ver: 1 Owner: %s %s",
           nbuid, object_get_owner(nb), text);
  tests_assert_equal(object_to_text(nb,textbuff,TEXTBUFFLEN,OBJECT_TO_TEXT_PERSIST), fulltext, "gives same text back from reconstruction 3");

  text="type: messed up  : --";
  object* nm=object_new_from(text);
  tests_assert(!nm, "does not parse messed up text");

  text=" UID: uid-colon-escape Ver: 1 first: \\: starts next: okay";
  object* escaped_leading_colon=object_new_from(text);
  tests_assert(escaped_leading_colon!=0,
               "parses an escaped leading colon in a property value");
  if(escaped_leading_colon){
    char escaped_value[32];
    tests_assert_equal(object_property_values_into(escaped_leading_colon, "first",
                                 escaped_value, sizeof(escaped_value)), ": starts",
                       "escaped leading colon is restored in property value");
    tests_assert_equal(object_property(escaped_leading_colon,"next"),"okay",
                       "parser continues after escaped leading colon");
  }

  text=" UID: uid-colon-invalid Ver: 1 first: : starts next: okay";
  object* invalid_leading_colon=object_new_from(text);
  tests_assert(invalid_leading_colon==0,
               "rejects an unescaped leading colon without reading before the value buffer");

  text="UID: uid-1--2-3 Ver: 2 type: messed up name: mangoUID: uid-1-2-3 Ver: 2 type: messed up name: mango";
  nm=object_new_from(text);
  tests_assert(!nm, "does not parse messed up text");
}

uint8_t evaluate_persistence_n1_called=0;

bool evaluate_persistence_n1(object* n1, void* d) {

  if(evaluate_persistence_n1_called) return true;
  tests_assert_equal(object_property(    n1, "state:1"), "good:",            "can still see n1's state because it's refetched from persistence");
  tests_assert_equal(object_property(    n1, "state:2"), "good",             "can still see n1's state because it's refetched from persistence");
  tests_assert(      object_property_set(n1, "state",    ":better better:"), "can change n1 to :better better: (awaiting n3/n4 to be notified)");
  evaluate_persistence_n1_called++;
  return true;
}

uint8_t evaluate_persistence_n4_before_called=0;

bool evaluate_persistence_n4_before(object* n4, void* d) {
  tests_assert_equal(object_property(n4, "n3:n2:n1:state:1"), "good:", "n4 can look through objects in the cache on notify before persist");
  tests_assert_equal(object_property(n4, "n3:n2:n1:state:2"), "good",  "n4 can look through objects in the cache on notify before persist");
  evaluate_persistence_n4_before_called++;
  return true;
}

uint8_t evaluate_persistence_n4_after_called=0;

bool evaluate_persistence_n4_after(object* n4, void* d) {
  tests_assert_equal(object_property(n4, "n3:n2:n1:state:1"), ":better", "n4 can look through objects in the cache on notify after persist");
  tests_assert_equal(object_property(n4, "n3:n2:n1:state:2"), "better:", "n4 can look through objects in the cache on notify after persist");
  evaluate_persistence_n4_after_called++;
  return true;
}

uint32_t start_persist_timer = 0;

uint8_t evaluate_persistence_timer_called=0;

bool evaluate_persistence_timer(object* n4, void* d) {
  uint32_t e = (uint32_t)time_ms() - start_persist_timer; log_write(">>>> evaluate_persistence_timer %ld\n", e);
  evaluate_persistence_timer_called++;
  return true;
}

static uint8_t evaluate_restored_activation_called=0;

bool evaluate_restored_activation(object* n, void* d) {
  (void)n;
  (void)d;
  evaluate_restored_activation_called++;
  return true;
}

void test_persistence() {

  log_write("\n------------ Persistence ----------------\n\n");

  object* n4=onn_test_get_object("uid-4");
  object* n1=onn_test_get_object("uid-1");

  object_set_cache(n1, "keep-active");

  /* Keep the two state transitions separate. The notification queue
     coalesces repeated alerts for the same observer, so updating and then
     mutating n1 in one evaluator chain cannot test both snapshots. */
  onn_set_evaluators("eval_persistence_n1", apply_test_property_update, 0);
  onn_set_evaluators("eval_persistence_n4", evaluate_persistence_n4_before, 0);

  object_set_evaluator(n1, "eval_persistence_n1");
  object_set_evaluator(n4, "eval_persistence_n4");

  tests_assert_equal(object_property(n4, "n3:n2:n1:state:1"), "good",   "n4 can look through objects in the cache");
  tests_assert_equal(object_property(n4, "n3:n2:n1:state:2"), "mostly", "n4 can look through objects in the cache");
  test_property_update update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"state","good: good"}}};
  run_test_property_update("uid-1",&update);

  /* The first notification has now observed the good: good state. Switch
     the observer, then run n1's second transition as a distinct request so
     its alert cannot coalesce with the first. */
  onn_set_evaluators("eval_persistence_n4", evaluate_persistence_n4_after, 0);
  onn_set_evaluators("eval_persistence_n1", evaluate_persistence_n1, 0);
  onn_run_evaluators("uid-1",0);
  tests_drain_onn();

  // not currently testing anything here REVISIT
//object* nn=object_new("uid-n", "eval_test_setup", "volatile");
//object_set_persist(nn, "1000");

  onn_set_evaluators("eval_persistence_timer", evaluate_persistence_timer, 0);
  object* nt=object_new("uid-t", "eval_persistence_timer", "timer persist");
  object_set_cache(nt, "keep-active");

  start_persist_timer=(uint32_t)time_ms();
  uint32_t e;

  object_property_set(nt, "Timer", "1000");

  onn_loop();

  tests_assert_equal(object_property(nt, "Timer"), "1000", "Timer is 1000");
  onn_show_notify();

  onn_show_cache();
  onn_persist_show();

  onn_loop();

  onn_persist_flush();

  onn_un_cache("uid-t");
  onn_un_cache("uid-n");
  onn_un_cache("uid-5");
  onn_un_cache("uid-4");
  onn_un_cache("uid-3");
  onn_un_cache("uid-2");
  onn_un_cache("uid-1");

  onn_show_cache();
  onn_show_notify();

  onn_persist_show();

  onn_persist_reload();
  onn_show_cache();
  onn_show_notify();

  /* A persisted local object is activated and evaluated as soon as ONN
     retrieves it from the database, without application-side activation. */
  onn_set_evaluators("eval_restored_activation", evaluate_restored_activation, 0);
  object* restore_target=object_new(0,"eval_restored_activation","restored-activation");
  tests_assert(restore_target!=0,"activation test object is created");
  if(!restore_target) return;
  char restore_uid[MAX_UID_LEN];
  char restore_owner[MAX_UID_LEN];
  snprintf(restore_uid,sizeof(restore_uid),"%s",object_property(restore_target,"UID"));
  snprintf(restore_owner,sizeof(restore_owner),"%s",object_get_owner(restore_target));
  onn_persist_flush();
  onn_un_cache(restore_uid);
  onn_persist_reload();
  restore_target=onn_test_get_object(restore_uid);
  tests_assert(restore_target!=0,"activation test object reloads from persistence");
  tests_assert_equal(object_get_owner(restore_target),restore_owner,
                     "Owner is restored from persistence");
  tests_assert(object_is_live(restore_target),
               "loading from persistence activates the object automatically");
  tests_drain_onn();
  tests_assert_equal_num(evaluate_restored_activation_called,1,
                         "loading from persistence queues the evaluator automatically");

  e=(uint32_t)time_ms() - start_persist_timer; log_write(">>>> time passed after persist reload %lu\n", e);
}

uint8_t evaluate_timer_n4_called=0;
uint8_t evaluate_timer_observer_called=0;

bool evaluate_timer_n4(object* timer, void* d) {
  (void)d;
  evaluate_timer_n4_called++;
  if(evaluate_timer_n4_called==2){
    tests_assert_equal(object_property(timer, "Timer"), "0",
                       "Timer is zero on timeout");
  }
  return true;
}

bool evaluate_timer_observer(object* observer, void* d) {
  (void)d;
  evaluate_timer_observer_called++;
  tests_assert_equal(object_property(observer,"timer:Timer"),"0",
                     "observer sees committed Timer zero on timeout");
  return true;
}

void test_timer() {

  /* Use isolated objects: uid-4 already has unrelated pending alert traffic. */
  onn_set_evaluators("eval_timer_n4", evaluate_timer_n4,
                     apply_test_property_update, 0);
  onn_set_evaluators("eval_timer_observer", evaluate_timer_observer, 0);

  object* timer=object_new(0,"eval_timer_n4","timer test");
  object* observer=object_new(0,"eval_timer_observer","timer observer");
  tests_assert(timer && observer,"timer test objects created");
  if(!timer || !observer) return;

  char* timer_uid=object_property(timer,"UID");
  tests_assert(object_property_set(observer,"timer",timer_uid),
               "timer observer links to timer object");
  tests_assert(!object_property(observer,"timer:Timer"),
               "observer subscribes before Timer is set");

  evaluate_timer_n4_called=0;
  evaluate_timer_observer_called=0;

  test_property_update timer_update={TEST_PROPERTY_UPDATE_TAG,1,
    {{TEST_PROPERTY_SET,"Timer","300"}}};
  run_test_property_update(timer_uid,&timer_update);

  tests_assert_equal(object_property(timer,"Timer"),"300",
                     "Timer is set inside its evaluator transaction");
  tests_assert_equal_num(evaluate_timer_n4_called,1,
                         "timer-setting evaluator ran once immediately");

  tests_assert_equal(object_property(observer,"timer:Timer"),"300",
                     "observer can read the active Timer");
}

// ---------------------------------------------------------------------------------


static uint8_t transaction_watcher_calls=0;

static bool evaluate_transaction_watcher(object* o, void* data){
  (void)o;
  (void)data;
  transaction_watcher_calls++;
  return true;
}

static bool transaction_attempt_activate(object* shadow, void* context){
  bool* activated=(bool*)context;
  *activated=object_activate(shadow);
  return true;
}

typedef struct {
  bool evaluator_unchanged;
  bool cache_unchanged;
  bool persist_unchanged;
} local_metadata_shadow_checks;

static bool transaction_attempt_local_metadata_setters(object* shadow,
                                                        void* context){
  local_metadata_shadow_checks* checks=
    (local_metadata_shadow_checks*)context;
  object_set_evaluator(shadow,"eval_transaction_watcher");
  object_set_cache(shadow,"keep-active");
  object_set_persist(shadow,"1000");
  char metadata[MAX_OBJ_TEXT_LEN];
  object_to_text(shadow,metadata,sizeof(metadata),OBJECT_TO_TEXT_PERSIST);
  checks->evaluator_unchanged=
    strstr(metadata,"Eval: eval_transaction_target")!=0 &&
    !strstr(metadata,"Eval: eval_transaction_watcher");
  checks->cache_unchanged=object_get_cache(shadow)==0;
  checks->persist_unchanged=object_get_persist(shadow)==0;
  return true;
}

static bool transaction_abort_after_edit(object* shadow, void* context){
  (void)context;
  static const char* const invalid_values[]={"valid","not valid"};
  if(!object_property_set(shadow,"rollback-only","temporary")) return false;
  return object_property_set_values(shadow,"invalid-list",invalid_values,2);
}

static const char* const transaction_values[]={"red","green","blue"};

static bool transaction_change_many(object* shadow, void* context){
  (void)context;
  if(!object_property_set(shadow,"alpha","one")) return false;
  if(!object_property_set(shadow,"beta","two")) return false;
  if(!object_property_set_values(shadow,"list",
                                 transaction_values,3)) return false;
  return object_property_copy(shadow,"list","list-copy");
}

static bool transaction_no_change(object* shadow, void* context){
  (void)context;
  if(!object_property_set(shadow,"alpha","one")) return false;
  return object_property_set_values(shadow,"list",
                                    transaction_values,3);
}


typedef struct {
  object_edit_result set_same;
  object_edit_result set_values_same;
  object_edit_result copy_same;
  object_edit_result set_fmt_same;
  object_edit_result set_list_same;
  object_edit_result setwise_same;
  object_edit_result add_list;
} mutation_result_checks;

static bool transaction_check_mutation_results(object* shadow, void* context){
  mutation_result_checks* results=(mutation_result_checks*)context;
  results->set_same=object_property_set(shadow,"alpha","one");
  results->set_values_same=object_property_set_values(
    shadow,"list",transaction_values,3);
  results->copy_same=object_property_copy(shadow,"list","list-copy");
  results->set_fmt_same=object_property_set_fmt(shadow,"alpha","%s","one");
  results->set_list_same=object_property_set_list(
    shadow,"list","red","green","blue",(char*)0);
  results->setwise_same=object_property_setwise_insert(shadow,"beta","two");
  results->add_list=object_property_add_list(
    shadow,"list-wrapper","north","south",(char*)0);
  return results->set_same!=OBJECT_EDIT_FAILED &&
         results->set_values_same!=OBJECT_EDIT_FAILED &&
         results->copy_same!=OBJECT_EDIT_FAILED &&
         results->set_fmt_same!=OBJECT_EDIT_FAILED &&
         results->set_list_same!=OBJECT_EDIT_FAILED &&
         results->setwise_same!=OBJECT_EDIT_FAILED &&
         results->add_list!=OBJECT_EDIT_FAILED;
}

static bool transaction_reorder_property(object* shadow, void* context){
  (void)context;
  if(!object_property_set(shadow,"alpha",0)) return false;
  return object_property_set(shadow,"alpha","one");
}

static bool transaction_change_property_and_notify(object* shadow, void* context){
  if(!object_property_set(shadow,"metadata-save-property","persisted")){
    return false;
  }
  return object_property_setwise_insert(shadow,"Notifying",(char*)context)!=
         OBJECT_EDIT_FAILED;
}

static bool transaction_add_remove_notify(object* shadow, void* context){
  const char* uid=context;
  if(object_property_add(shadow,"Notifying",(char*)uid)==OBJECT_EDIT_FAILED){
    return false;
  }
  return object_property_remove(shadow,"Notifying",(char*)uid)!=OBJECT_EDIT_FAILED;
}

typedef struct {
  object_transaction_mutator mutate;
  void* context;
  object_transaction_result result;
  object_edit_result notify_result;
  char* notify_uid;
} transaction_evaluator_request;

static bool evaluate_transaction_target(object* shadow, void* data){
  transaction_evaluator_request* request=(transaction_evaluator_request*)data;
  if(!request) return true;
  if(request->notify_uid){
    request->notify_result=
      object_property_setwise_insert(shadow,"Notifying",request->notify_uid);
    return request->notify_result!=OBJECT_EDIT_FAILED;
  }
  request->result=object_transaction(shadow,request->mutate,request->context);
  return request->result!=OBJECT_TRANSACTION_FAILED;
}

static object_transaction_result run_transaction_in_evaluator(
    object_transaction_mutator mutate, void* context){
  transaction_evaluator_request request={
    .mutate=mutate,
    .context=context,
    .result=OBJECT_TRANSACTION_FAILED
  };
  onn_run_evaluators("uid-transaction-target",&request);
  onn_loop();
  return request.result;
}

typedef struct {
  const char* path;
  char* value;
} linked_read_request;

static bool transaction_read_link_then_abort(object* shadow, void* context){
  linked_read_request* request=(linked_read_request*)context;
  request->value=object_property(shadow,(char*)request->path);
  return false;
}

static uint8_t transaction_after_abort_calls=0;

typedef struct {
  object* helper;
  object* secondary_helper;
  object* root_target;
  const char* value;
  object_transaction_result direct_result;
  object_transaction_result linked_result;
  const char* linked_path;
  object_transaction_result root_result;
  object_transaction_result secondary_result;
  object_transaction_result nested_result;
  object_transaction_result savepoint_result;
  bool try_nested;
} helper_transaction_request;

static bool set_transaction_helper_value(object* shadow, void* context){
  return object_property_set(shadow,"owner-edit",(char*)context)!=OBJECT_EDIT_FAILED;
}

static bool set_transaction_linked_helper_value(object* shadow, void* context){
  return object_property_set(shadow,"linked-edit",(char*)context)!=OBJECT_EDIT_FAILED;
}

static bool try_transaction_helper_from_nested_shadow(object* shadow, void* context){
  (void)shadow;
  helper_transaction_request* request=(helper_transaction_request*)context;
  request->nested_result=object_transaction(request->helper,
                                            set_transaction_helper_value,
                                            (void*)request->value);
  return true;
}

static char unpublished_helper_alert_uid[MAX_UID_LEN];
static bool unpublished_helper_alert_seen=false;

static bool evaluate_transaction_helper_owner(object* shadow, void* context){
  helper_transaction_request* request=(helper_transaction_request*)context;
  if(!request){
    if(*unpublished_helper_alert_uid &&
       object_property_is(shadow,"Alerted",unpublished_helper_alert_uid)){
      unpublished_helper_alert_seen=true;
    }
    return true;
  }
  if(object_property_set(shadow,"self-edit","yes")==OBJECT_EDIT_FAILED){
    return false;
  }
  request->direct_result=object_transaction(request->helper,
                                             set_transaction_helper_value,
                                             (void*)request->value);
  if(request->linked_path){
    request->linked_result=object_transaction_linked(
      shadow,(char*)request->linked_path,set_transaction_linked_helper_value,
      (void*)request->value);
  }
  if(request->root_target){
    request->root_result=object_transaction(request->root_target,
                                              set_transaction_helper_value,
                                              (void*)request->value);
  }
  if(request->secondary_helper){
    request->secondary_result=object_transaction(
      request->secondary_helper,set_transaction_helper_value,
      (void*)request->value);
  }
  if(request->try_nested){
    request->savepoint_result=object_transaction(
      shadow,try_transaction_helper_from_nested_shadow,request);
  }
  return true;
}

static bool evaluate_transaction_abort_after_edit(object* shadow, void* data){
  (void)data;
  if(object_property_set(shadow,"aborted-evaluator-edit","temporary")==
     OBJECT_EDIT_FAILED) return false;
  return false;
}

static bool evaluate_transaction_after_abort(object* shadow, void* data){
  (void)shadow;
  (void)data;
  transaction_after_abort_calls++;
  return true;
}


void test_transactions(){

  onn_set_evaluators("eval_transaction_watcher",evaluate_transaction_watcher,0);
  onn_set_evaluators("eval_transaction_target",evaluate_transaction_target,0);
  object* target=object_new("uid-transaction-target",
                            "eval_transaction_target","transaction-target");
  object* watcher=object_new("uid-transaction-watcher",
                             "eval_transaction_watcher","transaction-watcher");
  tests_assert(target && watcher,"can create transaction test objects");
  if(!target || !watcher) return;

  tests_assert_equal_num(object_property_set(target,"initial-state","ready"),
                         OBJECT_EDIT_CHANGED,
                         "unobserved object permits direct initialisation mutation");
  tests_assert_equal(object_property(target,"initial-state"),"ready",
                     "direct initialisation mutation is applied");

  tests_assert_equal_num(object_property_setwise_insert(
                           target,"Notifying","uid-transaction-watcher"),
                         OBJECT_EDIT_CHANGED,
                         "subscription insertion reports its notification action");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,1,
                         "initial transaction watcher notification delivered");
  transaction_watcher_calls=0;
  tests_assert(object_activate(target),
               "transaction target enters the live phase");
  onn_loop();

  object_set_evaluator(target,"eval_transaction_watcher");
  object_set_cache(target,"keep-active");
  object_set_persist(target,"1000");
  char live_metadata[MAX_OBJ_TEXT_LEN];
  object_to_text(target,live_metadata,sizeof(live_metadata),OBJECT_TO_TEXT_PERSIST);
  tests_assert(strstr(live_metadata,"Eval: eval_transaction_watcher")!=0,
               "live canonical object accepts evaluator metadata changes");
  tests_assert_equal(object_get_cache(target),"keep-active",
                     "live canonical object accepts cache metadata changes");
  tests_assert_equal(object_get_persist(target),"1000",
                     "live canonical object accepts persistence metadata changes");
  object_set_evaluator(target,"eval_transaction_target");
  object_set_cache(target,0);
  object_set_persist(target,0);

  local_metadata_shadow_checks metadata_checks={0};
  tests_assert_equal_num(run_transaction_in_evaluator(
                           transaction_attempt_local_metadata_setters,
                           &metadata_checks),
                         OBJECT_TRANSACTION_UNCHANGED,
                         "local metadata setters do not alter an evaluator transaction shadow");
  tests_assert(metadata_checks.evaluator_unchanged,
               "evaluator setter rejects a transaction shadow");
  tests_assert(metadata_checks.cache_unchanged,
               "cache setter rejects a transaction shadow");
  tests_assert(metadata_checks.persist_unchanged,
               "persistence setter rejects a transaction shadow");

  int32_t version=object_property_int32(target,"Ver");
  const char* outside_values[]={"one","two"};
  tests_assert_equal_num(object_property_set(target,"outside-evaluator","no"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct property set");
  tests_assert_equal_num(object_property_add(target,"outside-list","no"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct append");
  tests_assert_equal_num(object_property_insert(target,"outside-list","no"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct insert");
  tests_assert_equal_num(object_property_remove(target,"alpha","one"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct remove");
  tests_assert_equal_num(object_property_set_n(target,"list",1,"no"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct indexed set");
  tests_assert_equal_num(object_property_set_fmt(target,"outside-format","%s","no"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct formatted set");
  tests_assert_equal_num(object_property_set_list(target,"outside-list","one","two",(char*)0),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct list replacement");
  tests_assert_equal_num(object_property_add_list(target,"outside-list","one","two",(char*)0),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct list append");
  tests_assert_equal_num(object_property_copy(target,"alpha","outside-copy"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct property copy");
  tests_assert_equal_num(object_property_set_values(target,"outside-list",outside_values,2),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct array set");
  tests_assert_equal_num(object_property_setwise_insert(target,"Notifying","uid-transaction-watcher"),
                         OBJECT_EDIT_FAILED,
                         "observed object rejects a direct notification side effect");
  tests_assert(!object_property(target,"outside-evaluator") &&
               !object_property(target,"outside-format") &&
               !object_property(target,"outside-copy") &&
               !object_property(target,"outside-list"),
               "rejected direct mutations leave the object unchanged");
  tests_assert_equal_num(object_transaction(target,transaction_change_many,0),
                         OBJECT_TRANSACTION_FAILED,
                         "observed object rejects a transaction outside its evaluator");

  bool shadow_activated=true;
  tests_assert_equal_num(run_transaction_in_evaluator(
                           transaction_attempt_activate,&shadow_activated),
                         OBJECT_TRANSACTION_UNCHANGED,
                         "lifecycle activation does not change transaction properties");
  tests_assert(!shadow_activated && object_is_live(target),
               "transaction shadows cannot change their owning object's live state");

  transaction_evaluator_request notify_request={
    .notify_uid="uid-transaction-watcher",
    .notify_result=OBJECT_EDIT_FAILED
  };
  onn_run_evaluators("uid-transaction-target",&notify_request);
  onn_loop();
  tests_assert_equal_num(notify_request.notify_result,OBJECT_EDIT_CHANGED,
                         "repeated Notifying insertion reports its re-alert action");
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "repeated Notifying insertion leaves Ver unchanged");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,1,
                         "repeated Notifying insertion re-alerts subscriber");
  transaction_watcher_calls=0;
  object_transaction_result result=
    run_transaction_in_evaluator(transaction_add_remove_notify,
                                 "uid-transaction-temporary");
  tests_assert_equal_num(result,OBJECT_TRANSACTION_UNCHANGED,
                         "cancelled subscription edit is a transaction no-op");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,0,
                         "cancelled subscription edit does not re-alert observers");

  result=run_transaction_in_evaluator(transaction_abort_after_edit,0);
  tests_assert_equal_num(result,OBJECT_TRANSACTION_FAILED,
                         "failed transaction reports Failed");
  tests_assert(!object_property(target,"rollback-only"),
               "failed transaction discards earlier shadow edit");
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "failed transaction leaves Ver unchanged");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,0,
                         "failed transaction does not notify subscribers");

  result=run_transaction_in_evaluator(transaction_change_many,0);
  tests_assert_equal_num(result,OBJECT_TRANSACTION_CHANGED,
                         "multi-edit transaction reports Changed");
  version++;
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "multi-edit transaction increments Ver exactly once");
  tests_assert_equal(object_property_get_n(target,"list",1),"red",
                     "list setter stores its first value");
  tests_assert_equal(object_property_get_n(target,"list",3),"blue",
                     "list setter stores its final value");
  tests_assert(object_property_values_equal(target,"list","list-copy"),
               "copied property contents compare equal");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,1,
                         "changed transaction notifies subscriber once");
  transaction_watcher_calls=0;

  result=run_transaction_in_evaluator(transaction_no_change,0);
  tests_assert_equal_num(result,OBJECT_TRANSACTION_UNCHANGED,
                         "no-op transaction reports Unchanged");
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "no-op transaction does not increment Ver");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,0,
                         "no-op transaction does not notify subscribers");

  mutation_result_checks checks={0};
  result=run_transaction_in_evaluator(transaction_check_mutation_results,&checks);
  tests_assert_equal_num(result,OBJECT_TRANSACTION_CHANGED,
                         "add-list wrapper changes the object while other mutations are no-ops");
  tests_assert_equal_num(checks.set_same,OBJECT_EDIT_UNCHANGED,
                         "single value setter reports Unchanged");
  tests_assert_equal_num(checks.set_values_same,OBJECT_EDIT_UNCHANGED,
                         "array setter reports Unchanged");
  tests_assert_equal_num(checks.copy_same,OBJECT_EDIT_UNCHANGED,
                         "property copy reports Unchanged");
  tests_assert_equal_num(checks.set_fmt_same,OBJECT_EDIT_UNCHANGED,
                         "formatted setter reports Unchanged");
  tests_assert_equal_num(checks.set_list_same,OBJECT_EDIT_UNCHANGED,
                         "list setter reports Unchanged");
  tests_assert_equal_num(checks.setwise_same,OBJECT_EDIT_UNCHANGED,
                         "set-wise insertion reports Unchanged");
  tests_assert_equal_num(checks.add_list,OBJECT_EDIT_CHANGED,
                         "add-list wrapper reports Changed");
  version++;
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "multi-value append wrapper commits once in transaction");
  tests_assert_equal(object_property_get_n(target,"list-wrapper",2),"south",
                     "add-list wrapper appends all requested values");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,1,
                         "changed wrapper transaction notifies subscribers once");
  transaction_watcher_calls=0;

  result=run_transaction_in_evaluator(transaction_reorder_property,0);
  tests_assert_equal_num(result,OBJECT_TRANSACTION_CHANGED,
                         "insertion-order-only transaction reports Changed");
  version++;
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "insertion-order change increments Ver once");
  tests_assert_equal(object_property_key(target,"",6),"list-wrapper",
                     "transaction preserves preceding property insertion order");
  tests_assert_equal(object_property_key(target,"",7),"alpha",
                     "transaction preserves changed property insertion order");
  onn_loop();
  tests_assert_equal_num(transaction_watcher_calls,1,
                         "second changed transaction notifies subscriber once");

  /* A committed transaction must survive a database reopen, while a
     discarded shadow edit must remain absent. */
  onn_persist_flush();
  onn_un_cache("uid-transaction-target");
  onn_persist_reload();
  target=onn_test_get_object("uid-transaction-target");
  tests_assert(target!=0,"transaction target reloads from persistence");
  if(!target) return;
  tests_assert(object_is_live(target),
               "objects loaded from persistence enter the live phase");
  tests_assert_equal(object_property(target,"alpha"),"one",
                     "persisted transaction retains first property");
  tests_assert_equal(object_property(target,"beta"),"two",
                     "persisted transaction retains second property");
  tests_assert_equal(object_property_get_n(target,"list",3),"blue",
                     "persisted transaction retains list contents");
  tests_assert(!object_property(target,"rollback-only"),
               "failed transaction's shadow edit was not persisted");
  tests_assert_equal_num(object_property_int32(target,"Ver"),version,
                         "persisted transaction retains committed Ver");

  /* Persist:1000 suppresses property-only saves, but a Notifying metadata
     change in the same transaction must still queue a metadata save. */
  object_set_persist(target,"1000");
  onn_persist_flush();
  result=run_transaction_in_evaluator(transaction_change_property_and_notify,
                                      "uid-transaction-metadata-watcher");
  tests_assert_equal_num(result,OBJECT_TRANSACTION_CHANGED,
                         "combined property and subscription transaction commits");
  onn_persist_flush();
  onn_un_cache("uid-transaction-target");
  target=onn_test_get_object("uid-transaction-target");
  tests_assert(target!=0,"Persist:1000 target reloads after metadata update");
  if(target){
    char persisted_text[MAX_OBJ_TEXT_LEN];
    object_to_text(target,persisted_text,sizeof(persisted_text),OBJECT_TO_TEXT_PERSIST);
    tests_assert(strstr(persisted_text,"Notify: uid-transaction-watcher uid-transaction-metadata-watcher")!=0,
                 "combined transaction persists new Notify metadata despite Persist:1000");
    tests_assert_equal(object_property(target,"metadata-save-property"),"persisted",
                       "metadata-triggered save serialises the committed object state");
  }

  /* Ordinary linked reads observe their peer. Peek is the explicit opt-out. */
  object* linked_peer=object_new(0,0,"linked-read-peer");
  char linked_peer_uid[MAX_UID_LEN];
  snprintf(linked_peer_uid,sizeof(linked_peer_uid),"%s",
           object_property(linked_peer,"UID"));
  object_property_set(linked_peer,"x","linked-value");

  /* Locality is an ONN-level query and observes the referenced object. */
  object* locality_reader=object_new(0,0,"linked-locality-reader");
  char locality_reader_uid[MAX_UID_LEN];
  snprintf(locality_reader_uid,sizeof(locality_reader_uid),"%s",
           object_property(locality_reader,"UID"));
  object_property_set(locality_reader,"peer",linked_peer_uid);
  tests_assert(object_path_is_local(locality_reader,"peer"),
               "linked local object is identified as local");
  tests_assert(tests_has_notify(linked_peer,locality_reader_uid),
               "checking linked locality observes the local object");

  object* remote_peer=object_new_from(
    "UID: uid-linked-locality-remote Ver: 1 Devices: uid-linked-locality-device type: test replica");
  tests_assert(remote_peer && object_is_remote(remote_peer),
               "linked locality remote fixture is recognised as remote");
  if(remote_peer){
    char remote_peer_uid[MAX_UID_LEN];
    snprintf(remote_peer_uid,sizeof(remote_peer_uid),"%s",
             object_property(remote_peer,"UID"));
    object_property_set(locality_reader,"remote_peer",remote_peer_uid);
    tests_assert(!object_path_is_local(locality_reader,"remote_peer"),
                 "linked remote object is identified as non-local");
    tests_assert(tests_has_notify(remote_peer,locality_reader_uid),
                 "checking linked locality observes the remote object");
  }

  object* copy_target=object_new(0,0,"linked-copy-target");
  char copy_target_uid[MAX_UID_LEN];
  snprintf(copy_target_uid,sizeof(copy_target_uid),"%s",
           object_property(copy_target,"UID"));
  object_property_set(copy_target,"peer",linked_peer_uid);
  tests_assert_equal_num(object_property_copy(copy_target,"peer:x","copied"),
                         OBJECT_EDIT_CHANGED,
                         "copying a linked property succeeds");
  tests_assert_equal(object_property(copy_target,"copied"),"linked-value",
                     "copying a linked property reads the peer value");
  tests_assert(tests_has_notify(linked_peer,copy_target_uid),
               "copying a linked property observes its source object");

  object* compare_target=object_new(0,0,"linked-compare-target");
  char compare_target_uid[MAX_UID_LEN];
  snprintf(compare_target_uid,sizeof(compare_target_uid),"%s",
           object_property(compare_target,"UID"));
  object_property_set(compare_target,"peer",linked_peer_uid);
  object_property_set(compare_target,"expected","linked-value");
  tests_assert(object_property_values_equal(compare_target,"peer:x","expected"),
               "linked path compares equal to its local value");
  tests_assert(tests_has_notify(linked_peer,compare_target_uid),
               "comparing a linked path observes its source object");

  object* peek_target=object_new(0,0,"linked-peek-target");
  char peek_target_uid[MAX_UID_LEN];
  snprintf(peek_target_uid,sizeof(peek_target_uid),"%s",
           object_property(peek_target,"UID"));
  object_property_set(peek_target,"peer",linked_peer_uid);
  tests_assert_equal(object_property_peek(peek_target,"peer:x"),"linked-value",
                     "peek reads a linked property value");
  tests_assert_equal(object_pathpair_peek(peek_target,"peer","x"),"linked-value",
                     "path-pair peek reads a linked property value");
  tests_assert(!tests_has_notify(linked_peer,peek_target_uid),
               "peek does not observe its linked source object");

  /* A linked read inside a failed nested savepoint still subscribes to the peer. */
  object* nested_read_target=object_new(0,"eval_transaction_target",
                                        "nested-linked-read-target");
  char nested_read_target_uid[MAX_UID_LEN];
  snprintf(nested_read_target_uid,sizeof(nested_read_target_uid),"%s",
           object_property(nested_read_target,"UID"));
  object_property_set(nested_read_target,"peer",linked_peer_uid);
  linked_read_request read_request={
    .path="peer:x",
    .value=0
  };
  transaction_evaluator_request nested_request={
    .mutate=transaction_read_link_then_abort,
    .context=&read_request,
    .result=OBJECT_TRANSACTION_UNCHANGED
  };
  onn_run_evaluators(nested_read_target_uid,&nested_request);
  tests_drain_onn();
  tests_assert_equal(read_request.value,"linked-value",
                     "nested transaction can read a linked peer");
  tests_assert_equal_num(nested_request.result,OBJECT_TRANSACTION_FAILED,
                         "failed nested savepoint reports failure");
  tests_assert(tests_has_notify(linked_peer,nested_read_target_uid),
               "linked read observation survives nested savepoint rollback");

  /* Returning false from an evaluator rolls back it and prevents later callbacks. */
  transaction_after_abort_calls=0;
  onn_set_evaluators("eval_transaction_abort",
                     evaluate_transaction_abort_after_edit,
                     evaluate_transaction_after_abort,0);
  object* abort_target=object_new(0,"eval_transaction_abort",
                                  "evaluator-abort-target");
  char abort_target_uid[MAX_UID_LEN];
  snprintf(abort_target_uid,sizeof(abort_target_uid),"%s",
           object_property(abort_target,"UID"));
  int32_t abort_version=object_property_int32(abort_target,"Ver");
  onn_run_evaluators(abort_target_uid,0);
  tests_drain_onn();
  tests_assert(!object_property(abort_target,"aborted-evaluator-edit"),
               "false evaluator result rolls back its staged property edit");
  tests_assert_equal_num(object_property_int32(abort_target,"Ver"),abort_version,
                         "rolled-back evaluator does not advance Ver");
  tests_assert_equal_num(transaction_after_abort_calls,0,
                         "false evaluator result stops the remaining chain");

  onn_set_evaluators("eval_transaction_helper_owner",
                     evaluate_transaction_helper_owner,0);
  object* owner_a=object_new(0,"eval_transaction_helper_owner","helper owner");
  object* owner_b=object_new(0,"eval_transaction_helper_owner","helper owner");
  object* helper_a=object_new(0,0,"helper object");
  object* helper_b=object_new(0,0,"helper object");
  object* helper_registry=object_new(0,0,"helper registry");
  object* detached_helper=object_new(0,0,"helper object");
  tests_assert(owner_a && owner_b && helper_a && helper_b && helper_registry && detached_helper,
               "helper ownership fixtures are created");
  if(!owner_a || !owner_b || !helper_a || !helper_b || !helper_registry || !detached_helper) return;

  char* owner_a_uid=object_property(owner_a,"UID");
  char* owner_b_uid=object_property(owner_b,"UID");

  object* unpublished_helper=object_new_unpublished(0,0,"helper object");
  tests_assert(unpublished_helper!=0,
               "can construct a helper without publishing it");
  if(!unpublished_helper) return;
  char* unpublished_uid=object_property(unpublished_helper,"UID");
  tests_assert(!object_is_live(unpublished_helper),
               "unpublished helper remains in the constructing phase");
  tests_assert(!onn_test_get_object(unpublished_uid),
               "unpublished helper is absent from the object cache");
  tests_assert(!object_activate(unpublished_helper),
               "unpublished helper cannot be activated");
  tests_assert(object_set_sub_of(unpublished_helper,owner_a_uid),
               "can assign ownership before helper publication");
  tests_assert(object_property_set(unpublished_helper,"seeded","before-publish")==
               OBJECT_EDIT_CHANGED,
               "can seed an unpublished helper");
  tests_drain_onn();
  unpublished_helper_alert_seen=false;
  snprintf(unpublished_helper_alert_uid,sizeof(unpublished_helper_alert_uid),
           "%s",unpublished_uid);
  tests_assert(object_property_setwise_insert(
                 unpublished_helper,"Notifying",owner_a_uid)==OBJECT_EDIT_CHANGED,
               "can seed a Notify relationship before helper publication");
  tests_assert(!onn_has_pending_evaluator_work(),
               "unpublished helper does not send its Notify relationship");
  tests_assert(!onn_test_get_object(unpublished_uid),
               "seeding helper metadata does not publish it");
  tests_assert(object_publish(unpublished_helper),
               "can publish a fully seeded helper");
  tests_assert(onn_has_pending_evaluator_work(),
               "publishing helper activates its seeded Notify relationship");
  tests_drain_onn();
  tests_assert(unpublished_helper_alert_seen,
               "publication notifies the helper's seeded observer");
  tests_assert(onn_test_get_object(unpublished_uid)==unpublished_helper,
               "published helper becomes addressable through the cache");
  tests_assert_equal(object_get_sub_of(unpublished_helper),owner_a_uid,
                     "helper ownership is retained through publication");

  char* helper_a_uid=object_property(helper_a,"UID");
  char* helper_b_uid=object_property(helper_b,"UID");
  char* helper_registry_uid=object_property(helper_registry,"UID");
  tests_assert(object_property_set(owner_a,"helper",helper_a_uid)==OBJECT_EDIT_CHANGED &&
               object_property_set(owner_b,"registry",helper_registry_uid)==OBJECT_EDIT_CHANGED &&
               object_property_set(helper_registry,"entry",helper_b_uid)==OBJECT_EDIT_CHANGED,
               "owners link to their helpers through the registry");
  tests_assert(object_set_sub_of(helper_a,owner_a_uid) &&
               object_set_sub_of(helper_b,owner_b_uid) &&
               object_set_sub_of(helper_registry,owner_b_uid) &&
               object_set_sub_of(detached_helper,owner_b_uid),
               "helpers record their direct evaluator owner");
  tests_assert_equal(object_get_sub_of(helper_b),owner_b_uid,
                     "helper exposes its direct owner UID");
  tests_assert(!object_set_sub_of(owner_a,owner_b_uid),
               "objects with evaluators cannot be declared as helpers");

  helper_transaction_request owned_request={
    .helper=helper_b,
    .secondary_helper=helper_registry,
    .root_target=owner_b,
    .linked_path="registry:entry",
    .value="owned",
    .direct_result=OBJECT_TRANSACTION_FAILED,
    .linked_result=OBJECT_TRANSACTION_FAILED,
    .nested_result=OBJECT_TRANSACTION_FAILED,
    .savepoint_result=OBJECT_TRANSACTION_FAILED
  };
  tests_assert(object_activate(helper_a) && object_activate(helper_b) &&
               object_activate(helper_registry) && object_activate(detached_helper) &&
               object_activate_with_data(owner_b,&owned_request),
               "helper owner and helpers enter the live phase");
  onn_loop();
  tests_assert_equal_num(owned_request.direct_result,OBJECT_TRANSACTION_CHANGED,
                         "evaluator can transact a helper linked through its registry");
  tests_assert_equal(object_property(helper_b,"owner-edit"),"owned",
                     "owned helper transaction commits its property edit");
  tests_assert_equal_num(owned_request.linked_result,OBJECT_TRANSACTION_CHANGED,
                         "evaluator can transact a helper resolved through a linked path");
  tests_assert_equal(object_property(helper_b,"linked-edit"),"owned",
                     "linked-path helper transaction commits its property edit");
  tests_assert(tests_has_notify(helper_registry,owner_b_uid) &&
               tests_has_notify(helper_b,owner_b_uid),
               "linked helper transaction observes every object along its path");
  tests_assert_equal_num(owned_request.secondary_result,OBJECT_TRANSACTION_CHANGED,
                         "evaluator can transact its directly linked helper registry");
  tests_assert_equal(object_property(helper_registry,"owner-edit"),"owned",
                     "helper registry transaction commits its property edit");
  tests_assert_equal_num(owned_request.root_result,OBJECT_TRANSACTION_FAILED,
                         "evaluator cannot start a second outer transaction through its live object pointer");
  tests_assert_equal(object_property(owner_b,"self-edit"),"yes",
                     "live object evaluator can mutate its own object");
  tests_assert_equal_num(object_property_set(owner_b,"direct-write","no"),
                         OBJECT_EDIT_FAILED,
                         "live unobserved object rejects direct property mutation");
  tests_assert_equal_num(object_transaction(owner_b,set_transaction_helper_value,
                                            "outside"),
                         OBJECT_TRANSACTION_FAILED,
                         "live unobserved object rejects transactions outside its evaluator");
  tests_assert_equal_num(object_property_set(helper_b,"direct-write","no"),
                         OBJECT_EDIT_FAILED,
                         "live helper rejects direct property mutation");
  tests_assert_equal_num(object_transaction(helper_b,set_transaction_helper_value,
                                            "outside"),
                         OBJECT_TRANSACTION_FAILED,
                         "live helper rejects transactions outside its owner evaluator");

  char persisted_helper[MAX_OBJ_TEXT_LEN];
  object_to_text(helper_b,persisted_helper,sizeof(persisted_helper),
                 OBJECT_TO_TEXT_PERSIST);
  tests_assert(strstr(persisted_helper,"Sub-Of: ")!=0,
               "helper owner metadata is included in persistence text");
  char network_helper[MAX_OBJ_TEXT_LEN];
  object_to_text(helper_b,network_helper,sizeof(network_helper),
                 OBJECT_TO_TEXT_NETWORK);
  tests_assert(!strstr(network_helper,"Sub-Of: "),
               "helper owner metadata is excluded from network text");
  object* untrusted_metadata=object_from_text(
    "UID: uid-network-subof-test Ver: 1 Devices: uid-network-device Sub-Of: uid-owner type: device",
    true);
  tests_assert(untrusted_metadata!=0,"network object with a Sub-Of field parses");
  if(untrusted_metadata){
    tests_assert(!object_get_sub_of(untrusted_metadata),
                 "network text cannot assign local helper ownership");
    object_free(untrusted_metadata);
  }

  helper_transaction_request cross_request={
    .helper=helper_b,
    .value="intrusion",
    .direct_result=OBJECT_TRANSACTION_CHANGED,
    .nested_result=OBJECT_TRANSACTION_CHANGED,
    .savepoint_result=OBJECT_TRANSACTION_FAILED,
    .try_nested=true
  };
  tests_assert(object_activate_with_data(owner_a,&cross_request),
               "second evaluator can be activated for ownership checks");
  onn_loop();
  tests_assert_equal_num(cross_request.direct_result,OBJECT_TRANSACTION_FAILED,
                         "evaluator cannot transact another owner's helper");
  tests_assert_equal_num(cross_request.nested_result,OBJECT_TRANSACTION_FAILED,
                         "nested transaction cannot bypass helper ownership");
  tests_assert_equal_num(cross_request.savepoint_result,OBJECT_TRANSACTION_UNCHANGED,
                         "rejected cross-owner mutation leaves its savepoint unchanged");
  tests_assert_equal(object_property(helper_b,"owner-edit"),"owned",
                     "rejected cross-owner transactions leave helper unchanged");

  helper_transaction_request cross_object_request={
    .helper=owner_b,
    .value="intrusion",
    .direct_result=OBJECT_TRANSACTION_CHANGED,
    .nested_result=OBJECT_TRANSACTION_CHANGED,
    .savepoint_result=OBJECT_TRANSACTION_FAILED,
    .try_nested=true
  };
  tests_assert(object_activate_with_data(owner_a,&cross_object_request),
               "first evaluator can be reactivated for cross-object checks");
  onn_loop();
  tests_assert_equal_num(cross_object_request.direct_result,OBJECT_TRANSACTION_FAILED,
                         "evaluator cannot transact another evaluator-bearing object");
  tests_assert_equal_num(cross_object_request.nested_result,OBJECT_TRANSACTION_FAILED,
                         "nested transaction cannot mutate another evaluator-bearing object");
  tests_assert_equal_num(cross_object_request.savepoint_result,
                         OBJECT_TRANSACTION_UNCHANGED,
                         "rejected cross-object transaction leaves savepoint unchanged");
  tests_assert_equal(object_property(owner_b,"self-edit"),"yes",
                     "cross-object attempt leaves the other evaluator target unchanged");

  helper_transaction_request detached_request={
    .helper=detached_helper,
    .value="detached",
    .direct_result=OBJECT_TRANSACTION_FAILED
  };
  tests_assert(object_activate_with_data(owner_b,&detached_request),
               "helper owner can be reactivated for detached-helper checks");
  onn_loop();
  tests_assert_equal_num(detached_request.direct_result,OBJECT_TRANSACTION_CHANGED,
                         "Sub-Of alone authorises the declared owner to transact a helper");
  tests_assert_equal(object_property(detached_helper,"owner-edit"),"detached",
                     "detached helper mutation commits without a graph traversal");

  char helper_b_uid_copy[MAX_UID_LEN];
  snprintf(helper_b_uid_copy,sizeof(helper_b_uid_copy),"%s",helper_b_uid);
  onn_persist_flush();
  onn_un_cache(helper_b_uid_copy);
  helper_b=onn_test_get_object(helper_b_uid_copy);
  tests_assert(helper_b!=0,"owned helper reloads from persistence");
  if(helper_b){
    tests_assert_equal(object_get_sub_of(helper_b),owner_b_uid,
                       "helper owner metadata survives persistence reload");
    tests_drain_onn();

    helper_transaction_request restored_request={
      .helper=helper_b,
      .value="restored",
      .direct_result=OBJECT_TRANSACTION_FAILED
    };
    tests_assert(object_activate_with_data(owner_b,&restored_request),
                 "restored helper owner can be activated for an ownership check");
    onn_loop();
    tests_assert_equal_num(restored_request.direct_result,
                           OBJECT_TRANSACTION_CHANGED,
                           "declared owner can transact a restored helper");
    tests_assert_equal(object_property(helper_b,"owner-edit"),"restored",
                       "restored helper transaction commits its property edit");

    helper_transaction_request restored_cross_request={
      .helper=helper_b,
      .value="restored-intrusion",
      .direct_result=OBJECT_TRANSACTION_CHANGED
    };
    tests_assert(object_activate_with_data(owner_a,&restored_cross_request),
                 "other owner can be activated for a restored-helper check");
    onn_loop();
    tests_assert_equal_num(restored_cross_request.direct_result,
                           OBJECT_TRANSACTION_FAILED,
                           "another evaluator cannot transact a restored helper");
    tests_assert_equal(object_property(helper_b,"owner-edit"),"restored",
                       "cross-owner transaction leaves restored helper unchanged");
  }
}

static void test_local_root_access(){

  object* local_root = onn_local_root(false);

  if(local_root){
    tests_assert(false, "local_root already exists");
    return;
  }

  local_root = onn_local_root(true);

  object_property_set(local_root, "xyz", "abc");

  local_root = onn_local_root(false);

  tests_assert(      !!local_root,                              "local_root now available");
  tests_assert_equal(object_property(local_root, "xyz"), "abc", "it's the right local_root object");
}

static void test_persist_policies(){
  object* o=object_new("uid-persist-every", 0, "test");
  if(!o) return;
  object_set_persist(o, "10");
  for(int i=2; i<=13; i++) object_property_set_fmt(o, "count", "%d", i);
  onn_persist_flush();
  onn_un_cache("uid-persist-every");
  o=onn_test_get_object("uid-persist-every");
  tests_assert(o!=0, "numbered persistence reloads");
  tests_assert_equal(object_property(o, "count"), "10", "content is from the last step");
  tests_assert_equal_num(object_property_int32(o, "Ver"), 20, "Ver resumes one step on");
  onn_un_cache("uid-persist-every");
  o=onn_test_get_object("uid-persist-every");
  tests_assert_equal_num(object_property_int32(o, "Ver"), 30, "a second restart never reuses Ver");

  object* y=object_new("uid-persist-sync", 0, "test");
  if(!y) return;
  object_set_persist(y, "sync");
  object_property_set(y, "state", "kept");
  tests_assert(!onn_test_is_dirty("uid-persist-sync"), "sync writes without waiting for a flush");
  onn_un_cache("uid-persist-sync");
  y=onn_test_get_object("uid-persist-sync");
  tests_assert_equal(object_property(y, "state"), "kept", "sync content reloads");
}

void run_onn_tests() {

  log_write("\n----------ONN tests-----------\n");

  test_object_set_up();

  tests_assert(object_activate(onn_device_object),
               "ONN test setup activates the local device object");
  onn_loop();

  test_device();

  tests_drain_onn();

  test_local_state();

  tests_drain_onn();

  tests_assert_equal_num(evaluate_setup_called,2,
                         "activation queued one initial evaluator run per object");
  tests_assert(evaluate_setup_data==&activation_data_marker,
               "activation passed its supplied initial evaluator data");
  tests_assert_equal_num(evaluate_local_state_n2_called, 1,
                         "evaluate_local_state_n2 handled an explicit evaluator request");
  tests_assert_equal_num(evaluate_local_state_n3_called, 1,  "evaluate_local_state_n3 was called");

  test_local_notify();

  tests_drain_onn();

  tests_assert_equal_num(pre_evaluate_n2_called, 2,           "pre_evaluate_n2 was called twice");
  tests_assert_equal_num(evaluate_local_notify_n2_called, 2,  "evaluate_local_notify_n2 was called twice");
  tests_assert_equal_num(post_evaluate_n2_called, 2,          "post_evaluate_n2 was called twice");
  tests_assert_equal_num(evaluate_local_notify_n3_called, 2,  "evaluate_local_notify_n3 was called twice");

  test_from_text();
  test_to_text();

  test_remote_object();

  tests_drain_onn();

  tests_assert_equal_num(evaluate_remote_notify_n1_called, 1, "evaluate_remote_notify_n1 was called");
  tests_assert_equal_num(evaluate_remote_notify_n2_called, 2, "evaluate_remote_notify_n2 was called twice");
  tests_assert_equal_num(evaluate_remote_notify_n4_called, 1, "evaluate_remote_notify_n4 was called");
  tests_assert_equal_num(evaluate_local_notify_n3_called,  4, "evaluate_local_notify_n3 was called four times");

  /* -------------------------------- */ {

  test_persistence();

  start_persist_timer=(uint32_t)time_ms(); // restart from the reload
  uint32_t e;

  tests_drain_onn();

  tests_assert_equal_num(evaluate_persistence_n1_called,        1, "evaluate_persistence_n1 was called");
  tests_assert_equal_num(evaluate_persistence_n4_before_called, 1, "evaluate_persistence_n4_before was called");
  tests_assert_equal_num(evaluate_persistence_n4_after_called,  1, "evaluate_persistence_n4_after was called");
  tests_assert_equal_num(evaluate_local_notify_n3_called,       6, "evaluate_local_notify_n3 was called 6 times");
  tests_assert_equal_num(evaluate_persistence_timer_called,     1, "evaluate_persistence_timer not called yet");

  e=(uint32_t)time_ms() - start_persist_timer; log_write(">>>> time passed after looping and asserting %lu\n", e);

  int32_t d = (1100 - (int32_t)e);
  time_delay_ms(d < 0? 0: d);

  onn_loop();

  e=(uint32_t)time_ms() - start_persist_timer; log_write(">>>> time passed after waiting %lu\n", e);

  tests_assert_equal_num(evaluate_persistence_timer_called,     2,
                           "evaluate_persistence_timer_called was called after 1100ms after persist reload");

  } /* -------------------------------- */ {

  test_timer();

  /* Measure from after the Timer edit has committed, not before test setup. */
  uint64_t timer_set_at=time_ms();

  uint64_t before_deadline=timer_set_at+150;
  uint64_t now=time_ms();
  if(now<before_deadline) time_delay_ms((uint32_t)(before_deadline-now));
  tests_drain_onn();
  tests_assert_equal_num(evaluate_timer_n4_called, 1,
                         "timer evaluator has not run before its deadline");
  tests_assert_equal_num(evaluate_timer_observer_called,0,
                         "observer has not been notified before expiry");

  uint64_t after_deadline=timer_set_at+350;
  now=time_ms();
  if(now<after_deadline) time_delay_ms((uint32_t)(after_deadline-now));
  tests_drain_onn();
  tests_assert_equal_num(evaluate_timer_n4_called, 2,
                         "timer evaluator ran on expiry");
  tests_assert_equal_num(evaluate_timer_observer_called,1,
                         "observer notified once after Timer was committed to zero");

  } /* -------------------------------- */

  test_transactions();

  test_local_root_access();
  test_persist_policies();
}

// ---------------------------------------------------------------------------------

