
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <sys/stat.h>

#include <sync-and-mem.h>

#include <onx/mem.h>
#include <lib/lib.h>
#include <onx/log.h>
#include <onx/random.h>
#include <onx/time.h>
#include <onx/gpio.h>
#include <onx/irq-callbacks.h>
#include <lib/items.h>

#include <lib/database.h>

#include <onp.h>
#include <onn.h>
#include <onn-test.h>

#include "onn-internal.h"


// Core-private declarations.
static char* get_key(char** p);
static char* get_val(char** p);
static bool add_to_cache(object* n);
static object* object_new_with_uid(value* uid, char* evaluator, char* type);
static object* new_object(value* uid, value* version, char* evaluator, char* type);
static object* object_from_text_internal(char* obj_text, bool need_uid_ver, bool local_metadata);
static bool object_ensure_owner(object* n, char* operation);
static bool object_set_owner(object* n, char* owner_uid);
static char* object_default_owner_uid(object* n);
static void run_timer(object* n);
static void persistence_init(void);
static bool persistence_loop(void);
static void persistence_flush(void);
static int32_t persist_every(object* o);
static int persistence_write(object* o);
static void persistence_write_now(object* o);
static bool persistence_get(char* uid, char* buf, uint16_t size);
static void device_init(void);

object* onn_device_object=0;

// ----------------------------------------------------------

bool is_uid(char* uid){
  return uid && !strncmp(uid,"uid-",4);
}

bool object_is_local(object* o){
  return o && !list_size(o->devices);  // REVISIT: implied remote when !o
}

bool is_local(char* uid){
  object* o=onn_get_from_cache(uid);
  return object_is_local(o);
}

bool object_is_remote(object* o){
  return o && list_size(o->devices); // REVISIT: o || list_s...?
}

bool object_is_shell(object* o){
  return object_is_remote(o) && value_is(list_get_n(o->devices,1), "shell");
}

bool is_shell(char* uid){
  object* o=onn_get_from_cache(uid);
  return object_is_shell(o);
}

static bool property_contains_value(object* o, char* key, char* expected){
  if(!o) return false;
  item* i=properties_get(o->properties,key);
  if(i && i->type==ITEM_VALUE) return value_is((value*)i,expected);
  if(i && i->type==ITEM_LIST){
    for(int j=1; j<=list_size((list*)i); j++){
      item* y=list_get_n((list*)i,j);
      if(y && y->type==ITEM_VALUE && value_is((value*)y,expected)) return true;
    }
  }
  return false;
}

static bool object_is_device_internal(object* o){
  return property_contains_value(o,"type","device");
}

bool object_is_device(object* o){
  return o && object_property_contains(o, "type", "device");
}

static bool object_is_local_device_internal(object* o){
  return object_is_local(o) && object_is_device_internal(o);
}

bool object_is_local_device(object* o){
  return object_is_local(o) && object_is_device(o);
}

static bool object_is_remote_device_internal(object* o){
  return object_is_remote(o) && object_is_device_internal(o);
}

bool object_is_remote_device(object* o){
  return object_is_remote(o) && object_is_device(o);
}

// ----------------------------------------------------------

static bool object_ensure_owner(object* n, char* operation){
  char* uid=value_string(n->uid);
  char* current_owner = object_get_owner(n);
  if(current_owner) return true;
  char* owner_uid = object_default_owner_uid(n);
  if(!owner_uid){
    log_write("Cannot %s: no default Owner available for object %s\n",
              operation, uid);
    return false;
  }
  if(!object_set_owner(n, owner_uid)){
    log_write("Cannot %s: failed to set Owner %s for object %s\n",
              operation, owner_uid, uid);
    return false;
  }
  return true;
}

object* object_new_from(char* obj_text){
  object* n=object_from_text(obj_text, false);
  if(!n) return 0;
  if(object_is_local(n)){
    if(!object_ensure_owner(n, "create local object")){
      goto err_return;
    }
  }
  char* uid=value_string(n->uid);
  if(onn_get_from_cache(uid)){
    log_write("Attempt to create an object with UID %s that already exists\n", uid);
    goto err_return;
  }
  if(!add_to_cache_and_persist(n)){
    log_write("Cannot create object %s: failed to add it to the ONN cache\n", uid);
    goto err_return;
  }
  return n;

err_return:
  object_free(n);
  return 0;
}

static object* object_new_with_uid(value* uid, char* evaluator, char* type) {
  object* n=new_object(uid, value_new("1"), evaluator, type);
  if(!n) return 0;
  n->devices  = 0;
  n->notifies = list_new();
  return n;
}

static object* new_object(value* uid, value* version, char* evaluator, char* type) {
  object* n=(object*)mem_alloc(sizeof(object));
  if(!n) return 0;
  n->transaction=0;
  n->owner=0;
  n->live=false;
  n->published=false;
  n->sub_of=0;
  n->uid=uid;
  n->version=version? version: value_new("1");
  n->properties=properties_new();
  if(evaluator) n->evaluator=value_new(evaluator);
  if(type) property_edit(n, "type", type, LIST_EDIT_MODE_SET);
  return n;
}

