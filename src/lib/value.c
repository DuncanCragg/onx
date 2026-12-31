
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <ctype.h>

#include <sync-and-mem.h>

#include <lib/items.h>

#include <onx/mem.h>
#include <lib/lib.h>
#include <onx/log.h>

#define UNK_TO_TXT_CHK if(ln>=s){ *b = 0; return b; }

char* unknown_to_text(void* u, char* b, uint16_t s){

  int ln=0;

  if(decent_string(u)){
    ln+=snprintf(b+ln, s-ln, "(%s)", (char*)u);              UNK_TO_TXT_CHK
  }
  else{
    ln+=snprintf(b+ln, s-ln, "??");                          UNK_TO_TXT_CHK
  }

  return b;
}

typedef struct value {
  item_type type;
  char*  val;
  uint16_t refs;
} value;

static properties* all_values=0;

#define MAX_VALUES 1024
#define MAX_VALUE_LEN 64

static CRITICAL_SECTION cs;

value* value_new(char* val) {
  if(!val) return 0;
  if(!all_values){
    all_values=properties_new();
    CRITICAL_SECTION_INIT(cs);
  }
  CRITICAL_SECTION_ENTER(cs);

  value* ours=(value*)properties_get(all_values, val);
  if(ours){
    if(ours->refs==UINT16_MAX){
      log_write("value reference count overflow: %s\n", ours->val);
      CRITICAL_SECTION_RETURN(cs,0);
    }
    ours->refs++;
    /* Interned values are intentionally shared; repeated list entries can
       legitimately have high reference counts. Enable this diagnostic only
       when investigating unexpected sharing, and report the threshold crossing
       once rather than logging every subsequent reference. */
#if defined(DO_LOG_VALUE_REFS)
    if(ours->refs == 33 && strcmp(val,"1")
                       && strncmp(val,"uid-",4)
                       && strcmp(val,"editable") && strcmp(val,"changeable") // static candidates
                       && !strchr(val, ' ')){
      log_write("VREF! #%d %s\n", ours->refs, ours->val);
    }
#endif
    CRITICAL_SECTION_RETURN(cs,ours);
  }
  if(properties_size(all_values) >= MAX_VALUES){
    log_write("value table full\n");
    CRITICAL_SECTION_RETURN(cs,0);
  }
  ours=(value*)mem_alloc(sizeof(value));
  if(!ours){
    log_write("VALS!!\n"); // this is serious
    CRITICAL_SECTION_RETURN(cs,0);
  }
  if(strchr(val, ' ') || strchr(val, '\n')){
    log_write("VALS ! '%s'\n", val); // this is serious
 // CRITICAL_SECTION_RETURN(cs,0);
 // it happens, so...
  }
  ours->type=ITEM_VALUE;
  ours->val=mem_strdup(val);
  ours->refs=1; // don't count our own 2 uses in all_values

  if(!ours->val){
    log_write("!VALS!\n"); // this is serious
    mem_free(ours);
    CRITICAL_SECTION_RETURN(cs,0);
  }
  if(!properties_set(all_values, ours->val, ours)){
    log_write("!!VALS\n"); // this is serious
    value_dump_small();
    mem_freestr(ours->val);
    mem_free(ours);
    CRITICAL_SECTION_RETURN(cs,0);
  }
  CRITICAL_SECTION_RETURN(cs,ours);
}

value* value_new_fmt(char* fmt, ...){
  char valbuf[MAX_VALUE_LEN];
  va_list args;
  va_start(args, fmt);
  vsnprintf(valbuf, MAX_VALUE_LEN, fmt, args);
  va_end(args);
  return value_new(valbuf);
}

bool value_swap(value** dst, value* v){
  if(!v) return false;
  value* p=*dst;
  *dst=v;
  value_free(p);
  return true;
}

bool value_swap_or_clear(value** dst, char* s){
  if(s) return value_swap(dst, value_new(s));
  value_free(*dst);
  *dst=0;
  return true;
}

value* value_inc(value* v, int32_t inc) {
  int64_t v1=(int64_t)value_int32(v) + inc;
  return value_new_fmt("%ld", (long)(v1 > INT32_MAX? INT32_MAX: v1));
}

value* value_ref(value* v) {
  if(!v) return 0;
  CRITICAL_SECTION_ENTER(cs);
  if(v->refs==UINT16_MAX){
    log_write("value reference count overflow: %s\n", v->val);
    CRITICAL_SECTION_RETURN(cs,0);
  }
  v->refs++;
  CRITICAL_SECTION_RETURN(cs,v);
}

void value_free(value* v) {

  if(!v) return;
  CRITICAL_SECTION_ENTER(cs);
  if(!v->refs){
    log_write("value reference count underflow: %s\n", v->val);
    CRITICAL_SECTION_EXIT(cs);
    return;
  }
  v->refs--;
  if(v->refs){
    CRITICAL_SECTION_EXIT(cs);
    return;
  }
  properties_del(all_values, v->val);
  mem_freestr(v->val);
  mem_free(v);
  CRITICAL_SECTION_EXIT(cs);
}

char* value_string(value* v) {
  if(!v) return 0;
  return v->val;
}

bool value_equal(value* v1, value* v2) {
  if(!v1) return !v2;
  if(!v2) return false;
  if(v1==v2) return true;
  return v1->val == v2->val;
}

int32_t value_int32(value* v){
  return strto_int32(value_string(v));
}

bool value_num_greater(value* v1, value* v2){
  int32_t i1 = strto_int32(value_string(v1));
  int32_t i2 = strto_int32(value_string(v2));
  return i1 > i2;
}

bool value_is(value* v, char* s) {
  if(!v) return !s;
  return !strcmp(v->val, s);
}

char* value_to_text(value* v, char* b, uint16_t s) {
  if(!v){ *b = 0; return b; }
  int ln=snprintf(b,s,"%s",v->val);
  if(ln>=s){ *b = 0; return b; }
  if(ln>0 && b[ln-1]==':'){
    ln++;
    if(ln>=s){ *b = 0; return b; }
    b[ln-2]='\\';
    b[ln-1]=':';
    b[ln]=0;
  }
  return b;
}

void value_log(value* v) {
  char buf[MAX_VALUE_LEN];
  log_write("%s\n", value_to_text(v,buf,MAX_VALUE_LEN));
}

void value_dump() {
  uint16_t s=properties_size(all_values);
  for(uint16_t i=1; i<=s; i++){
    char* key=properties_key_n(all_values, i);
    value* val=(value*)properties_get_n(all_values, i);
    log_write("[%d|%s|%d]\n", i, key, val->refs);
  }
  log_write("#vals=%d\n", s);
}

void value_dump_small() {
  uint16_t num_nums=0;
  char b[128];
  uint8_t ln=0; b[0]=0;
  uint16_t num_vals=properties_size(all_values);
  for(uint16_t i=1; i<=num_vals; i++){
    char* key=properties_key_n(all_values, i);
    if(strto_int32(key)) num_nums++;
    ln+=snprintf(b+ln,128-ln,"%d=%.8s ", i, key);
    if(ln>=128){
      log_write("%s\n", b);
      ln=0; b[0]=0;
    }
  }
  log_write("%s\n#vals=%d #nums=%d\n", b, num_vals, num_nums);
}



