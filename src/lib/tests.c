
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <onx/log.h>
#include <onx/time.h>

#include <lib/tests.h>

// -----------------------------------------------------------------------

static uint16_t success=0;
static uint16_t failure=0;
static uint16_t last_failure=0;

bool exit_on_fail=false;

bool tests_assert_i(bool condition, const char* fail_message, char* actual, char* expected) {
  if(condition){
    success++;
    log_write("%d (%s)\n",  success+failure, fail_message);
  }
  else {
    failure++;
    log_write("%d **** Failed to ensure %s ********\n",  success+failure, fail_message);
    last_failure = success+failure;
  }
  if(expected) log_write("    Expected: [%s]\n",  expected);
  if(actual  ) log_write("    Actual:   [%s]\n",  actual);
  log_write("-------------\n");
  if(exit_on_fail && !condition){ tests_assert_summary(); log_write("exit on fail!\n-------------\n"); exit(1); }
  return condition;
}

bool tests_assert(bool condition, const char* fail_message) {
  return tests_assert_i(condition, fail_message, 0,0);
}

bool tests_assert_equal(char* actual, char* expected, const char* fail_message) {
  return tests_assert_i(actual && expected && !strcmp(actual, expected), fail_message, actual, expected);
}

bool tests_assert_equal_num(int actual, int expected, const char* fail_message) {
  char a[32]; char e[32];
  snprintf(a, 32, "%d", actual);
  snprintf(e, 32, "%d", expected);
  return tests_assert_i(actual==expected, fail_message, a, e);
}

// ---------------------------------------------------------------------------------------

int tests_assert_summary() {
  char s[128];
  if(!failure) sprintf(s, "---------------------\nTests done: %d OK, 0 failed\n---------------------\n", success);
  else         sprintf(s, "---------------------\nTests done: %d OK, %d FAILED (last=%d)\n-----------------------\n", success, failure, last_failure);
  log_write("%s", s);
  return failure;
}

// -----------------------------------------------------------------------

