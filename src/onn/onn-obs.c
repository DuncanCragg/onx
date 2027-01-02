#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <onx/mem.h>
#include <onx/log.h>
#include <lib/lib.h>
#include <lib/items.h>
#include <onp.h>
#include <onn.h>
#include "onn-internal.h"

static char* object_property_observe(object* n, char* path, bool notify);
static bool object_property_is_observe(object* n, char* path, char* expected, bool notify);
static bool object_property_contains_observe(object* n, char* path, char* expected, bool notify);
static item* nested_property_item(object* n, char* path, object* t, bool notify);

static char* object_property_observe(object* n, char* path, bool notify) {

  if(!n || !path) return 0;

  if(!strcmp(path, "UID")    ||
     !strcmp(path, "Ver")    ||
     !strcmp(path, "Timer")  ||
     !strcmp(path, "Devices")   ){

    onn_check_property_read(n,path,n);

    if(!strcmp(path, "UID"))     return value_string(n->uid);
    if(!strcmp(path, "Ver"))     return value_string(n->version);
    if(!strcmp(path, "Timer"))   return value_string(n->timer);
    if(!strcmp(path, "Devices")) return value_string(list_get_n(n->devices, 1));
                               // REVISIT Device<s> but only returns the first!!
  }

  item* i=property_item(n,path,n,notify);

  if(i && i->type==ITEM_VALUE) return value_string((value*)i);
  if(i && i->type==ITEM_LIST){
    item* j=list_get_n((list*)i,1);
    if(j && j->type==ITEM_VALUE) return value_string((value*)j);
  }
  return 0;
}

char* object_property(object* n, char* path) {
  return object_property_observe(n, path, true);
}

static bool object_path_ends_in_separator(const char* path) {
  size_t length=strlen(path);
  return length && path[length-1]==':' &&
         (length==1 || path[length-2]!='\\');
}

bool object_pathpair_build(char* pathbuf, size_t path_size,
                           const char* path1, const char* path2) {
  if(pathbuf && path_size) pathbuf[0] = 0;
  if(!pathbuf || !path_size || !path1 || !*path1 || !path2 || !*path2) return false;

  size_t limit=path_size < MAX_PATH_LEN? path_size: MAX_PATH_LEN;
  const char* separator=object_path_ends_in_separator(path1)? "": ":";
  int length=snprintf(pathbuf, limit, "%s%s%s", path1, separator, path2);
  if(length<0 || (size_t)length >= limit) {
    pathbuf[0] = 0;
    return false;
  }
  return true;
}

static bool object_path_index_build_internal(char* pathbuf, size_t path_size,
                                             const char* base_path,
                                             uint16_t index, bool linked) {
  if(pathbuf && path_size) pathbuf[0] = 0;
  if(!pathbuf || !path_size || !base_path || !*base_path || !index) return false;

  size_t limit=path_size < MAX_PATH_LEN? path_size: MAX_PATH_LEN;
  const char* separator=object_path_ends_in_separator(base_path)? "": ":";
  int length=snprintf(pathbuf, limit, "%s%s%u%s", base_path, separator,
                      (unsigned)index, linked? ":": "");
  if(length<0 || (size_t)length >= limit) {
    pathbuf[0] = 0;
    return false;
  }
  return true;
}

bool object_path_index_build(char* pathbuf, size_t path_size,
                             const char* base_path, uint16_t index) {
  return object_path_index_build_internal(pathbuf, path_size, base_path, index, false);
}

bool object_path_index_link_build(char* pathbuf, size_t path_size,
                                  const char* base_path, uint16_t index) {
  return object_path_index_build_internal(pathbuf, path_size, base_path, index, true);
}

