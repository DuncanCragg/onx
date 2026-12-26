#ifndef ONX_TEST_HELPERS_H
#define ONX_TEST_HELPERS_H

#include <onn.h>

/* Test support shared by the host and device regression suites. */
void tests_drain_onn(void);
bool tests_has_notify(object* o, const char* subscriber_uid);
bool tests_assert_property_values_equal(object* o, char* path,
                                        char* expected,
                                        const char* fail_message);

#endif
