#include <string.h>

#include <lib/tests.h>
#include <onx/log.h>

#include "../ont/edit-rebase.h"

static void seq(edit_sequence* s, const char* words[], uint16_t n){
  s->n = n;
  for(uint16_t i = 0; i < n; i++) s->words[i] = words[i];
}

static void expect_seq(edit_sequence* got, const char* words[], uint16_t n, char* msg){
  edit_sequence want;
  seq(&want, words, n);
  tests_assert(edit_sequence_equal(got, &want), msg);
}

void run_edit_rebase_tests(void){
  log_write("------edit rebase tests-----\n");

  edit_sequence base, desired, current, merged;
  const char* b1[] = {"a", "b", "c", "d"};
  const char* d1[] = {"a", "x", "c", "d"};
  const char* c1[] = {"a", "b", "c", "y"};
  const char* m1[] = {"a", "x", "c", "y"};
  seq(&base, b1, 4); seq(&desired, d1, 4); seq(&current, c1, 4);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_MERGED,
               "three-way merge accepts non-overlapping replacements");
  expect_seq(&merged, m1, 4, "three-way merge keeps both non-overlapping edits");

  const char* b2[] = {"cat", "sat"};
  const char* d2[] = {"dog", "sat"};
  const char* c2[] = {"dog", "sat"};
  seq(&base, b2, 2); seq(&desired, d2, 2); seq(&current, c2, 2);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_MERGED,
               "three-way merge recognises an already-satisfied edit");
  tests_assert(edit_sequence_equal(&merged, &current),
               "an already-satisfied edit does not produce another change");

  const char* b3[] = {"a", "b", "c"};
  const char* d3[] = {"a", "x", "c"};
  const char* c3[] = {"a", "y", "c"};
  seq(&base, b3, 3); seq(&desired, d3, 3); seq(&current, c3, 3);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_CONFLICT,
               "three-way merge reports overlapping replacements");

  const char* b4[] = {"a", "b"};
  const char* d4[] = {"a", "local", "b"};
  const char* c4[] = {"a", "remote", "b"};
  const char* m4[] = {"a", "remote", "local", "b"};
  seq(&base, b4, 2); seq(&desired, d4, 3); seq(&current, c4, 3);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_MERGED,
               "concurrent insertions at one anchor are both retained");
  expect_seq(&merged, m4, 4, "concurrent insertions have deterministic remote-then-local order");

  const char* b5[] = {"a", "b", "c", "d"};
  const char* d5[] = {"a", "x", "c", "d"};
  const char* c5[] = {"a", "b", "d"};
  const char* m5[] = {"a", "x", "d"};
  seq(&base, b5, 4); seq(&desired, d5, 4); seq(&current, c5, 3);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_MERGED,
               "adjacent changes do not conflict");
  expect_seq(&merged, m5, 3, "adjacent local and remote changes are both retained");

  const char* b6[] = {"a", "b", "c"};
  const char* d6[] = {"a", "local", "b", "c"};
  const char* c6[] = {"a", "remote", "c"};
  seq(&base, b6, 3); seq(&desired, d6, 4); seq(&current, c6, 3);
  tests_assert(edit_sequence_merge3(&base, &desired, &current, &merged) == EDIT_REBASE_CONFLICT,
               "an insertion on the boundary of a remote replacement is kept as a conflict");

  /* Reconstruct a desired value from the editor's ordinary rule syntax. */
  const char* words[] = {"cat", "sat", "mat"};
  edit_sequence projected;
  seq(&projected, words, 3);
  char storage[MAX_OBJ_TEXT_LEN];
  uint16_t used = 0;
  tests_assert(edit_sequence_apply(&projected, "text\\:2", "sat => sit",
                                  storage, sizeof(storage), &used),
               "projected edit applies a guarded indexed replacement");
  tests_assert(edit_sequence_apply(&projected, "text", "=> @. dog",
                                  storage, sizeof(storage), &used),
               "projected edit applies an append");
  tests_assert(edit_sequence_apply(&projected, "text\\:1", "cat =>",
                                  storage, sizeof(storage), &used),
               "projected edit applies a guarded deletion");
  const char* want7[] = {"sit", "mat", "dog"};
  expect_seq(&projected, want7, 3, "projected operations preserve their application order");

  /* Guarded insertions are idempotent: the anchor must still be present, or
     the indexed end slot must still be absent. */
  const char* append_words[] = {"a", "b"};
  seq(&projected, append_words, 2);
  used = 0;
  tests_assert(edit_sequence_apply(&projected, "list\\:3", "# => c",
                                  storage, sizeof(storage), &used),
               "projected edit applies an absent-slot append");
  const char* appended_words[] = {"a", "b", "c"};
  expect_seq(&projected, appended_words, 3, "guarded append adds one token");
  tests_assert(!edit_sequence_apply(&projected, "list\\:3", "# => c",
                                   storage, sizeof(storage), &used),
               "replaying an append fails once its end slot is occupied");

  const char* anchored_words[] = {"a", "b", "c"};
  seq(&projected, anchored_words, 3);
  used = 0;
  tests_assert(edit_sequence_apply(&projected, "list\\:2", "b => local @.",
                                  storage, sizeof(storage), &used),
               "projected edit applies an insertion guarded by an anchor token");
  const char* anchored_result[] = {"a", "local", "b", "c"};
  expect_seq(&projected, anchored_result, 4,
             "anchored insertion preserves the existing anchor token");
  tests_assert(!edit_sequence_apply(&projected, "list\\:2", "b => local @.",
                                   storage, sizeof(storage), &used),
               "replaying an anchored insertion fails after the anchor moves");

}