bool object_path_key_escape(char* escaped_key, size_t key_size,
                            const char* key) {
  if(escaped_key && key_size) escaped_key[0]=0;
  if(!escaped_key || !key_size || !key || !*key) return false;

  size_t used=0;
  for(size_t i=0;key[i];i++) {
    if(key[i]==':') {
      if(used+1>=key_size || used+1>=MAX_PATH_LEN) {
        escaped_key[0]=0;
        return false;
      }
      escaped_key[used++]='\\';
    }
    if(used+1>=key_size || used+1>=MAX_PATH_LEN) {
      escaped_key[0]=0;
      return false;
    }
    escaped_key[used++]=key[i];
  }
  escaped_key[used]=0;
  return true;
}

char* object_pathpair(object* n, char* path1, char* path2){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return 0;
  return object_property_observe(n, pathbuf, true);
}

char* object_property_peek(object* n, char* path) {
  return object_property_observe(n, path, false);
}

char* object_pathpair_peek(object* n, char* path1, char* path2){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return 0;
  return object_property_observe(n, pathbuf, false);
}

bool object_path_is_local(object* n, char* path) {
  if(!n || !path || !*path) return false;

  char* uid=object_property(n,path);
  if(!is_uid(uid)) return false;

  object* target=0;
  if(n->transaction && value_is(n->uid,uid)) {
    // as in nested_property_item(), stage self-observation on the shadow so
    // the transaction commit does not overwrite an update to the cached object
    list_vals_set_add(n->notifies,value_string(n->uid));
    target=n;
  }
  else target=find_object(uid,value_string(n->uid),true);

  return object_is_local(target);
}

char* object_property_values_into(object* n, char* path,
                                   char* buffer, size_t size) {
  if(!buffer || !size) return 0;
  buffer[0]=0;

  item* i=property_item(n,path,n,true);
  if(!i) return 0;

  if(i->type==ITEM_VALUE){
    char* v=value_string((value*)i);
    if(is_uid(v)) return 0;
    size_t len=strlen(v);
    if(len>=size) return 0;
    memcpy(buffer,v,len+1);
    return buffer;
  }

  if(i->type==ITEM_LIST){
    size_t used=0;
    bool have_value=false;
    for(size_t j=1; j<=list_size((list*)i); j++){
      item* y=list_get_n((list*)i,j);
      if(!y || y->type!=ITEM_VALUE) continue;
      char* v=value_string((value*)y);
      if(is_uid(v)) continue;
      size_t len=strlen(v);
      size_t need=len+(have_value? 1u: 0u);
      if(need>=size-used){
        buffer[0]=0;
        return 0;
      }
      if(have_value) buffer[used++]=' ';
      memcpy(buffer+used,v,len);
      used+=len;
      buffer[used]=0;
      have_value=true;
    }
    return have_value? buffer: 0;
  }
  return 0;
}

item* property_item(object* n, char* path, object* t, bool notify) {
  if(!n || !path) return 0;
  onn_check_property_read(n,path,t);

  // REVISIT: why dupe these here? can't go "x:y:Alerted|Timer", or can u?
  if(!strcmp(path, "UID"))     return (item*)n->uid;
  if(!strcmp(path, "Ver"))     return (item*)n->version;
  if(!strcmp(path, "Owner"))   return (item*)n->owner;
  if(!strcmp(path, "Timer"))   return (item*)n->timer;
  if(!strcmp(path, ""))        return (item*)n->properties;
  if(!strcmp(path, ":"))       return (item*)n->properties;
  if(!strcmp(path, "Alerted")) return (item*)n->alerted;
  if(find_unescaped_colon(path)){
    return nested_property_item(n, path, t, notify);
  }
  size_t m=strlen(path)+1;
  char key[m]; memcpy(key, path, m);
  remove_char_in_place(key, '\\');

  return properties_get(n->properties, key);
}