object* object_new_unpublished(char* uid, char* evaluator, char* type) {
  if(onn_get_from_cache(uid)){
    log_write("Attempt to create an object with UID %s that already exists\n", uid);
    return 0;
  }
  value* uid_v = uid? value_new(uid): random_uid(onn_test_uid_prefix);
  if(!uid_v) return 0;
  return object_new_with_uid(uid_v, evaluator, type);
}

bool object_publish(object* n){
  if(!n || n->published || n->transaction || n->live || list_size(n->devices)){
    return false;
  }
  if(!object_ensure_owner(n, "publish")){
    return false;
  }
  char* uid=value_string(n->uid);
  if(!uid || !*uid || onn_get_from_cache(uid)) return false;
  if(!add_to_cache_and_persist(n)) return false;
  for(size_t i=1; i<=list_size(n->notifies); i++)
    set_to_notify(list_get_n(n->notifies,i),0,n->uid,0);
  if(n->timer) run_timer(n);
  return true;
}

object* object_new(char* uid, char* evaluator, char* type) {
  object* n=object_new_unpublished(uid,evaluator,type);
  if(!n) return 0;
  if(!object_publish(n)){
    object_free(n);
    return 0;
  }
  return n;
}

/* Construction is explicit and one-way. Restored and remote objects are
   marked live by their respective publication paths below. */
bool object_activate_with_data(object* n, void* data){
  if(!n || n->transaction || !n->published) return false;
  n->live=true;
  if(n->evaluator) set_to_notify(n->uid,data,0,0);
  return true;
}

bool object_activate(object* n){
  return object_activate_with_data(n,0);
}

bool object_is_live(object* n){
  return n && n->live;
}

void log_syntax_fl(char* fi, int li, char* t, char* p){
  size_t textlen=strlen(t);
  size_t offset=(size_t)(p-t);
  if(offset>textlen) offset=textlen;

  char before[5]={0};
  char current[5]={0};
  char after[5]={0};

  size_t before_len=offset<4? offset: 4;
  size_t current_len=textlen-offset;
  if(current_len>4) current_len=4;
  if(before_len) memcpy(before, t+offset-before_len, before_len);
  if(current_len) memcpy(current, t+offset, current_len);

  size_t after_start=offset+before_len;
  if(after_start>textlen) after_start=textlen;
  size_t after_len=textlen-after_start;
  if(after_len>4) after_len=4;
  if(after_len) memcpy(after, t+after_start, after_len);

  log_write("%s:%d %.8s..%s>>%s<<%s\n", fi,li, t, before, current, after);
}

#define log_syntax(t,p) log_syntax_fl(__FILE__,__LINE__, t,p)

static object* object_from_parts(value* uid,
                                 value* version,
                                 value* owner,
                                 char*  devices,
                                 char*  notifies,
                                 value* evaluator,
                                 value* cache,
                                 value* persist,
                                 value* timer,
                                 value* sub_of){

  object* n=new_object(uid, version, 0, 0);
  n->owner=owner;

  if(devices)   n->devices  = list_vals_new_from(devices);
  ;             n->notifies = list_vals_new_from(notifies);
  if(evaluator) n->evaluator=evaluator;
  if(sub_of)    n->sub_of=sub_of;
  if(cache)     n->cache=cache;
  if(persist)   n->persist=persist;
  if(timer)   { n->timer=timer; run_timer(n); }

  return n;
}

static object* object_from_text_internal(char* obj_text, bool need_uid_ver, bool local_metadata){

  object* n=0;
  bool    failed=false;
  bool    owned=false;

  value* uid=0;
  value* version=0;
  value* owner=0;
  char*  devices=0;
  char*  notifies=0;
  value* evaluator=0;
  value* cache=0;
  value* persist=0;
  value* timer=0;
  value* sub_of=0;

  // REVISIT: presumably to allow read-only strings, but seems expensive and risky
  size_t m=strlen(obj_text)+1; char t[m]; memcpy(t, obj_text, m);
  char* p=t;

  char* key=0; char* val=0;
  #define FREE_BREAK_1 { log_syntax(t,p); mem_freestr(key); mem_freestr(val); object_free(n); n=0; failed=true; break; }
  while(true){

    key=get_key(&p); if(!key) break; if(!*key) FREE_BREAK_1;
    val=get_val(&p); if(!val     ||     !*val) FREE_BREAK_1;

    if(!strcmp(key,"UID")) uid=value_new(val);
    else
    if(!strcmp(key,"Ver")) version=value_new(val);
    else
    if(!strcmp(key,"Owner")) owner=value_new(val);
    else
    if(!strcmp(key,"Devices") && !devices) devices=mem_strdup(val);
    else
    if(!strcmp(key,"Notify") && !notifies) notifies=mem_strdup(val);
    else
    if(!strcmp(key,"Eval")) evaluator=value_new(val);
    else
    if(!strcmp(key,"Cache")) cache=value_new(val);
    else
    if(!strcmp(key,"Persist")) persist=value_new(val);
    else
    if(!strcmp(key,"Timer")) timer=value_new(val);
    else
    if(!strcmp(key,"Sub-Of") && local_metadata) sub_of=value_new(val);
    else
    if(!isupper((unsigned char)(*key))){
      if(!n){
        if(need_uid_ver && (!uid || !version)) FREE_BREAK_1;
        if(!uid) uid=random_uid(onn_test_uid_prefix);
        n=object_from_parts(uid, version, owner, devices, notifies, evaluator, cache, persist, timer, sub_of);
        owned=true;
      }
      if(!n){ log_write("Can't build object: %s\n", uid? value_string(uid): "no uid"); return 0; }
      if(!property_edit(n, key, val, LIST_EDIT_MODE_SET)) FREE_BREAK_1;
    }
    mem_freestr(key); key=0;
    mem_freestr(val); val=0;
  }
  if(!n && !failed && uid && (version || !need_uid_ver)){
    n=object_from_parts(uid, version, owner, devices, notifies, evaluator, cache, persist, timer, sub_of);
    owned=true;
  }
  if(n && list_size(n->devices)) n->live=true;
  if(!owned){
    value_free(uid); value_free(version); value_free(owner); value_free(evaluator); value_free(cache); value_free(persist); value_free(timer); value_free(sub_of);
  }
  mem_freestr(devices);
  mem_freestr(notifies);
  return n;
}

