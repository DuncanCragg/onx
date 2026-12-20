#include <onn.h>
#include <lib/tests.h>

void run_list_tests(void);
void run_properties_tests(void);
void run_value_tests(void);
void run_onn_tests(void);

int main(void) {
  run_list_tests();
  run_properties_tests();
  run_value_tests();
  onn_init();
  run_onn_tests();
  return tests_assert_summary() ? 1 : 0;
}