item* nested_property_item(object* n, char* path, object* t, bool notify) {
  size_t m=strlen(path)+1;
  char p[m]; memcpy(p, path, m);
  char* c=find_unescaped_colon(p);
  *c=0; c++;
  bool notify2=notify &&
               (!isupper((unsigned char)(*p)) || !strcmp(p,"Rules"));
  item* i=property_item(n,p,t,notify2);
  if(!i) return 0;
  if(i->type==ITEM_VALUE){
    char* uid=value_string((value*)i);
    bool looksLikeItIsIndexedOne=(*c=='1');
    if(looksLikeItIsIndexedOne){
      if(strlen(c)==1) return i;
      c+=2; // skip '1:' to next bit
    }
    if(is_uid(uid)){
      if(t->transaction && value_is(t->uid,uid)){
        // Self-observation must be staged with the evaluator shadow. Updating
        // the cached object's Notify list here would be overwritten when the
        // transaction commits
        if(notify2) list_vals_set_add(t->notifies,value_string(t->uid));
        return property_item(t,c,t,notify2);
      }
      object* o=find_object(uid,value_string(t->uid),notify2);
      return o? property_item(o,c,t,notify2): 0;
    }
    return 0;
  }
  if(i->type==ITEM_LIST){
    char* e; uint16_t in=(uint16_t)strtol(c,&e,10);
    if(!(*e==0 || *e==':')) return 0;
    item* r=list_get_n((list*)i,in);
    if(!(r && r->type==ITEM_VALUE && *e==':')) return r;
    char* uid=value_string((value*)r);
    if(t->transaction && is_uid(uid) && value_is(t->uid,uid)){
      if(notify2) list_vals_set_add(t->notifies,value_string(t->uid));
      return property_item(t,e+1,t,notify2);
    }
    object* o=find_object(uid,value_string(t->uid),notify2);
    return o? property_item(o,e+1,t,notify2): 0;
  }
  return 0;
}

object* find_object(char* uid, char* nuid, bool notify) {

  if(!(is_uid(uid) && is_uid(nuid))) return 0;

  object* o=onn_get_from_cache(uid);

  if(!o){
    o=new_shell(value_new(uid));
    if(!o) return 0;
    if(!add_to_cache_and_persist(o)){ object_free(o); return 0; }
  }
  if(notify){
    add_notify(o, nuid);
    if(object_is_remote(o)) onp_send_observe(uid, value_string(list_get_n(o->devices, 1)));
  }
  return o;
}

int32_t object_property_int32(object* n, char* path){
  char* val = object_property_observe(n, path, true);
  return strto_int32(val);
}

int32_t object_pathpair_int32(object* n, char* path1, char* path2){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return 0;
  return object_property_int32(n, pathbuf);
}

uint16_t object_property_length(object* n, char* path) {
  item* i=property_item(n,path,n,true);
  if(!i) return 0;
  switch(i->type){
    case ITEM_VALUE:      return 1;
    case ITEM_PROPERTIES: return 1;
    case ITEM_LIST:       return list_size((list*)i);
  }
  return 0;
}

uint16_t object_pathpair_length(object* n, char* path1, char* path2){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return 0;
  return object_property_length(n, pathbuf);
}

char* object_property_get_n(object* n, char* path, uint16_t index) {
  item* v=0;
  item* i=property_item(n,path,n,true);
  if(!i) return 0;
  switch(i->type){
    case ITEM_LIST: { v=list_get_n((list*)i,index); break; }
    case ITEM_VALUE: { if(index==1) v=i; break; }
    case ITEM_PROPERTIES: break;
  }
  if(!(v && v->type==ITEM_VALUE)) return 0;
  return value_string((value*)v);
}

char* object_pathpair_get_n(object* n, char* path1, char* path2, uint16_t index){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return 0;
  return object_property_get_n(n, pathbuf, index);
}

int16_t object_property_size(object* n, char* path) {
  item* i=property_item(n,path,n,true);
  if(!i) return -1;
  switch(i->type){
    case ITEM_PROPERTIES: {
      return properties_size((properties*)i);
    }
    case ITEM_VALUE: {
      break;
    }
    case ITEM_LIST: {
      break;
    }
  }
  return -1;
}

char* object_property_key(object* n, char* path, uint16_t index) {
  char* key=0;
  item* i=property_item(n,path,n,true);
  if(!i) return 0;
  switch(i->type){
    case ITEM_PROPERTIES: {
      key=properties_key_n((properties*)i, index);
      break;
    }
    case ITEM_VALUE: {
      break;
    }
    case ITEM_LIST: {
      break;
    }
  }
  return key;
}

