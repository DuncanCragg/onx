#include <stdio.h>
#include <onn.h>
#include <lib/tests.h>
void run_evaluate_edit_rule_tests(void);
void run_evaluate_onr_rule_tests(void);
void run_para_editor_tests(void);
int main(void) {
  onn_init();
  run_evaluate_edit_rule_tests();
  run_evaluate_onr_rule_tests();
  run_para_editor_tests();
  return tests_assert_summary() ? 1 : 0;
}
