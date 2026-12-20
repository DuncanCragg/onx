
#include <stdlib.h>
#include <string.h>
#include <lib/items.h>
#include <ctype.h>

#include <onx/mem.h>
#include <onx/log.h>

typedef struct hash_item hash_item;

typedef struct properties{
  item_type          type;
  char*              func;
  uint32_t           line;
  uint16_t           max_size;
  int                buckets;
  uint16_t           size;
  hash_item**        lists;
  char**             keys;
} properties;

struct hash_item{
  hash_item* next;
  char*      key;
  void*      item;
};

unsigned int string_hash(char* p) {
  unsigned int h=0;
  while(*p) h=(h<<5)-h+tolower(*p++);
  return h;
}

#define NUM_BUX 64

#define WARN_SZLG(op,key) \
 static uint16_t warned_size=0; \
 if(op->size > warned_size && (op->size % NUM_BUX)==0){ \
   warned_size=op->size; \
   log_write("%s:%ld{%s:%d/%d}\n", op->func, op->line, key, op->size, op->max_size); \
 }

properties* properties_new_(char* func, uint32_t line, uint16_t max_size){
  if(max_size < 3){
    max_size=3;
    log_write("properties_new setting max_size=%d\n", max_size);
  }
  properties* op=(properties*)mem_alloc_p(sizeof(properties));
  if(!op) return 0;
  op->type=ITEM_PROPERTIES;
  op->func=func;
  op->line=line;
  op->max_size=max_size;
  op->buckets=NUM_BUX;
  op->size=0;
  op->lists=mem_alloc_p((op->buckets)*sizeof(hash_item*));
  op->keys=(char**)mem_alloc_p(max_size*sizeof(char*));
  if(!op->lists || !op->keys){
    mem_free(op->lists);
    mem_free(op->keys);
    mem_free(op);
    return 0;
  }
  int i; for(i=0; i< op->buckets; i++) op->lists[i]=0;
  return op;
}

bool properties_set(properties* op, char* key, void* i) {
  if(!(op && key && i)) return false;
  hash_item** lisp;
  lisp=&op->lists[string_hash(key) % op->buckets];
  while((*lisp) && strcmp((*lisp)->key, key)){
    lisp=&(*lisp)->next;
  }
  if(!(*lisp)){
    if(op->size==op->max_size){
      log_write("properties hit max_size %s:%ld{%s:%d/%d}\n", op->func, op->line, key, op->size, op->max_size);
      return false;
    }
    hash_item* entry=mem_alloc(sizeof(hash_item));
    if(!entry) return false;
    entry->key=mem_strdup(key);
    if(!entry->key){ mem_free(entry); return false; }
    entry->item=i;
    entry->next=0;
    (*lisp)=entry;
    op->keys[op->size]=entry->key;
    op->size++;
    WARN_SZLG(op, key);
  }
  else{
    (*lisp)->item=i;
  }
  return true;
}

void* properties_get(properties* op, char* key) {
  if(!(op && key)) return 0;
  hash_item* list;
  list=op->lists[string_hash(key) % op->buckets];
  while(list && strcmp(list->key,key)){
    list=list->next;
  }
  return list? list->item: 0;
}

void* properties_del(properties* op, char* key) {
  if(!(op && key)) return 0;
  void* v=0;
  hash_item** lisp;
  lisp=&op->lists[string_hash(key) % op->buckets];
  while((*lisp) && strcmp((*lisp)->key,key)){
    lisp=&(*lisp)->next;
  }
  if((*lisp)){
    int j;
    for(j=0; j<op->size; j++) if(!strcmp(op->keys[j], key)) break;
    mem_freestr(op->keys[j]);
    for(; j<op->size-1; j++) op->keys[j]=op->keys[j+1];
    hash_item* next=(*lisp)->next;
    v=(*lisp)->item;
    mem_free((*lisp));
    (*lisp)=next;
    op->size--;
    return v;
  }
  return 0;
}

char* properties_key_n(properties* op, uint16_t index) {
  if(!op) return 0;
  if(index<=0 || index>op->size) return 0;
  return op->keys[index-1];
}

void* properties_get_n(properties* op, uint16_t index) {
  if(!op) return 0;
  if(index<=0 || index>op->size) return 0;
  return properties_get(op, op->keys[index-1]);
}

