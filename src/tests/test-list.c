
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lib/tests.h>
#include <onx/log.h>
#include <lib/items.h>

// ---------------------------------------------------------------------------------

void test_list() {

  char buf[32];

  list* li=list_new();
                                 list_add(  li, value_new("y"));
                                 list_add(  li, value_new("3"));

  tests_assert(                   list_size( li)==2,              "size should be 2");
  tests_assert(                   list_vals_set_add(li, "y"),  "set-add accepts an existing value");
  tests_assert(                   list_size( li)==2,              "set-add does not duplicate an existing value");
  tests_assert(                  !list_get_n(li,-1),              "-1th item is null");
  tests_assert(                  !list_get_n(li,0),               "0th item is null");
  tests_assert_equal(item_to_text(list_get_n(li,1),buf,32), "y", "1st item is y");
  tests_assert_equal(item_to_text(list_get_n(li,2),buf,32), "3", "2nd item is 3");
  tests_assert(                  !list_get_n(li,3),               "3rd item is null");

  list* value_copy=list_vals_copy(li);
  tests_assert(                   value_copy && value_copy!=li,      "list_vals_copy creates a distinct list");
  tests_assert(                   list_vals_equal(li,value_copy),    "list_vals_copy preserves values");
  tests_assert(                   list_vals_add(value_copy,"extra"), "can mutate copied value list");
  tests_assert_equal_num(         list_size(li),2,                    "mutating copied list leaves source size unchanged");
  list_free(value_copy,true);

                                 list_set_n(li,2,value_new("5"));

  tests_assert(                   list_size( li)==2,               "size should still be 2");
  tests_assert_equal(item_to_text(list_get_n(li,2),buf,32), "5",  "2nd item is now 5");

  tests_assert(                  !list_set_n(li,3,value_new("+")), "can't set item out of range");

  tests_assert(                   list_size( li)==2,               "size should still be 2");

  tests_assert(                   list_add(  li,value_new("N")),   "can add a 3rd item");
  tests_assert(                   list_size( li)==3,               "size should be 3");

  tests_assert(                   list_set_n(li,3,value_new("+")), "now can set 3rd item");

  tests_assert(                   list_add(  li,value_new("N")),   "should be able to add a fourth item");
  tests_assert(                   list_size( li)==4,               "size should be 4");

  tests_assert(                   list_add(li,value_new("X")),   "list grows beyond its initial capacity");
  tests_assert_equal_num(         list_size(li),5,                  "list size grows to five");
  tests_assert(                   list_vals_set_add(li, "N"),   "set-add accepts an existing value");
  tests_assert(                   list_vals_set_add(li, "X"),   "set-add accepts an existing value");
  value_free((value*)list_del_n(li,5));
  tests_assert_equal_num(         list_size(li),4,                  "can delete from the grown list");

  list* lj=list_new();
  list_add(lj, value_new("z"));
  tests_assert(                  !list_vals_equal(li, lj),         "lists not equal");

  list_free(lj, true);
  lj = list_vals_new_from("y 5 + N");
  tests_assert(                   list_vals_equal(li, lj),         "lists equal");
  list_free(lj, true);

  lj=list_new_from("a",0,value_new("banana"));
  tests_assert_equal_num(         list_size(lj), 3,                   "list_new_from correct size");
  tests_assert_equal(             list_get_n(lj,1),         "a",      "list_new_from correct 1st el");
  tests_assert(                   list_get_n(lj,2)     ==    0,       "list_new_from correct 2nd el");
  tests_assert_equal(item_to_text(list_get_n(lj,3),buf,32), "banana", "list_new_from correct 3rd el");
  list_free(lj, false);

  tests_assert_equal_num(         list_items_find( li, (item*)value_new("y")), 1, "y is found at location 1");
  tests_assert_equal_num(         list_items_find( li, (item*)value_new("5")), 2, "5 is found at location 2");
  tests_assert_equal_num(         list_items_find( li, (item*)value_new("+")), 3, "+ is found at location 3");
  tests_assert_equal_num(         list_items_find( li, (item*)value_new("X")), 0, "X is not found ");

  tests_assert_equal(item_to_text(li, buf, 32), "y 5 + N", "serialise to string works");

  tests_assert(                   list_del_n(li,2),                "can delete 2nd item");
  tests_assert(                   list_del_n(li,3),                "can delete 3rd item");
  tests_assert(                   list_size( li)==2,               "size now 2");

  tests_assert_equal(item_to_text(li, buf, 32), "y +", "serialise to string works");

  tests_assert(                   list_del_n(li,2),                "can delete 2nd item");
  tests_assert(                   list_size( li)==1,               "size now 1");

  tests_assert_equal(item_to_text(li, buf, 32), "y", "serialise to string works");

  tests_assert(                   list_del_n(li,1),                "can delete 1st item");
  tests_assert(                   list_size( li)==0,               "size now 0");

  tests_assert_equal(item_to_text(li, buf, 32), "", "serialise to string works");

  tests_assert(                   list_ins_n(li,1,value_new("3")), "can insert an item into empty");
  tests_assert(                   list_size( li)==1,               "size should be 1");

  tests_assert(                   list_ins_n(li,1,value_new("1")), "can insert another item before it");
  tests_assert(                   list_size( li)==2,               "size should be 2");

  tests_assert_equal(item_to_text(li, buf, 32), "1 3", "serialise to string works");

  tests_assert(                   list_ins_n(li,2,value_new("2")), "can insert another item before it");
  tests_assert(                   list_size( li)==3,               "size should be 3");

  tests_assert_equal(item_to_text(li, buf, 32), "1 2 3", "serialise to string works");

  tests_assert(                   list_ins_n(li,4,value_new("4")), "can insert item at end using index size+1");
  tests_assert(                   list_size( li)==4,               "size should be 4");

  tests_assert_equal(item_to_text(li, buf, 32), "1 2 3 4", "serialise to string works");

                                 list_clear(li, true);
  tests_assert_equal_num(         list_size( li), 0,               "can clear the list");

  list_free(li, false);
  li=list_vals_new_from(" one\n");
  tests_assert(         list_size(li)==1,              "size should be 1");
  tests_assert_equal(item_to_text(li, buf, 32), "one", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n ");
  tests_assert(         list_size(li)==1,              "size should be 1");
  tests_assert_equal(item_to_text(li, buf, 32), "one", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n two");
  tests_assert(         list_size(li)==2,                  "size should be 2");
  tests_assert_equal(item_to_text(li, buf, 32), "one two", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n two  three  \n ");
  tests_assert(         list_size(li)==3,                        "size should be 3");
  tests_assert_equal(item_to_text(li, buf, 32), "one two three", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n");
  tests_assert(         list_size(li)==1,              "size should be 1");
  tests_assert_equal(item_to_text(li, buf, 32), "one", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n ");
  tests_assert(         list_size(li)==1,              "size should be 1");
  tests_assert_equal(item_to_text(li, buf, 32), "one", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n two");
  tests_assert(         list_size(li)==2,                  "size should be 2");
  tests_assert_equal(item_to_text(li, buf, 32), "one two", "can parse whitespace separated lists");

  list_free(li, false);
  li=list_vals_new_from(" one\n two  three  \n ");
  tests_assert(         list_size(li)==3,                        "size should be 3");
  tests_assert_equal(item_to_text(li, buf, 32), "one two three", "can parse whitespace separated lists");

  list_free(li, false);

  char* a="a"; char* b="b"; char* c="c";
  lj=list_new_from(a,b,c);
  li=list_copy(lj);

  tests_assert(         list_size( li)  == 3,  "size should be 3");
  tests_assert_equal(   list_get_n(li,1), "a", "list_copy correct 1st el");
  tests_assert_equal(   list_get_n(li,2), "b", "list_copy correct 2nd el");
  tests_assert_equal(   list_get_n(li,3), "c", "list_copy correct 3rd el");
  tests_assert(         list_get_n(li,1)==a,   "list_copy correct 1st el");
  tests_assert(         list_get_n(li,2)==b,   "list_copy correct 2nd el");
  tests_assert(         list_get_n(li,3)==c,   "list_copy correct 3rd el");

  list_free(lj, false);
}


void test_list_growth() {
  list* li = list_new();
  bool ok = li != 0;
  char token[24];
  for(size_t i = 0; ok && i < 300; i++) {
    snprintf(token, sizeof(token), "item-%lu", (unsigned long)i);
    ok = list_vals_add(li, token);
  }
  tests_assert(ok, "list grows through repeated appends");
  tests_assert_equal_num((int)list_size(li), 300, "dynamic list holds 300 values");
  tests_assert_equal(value_string((value*)list_get_n(li, 257)),
                     "item-256", "indexed access works after multiple growths");
  tests_assert(list_ins_n(li, 2, value_new("inserted")),
               "insert works after growth");
  tests_assert_equal(value_string((value*)list_get_n(li, 2)),
                     "inserted", "insert keeps one-based ordering");
  value_free((value*)list_del_n(li, 2));
  tests_assert_equal(value_string((value*)list_get_n(li, 2)),
                     "item-1", "delete restores the original ordering");
  list_free(li, true);
}

void run_list_tests() {

  log_write("------list tests-----\n");

  test_list();
  test_list_growth();
}

