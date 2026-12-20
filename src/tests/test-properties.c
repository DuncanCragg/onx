
#include <stdio.h>
#include <lib/tests.h>
#include <onx/log.h>
#include <lib/items.h>

// ---------------------------------------------------------------------------------

void test_items() {

  properties* op=properties_new();
  list*       li=list_new();
  value*      va=value_new("banana");
  tests_assert(item_is_type(op, ITEM_PROPERTIES), "properties has the right type");
  tests_assert(item_is_type(li, ITEM_LIST),       "list has the right type");
  tests_assert(item_is_type(va, ITEM_VALUE),      "value has the right type");
  list_free(li, false);
  properties_free(op, true);
}

void test_properties() {

  char buf[64];

  properties* op=properties_new();

                    properties_set(op,"x",value_new("y"));
                    properties_set(op,"3",value_new("4"));

  tests_assert(      properties_size(op)==2,                              "size should be 2");
  tests_assert_equal(item_to_text(properties_get(op,"x"), buf, 64), "y",  "x returns y");
  tests_assert_equal(item_to_text(properties_get(op,"3"), buf, 64), "4",  "3 returns 4");
  tests_assert(     !properties_get(op,"?"),                              "? returns null");

                    properties_set(op,"3",value_new("5"));

  tests_assert_equal_num(properties_size(op), 2,                          "size should still be 2");
  tests_assert_equal(item_to_text(properties_get(op,"3"), buf, 64), "5",  "3 now returns 5");

                    properties_set(op,"*",value_new("+"));

  tests_assert(      properties_size(op)==3,       "size should now be 3");
  tests_assert(      properties_set(op,"M",value_new("N")),   "properties grow beyond their initial size");
  tests_assert_equal_num((int)properties_size(op),4, "four properties are stored");
  item_free((item*)properties_del(op,"M"));
  tests_assert_equal_num((int)properties_size(op),3, "property deletion restores the original size");

  tests_assert_equal(             properties_key_n(op,1), "x",           "1st key is 'x'");
  tests_assert_equal(item_to_text(properties_get_n(op,1), buf, 64), "y", "1st val is 'y'");
  tests_assert_equal(             properties_key_n(op,2), "3",           "2nd key is '3'");
  tests_assert_equal(item_to_text(properties_get_n(op,2), buf, 64), "5", "2nd val is '5'");
  tests_assert_equal(             properties_key_n(op,3), "*",           "3rd key is '*'");
  tests_assert_equal(item_to_text(properties_get_n(op,3), buf, 64), "+", "3rd val is '+'");
  tests_assert(                  !properties_key_n(op,4),                "4th key is 0");
  tests_assert(                  !properties_get_n(op,4),                "4th val is 0");
  tests_assert(                  !properties_key_n(op,0),                "0th key is 0");
  tests_assert(                  !properties_get_n(op,0),                "0th val is 0");

  tests_assert_equal(item_to_text(op, buf, 64), "{\n  x: y\n  3: 5\n  *: +\n}\n", "serialise to string works");

  tests_assert(      properties_set(op,"x", value_new("i")), "can set x");

  tests_assert(((item*)properties_get(op,"x"))->type==ITEM_VALUE,         "x is a value");
  tests_assert_equal(item_to_text(properties_get(op,"x"), buf, 64), "i",  "x now returns i");

                    list* li=list_new();
                    list_add(li,value_new("l"));
                    list_add(li,value_new("m"));
  tests_assert(      properties_set(op,"3",li),                            "can set 3");
  tests_assert(((item*)properties_get(op,"3"))->type==ITEM_LIST,           "x is a list");

  tests_assert_equal(item_to_text(op, buf, 64), "{\n  x: i\n  3: l m\n  *: +\n}\n", "serialise to string works");

                    properties_del(op,"3");
  tests_assert(      properties_size(op)==2,                               "after delete size should now be 2");
                    properties_del(op,"x");
  tests_assert(      properties_size(op)==1,                               "after delete size should now be 1");
                    properties_del(op,"*");
  tests_assert(      properties_size(op)==0,                               "after delete size should now be 0");
  tests_assert_equal(item_to_text(op, buf, 64), "{\n}\n",                  "serialise to string works");

  tests_assert(      properties_set(op,"x", value_new("i")),      "can set x");
                    list_free(li, false);
                    li=list_new();
                    list_add(li,value_new("l"));
                    list_add(li,value_new("m"));
  tests_assert(      properties_set(op,"3",li),                   "can set 3");
  tests_assert_equal(item_to_text(op, buf, 64), "{\n  x: i\n  3: l m\n}\n", "serialise to string works");
                    properties_clear(op, true);
  tests_assert_equal(item_to_text(op, buf, 64), "{\n}\n",                   "properties_clear empties");
  tests_assert_equal(properties_to_text(0, buf, 64), "{ }\n",               "properties_to_text shows null");

                    properties_log(op);
  properties_free(op, true);
}