void* properties_del_n(properties* op, uint16_t index) {
  if(!op) return 0;
  if(index<=0 || index>op->size) return 0;
  return properties_del(op, op->keys[index-1]);
}

/** Use list_vals_set_ins() on this property key. */
bool properties_set_ins(properties* op, char* k, char* v){
  if(!op) return false;
  list* li = (list*)properties_get(op,k); // REVISIT: check type
  if(!li) properties_set(op,k,list_vals_new_from(v,16));
  else    list_vals_set_ins(li,v);
  return true;
}

bool properties_set_del(properties* op, char* k, char* v){
  if(!op) return false;
  list* li = (list*)properties_get(op,k); // REVISIT: check type
  return list_vals_set_del(li,v);
}

void properties_clear(properties* op, bool free_items) {
  if(!op) return;
  int sz=op->size;
  for(int j=0; j<sz; j++){
    void* v=properties_del(op, op->keys[0]);
    if(free_items) item_free((item*)v);
  }
}

void properties_free(properties* op, bool free_items) {
  if(!op) return;
  properties_clear(op, free_items);
  mem_free(op->keys);
  mem_free(op->lists);
  mem_free(op);
}

/* Copy supported property items recursively. Values are immutable/interned;
   lists and property maps receive independent containers. */
item* item_copy(item* i){
  if(!i) return 0;
  switch(i->type){
    case ITEM_VALUE:      return (item*)value_ref((value*)i);
    case ITEM_LIST:       return (item*)list_vals_copy((list*)i);
    case ITEM_PROPERTIES: return (item*)properties_copy((properties*)i);
    default:              return 0;
  }
}

properties* properties_copy(properties* op){
  if(!op) return 0;
  properties* copy=properties_new(op->max_size);
  if(!copy) return 0;
  for(uint16_t i=1; i<=op->size; i++){
    char* key=properties_key_n(op,i);
    if(!key){
      properties_free(copy,true);
      return 0;
    }
    item* copied_item=item_copy((item*)properties_get(op,key));
    if(!copied_item || !properties_set(copy,key,copied_item)){
      item_free(copied_item);
      properties_free(copy,true);
      return 0;
    }
  }
  return copy;
}

/* Property maps are equal by key/value content, independent of insertion order
   and spare capacity. */
bool properties_equal(properties* op1, properties* op2){
  if(!op1) return !op2;
  if(!op2) return false;
  if(op1==op2) return true;
  if(op1->size!=op2->size) return false;
  for(uint16_t i=1; i<=op1->size; i++){
    char* key=properties_key_n(op1,i);
    if(!key) return false;
    void* left=properties_get(op1,key);
    void* right=properties_get(op2,key);
    if(!left || !right || !item_equal((item*)left,(item*)right)) return false;
  }
  return true;
}

uint16_t properties_size(properties* op) {
  if(!op) return 0;
  return op->size;
}

#define PROP_TO_TXT_CHK if(ln>=s){ *b = 0; return b; }

char* properties_to_text(properties* op, char* b, uint16_t s) {
  int ln=0;
  if(!op){
    ln+=snprintf(b+ln, s-ln, "{ }\n");                                     PROP_TO_TXT_CHK
    return b;
  }
  ln+=snprintf(b+ln, s-ln, "{\n");                                         PROP_TO_TXT_CHK
  for(uint16_t j=0; j<op->size; j++){
    ln+=snprintf(b+ln, s-ln, "  ");                                        PROP_TO_TXT_CHK
    ln+=snprintf(b+ln, s-ln, "%s", op->keys[j]);                           PROP_TO_TXT_CHK
    ln+=snprintf(b+ln, s-ln, ": ");                                        PROP_TO_TXT_CHK
    ln+=strlen(item_to_text(properties_get(op, op->keys[j]), b+ln, s-ln)); PROP_TO_TXT_CHK
    ln+=snprintf(b+ln, s-ln, "\n");                                        PROP_TO_TXT_CHK
  }
  ln+=snprintf(b+ln, s-ln, "}\n");                                         PROP_TO_TXT_CHK
  return b;
}

void properties_log(properties* op) {
  if(!op) return;
  char buf[4096]; // REVISIT!
  log_write("%s:%u\n%s\n", op->func, (uint16_t)op->line, properties_to_text(op,buf,4096));
}


