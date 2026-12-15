#include <stdio.h>
#include <string.h>

#include <lib/tests.h>
#include <onx/log.h>

#include "../ont/edit-merge.h"

static void merges(char* ekp, char* erule, char* nkp, char* nrule, char* wkp, char* wrule, char* msg){
  char okp[KEYPATH_LEN], orule[RULE_LEN];
  bool ok = edit_merge_op(ekp, erule, nkp, nrule, okp, orule);
  tests_assert(ok, msg);
  if(!ok) return;
  tests_assert_equal(okp,   wkp,   msg);
  tests_assert_equal(orule, wrule, msg);
}

static void refuses(char* ekp, char* erule, char* nkp, char* nrule, char* msg){
  char okp[KEYPATH_LEN], orule[RULE_LEN];
  tests_assert(!edit_merge_op(ekp, erule, nkp, nrule, okp, orule), msg);
}

static void escapes(char* in, char* want, char* msg){
  char out[RULE_LEN];
  edit_escape_tokens(in, out, RULE_LEN);
  tests_assert_equal(out, want, msg);
}

void run_edit_merge_tests() {

  log_write("------edit merge tests-----\n");

  // ----- helpers -------

  char base[KEYPATH_LEN], kp[KEYPATH_LEN];

  tests_assert_equal_num(edit_split_keypath("text\\:5", base, KEYPATH_LEN), 5, "split keypath: index");
  tests_assert_equal(base, "text", "split keypath: base");
  tests_assert_equal_num(edit_split_keypath("title", base, KEYPATH_LEN), 0, "split keypath: no index");
  tests_assert_equal(base, "title", "split keypath: no index base");

  edit_make_keypath(kp, "text", 3);
  tests_assert_equal(kp, "text\\:3", "make keypath with index");
  edit_make_keypath(kp, "text", 0);
  tests_assert_equal(kp, "text", "make keypath without index");

  tests_assert_equal_num(edit_token_count(""), 0, "token count: none");
  tests_assert_equal_num(edit_token_count("a"), 1, "token count: one");
  tests_assert_equal_num(edit_token_count("a b c"), 3, "token count: three");

  // ----- escaping -------

  escapes("banana",   "banana",     "plain word is left alone");
  escapes("banana !", "banana !",   "punctuation is left alone");
  escapes("",         "",           "empty is empty");
  escapes("=>",       "\\=>",       "=> is escaped");
  escapes("@.",       "\\@.",       "@. is escaped");
  escapes("#",        "\\#",        "# is escaped");
  escapes("*",        "\\*",        "* is escaped");
  escapes("\\x",      "\\\\x",      "a word starting with \\ is escaped");
  escapes("a => b",   "a \\=> b",   "only the symbol token is escaped");

  // ----- insert runs -------

  merges("text\\:3", "=> a @.",   "text\\:4", "=> b @.", "text\\:3", "=> a b @.",
         "insert run: next word goes after");
  merges("text\\:3", "=> a b @.", "text\\:5", "=> c @.", "text\\:3", "=> a b c @.",
         "insert run: after a multi-token insert");
  merges("text\\:3", "=> a @.",   "text\\:3", "=> b @.", "text\\:3", "=> b a @.",
         "insert at the same index goes first");

  refuses("text\\:3", "=> a @.", "text\\:6",  "=> b @.", "insert with a gap doesn't merge");
  refuses("text\\:3", "=> a @.", "text\\:2",  "=> b @.", "insert before the earlier one doesn't merge");
  refuses("text\\:3", "=> a @.", "title\\:4", "=> b @.", "insert on another list doesn't merge");

  // ----- prepend, append, set -------

  merges("text", "=> a @.", "text", "=> b @.", "text", "=> b a @.", "prepend run: newest first");
  refuses("text", "=> a b c @.", "text\\:3", "=> x @.", "prepend and indexed insert don't merge");
  refuses("text\\:3", "=> x @.", "text", "=> a b c @.", "indexed insert and prepend don't merge");

  merges("text", "=> @. a", "text", "=> @. b", "text", "=> @. a b", "append run");
  merges("text", "=> @. a b", "text", "=> @. c d", "text", "=> @. a b c d", "append run of several");

  merges("title", "=> a", "title", "=> b", "title", "=> b", "set: the last one wins");

  refuses("text", "=> @. a", "text", "=> a @.", "append and prepend don't merge");
  refuses("text", "=> a",    "text", "=> @. b", "set and append don't merge");

  // ----- delete runs -------

  merges("text\\:3", "w1 =>", "text\\:3", "w2 =>", "text\\:3", "w1 w2 =>",
         "delete forwards: next word moved up to the same index");
  merges("text\\:3", "w1 =>", "text\\:2", "w0 =>", "text\\:2", "w0 w1 =>",
         "delete backwards: word before");
  merges("text\\:5", "w1 w2 =>", "text\\:3", "a b =>", "text\\:3", "a b w1 w2 =>",
         "delete backwards: several before several");

  char okp[KEYPATH_LEN], orule[RULE_LEN];
  tests_assert(edit_merge_op("text\\:5", "w5 =>", "text\\:4", "w4 =>", okp, orule),
               "backspace run: second");
  char ekp[KEYPATH_LEN], erule[RULE_LEN];
  snprintf(ekp,   KEYPATH_LEN, "%s", okp);
  snprintf(erule, RULE_LEN,    "%s", orule);
  tests_assert(edit_merge_op(ekp, erule, "text\\:3", "w3 =>", okp, orule),
               "backspace run: third");
  tests_assert_equal(okp,   "text\\:3",    "backspace run: ends up at the first word");
  tests_assert_equal(orule, "w3 w4 w5 =>", "backspace run: in order");

  refuses("text\\:3", "w1 =>", "text\\:5", "w =>",   "delete with a gap doesn't merge");
  refuses("text\\:3", "w1 =>", "text\\:1", "a =>",   "delete that stops short doesn't merge");
  refuses("text\\:3", "=>",    "text\\:3", "=>",     "unguarded deletes don't merge");
  refuses("text\\:3", "w1 =>", "text\\:3", "=> x @.", "delete and insert don't merge");

  // ----- limits -------

  char big[131];
  memset(big, 'a', 130);
  big[130] = 0;
  char r1[RULE_LEN], r2[RULE_LEN];
  snprintf(r1, RULE_LEN, "=> @. %s", big);
  snprintf(r2, RULE_LEN, "=> @. %s", big);
  refuses("text", r1, "text", r2, "a merge that wouldn't fit in a rule is refused");
}