void test_properties_copy_equal() {
  properties* original=properties_new();
  list* colours=list_new();
  properties* meta=properties_new();

  list_add(colours,value_new("red"));
  list_add(colours,value_new("blue"));
  properties_set(meta,"ripe",value_new("yes"));
  properties_set(original,"name",value_new("fruit"));
  properties_set(original,"colours",colours);
  properties_set(original,"meta",meta);

  properties* copy=properties_copy(original);
  tests_assert(                 copy!=0,                              "properties_copy succeeds");
  tests_assert(                 properties_equal(original,copy),     "copied property maps are equal");
  tests_assert(                 item_equal((item*)original,(item*)copy), "item_equal compares property maps");
  tests_assert(                 properties_get(original,"colours")!=properties_get(copy,"colours"),
                                                                    "copied sequence has independent storage");
  tests_assert(                 properties_get(original,"meta")!=properties_get(copy,"meta"),
                                                                    "nested property map has independent storage");

  properties* reordered=properties_new();
  properties_set(reordered,"meta",item_copy((item*)properties_get(original,"meta")));
  properties_set(reordered,"colours",item_copy((item*)properties_get(original,"colours")));
  properties_set(reordered,"name",item_copy((item*)properties_get(original,"name")));
  tests_assert(                 properties_equal(original,reordered),
                                                                    "property equality ignores insertion order");
  properties_free(reordered,true);

  list* copied_colours=(list*)properties_get(copy,"colours");
  tests_assert(                 list_vals_add(copied_colours,"green"), "can mutate copied sequence");
  tests_assert_equal_num(       list_size((list*)properties_get(original,"colours")),2,
                                                                    "copy mutation leaves source sequence unchanged");
  tests_assert(                !properties_equal(original,copy),     "changed sequence makes maps unequal");
  tests_assert(                 list_vals_set_del(copied_colours,"green"), "can restore copied sequence");
  tests_assert(                 properties_equal(original,copy),     "restored copy compares equal");

  properties* copied_meta=(properties*)properties_get(copy,"meta");
  item* old_ripe=(item*)properties_del(copied_meta,"ripe");
  item_free(old_ripe);
  tests_assert(                 properties_set(copied_meta,"ripe",value_new("no")),
                                                                    "can mutate copied nested map");
  tests_assert(                !properties_equal(original,copy),     "changed nested map makes maps unequal");

  tests_assert(                 properties_equal(0,0),              "two null property maps are equal");
  tests_assert(                !properties_equal(original,0),       "non-null and null property maps are unequal");

  properties_free(original,true);
  properties_free(copy,true);
}


void test_properties_growth() {
  properties* op = properties_new();
  value* shared = value_new("shared-growth-test-value");
  if(!op || !shared) {
    tests_assert(false, "allocate property growth test fixtures");
    properties_free(op, true);
    value_free(shared);
    return;
  }

  bool ok = true;
  char key[24];
  /* 72 entries cross the former 64-entry limit without exhausting the
     nRF52840 dongle's 8 KB heap with hundreds of distinct interned values. */
  for(size_t i = 0; ok && i < 72; i++) {
    snprintf(key, sizeof(key), "key-%lu", (unsigned long)i);
    value* v = value_ref(shared);
    ok = v && properties_set(op, key, v);
    if(!ok) value_free(v);
  }
  tests_assert(ok, "properties grow through repeated insertions");
  tests_assert_equal_num((int)properties_size(op),72, "dynamic map holds 72 properties");
  tests_assert_equal(properties_key_n(op,1), "key-0", "insertion order starts with first key");
  tests_assert_equal(properties_key_n(op,72), "key-71", "insertion order includes final key");
  tests_assert(properties_get(op,"key-37") == shared,
               "hash lookup works after rehashes");
  item_free((item*)properties_del(op,"key-37"));
  tests_assert(!properties_get(op,"key-37"), "deleted key is no longer found");
  tests_assert_equal(properties_key_n(op,38), "key-38",
                     "ordered index remains correct after deletion");
  tests_assert_equal_num((int)properties_size(op),71, "map size follows deletion");
  properties_free(op,true);
  value_free(shared);
}

void run_properties_tests() {

  log_write("------properties tests-----\n");

  test_items();
  test_properties();
  test_properties_copy_equal();
  test_properties_growth();
}