char* object_property_key_esc(object* n, char* path, uint16_t index,
                              char* keyesc, uint8_t len){

  char* key=object_property_key(n, path, index);
  if(!key){
    if(keyesc && len) keyesc[0]=0;
    return 0;
  }
  return object_path_key_escape(keyesc,len,key)? keyesc: 0;
}

char* object_property_val(object* n, char* path, uint16_t index) {
  item* v=0;
  item* i=property_item(n,path,n,true);
  if(!i) return 0;
  switch(i->type){
    case ITEM_PROPERTIES: {
      v=properties_get_n((properties*)i, index);
      break;
    }
    case ITEM_VALUE: {
      break;
    }
    case ITEM_LIST: {
      break;
    }
  }
  if(!(v && v->type==ITEM_VALUE)) return 0;
  return value_string((value*)v);
}

static bool object_property_is_observe(object* n, char* path, char* expected, bool notify) {
  if(!n) return false;
  item* i=property_item(n,path,n,notify);
  if(!i) return (!expected || !*expected);
  if(i->type==ITEM_VALUE){
    return expected && value_is((value*)i, expected);
  }
  return false;
}

bool object_property_is(object* n, char* path, char* expected) {
  return object_property_is_observe(n, path, expected, true);
}

bool object_property_is_peek(object* n, char* path, char* expected) {
  return object_property_is_observe(n, path, expected, false);
}

bool object_pathpair_is(object* n, char* path1, char* path2, char* expected){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return false;
  return object_property_is_observe(n, pathbuf, expected, true);
}

static bool object_property_contains_observe(object* n, char* path, char* expected, bool notify) {
  if(!n) return false;
  item* i=property_item(n,path,n,notify);
  if(!i) return (!expected || !*expected);
  if(i->type==ITEM_VALUE){
    return expected && value_is((value*)i, expected);
  }
  if(i->type==ITEM_LIST){
    int j; int sz=list_size((list*)i);
    for(j=1; j<=sz; j++){
      item* y=list_get_n((list*)i, j);
      if(y->type!=ITEM_VALUE) continue;
      if(expected && value_is((value*)y, expected)) return true;
    }
    return false;
  }
  return false;
}

bool object_property_contains(object* n, char* path, char* expected) {
  return object_property_contains_observe(n, path, expected, true);
}

bool object_pathpair_contains(object* n, char* path1, char* path2, char* expected){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, sizeof(pathbuf), path1, path2)) return false;
  return object_property_contains_observe(n, pathbuf, expected, true);
}

bool object_property_contains_peek(object* n, char* path, char* expected) {
  return object_property_contains_observe(n, path, expected, false);
}

size_t property_value_count(item* i){
  if(item_is_type(i,ITEM_VALUE)) return 1;
  if(item_is_type(i,ITEM_LIST))  return list_size((list*)i);
  return (size_t)-1;
}

item* property_value_at(item* i, size_t index){
  if(item_is_type(i,ITEM_VALUE)) return index==1? i: 0;
  if(item_is_type(i,ITEM_LIST))  return (item*)list_get_n((list*)i,index);
  return 0;
}

bool object_property_values_equal(object* n, char* path1, char* path2){
  if(!n || !path1 || !path2) return false;
  item* left=property_item(n,path1,n,true);
  item* right=property_item(n,path2,n,true);
  if(!left || !right) return left==right;

  size_t left_size=property_value_count(left);
  size_t right_size=property_value_count(right);
  if(left_size==(size_t)-1 || right_size==(size_t)-1 ||
     left_size!=right_size) return false;

  for(size_t i=1; i<=left_size; i++){
    item* a=property_value_at(left,i);
    item* b=property_value_at(right,i);
    if(!item_is_type(a,ITEM_VALUE) || !item_is_type(b,ITEM_VALUE) ||
       !value_equal((value*)a,(value*)b)) return false;
  }
  return true;
}