object* object_from_text(char* obj_text, bool need_uid_ver){
  return object_from_text_internal(obj_text,need_uid_ver,false);
}

observe observe_from_text(char* u){

  char* o=u;
  while(*u > ' ') u++;
  if(!*u) return (observe){0,0};
  *u=0;
  if(strcmp(o, "OBS:")) return (observe){0,0};
  *u=' ';
  u++;

  char* uid=u;
  while(*u > ' ') u++;
  if(!*u) return (observe){0,0};
  *u=0;
  if(!strlen(uid)) return (observe){0,0};
  uid=mem_strdup(uid);
  *u=' ';
  u++;

  char* dvp=u;
  while(*u > ' ') u++;
  if(!*u){ mem_freestr(uid); return (observe){0,0}; }
  *u=0;
  if(strcmp(dvp, "Devices:")){ mem_freestr(uid); return (observe){0,0}; }
  *u=' ';
  u++;

  char* dev=u;
  while(*u > ' ') u++;
  *u=0;
  if(!strlen(dev)){ mem_freestr(uid); return (observe){0,0}; }
  dev=mem_strdup(dev);

  if(object_property_is(onn_device_object, "UID", dev)){
    mem_freestr(uid); mem_freestr(dev);
    return (observe){0,0};
  }

  return (observe){ uid, dev };
}

object* new_shell(value* uid){
  object* n=(object*)mem_alloc(sizeof(object));
  n->transaction=0;
  n->published=false;
  n->uid=uid;
  n->version=value_new("0");
  n->sub_of=0;
  n->owner=0;
  n->devices  = list_vals_new_from("shell");
  n->live=true;
  n->notifies = list_new();
  n->properties=properties_new();
  return n;
}

void object_free(object* o) {
  if(!o) return;
  value_free(o->uid);
  value_free(o->version);
  value_free(o->owner);
  list_free(o->devices, true);
  list_free(o->notifies, true);
  properties_free(o->properties, true);
  value_free(o->alerted);
  value_free(o->sub_of);
  value_free(o->evaluator);
  value_free(o->cache);
  value_free(o->persist);
  value_free(o->timer);
  mem_free(o);
}

char* get_key(char** sp) {
  unsigned char** p=(unsigned char**)sp;
  while(isspace(**p)) (*p)++;
  if(!**p) return 0;
  char* s=strchr(*p, ' ');
  char* c=strstr(*p, ": ");
  if(s<c || !c) return 0;
  (*c)=0;
  char* r=mem_strdup(*p);
  (*c)=':';
  (*p)=c+1;
  return r;
}

char* get_val(char** sp) {
  unsigned char** p=(unsigned char**)sp;
  while(isspace(**p)) (*p)++;
  if(!**p) return 0;
  char* c=strstr(*p, ": ");
  while(c && c>(char*)*p && *(c-1)=='\\') c=strstr(c+1, ": ");
  char* r=0;
  if(!c){
    unsigned char* s=strrchr(*p, 0);
    do s--; while(isspace(*s)); s++;
    (*s)=0;
    r=mem_strdup(*p);
    (*p)+=strlen(*p);
  }
  else{
    (*c)=0;
    unsigned char* s=strrchr(*p, ' ');
    if(!s){ (*c)=':'; return 0; }
    do s--; while(isspace(*s)); s++;
    (*c)=':';
    (*s)=0;
    r=mem_strdup(*p);
    (*s)=' ';
    (*p)=s+1;
  }
  uint16_t y=0;
  for(uint16_t x=0; x<strlen(r); x++){
    if(r[x]=='\\') continue;
    if(y!=x) r[y]=r[x];
    y++;
  }
  r[y]=0;
  return r;
}

static bool object_set_owner(object* n, char* owner_uid){
  if(!n || n->transaction || !is_uid(owner_uid) || !object_is_local(n)) return false;

  if(n->owner) return value_is(n->owner, owner_uid);

  value* owner = value_new(owner_uid);
  if(!owner) return false;

  n->owner=owner;
  if(n->published) persistence_save(n, true);

  return true;
}

char* object_get_owner(object* n){
  char* owner_uid=value_string(n? n->owner: 0);
  return is_uid(owner_uid)? owner_uid: 0;
}

