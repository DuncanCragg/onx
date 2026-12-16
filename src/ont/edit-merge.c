#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "edit-merge.h"

// -------------------- Merging edits --------------------
//
// The edits made are in sequence, each in the coordinates the one before left. A rule has
// them all in the coordinates of the state before the first, so only the ones that can be a
// single edit are merged: a typing run, an append run, a backspace run. The rest wait.

// snprintf that says whether it all fitted. GCC can't second-guess it (it takes a va_list
// so can't be inlined), and callers have to deal with a false instead of a cut-off rule.
bool edit_fmt(char* out, uint16_t n, const char* fmt, ...){
  va_list ap;
  va_start(ap, fmt);
  int w = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return w >= 0 && w < n;
}

bool edit_make_keypath(char* out, char* key, uint16_t index){
  if(index) return edit_fmt(out, KEYPATH_LEN, "%s\\:%d", key, index);
  else      return edit_fmt(out, KEYPATH_LEN, "%s", key);
}

// "text\:5" -> base "text", returns 5
uint16_t edit_split_keypath(char* keypath, char* base, uint16_t n){
  char* c = strstr(keypath, "\\:");
  if(!c){
    snprintf(base, n, "%s", keypath);
    return 0;
  }
  snprintf(base, n, "%.*s", (int)(c - keypath), keypath);
  return atoi(c + 2);
}

uint16_t edit_token_count(char* s){
  uint16_t n = *s? 1: 0;
  for(; *s; s++) if(*s == ' ') n++;
  return n;
}

// a token that's a rule symbol, or starts with \, gets a \ in front (the target strips it)
bool edit_escape_tokens(char* in, char* out, uint16_t n){
  char tmp[RULE_LEN];
  if(!edit_fmt(tmp, RULE_LEN, "%s", in)) return false;
  out[0] = 0;
  char* save;
  for(char* t = strtok_r(tmp, " ", &save); t; t = strtok_r(0, " ", &save)){
    bool esc = !strcmp(t, "=>") || !strcmp(t, "@.") || !strcmp(t, "#") || !strcmp(t, "*") || t[0] == '\\';
    uint16_t l = strlen(out);
    if(!edit_fmt(out + l, n - l, "%s%s%s", l? " ": "", esc? "\\": "", t)) return false;
  }
  return true;
}

static bool inner(char* s, char* pre, char* suf, char* out, uint16_t n){
  uint16_t sl = strlen(s), pl = strlen(pre), fl = strlen(suf);
  if(sl < pl + fl || strncmp(s, pre, pl) || strcmp(s + sl - fl, suf)) return false;
  snprintf(out, n, "%.*s", (int)(sl - pl - fl), s + pl);
  return true;
}

rule_kind edit_classify(char* rule, char* body, uint16_t n){
  if(inner(rule, "=> @. ", "",    body, n)) return K_APPEND;
  if(inner(rule, "=> ",    " @.", body, n)) return K_INSERT;
  if(inner(rule, "",       " =>", body, n)) return K_DELETE;
  if(inner(rule, "=> ",    "",    body, n)) return K_SET;
  return K_OTHER;
}

bool edit_reanchor(char* kp, char* rule, edit_text* txt, char* okp, char* orule){

  char body[RULE_LEN], base[KEYPATH_LEN];
  rule_kind k = edit_classify(rule, body, RULE_LEN);
  uint16_t idx = edit_split_keypath(kp, base, KEYPATH_LEN);
  if(!idx) return false;

  uint16_t len = txt->len(txt->ctx, base);

  if(k == K_INSERT){
    return edit_make_keypath(okp, base, idx > len + 1? len + 1: idx) && edit_fmt(orule, RULE_LEN, "%s", rule);
  }
  if(k == K_DELETE){

    char tmp[RULE_LEN];
    char* want[16];
    uint16_t c = 0;
    if(!edit_fmt(tmp, RULE_LEN, "%s", body)) return false;
    char* save;
    for(char* t = strtok_r(tmp, " ", &save); t; t = strtok_r(0, " ", &save)){
      if(c == 16) return false;
      want[c++] = (t[0] == '\\')? t + 1: t;
    }
    uint16_t best = 0;
    uint16_t bestd = 0xffff;
    for(uint16_t j = 1; c && j + c - 1 <= len; j++){
      bool match = true;
      for(uint16_t t = 0; t < c && match; t++){
        char* have = txt->at(txt->ctx, base, j + t);
        match = have && !strcmp(have, want[t]);
      }
      if(!match) continue;
      uint16_t d = (j > idx)? j - idx: idx - j;
      if(!best || d < bestd){ best = j; bestd = d; }
    }
    if(!best) return false;
    return edit_make_keypath(okp, base, best) && edit_fmt(orule, RULE_LEN, "%s", rule);
  }
  return false;
}

bool edit_merge_op(char* ekp, char* erule, char* nkp, char* nrule, char* okp, char* orule){

  char eb[RULE_LEN], nb[RULE_LEN];
  rule_kind ek = edit_classify(erule, eb, RULE_LEN);
  rule_kind nk = edit_classify(nrule, nb, RULE_LEN);
  if(ek != nk || ek == K_OTHER) return false;

  char ebase[KEYPATH_LEN], nbase[KEYPATH_LEN];
  uint16_t ei = edit_split_keypath(ekp, ebase, KEYPATH_LEN);
  uint16_t ni = edit_split_keypath(nkp, nbase, KEYPATH_LEN);
  if(strcmp(ebase, nbase)) return false;

  if(!edit_fmt(okp, KEYPATH_LEN, "%s", ekp)) return false;

  switch(ek){
    case K_SET:
      return ei == ni && edit_fmt(orule, RULE_LEN, "=> %s", nb);
    case K_APPEND:
      return ei == ni && edit_fmt(orule, RULE_LEN, "=> @. %s %s", eb, nb);
    case K_INSERT:
      if((ei == 0) != (ni == 0)) return false; // a prepend and an insert don't merge
      if(ni == ei + edit_token_count(eb)) return edit_fmt(orule, RULE_LEN, "=> %s %s @.", eb, nb);
      if(ni == ei)                        return edit_fmt(orule, RULE_LEN, "=> %s %s @.", nb, eb);
      return false;
    case K_DELETE:
      if(ni == ei) return edit_fmt(orule, RULE_LEN, "%s %s =>", eb, nb);
      if(ni + edit_token_count(nb) == ei){
        return edit_make_keypath(okp, nbase, ni) && edit_fmt(orule, RULE_LEN, "%s %s =>", nb, eb);
      }
      return false;
    default:
      return false;
  }
}
