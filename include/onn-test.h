#ifndef ONN_TEST_H
#define ONN_TEST_H

#include <onn.h>

// For tests only: unrestricted lookup. Loads from persistence if needed,
// and activates a local object that it loads.
object* onn_test_get_object(char* uid);

// is this object still waiting for a flush?
bool onn_test_is_dirty(char* uid);

#endif