static char* object_default_owner_uid(object* n){
  if(n && n->sub_of){
    object* parent = onn_get_from_cache(value_string(n->sub_of));
    return object_get_owner(parent);
  }
  if(onn_device_object){
    return value_string(onn_device_object->uid);
  }
  if(object_is_device_internal(n)){
    return value_string(n->uid);
  }
  return 0;
}

void object_set_evaluator(object* n, char* evaluator) {
  if(!n || n->transaction) return;
  if(!value_swap_or_clear(&n->evaluator, (evaluator && *evaluator)? evaluator: 0)) return;
  if(n->published) persistence_save(n, true);
}

bool object_set_sub_of(object* n, char* parent_uid){
  if(!n || n->transaction || !is_uid(parent_uid) || !object_is_local(n) || n->evaluator){
    return false;
  }
  object* parent = onn_get_from_cache(parent_uid);
  if(!parent || !object_is_local(parent) || !parent->evaluator){
    return false;
  }
  char* parent_owner = object_get_owner(parent);
  if(!object_set_owner(n, parent_owner)){
    return false;
  }
  if(n->sub_of){
    return value_is(n->sub_of, parent_uid);
  }
  if(!value_swap_or_clear(&n->sub_of, parent_uid)){
    return false;
  }
  if(n->published){
    persistence_save(n, true);
  }
  return true;
}

char* object_get_sub_of(object* n){
  return value_string(n? n->sub_of: 0);
}

// ------------------------------------------------------

void object_set_cache(object* n, char* cache) {
  if(!n || n->transaction) return;
  if(!value_swap_or_clear(&n->cache, (cache && *cache)? cache: 0)) return;
  if(n->published) persistence_save(n, true);
}

char* object_get_cache(object* n) {
  return value_string(n->cache);
}

void object_set_persist(object* n, char* persist){
  if(!n || n->transaction) return;
  if(!value_swap_or_clear(&n->persist, (persist && *persist)? persist: 0)) return;
  if(!n->published) return;
  if(n->persist) persistence_write_now(n);
  else           persistence_save(n, true);
}

char* object_get_persist(object* n){
  return value_string(n->persist);
}

// ------------------------------------------------------
































// ---------------------------------------------------------------------------------


static void run_timer(object* n){
  char* e; uint32_t tm=strtol(value_string(n->timer),&e,10);
  if(!*e) set_to_notify(n->uid, 0, 0, time_ms()+tm);
}



// ----------------------------------------------

void device_init() {
  onn_set_evaluators("eval_device", evaluate_device_logic, 0);
  if(onn_device_object) return;
  value* uid_v = random_device_uid(onn_test_uid_prefix);
  onn_device_object=object_new_with_uid(uid_v, "eval_device", "device");
  if(onn_device_object && !object_publish(onn_device_object)){
    object_free(onn_device_object);
    onn_device_object=0;
  }
  if(onn_device_object) object_set_cache(onn_device_object, "keep-active");
}

// ----------------------------------------------







// ------------------------------------------------------








/* These helpers operate on one direct property key. They preserve values as
   interned items and never serialise property contents to text and parse them again. */





/* Copy the source property value or list to a direct destination property.
   The copied item owns its own references and independent list storage. */

/* Set a direct property from an array of values. Zero values deletes the
   property; one value is stored as a value; multiple values as a list.
   Identical property contents succeed without changing insertion order or Ver. */

/* Compare property contents by position. An unindexed value and its :1 path
   resolve to the same value; two absent properties also compare equal. */


