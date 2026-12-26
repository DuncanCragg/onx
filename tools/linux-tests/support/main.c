#include <stdio.h>
#include <onn.h>
#include <lib/tests.h>

void run_list_tests(void);
void run_properties_tests(void);
void run_value_tests(void);
void run_onn_tests(void);
void run_evaluate_edit_rule_tests(void);
void run_evaluate_onr_rule_tests(void);
void run_para_editor_tests(void);

int main(void) {
  run_list_tests();
  run_properties_tests();
  run_value_tests();

  onn_init();
  run_onn_tests();
  run_evaluate_edit_rule_tests();
  run_evaluate_onr_rule_tests();
  run_para_editor_tests();

  return tests_assert_summary() ? 1 : 0;
}
