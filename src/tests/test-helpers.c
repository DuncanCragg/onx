#include <ctype.h>
#include <string.h>

#include <lib/tests.h>
#include <onn.h>

#include "test-helpers.h"

#define TESTS_ONN_DRAIN_LIMIT 64

/* onn_loop() scans the notification slots once. Evaluators can enqueue work
   into an earlier slot, so drain until the evaluator queue is quiescent.
   Future timers and unrelated platform keep-awake activity are excluded. */
void tests_drain_onn(void) {
  for(unsigned int i = 0; i < TESTS_ONN_DRAIN_LIMIT; i++) {
    onn_loop();
    if(!onn_has_pending_evaluator_work()) return;
  }
  tests_assert(false, "ONN evaluator queue did not become idle");
}

/* Notify is ONN metadata rather than an ordinary property. Inspect its
   serialised header and compare complete UID tokens, not substrings or only
   the first subscriber. */
bool tests_has_notify(object* o, const char* subscriber_uid) {
  if(!o || !subscriber_uid || !*subscriber_uid) return false;

  char text[MAX_OBJ_TEXT_LEN];
  object_to_text(o, text, sizeof(text), OBJECT_TO_TEXT_PERSIST);

  char* notify = strstr(text, " Notify:");
  if(!notify) return false;

  size_t uid_len = strlen(subscriber_uid);
  char* cursor = notify + 8;
  while(*cursor) {
    while(*cursor && isspace((unsigned char)*cursor)) cursor++;
    if(!*cursor) break;

    char* token = cursor;
    while(*cursor && !isspace((unsigned char)*cursor)) cursor++;
    size_t token_len = (size_t)(cursor - token);

    /* The next serialised field starts with a key ending in ':'. */
    if(token_len && token[token_len - 1] == ':') break;
    if(token_len == uid_len && !memcmp(token, subscriber_uid, uid_len)){
      return true;
    }
  }
  return false;
}
bool tests_assert_property_values_equal(object* o, char* path,
                                        char* expected,
                                        const char* fail_message) {
  if(!o) return tests_assert(false, fail_message);
  char buffer[MAX_OBJ_TEXT_LEN];
  return tests_assert_equal(
    object_property_values_into(o, path, buffer, sizeof(buffer)),
    expected, fail_message);
}