object_edit_result property_edit(object* n, char* key, char* val, uint8_t mode){

  if(mode==LIST_EDIT_MODE_SET){
    item* previous=(item*)properties_get(n->properties, key);
    if(!(strchr(val, ' ') || strchr(val, '\n'))){
      if(previous && previous->type==ITEM_VALUE &&
         value_is((value*)previous, val)) return OBJECT_EDIT_UNCHANGED;

      value* replacement=value_new(val);
      if(!replacement) return OBJECT_EDIT_FAILED;
      if(!properties_set(n->properties, key, replacement)){
        value_free(replacement);
        return OBJECT_EDIT_FAILED;
      }
      item_free(previous);
      return OBJECT_EDIT_CHANGED;
    }

    list* replacement=list_vals_new_from(val);
    if(!replacement) return OBJECT_EDIT_FAILED;
    if(previous && previous->type==ITEM_LIST &&
       list_vals_equal((list*)previous, replacement)){
      list_free(replacement, true);
      return OBJECT_EDIT_UNCHANGED;
    }
    if(!properties_set(n->properties, key, replacement)){
      list_free(replacement, true);
      return OBJECT_EDIT_FAILED;
    }
    item_free(previous);
    return OBJECT_EDIT_CHANGED;
  }

  if(mode==LIST_EDIT_MODE_DELETE){
    if(!val || !*val){
      item* i=(item*)properties_del(n->properties, key);
      item_free(i);
      return i? OBJECT_EDIT_CHANGED: OBJECT_EDIT_UNCHANGED;
    }
    item* i=(item*)properties_get(n->properties, key);
    if(!i) return OBJECT_EDIT_UNCHANGED;
    switch(i->type){
      case ITEM_VALUE: {
        if(!value_is((value*)i,val)) return OBJECT_EDIT_UNCHANGED;
        item_free(properties_del(n->properties, key));
        return OBJECT_EDIT_CHANGED;
      }
      case ITEM_LIST: {
        bool deleted=list_vals_set_del((list*)i,val);
        return deleted? OBJECT_EDIT_CHANGED: OBJECT_EDIT_UNCHANGED;
      }
      case ITEM_PROPERTIES:
        return OBJECT_EDIT_FAILED; // REVISIT
    }
    return OBJECT_EDIT_FAILED;
  }

  if(strchr(val, ' ') || strchr(val, '\n')) return OBJECT_EDIT_FAILED;

  item* previous=(item*)properties_get(n->properties, key);
  if(!previous){
    value* replacement=value_new(val);
    if(!replacement) return OBJECT_EDIT_FAILED;
    if(!properties_set(n->properties, key, replacement)){
      value_free(replacement);
      return OBJECT_EDIT_FAILED;
    }
    return OBJECT_EDIT_CHANGED;
  }

  switch(previous->type){
    case ITEM_VALUE: {
      list* replacement=list_new();
      value* added=value_new(val);
      if(!replacement || !added){
        list_free(replacement, false);
        value_free(added);
        return OBJECT_EDIT_FAILED;
      }

      bool ok=false;
      switch(mode){
        case LIST_EDIT_MODE_PREPEND:
          ok=list_add(replacement, added);
          if(ok) ok=list_add(replacement, previous);
          break;
        case LIST_EDIT_MODE_APPEND:
          ok=list_add(replacement, previous);
          if(ok) ok=list_add(replacement, added);
          break;
      }
      if(!ok){
        list_free(replacement, false);
        value_free(added);
        return OBJECT_EDIT_FAILED;
      }
      if(!properties_set(n->properties, key, replacement)){
        list_free(replacement, false);
        value_free(added);
        return OBJECT_EDIT_FAILED;
      }
      /* The old value and new value are now both owned by the list. */
      return OBJECT_EDIT_CHANGED;
    }
    case ITEM_LIST: {
      list* l=(list*)previous;
      value* added=value_new(val);
      if(!added) return OBJECT_EDIT_FAILED;
      bool ok=false;
      switch(mode){
        case LIST_EDIT_MODE_PREPEND:
          ok=list_ins_n(l,1,added);
          break;
        case LIST_EDIT_MODE_APPEND:
          ok=list_add(l,added);
          break;
      }
      if(!ok){
        value_free(added);
        return OBJECT_EDIT_FAILED;
      }
      return OBJECT_EDIT_CHANGED;
    }
    case ITEM_PROPERTIES:
      return OBJECT_EDIT_FAILED;
  }
  return OBJECT_EDIT_FAILED;
}


// ------------------------------------------------------




// ------------------------------------------------------









/* Report only ONN notifications ready for dispatch. The public onn_loop()
   return value also includes unrelated keep-awake requests from persistence,
   ONP and logging, so it cannot be used to detect evaluator-queue quiescence.
   Deadlines in the future are deliberately not considered pending work. */








/* Transaction equality includes property insertion order. The ordinary
   properties_equal() API deliberately ignores it, but ONN serialisation and
   indexed property access preserve it. */
static bool properties_same_order(properties* left, properties* right);














// ------------------------------------------------------

#define BUFCHK if(ln>=s){ \
  *(b+s-1) = 0; \
  log_write("!! object_to_text truncating !! [%s]\n", b); \
  return b; \
}

char* object_to_text(object* n, char* b, uint16_t s, int target) {

  if(!n){ *b = '0'; *(b+1)=0; return b; }

  int ln=0;

  // UID, Ver, Cache must be first in that order
  ln+=snprintf(b+ln, s-ln, "UID: %s", value_string(n->uid)); BUFCHK
  ln+=snprintf(b+ln, s-ln, " Ver: %s", value_string(n->version)); BUFCHK

  if(n->cache && target!=OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Cache: %s", value_string(n->cache)); BUFCHK
  }

  if(n->owner){
    ln+=snprintf(b+ln, s-ln, " Owner: %s", value_string(n->owner)); BUFCHK
  }

  if(n->persist && target!=OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Persist: %s", value_string(n->persist)); BUFCHK
  }

  if(n->sub_of && target!=OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Sub-Of: %s", value_string(n->sub_of)); BUFCHK
  }

  if(target==OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Devices: %s", value_string(onn_device_object->uid)); BUFCHK
  }

  if(n->devices && list_size(n->devices) && target!=OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Devices: %s", value_string(list_get_n(n->devices, 1))); BUFCHK
  } // REVISIT list_to_text()

  if(n->evaluator && target!=OBJECT_TO_TEXT_NETWORK){
    ln+=snprintf(b+ln, s-ln, " Eval: %s", value_string(n->evaluator)); BUFCHK
  }

  int j;
  for(j=1; j<=list_size(n->notifies); j++){
    if(j==1){ ln+=snprintf(b+ln, s-ln, " Notify:"); BUFCHK }
    ln+=snprintf(b+ln, s-ln, " "); BUFCHK
    ln+=strlen(value_to_text(list_get_n(n->notifies,j), b+ln, s-ln)); BUFCHK
  } // REVISIT list_to_text()

  if(n->alerted && target==OBJECT_TO_TEXT_LOG){
    ln+=snprintf(b+ln, s-ln, " Alerted: %s", value_string(n->alerted)); BUFCHK
  }

  if(n->timer){
    if((target==OBJECT_TO_TEXT_LOG) ||
       (value_is(n->cache, "keep-active") && !value_is(n->timer, "0"))){
      ln+=snprintf(b+ln, s-ln, " Timer: %s", value_string(n->timer)); BUFCHK
      // get absolute (Unix epoch) timeout from to_notify land:
      // get_to_notify_timeout_es(n->uid);
      // call it Timeout: ... and obvs parse and subtract time_es()
    }
  }

  properties* p=n->properties;
  for(j=1; j<=properties_size(p); j++){
    ln+=snprintf(b+ln, s-ln, " "); BUFCHK
    ln+=snprintf(b+ln, s-ln, "%s", properties_key_n(p,j)); BUFCHK
    ln+=snprintf(b+ln, s-ln, ": "); BUFCHK
    uint16_t item_len = strlen(item_to_text(properties_get_n(p,j), b+ln, s-ln));
    if(item_len == 0) ln = s; BUFCHK
    ln+=item_len;
  }

  return b;
}

