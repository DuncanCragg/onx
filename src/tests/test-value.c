
#include <lib/tests.h>
#include <onx/log.h>
#include <lib/items.h>

// ---------------------------------------------------------------------------------

void test_value() {

  value* v1=value_new("banana");
  value* v2=value_new("banana");

  tests_assert_equal(value_string(v1), "banana",           "get it back");
  tests_assert(      value_string(v1) == value_string(v2), "all bananas are the same");
  tests_assert(      value_equal(v1, v2),                  "bananas are equal");

  value* vc=value_new(":banana:mango:");

  char buf[18]; value_to_text(vc, buf, 18);
  tests_assert_equal(buf, ":banana:mango\\:", "colons escaped if on end in value_to_text");

  value* empty=value_new("");
  char empty_buf[2]={'x',0};
  value_to_text(empty,empty_buf,sizeof(empty_buf));
  tests_assert_equal(empty_buf,"","empty value converts without reading before its buffer");

                    value_log(vc);
  value_free(empty);
}

void run_value_tests() {

  log_write("------value tests-----\n");

  test_value();
}


