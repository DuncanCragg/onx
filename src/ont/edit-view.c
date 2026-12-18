#include <stdio.h>
#include <string.h>

#include "edit-merge.h"
#include "edit-view.h"

void edit_view_begin(edit_view* v, uint16_t base_len){
  if(base_len > VIEW_MAX) base_len = VIEW_MAX;
  for(uint16_t i = 0; i < base_len; i++){
    v->words[i].src = i + 1;
    v->words[i].flags = 0;
  }
  v->n = v->logical = base_len;
  v->pool_used = 0;
  v->np = 0;
}

// where the idx-th word that isn't deleted is, or the end
static uint16_t physical_of(edit_view* v, uint16_t idx){
  uint16_t seen = 0;
  for(uint16_t i = 0; i < v->n; i++){
    if(v->words[i].flags & VIEW_DEL) continue;
    if(++seen == idx) return i;
  }
  return v->n;
}

static void insert_tokens(edit_view* v, uint16_t p, char* body){
  char tmp[RULE_LEN];
  snprintf(tmp, RULE_LEN, "%s", body);
  char* save;
  for(char* t = strtok_r(tmp, " ", &save); t; t = strtok_r(0, " ", &save)){
    char* word = (t[0] == '\\')? t + 1: t;
    uint16_t l = strlen(word) + 1;
    if(v->n == VIEW_MAX || v->np == VIEW_PENDING_MAX || v->pool_used + l > VIEW_POOL) return;
    memcpy(v->pool + v->pool_used, word, l);
    v->pending[v->np] = v->pool + v->pool_used;
    v->pool_used += l;
    memmove(&v->words[p + 1], &v->words[p], (v->n - p) * sizeof(view_word));
    v->words[p].src = v->np++;
    v->words[p].flags = VIEW_ADD;
    v->n++;
    v->logical++;
    p++;
  }
}

static void delete_logical(edit_view* v, uint16_t idx, uint16_t count){
  for(; count && idx >= 1 && idx <= v->logical; count--){
    uint16_t p = physical_of(v, idx);
    if(v->words[p].flags & VIEW_ADD){ // a word that was only pending: gone
      memmove(&v->words[p], &v->words[p + 1], (v->n - p - 1) * sizeof(view_word));
      v->n--;
    }
    else v->words[p].flags |= VIEW_DEL;
    v->logical--;
  }
}

static void insert_token_range(edit_view* v, uint16_t p, char** tokens,
                               uint16_t start, uint16_t end){
  char body[RULE_LEN];
  uint16_t used = 0;
  body[0] = 0;
  for(uint16_t i = start; i < end; i++){
    uint16_t len = strlen(tokens[i]);
    uint16_t sep = used? 1: 0;
    if((uint32_t)used + sep + len + 1 > sizeof(body)) return;
    if(sep) body[used++] = ' ';
    memcpy(body + used, tokens[i], len);
    used += len;
    body[used] = 0;
  }
  if(used) insert_tokens(v, p, body);
}

void edit_view_apply(edit_view* v, char* list, char* keypath, char* rule){
  char base[KEYPATH_LEN], body[RULE_LEN];
  uint16_t idx = edit_split_keypath(keypath, base, KEYPATH_LEN);
  if(strcmp(base, list)) return;

  if(!strcmp(rule, "=>")){
    if(idx) delete_logical(v, idx, 1);
    return;
  }

  /* New wire rules carry an explicit LHS guard. Reflect these directly in the
     pending view; edit_classify() intentionally only recognises the older,
     unguarded editor syntax. */
  char tmp[RULE_LEN];
  if(strlen(rule) < sizeof(tmp)){
    snprintf(tmp, sizeof(tmp), "%s", rule);
    char* tokens[128];
    uint16_t nt = 0, arrow = UINT16_MAX, atdot = UINT16_MAX;
    char* save = 0;
    for(char* t = strtok_r(tmp, " ", &save); t; t = strtok_r(0, " ", &save)){
      if(nt == sizeof(tokens) / sizeof(tokens[0])) return;
      tokens[nt++] = t;
    }
    for(uint16_t i = 0; i < nt; i++){
      if(!strcmp(tokens[i], "=>")){ arrow = i; break; }
    }
    if(arrow != UINT16_MAX){
      for(uint16_t i = arrow + 1; i < nt; i++){
        if(!strcmp(tokens[i], "@.")){ atdot = i; break; }
      }
      uint16_t lhs = arrow;
      if(idx && lhs){
        if(lhs == 1 && !strcmp(tokens[0], "#")){
          /* A guarded append is anchored at the logical end of the list. */
          insert_token_range(v, physical_of(v, v->logical + 1), tokens,
                             arrow + 1, nt);
          return;
        }
        if(atdot != UINT16_MAX){
          uint16_t before = atdot - arrow - 1;
          insert_token_range(v, physical_of(v, idx), tokens, arrow + 1, atdot);
          insert_token_range(v, physical_of(v, idx + before + lhs), tokens,
                             atdot + 1, nt);
          return;
        }
        delete_logical(v, idx, lhs);
        insert_token_range(v, physical_of(v, idx), tokens, arrow + 1, nt);
        return;
      }
    }
  }

  /* Retain support for the original unguarded operations used by the editor
     before intent canonicalisation. */
  switch(edit_classify(rule, body, RULE_LEN)){
    case K_INSERT: insert_tokens(v, idx? physical_of(v, idx): 0, body); break;
    case K_APPEND: insert_tokens(v, v->n, body);                        break;
    case K_DELETE: if(idx) delete_logical(v, idx, edit_token_count(body)); break;
    default: break;
  }
}