char* object_uid_to_text(char* uid, char* b, uint16_t s, int style){
  return object_to_text(onn_get_from_cache(uid), b, s, style);
}

char* observe_uid_to_text(char* uid, char* b, uint16_t s){
  char* deviceuid = object_property(onn_device_object, "UID");
  snprintf(b, s, "OBS: %s Devices: %s", uid, deviceuid);
  return b;
}

static char obj_text[MAX_OBJ_TEXT_LEN];

void object_log(object* o) {
  log_write("{ %s }\n", object_to_text(o,obj_text,MAX_OBJ_TEXT_LEN,OBJECT_TO_TEXT_LOG));
}

// -----------------------------------------------------------------------

static volatile bool initialised=false;

void onn_init() {

  if(initialised) return;

  log_write("Initialising ONN...\n");

  onn_notification_init();

  persistence_init();
  device_init();
  onp_init();

  initialised=true;
}

#define NO_LOG_ONN_LOOP // DO_LOG_ONN_LOOP

bool onn_loop() {

  if(in_interrupt_context()){
    log_write("onn_loop called in interrupt context\n");
    return true;
  }

  irq_callbacks_loop();

  bool lka=false, pka=false, oka=false, eka=false;

#if defined(DO_LOG_ONN_LOOP)
  uint32_t zt=time_ms();
#endif

  lka = log_loop();

#if defined(DO_LOG_ONN_LOOP)
  uint32_t lt=time_ms();
#endif

  pka = persistence_loop();

#if defined(DO_LOG_ONN_LOOP)
  uint32_t pt=time_ms();
#endif

  oka = onp_loop();

#if defined(DO_LOG_ONN_LOOP)
  uint32_t ot=time_ms();
#endif

  eka = run_any_evaluators();

#if defined(DO_LOG_ONN_LOOP)
  uint32_t et=time_ms();
#endif

#if defined(DO_LOG_ONN_LOOP)
  log_write("l=%ld p=%ld o=%ld e=%ld\n", lt-zt, pt-lt, ot-pt, et-ot);
  if(lka) log_write("keep awake by log_loop\n");
  if(pka) log_write("keep awake by persistence_loop\n");
  if(oka) log_write("keep awake by onp_loop\n");
  if(eka) log_write("keep awake by run_any_evaluators\n");
#endif

  return lka||pka||oka||eka;
}

static properties* objects_cache=0;

static bool add_to_cache(object* n) {
  if(!n || !n->uid) return false;
  if(!objects_cache) objects_cache=properties_new();
  if(!properties_set(objects_cache, value_string(n->uid), n)){
    log_flash(1,0,0);
    log_write(n->uid? "No more room for objects!! %s\n": "No UID!! %s\n",
              object_to_text(n, obj_text, MAX_OBJ_TEXT_LEN, OBJECT_TO_TEXT_LOG));
    return false;
  }
  n->published=true;
  return true;
}

void onn_clear_cache(){
  onn_persist_flush();
  properties_clear(objects_cache, false);
}

object* onn_get_from_cache(char* uid) {

  if(!uid || !(*uid)) return 0;

  object* o=properties_get(objects_cache, uid);
  if(o) return o;

  if(!persistence_get(uid, obj_text, MAX_OBJ_TEXT_LEN)) return 0;

  o=object_from_text_internal(obj_text, true, true);
  if(o && object_is_local(o) && !object_get_owner(o)) {
    log_write("persisted local object %s has no valid Owner\n", uid);
    object_free(o);
    return 0;
  }
  if(!o || !add_to_cache(o)){
    object_free(o);
    return 0;
  }
  if(object_is_local(o)){
    int32_t every=persist_every(o);
    if(every && value_swap(&o->version, value_inc(o->version, every))){
      persistence_write_now(o);
    }
    object_activate(o);
  }
  return o;
}

object* onn_test_get_object(char* uid){
  return onn_get_from_cache(uid);
}

object* onn_local_root(bool make_if_none){
  object* local_root = onn_get_from_cache(ONN_LOCAL_ROOT_UID);
  if(!local_root && make_if_none){
    local_root = object_new(ONN_LOCAL_ROOT_UID, 0, "local-root");
  }
  return local_root;
}

bool add_to_cache_and_persist(object* n) {
  if(!add_to_cache(n)) return false;
  persistence_save(n, true);
  return true;
}

