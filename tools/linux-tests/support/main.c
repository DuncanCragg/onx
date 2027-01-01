#include <stdio.h>
#include <onn.h>
#include <lib/tests.h>

void onp_test_init(void);

void run_list_tests(void);
void run_properties_tests(void);
void run_value_tests(void);

void run_database_tests(void);
void run_chunkbuf_tests(void);

void run_onn_tests(void);

void run_onp_obs_uid_tests(void);
void run_onp_local_root_inbound_tests(void);
void run_onp_local_root_outbound_tests(void);

void run_evaluate_change_rule_tests(void);
void run_evaluate_onr_rule_tests(void);
void run_para_editor_tests(void);

int main(void) {
  run_list_tests();
  run_properties_tests();
  run_value_tests();

  onn_init();

  run_database_tests();
  run_chunkbuf_tests();

  onp_test_init();
  run_onp_local_root_inbound_tests(); // must be before ONN tests

  run_onn_tests();

  run_onp_obs_uid_tests();
  run_onp_local_root_outbound_tests();

  run_evaluate_change_rule_tests();
  run_evaluate_onr_rule_tests();
  run_para_editor_tests();

  return tests_assert_summary() ? 1 : 0;
}