void onn_show_cache() {
  log_write("+-----------cache dump------------\n");
  for(int n=1; n<=properties_size(objects_cache); n++){
    object* o=properties_get_n(objects_cache,n);
    log_write("| %s\n", object_to_text(o,obj_text,MAX_OBJ_TEXT_LEN,OBJECT_TO_TEXT_LOG));
  }
  log_write("+---------------------------------\n");
}

// currently only exists to give some testability of persistence
// but still leaves database as text serialisations
void onn_un_cache(char* uid) {
  onn_persist_flush();
  remove_to_notify(uid);
  object_free(properties_del(objects_cache, uid));
}




typedef struct {
  onn_evaluator evaluator;
  void* data;
} evaluator_transaction_context;




// -----------------------------------------------------------------------

static properties* objects_to_save=0;

static database_storage* ds = 0;

static bool persistence_storage_is_null(void){
  return ds && ds->storage_type && !strcmp(ds->storage_type, "null");
}

static bool persistence_mounted(void){
  return ds && ds->st;
}

extern database_storage* database_storage_new(uint16_t sector_size, uint16_t sector_count);

// flush-only buffer. obj_text (load/log) is a different buffer, so nothing that runs while
// we are flushing can scribble on what we are about to write.
static char persist_buf[MAX_OBJ_TEXT_LEN];

static void keep_active_cb(const char* uid, void* ctx){
  log_write("keep_active: %s\n", uid);
  object* o=onn_get_from_cache((char*)uid);
  if(!o){ log_write("keep_active: could not load %s\n", uid); return; }
  if(object_is_local_device_internal(o)) {
    onn_device_object = o;
  }
  set_to_notify(o->uid, 0, 0, 0);
}

static void persistence_init(){

  ds = database_storage_new(onn_database_storage_sector_size, onn_database_storage_sector_count);
  if(!ds){ log_write("no database storage!\n"); return; }

  /* The null backend is intentional: don't mount a zero-geometry database. */
  if(persistence_storage_is_null()) return;

  objects_to_save=properties_new();

  int rc = database_init(ds, onn_test_clear_db);
  if(rc) log_write("database_init: %s\n", database_strerror(rc));

  database_keep_actives(ds, keep_active_cb, 0);
}

void onn_persist_reload(){
  if(!ds || persistence_storage_is_null()) return;
  database_free(ds);
  int rc = database_init(ds, false);
  if(rc) log_write("database_init: %s\n", database_strerror(rc));
  database_keep_actives(ds, keep_active_cb, 0);
}

void onn_persist_wipe(){
  if(persistence_mounted()) database_wipe(ds);
}

void onn_persist_show(){
  if(persistence_mounted()){
    database_show(ds);
    database_dump(ds);
  }
}

char* onn_persist_type(){
  return ds? ds->storage_type: "no storage";
}

static bool persistence_get(char* uid, char* buf, uint16_t size){
  *buf=0;
  if(!persistence_mounted()) return false;
  int rc = database_get(ds, uid, (uint8_t*)buf, size);
  if(rc > 0) return true;
  if(rc != DB_ERR_NOT_FOUND) log_write("persistence_get %s: %s\n", uid, database_strerror(rc));
  *buf=0;
  return false;
}

static uint64_t lasttime=0;

#define FLUSH_RATE_MS 577

static bool persistence_loop() {

  if(!objects_to_save || !persistence_mounted()) return false;
  uint64_t curtime = time_ms();
  if(curtime - lasttime >= FLUSH_RATE_MS){
    onn_persist_flush();
    lasttime = curtime;
  }
  return false;
}

static int32_t persist_every(object* o) {
  char* p=object_get_persist(o);
  if(!p) return 0;
  char* end=0;
  long n=strtol(p, &end, 10);
  return (end!=p && !*end && n>0 && n<=INT32_MAX)? (int32_t)n: 0;
}

static void persistence_mark_dirty(char* uid) {
  if(properties_get(objects_to_save, uid)) return;       // already dirty
  if(!properties_set(objects_to_save, uid, uid)){
    log_write("onn_persist: dirty list full, %s will NOT be saved\n", uid);
  }
}

void persistence_save(object* o, bool saving_metadata) {

  if(!objects_to_save || !persistence_mounted() || !o) return;

  int32_t every=persist_every(o);
  bool at_step=every && !(value_int32(o->version) % every);

  if(every && !at_step && !saving_metadata) return;

  if(at_step || value_is(o->persist, "sync")) persistence_write_now(o);
  else persistence_mark_dirty(value_string(o->uid));
}

#define NO_LOG_FLUSH_TIME_AND_ERASES // DO_LOG_FLUSH_TIME_AND_ERASES

// Writes every dirty object. An object leaves the dirty list only once the database has
// accepted it. Transient errors (full, I/O) leave it dirty to be retried next time round.
void onn_persist_flush() {

  if(!objects_to_save || !persistence_mounted()) return;

  uint16_t num_to_save = properties_size(objects_to_save);

  if(num_to_save==0) return;

#ifdef DO_LOG_FLUSH_TIME_AND_ERASES
  uint64_t       tb = time_ms();
  database_stats sb;
  database_get_stats(ds, &sb);
#endif

  persistence_flush();

#ifdef DO_LOG_FLUSH_TIME_AND_ERASES
  uint64_t       ta = time_ms();
  database_stats sa;
  database_get_stats(ds, &sa);

  log_write("flush: %d ms, %d erases\n", (int)(ta - tb), (int)(sa.erases - sb.erases));
#endif
}

static int last_persist_err = DB_OK;

static int persistence_write(object* o) {

  object_to_text(o, persist_buf, MAX_OBJ_TEXT_LEN, OBJECT_TO_TEXT_PERSIST);
  size_t len=strlen(persist_buf);
  if(len >= MAX_OBJ_TEXT_LEN-1) return DB_ERR_TOO_BIG;   // object_to_text truncates silently

  uint8_t flags=value_is(o->cache, "keep-active")? DB_FLAG_KEEP_ACTIVE: 0;

  return database_put(ds, value_string(o->uid), (uint32_t)value_int32(o->version), flags,
                      (uint8_t*)persist_buf, (uint16_t)(len+1));
}

static void persistence_write_now(object* o) {
  if(!objects_to_save || !persistence_mounted()) return;
  char* uid=value_string(o->uid);
  int rc=persistence_write(o);
  if(rc==DB_OK){ properties_del(objects_to_save, uid); return; }
  log_write("onn_persist: %s not saved now (%s)\n", uid, database_strerror(rc));
  persistence_mark_dirty(uid);
}

bool onn_test_is_dirty(char* uid){
  return objects_to_save && properties_get(objects_to_save, uid);
}

static void persistence_flush() {

  // walk backwards so removing an entry never disturbs the ones still to visit
  for(int j=properties_size(objects_to_save); j>=1; j--){

    char uid[MAX_UID_LEN];
    char* key=properties_key_n(objects_to_save, j);
    if(!key) continue;
    mem_strncpy(uid, key, MAX_UID_LEN);

    object* o=properties_get(objects_cache, uid);      // not onn_get_from_cache: never resurrect a stale copy
    if(!o){
      log_write("onn_persist: %s was dirty but is not cached, dropped\n", uid);
      properties_del(objects_to_save, uid);
      continue;
    }

    int rc=persistence_write(o);
    if(rc==DB_OK){
      properties_del(objects_to_save, uid);
      last_persist_err=DB_OK;
      continue;
    }
    if(rc==DB_ERR_TOO_BIG || rc==DB_ERR_BAD_ARG){       // will never succeed: don't retry forever
      log_write("onn_persist: %s NOT SAVED: %s\n", uid, database_strerror(rc));
      properties_del(objects_to_save, uid);
      continue;
    }
    if(rc!=last_persist_err){                           // log changes only: this retries every second
      log_write("onn_persist: %s not saved (%s), will retry\n", uid, database_strerror(rc));
      last_persist_err=rc;
    }
    return;
  }
}

// -----------------------------------------------------------------------

void onn_recv_observe(observe obs){
  object* o=find_object(obs.uid, obs.dev, true);
  if(o && !object_is_shell(o)) onp_send_object(obs.uid, obs.dev);
  mem_freestr(obs.uid);
  mem_freestr(obs.dev);
  // REVISIT: and call the evaluator! fetching from ONP should run evaluator for
  // freshness as well as returning current state
}

void onn_recv_object(object* n) {
  if(!n) return;
  n->live=true; // network-received objects are replicas, never construction drafts
  object* o=onn_get_from_cache(value_string(n->uid));
  if(!o){
    if(!add_to_cache(n)){ object_free(n); return; }
    o=n;
  }
  else{
    if(value_equal(o->version, n->version) || value_num_greater(o->version, n->version)){
#ifdef LOG_VER_TEST
      log_write("Ver %s <= %s\n", value_string(n->uid), value_string(n->version));
#endif
      object_free(n);
      return;
    }
    /* Prepare both metadata merges before accepting the newer version or
       properties. A partial allocation failure must not advance the version:
       the sender can then retransmit the same object and we can retry cleanly. */
    list* merged_devices=o->devices? list_vals_copy(o->devices): list_new();
    list* merged_notifies=o->notifies? list_vals_copy(o->notifies): list_new();
    if(merged_devices) (void)list_vals_set_del(merged_devices,"shell");
    if(!merged_devices || !merged_notifies ||
       !list_vals_set_add_all(merged_devices,n->devices) ||
       !list_vals_set_add_all(merged_notifies,n->notifies)){
      list_free(merged_devices,true);
      list_free(merged_notifies,true);
      log_write("could not merge remote metadata for %s; retaining previous version\n",
                value_string(o->uid));
      object_free(n);
      return;
    }

    #define ITEM_SWAP(o,n,i) item_free(o->i); o->i = n->i; n->i = 0;
    ITEM_SWAP(o,n,version);
    ITEM_SWAP(o,n,owner);
    ITEM_SWAP(o,n,properties);

    list_free(o->devices,true);
    o->devices=merged_devices;
    list_free(o->notifies,true);
    o->notifies=merged_notifies;

    object_free(n);
  }
  o->live=true;
  if(object_is_remote_device_internal(o)){
    add_notify(o, value_string(onn_device_object->uid));
    add_notify(onn_device_object, value_string(o->uid));
  }
  save_and_notify(o);
}

// -----------------------------------------------------------------------

