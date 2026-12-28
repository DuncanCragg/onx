
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <sys/stat.h>

#if defined(ESP_PLATFORM)
#include <esp_attr.h>
#define ONN_TIMER_IRAM_ATTR IRAM_ATTR
#else
#define ONN_TIMER_IRAM_ATTR
#endif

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

// ---------------------------------------------------------------------------------

#define LIST_EDIT_MODE_SET     1
#define LIST_EDIT_MODE_PREPEND 2
#define LIST_EDIT_MODE_APPEND  3
#define LIST_EDIT_MODE_DELETE  4

#define TRANSACTION_TIMER_SET  1
#define TRANSACTION_TIMER_ZERO 2
#define TRANSACTION_TIMER_STOP 3

typedef struct staged_object staged_object;
typedef struct transaction_context transaction_context;

static char*   get_key(char** p);
static char*   get_val(char** p);
static bool    add_to_cache(object* n);
static bool    add_to_cache_and_persist(object* n);
static object* find_object(char* uid, char* nuid, bool notify);
static item*   property_item(object* n, char* path, object* t, bool notify);
static item*   nested_property_item(object* n, char* path, object* t, bool notify);
static object_edit_result object_property_edit(object* n, char* path, char* val, uint8_t mode);
static object_edit_result nested_property_edit(object* n, char* path, uint16_t index, char* val, uint8_t mode);
static object_edit_result property_edit(object* n, char* key, char* val, uint8_t mode);
static bool    transaction_metadata_path(char* path);
static bool    object_mutation_allowed(object* n);
static void    transaction_staged_object_observe(object* working,char* notifyuid);
static size_t  property_value_count(item* i);
static staged_object* staged_object_find(transaction_context* context, char* uid);
static object* find_staged_transaction_object(char* uid);
static bool object_transaction_is_active(object* target);
static transaction_context* active_evaluator_transaction(void);
static bool transaction_staged_objects_prepare(object* owner, transaction_context* context);
static void transaction_staged_objects_commit(object* owner, transaction_context* context);
static void transaction_staged_objects_discard(staged_object* staged);

static bool    add_notify(object* o, char* notifyuid);
static bool    rem_notify(object* o, char* notifyuid);
static void    save_and_notify(object* n);
static void    show_notifies(object* o);
static object* object_new_with_uid(value* uid, char* evaluator, char* is);
static object* new_object(value* uid, value* version, char* evaluator, char* is);
static object* new_shell(value* uid);
static object* object_from_text_internal(char* obj_text, bool need_uid_ver, bool local_metadata);
static void    run_evaluators(object* o, void* data, value* alerted, bool timedout);
static bool    run_any_evaluators();
static void    set_to_notify(value* uid, void* data, value* alerted, uint64_t timeout);
static bool    clear_to_notify(value* rem_uid, void* data, value* alerted, uint64_t timeout);
static void    run_timer(object* n);

static void    persistence_init();
static void    persistence_save(object* o, bool saving_metadata);
static bool    persistence_get(char* uid, char* buf, uint16_t size);
static bool    persistence_loop();
static void    persistence_flush();

static void    device_init();

// ---------------------------------

struct transaction_context {
  uint8_t   timer_action;
  uint32_t  timer_revision;
  bool      timer_expired;
  list*     notify_actions;
  staged_object* staged_objects;
  uint64_t staged_revision;
};

struct staged_object {
  object* target;
  object* working;
  transaction_context context;
  bool properties_changed;
  bool notifies_changed;
  bool timer_changed;
  bool save_and_notify;
  bool added_to_cache;
  staged_object* next;
};

typedef struct object {
  // --------- on-wire props ---------
  value*      uid;
  value*      version;
  list*       devices;
  list*       notifies;
  properties* properties;
  // --------- local props ---------
  bool        live; // local lifecycle state; never serialised
  bool        published;
  value*      sub_of;
  value*      evaluator;
  value*      alerted;
  value*      cache;
  value*      persist;
  value*      timer;
  transaction_context* transaction; // borrowed stack context on transaction shadows
} object;

typedef struct evaluator_run {
  object* target;
  struct evaluator_run* previous;
} evaluator_run;

typedef struct active_transaction {
  object* target;
  object* shadow;
  struct active_transaction* previous;
} active_transaction;

static evaluator_run* active_evaluators=0;
static active_transaction* active_transactions=0;

static transaction_context* active_evaluator_transaction(void){
  if(!active_evaluators) return 0;
  for(active_transaction* run=active_transactions; run; run=run->previous)
    if(run->target && value_equal(run->target->uid,active_evaluators->target->uid))
      return run->shadow? run->shadow->transaction: 0;
  return 0;
}

static bool evaluator_is_running(object* o){
  for(evaluator_run* run=active_evaluators; run; run=run->previous)
    if(run->target==o) return true;
  return false;
}

// ---------------------------------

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

bool object_is_device(object* o){
  return o && object_property_contains(o, "is", "device");
}

bool object_is_local_device(object* o){
  return object_is_local(o) && object_is_device(o);
}

bool object_is_remote_device(object* o){
  return object_is_remote(o) && object_is_device(o);
}

// ----------------------------------------------------------

object* object_new_from(char* obj_text) {
  object* n=object_from_text(obj_text, false);
  if(!n) return 0;
  char* uid=value_string(n->uid);
  if(onn_get_from_cache(uid)){
    log_write("Attempt to create an object with UID %s that already exists\n", uid);
    object_free(n);
    return 0;
  }
  if(!add_to_cache_and_persist(n)){ object_free(n); return 0; }
  return n;
}

static object* object_new_with_uid(value* uid, char* evaluator, char* is) {
  object* n=new_object(uid, value_new("1"), evaluator, is);
  if(!n) return 0;
  n->devices  = 0;
  n->notifies = list_new();
  return n;
}

static object* new_object(value* uid, value* version, char* evaluator, char* is) {
  object* n=(object*)mem_alloc(sizeof(object));
  if(!n) return 0;
  n->transaction=0;
  n->live=false;
  n->published=false;
  n->sub_of=0;
  n->uid=uid;
  n->version=version? version: value_new("1");
  n->properties=properties_new();
  if(evaluator) n->evaluator=value_new(evaluator);
  if(is) property_edit(n, "is", is, LIST_EDIT_MODE_SET);
  return n;
}

object* object_new_unpublished(char* uid, char* evaluator, char* is) {
  if(onn_get_from_cache(uid)){
    log_write("Attempt to create an object with UID %s that already exists\n", uid);
    return 0;
  }
  value* uid_v = uid? value_new(uid): random_uid(onn_test_uid_prefix);
  if(!uid_v) return 0;
  return object_new_with_uid(uid_v, evaluator, is);
}

bool object_publish(object* n){
  if(!n || n->published || n->transaction || n->live || list_size(n->devices))
    return false;
  char* uid=value_string(n->uid);
  if(!uid || !*uid || onn_get_from_cache(uid)) return false;
  if(!add_to_cache_and_persist(n)) return false;
  for(size_t i=1; i<=list_size(n->notifies); i++)
    set_to_notify(list_get_n(n->notifies,i),0,n->uid,0);
  if(n->timer) run_timer(n);
  return true;
}

bool object_stage_publication(object* root, object* n){
  transaction_context* context=active_evaluator_transaction();
  if(!root || !n || !context || root->transaction!=context ||
     !active_evaluators ||
     !value_equal(active_evaluators->target->uid,root->uid) ||
     n->published || n->live || n->transaction || n->evaluator ||
     !is_uid(value_string(n->uid)) || !object_is_local(n) ||
     !n->sub_of || !value_equal(n->sub_of,root->uid))
    return false;
  char* uid=value_string(n->uid);
  if(staged_object_find(context,uid) || onn_get_from_cache(uid)) return false;
  staged_object* staged=mem_alloc(sizeof(*staged));
  if(!staged) return false;
  *staged=(staged_object){.working=n,.next=context->staged_objects};
  n->transaction=&staged->context;
  context->staged_objects=staged;
  context->staged_revision++;
  return true;
}

bool object_unstage_publication(object* root, char* uid){
  transaction_context* context=active_evaluator_transaction();
  if(!root || !uid || !context || root->transaction!=context ||
     !active_evaluators ||
     !value_equal(active_evaluators->target->uid,root->uid))
    return false;
  staged_object** link=&context->staged_objects;
  while(*link && strcmp(value_string((*link)->working->uid),uid))
    link=&(*link)->next;
  if(!*link || (*link)->target ||
     object_transaction_is_active((*link)->working)) return false;
  staged_object* staged=*link;
  *link=staged->next;
  staged->next=0;
  transaction_staged_objects_discard(staged);
  context->staged_revision++;
  return true;
}

object* object_new(char* uid, char* evaluator, char* is) {
  object* n=object_new_unpublished(uid,evaluator,is);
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
                                 char*  devices,
                                 char*  notifies,
                                 value* evaluator,
                                 value* cache,
                                 value* persist,
                                 value* timer,
                                 value* sub_of){

  object* n=new_object(uid, version, 0, 0);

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
    if(isupper((unsigned char)(*key)));
    else {
      if(!n){
        if(need_uid_ver && (!uid || !version)) FREE_BREAK_1;
        if(!uid) uid=random_uid(onn_test_uid_prefix);
        n=object_from_parts(uid, version, devices, notifies, evaluator, cache, persist, timer, sub_of);
        owned=true;
      }
      if(!n){ log_write("Can't build object: %s\n", uid? value_string(uid): "no uid"); return 0; }
      if(!property_edit(n, key, val, LIST_EDIT_MODE_SET)) FREE_BREAK_1;
    }
    mem_freestr(key); key=0;
    mem_freestr(val); val=0;
  }
  if(!n && !failed && uid && (version || !need_uid_ver)){
    n=object_from_parts(uid, version, devices, notifies, evaluator, cache, persist, timer, sub_of);
    owned=true;
  }
  if(n && list_size(n->devices)) n->live=true;
  if(!owned){
    value_free(uid); value_free(version); value_free(evaluator); value_free(cache); value_free(persist); value_free(timer); value_free(sub_of);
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

  if(!strcmp(object_property(onn_device_object, "UID"), dev)){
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

void object_set_evaluator(object* n, char* evaluator) {
  if(!n || n->transaction) return;
  value* replacement=(evaluator && *evaluator)? value_new(evaluator): 0;
  if(evaluator && *evaluator && !replacement) return;
  value* previous=n->evaluator;
  n->evaluator=replacement;
  value_free(previous);
  if(n->published) persistence_save(n, true);
}

bool object_set_sub_of(object* n, char* owner_uid){
  if(!n || n->transaction || !is_uid(owner_uid) || !object_is_local(n) || n->evaluator)
    return false;
  object* owner=onn_get_from_cache(owner_uid);
  if(!owner || !object_is_local(owner) || !owner->evaluator) return false;
  if(n->sub_of) return value_is(n->sub_of, owner_uid);
  value* replacement=value_new(owner_uid);
  if(!replacement) return false;
  n->sub_of=replacement;
  if(n->published) persistence_save(n,true);
  return true;
}

char* object_get_sub_of(object* n){
  return value_string(n? n->sub_of: 0);
}

// ------------------------------------------------------

void object_set_cache(object* n, char* cache) {
  if(!n || n->transaction) return;
  value* replacement=(!cache || !*cache)? 0: value_new(cache);
  if(cache && *cache && !replacement) return;
  value* previous=n->cache;
  n->cache=replacement;
  value_free(previous);
  if(n->published) persistence_save(n, true);
}

char* object_get_cache(object* n) {
  return value_string(n->cache);
}

void object_set_persist(object* n, char* persist){
  if(!n || n->transaction) return;
  value* replacement=(!persist || !*persist)? 0: value_new(persist);
  if(persist && *persist && !replacement) return;
  value* previous=n->persist;
  n->persist=replacement;
  value_free(previous);
  if(n->published) persistence_save(n, true);
}

char* object_get_persist(object* n){
  return value_string(n->persist);
}

// ------------------------------------------------------

static char* object_property_observe(object* n, char* path, bool notify) {
  if(!n) return 0;
  if(!strcmp(path, "UID"))     return value_string(n->uid);
  if(!strcmp(path, "Ver"))     return value_string(n->version);
  if(!strcmp(path, "Timer"))   return value_string(n->timer);
  if(!strcmp(path, "Devices")) return value_string(list_get_n(n->devices, 1));
                     // REVISIT Device<s> but only returns the first!!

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

static bool object_pathpair_build(char* pathbuf, char* path1, char* path2) {
  if(!pathbuf || !path1 || !*path1 || !path2 || !*path2) return false;
  int length = snprintf(pathbuf, MAX_PATH_LEN, "%s:%s", path1, path2);
  return length >= 0 && (size_t)length < MAX_PATH_LEN;
}

char* object_pathpair(object* n, char* path1, char* path2){
  char pathbuf[MAX_PATH_LEN];
  if(!object_pathpair_build(pathbuf, path1, path2)) return 0;
  return object_property_observe(n, pathbuf, true);
}

char* object_property_peek(object* n, char* path) {
  return object_property_observe(n, path, false);
}

bool object_path_is_local(object* n, char* path) {
  if(!n || !path || !*path) return false;

  char* uid=object_property(n,path);
  if(!is_uid(uid)) return false;

  object* target=0;
  if(n->transaction && value_is(n->uid,uid)) {
    /* As in nested_property_item(), stage self-observation on the shadow so
       the transaction commit does not overwrite an update to the cached object. */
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
  // REVISIT: why dupe these here? can't go "x:y:Alerted|Timer", or can u?
  if(!strcmp(path, "UID"))     return (item*)n->uid;
  if(!strcmp(path, "Ver"))     return (item*)n->version;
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
        /* Self-observation must be staged with the evaluator shadow. Updating
           the cached object's Notify list here would be overwritten when the
           transaction commits. */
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

  object* o=find_staged_transaction_object(uid);
  if(!o) o=onn_get_from_cache(uid);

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
  if(!object_pathpair_build(pathbuf, path1, path2)) return 0;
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
  if(!object_pathpair_build(pathbuf, path1, path2)) return 0;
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
  if(!object_pathpair_build(pathbuf, path1, path2)) return 0;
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
    *keyesc=0;
    return 0;
  }
  mem_strncpy(keyesc, key, len);
  return prefix_char_in_place(keyesc, '\\', ':');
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
  if(!object_pathpair_build(pathbuf, path1, path2)) return false;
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
  if(!object_pathpair_build(pathbuf, path1, path2)) return false;
  return object_property_contains_observe(n, pathbuf, expected, true);
}

bool object_property_contains_peek(object* n, char* path, char* expected) {
  return object_property_contains_observe(n, path, expected, false);
}

// ---------------------------------------------------------------------------------

static bool set_timer(object* n, char* timer) {
  char* e;
  uint32_t tm=strtol(timer,&e,10);
  if(*e) return false;

  value* replacement=value_new(timer);
  if(!replacement) return false;
  value* previous=n->timer;
  n->timer=replacement;
  value_free(previous);

  if(n->published) set_to_notify(n->uid, 0, 0, time_ms()+tm);
  return true;
}

static void run_timer(object* n){
  char* e; uint32_t tm=strtol(value_string(n->timer),&e,10);
  if(!*e) set_to_notify(n->uid, 0, 0, time_ms()+tm);
}

static bool zero_timer(object* n) {
  value* replacement=value_new("0");
  if(!replacement) return false;
  value_free(n->timer);
  n->timer=replacement;
  save_and_notify(n);
  return true;
}

static bool stop_timer(object* n) {
  value_free(n->timer);
  n->timer=0;
  save_and_notify(n);
  return true;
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

#define NOT_IN_EVAL(o,action,act,p,v) \
  if(!log_to_g2d){ \
    log_write("--------------------------\n" \
              action " property directly outside its transaction!\n" \
              "uid: %s is: %s @ %s: '%s'\n" \
              "--------------------------\n", \
              value_string(o->uid), \
              object_property(o, "is:1")? object_property(o, "is:1"): "<none set>", \
              (p), (v)? (v): "<no val>"); \
  }
/*
  else { \
    char* uid=value_string(o->uid)+4+15; \
    log_write(act " %s|%s|%s", object_property(o, "is:1"), (p), (v), uid); \
  }
*/

#define IN_EVAL(o) \
  if(!log_to_g2d){ \
    log_write("--------------------------\n" \
              "Already in evaluators! %s\n" \
              "--------------------------\n", \
              value_string(o->uid)); \
  } \
  else{ \
    char* uid=value_string(o->uid)+4+15; \
    log_write("E %s", uid); \
  }

// ----------------------------------------------

object_edit_result object_property_set(object* n, char* path, char* val) {
  bool del=(!val || !*val);
  return object_property_edit(n, path, val, del? LIST_EDIT_MODE_DELETE: LIST_EDIT_MODE_SET);
}

object_edit_result object_property_set_n(object* n, char* path, uint16_t index, char* val){
  if(!n || !path || !*path || !index) return OBJECT_EDIT_FAILED;

  if(!object_mutation_allowed(n)){
    NOT_IN_EVAL(n, "Editing", "E!", path, val)
    return OBJECT_EDIT_FAILED;
  }
  if(n->transaction && transaction_metadata_path(path)) return OBJECT_EDIT_FAILED;
  if(!strcmp(path, "Timer") || !strcmp(path, "Notifying")) return OBJECT_EDIT_FAILED;
  bool del=(!val || !*val);
  uint8_t mode=del? LIST_EDIT_MODE_DELETE: LIST_EDIT_MODE_SET;
  return nested_property_edit(n, path, index, val, mode);
}

object_edit_result object_property_remove(object* n, char* path, char* val){
  if(!val || !*val) return OBJECT_EDIT_FAILED;
  return object_property_edit(n, path, val, LIST_EDIT_MODE_DELETE);
}

object_edit_result object_property_add(object* n, char* path, char* val) {
  return object_property_edit(n, path, val, LIST_EDIT_MODE_APPEND);
}

object_edit_result object_property_insert(object* n, char* path, char* val) {
  return object_property_edit(n, path, val, LIST_EDIT_MODE_PREPEND);
}

object_edit_result object_property_setwise_insert(object* n, char* path, char* val){
  if(!n || !path || !val || !*val) return OBJECT_EDIT_FAILED;
  if(!strcmp(path, "Notifying")){
    return object_property_edit(n, path, val, LIST_EDIT_MODE_APPEND);
  }
  if(object_property_contains(n, path, val)) return OBJECT_EDIT_UNCHANGED;
  return object_property_insert(n, path, val);
}

// ------------------------------------------------------


/* Metadata fields have storage and side effects outside the property map.
   A transaction is restricted to ordinary properties. */
static bool is_metadata_key(const char* key){
  return !strcmp(key,"UID") || !strcmp(key,"Ver") ||
         !strcmp(key,"Devices") || !strcmp(key,"Notify") ||
         !strcmp(key,"Eval") || !strcmp(key,"Cache") ||
         !strcmp(key,"Persist") || !strcmp(key,"Timer") ||
         !strcmp(key,"Notifying") || !strcmp(key,"Alerted");
}

static bool transaction_metadata_path(char* path){
  if(!path || !*path) return true;
  bool timer= !strcmp(path,"Timer");
  bool notifying= !strcmp(path,"Notifying");
  size_t length=strlen(path)+1;
  char key[length];
  memcpy(key,path,length);
  char* colon=find_unescaped_colon(key);
  if(colon) *colon=0;
  remove_char_in_place(key,'\\');
  return is_metadata_key(key) && !timer && !notifying;
}

static bool object_mutation_allowed(object* n){
  return n && (!n->live || n->transaction);
}

static list* transaction_value_list_copy(list* source){
  if(!source) return list_new();
  return (list*)item_copy((item*)source);
}

static object* object_copy_for_staging(object* source){
  if(!source) return 0;
  object* copy=mem_alloc(sizeof(*copy));
  if(!copy) return 0;
  *copy=*source;
  copy->uid=value_ref(source->uid);
  copy->version=value_ref(source->version);
  copy->devices=source->devices? list_vals_copy(source->devices): 0;
  copy->notifies=source->notifies? list_vals_copy(source->notifies): list_new();
  copy->properties=properties_copy(source->properties);
  copy->sub_of=source->sub_of? value_ref(source->sub_of): 0;
  copy->evaluator=source->evaluator? value_ref(source->evaluator): 0;
  copy->alerted=source->alerted? value_ref(source->alerted): 0;
  copy->cache=source->cache? value_ref(source->cache): 0;
  copy->persist=source->persist? value_ref(source->persist): 0;
  copy->timer=source->timer? value_ref(source->timer): 0;
  copy->transaction=0;
  copy->published=false;
  if(!copy->uid || !copy->version || !copy->notifies || !copy->properties ||
     (source->devices && !copy->devices) ||
     (source->sub_of && !copy->sub_of) ||
     (source->evaluator && !copy->evaluator) ||
     (source->alerted && !copy->alerted) ||
     (source->cache && !copy->cache) ||
     (source->persist && !copy->persist) ||
     (source->timer && !copy->timer)){
    object_free(copy);
    return 0;
  }
  return copy;
}

static void transaction_staged_objects_discard(staged_object* staged){
  while(staged){
    staged_object* next=staged->next;
    if(staged->working){
      staged->working->transaction=0;
      object_free(staged->working);
    }
    list_free(staged->context.notify_actions,true);
    transaction_staged_objects_discard(staged->context.staged_objects);
    mem_free(staged);
    staged=next;
  }
}

static staged_object* transaction_staged_objects_copy(staged_object* source){
  staged_object* head=0;
  staged_object** tail=&head;
  for(staged_object* item=source; item; item=item->next){
    staged_object* copy=mem_alloc(sizeof(*copy));
    if(!copy){
      transaction_staged_objects_discard(head);
      return 0;
    }
    *copy=(staged_object){
      .target=item->target,
      .working=object_copy_for_staging(item->working),
      .context={
        .timer_action=item->context.timer_action,
        .timer_revision=item->context.timer_revision,
        .timer_expired=item->context.timer_expired,
        .staged_revision=item->context.staged_revision
      },
      .next=0
    };
    if(!copy->working){
      mem_free(copy);
      transaction_staged_objects_discard(head);
      return 0;
    }
    if(item->context.notify_actions){
      copy->context.notify_actions=transaction_value_list_copy(item->context.notify_actions);
      if(!copy->context.notify_actions){
        copy->working->transaction=0;
        object_free(copy->working);
        mem_free(copy);
        transaction_staged_objects_discard(head);
        return 0;
      }
    }
    if(item->context.staged_objects){
      copy->context.staged_objects=
        transaction_staged_objects_copy(item->context.staged_objects);
      if(!copy->context.staged_objects){
        copy->working->transaction=0;
        object_free(copy->working);
        list_free(copy->context.notify_actions,true);
        mem_free(copy);
        transaction_staged_objects_discard(head);
        return 0;
      }
    }
    copy->working->transaction=&copy->context;
    *tail=copy;
    tail=&copy->next;
  }
  return head;
}

static bool transaction_context_copy(transaction_context* destination,
                                     const transaction_context* source){
  *destination=(transaction_context){
    .timer_action=source->timer_action,
    .timer_revision=source->timer_revision,
    .timer_expired=source->timer_expired,
    .staged_revision=source->staged_revision
  };
  if(source->notify_actions){
    destination->notify_actions=transaction_value_list_copy(source->notify_actions);
    if(!destination->notify_actions) return false;
  }
  if(source->staged_objects){
    destination->staged_objects=
      transaction_staged_objects_copy(source->staged_objects);
    if(!destination->staged_objects){
      list_free(destination->notify_actions,true);
      destination->notify_actions=0;
      return false;
    }
  }
  return true;
}

static staged_object* staged_object_find(transaction_context* context, char* uid){
  if(!context || !uid) return 0;
  for(staged_object* staged=context->staged_objects; staged; staged=staged->next)
    if(staged->working && value_is(staged->working->uid,uid)) return staged;
  return 0;
}

static staged_object* staged_object_find_working(transaction_context* context,
                                                 object* working){
  if(!context || !working) return 0;
  for(staged_object* staged=context->staged_objects; staged; staged=staged->next)
    if(staged->working==working) return staged;
  return 0;
}

static void transaction_staged_object_observe(object* working,char* notifyuid){
  if(!working || !notifyuid || !active_evaluators) return;
  char* uid=value_string(working->uid);
  for(active_transaction* run=active_transactions; run; run=run->previous){
    if(run->target && value_equal(run->target->uid,working->uid) &&
       run->shadow && run->shadow!=working)
      list_vals_set_add(run->shadow->notifies,notifyuid);
    if(!run->target ||
       !value_equal(run->target->uid,active_evaluators->target->uid)) continue;
    transaction_context* context=run->shadow? run->shadow->transaction: 0;
    staged_object* staged=staged_object_find(context,uid);
    if(!staged) continue;
    if(staged->working!=working &&
       list_vals_set_add(staged->working->notifies,notifyuid))
      context->staged_revision++;
    if(staged->target &&
       list_vals_set_add(staged->target->notifies,notifyuid))
      persistence_save(staged->target,true);
  }
}

static object* find_staged_transaction_object(char* uid){
  if(!active_evaluators || !is_uid(uid)) return 0;
  for(active_transaction* run=active_transactions; run; run=run->previous){
    if(!run->target ||
       !value_equal(run->target->uid,active_evaluators->target->uid)) continue;
    transaction_context* context=run->shadow? run->shadow->transaction: 0;
    staged_object* staged=staged_object_find(context,uid);
    return staged? staged->working: 0;
  }
  return 0;
}

static bool staged_object_add(transaction_context* context,
                              object* target, object* working){
  if(!context || !working) return false;
  staged_object* staged=mem_alloc(sizeof(*staged));
  if(!staged) return false;
  *staged=(staged_object){.target=target,.working=working,
                          .next=context->staged_objects};
  working->transaction=&staged->context;
  context->staged_objects=staged;
  return true;
}

static bool transaction_notify_action_add(object* n, char action, char* uid){
  if(!n->transaction) return false;
  if(!n->transaction->notify_actions)
    n->transaction->notify_actions=list_new();
  if(!n->transaction->notify_actions) return false;
  value* entry=value_new_fmt("%c%s",action,uid);
  if(!entry) return false;
  if(!list_add(n->transaction->notify_actions,entry)){
    value_free(entry);
    return false;
  }
  return true;
}

static object_edit_result transaction_timer_edit(object* n, char* val, uint8_t mode){
  if(val && !strcmp(val,"0")){
    value* replacement=value_new("0");
    if(!replacement) return OBJECT_EDIT_FAILED;
    value_free(n->timer);
    n->timer=replacement;
    n->transaction->timer_action=TRANSACTION_TIMER_ZERO;
    n->transaction->timer_revision++;
    return OBJECT_EDIT_CHANGED;
  }

  if(mode==LIST_EDIT_MODE_DELETE){
    if(!n->timer) return OBJECT_EDIT_UNCHANGED;
    value_free(n->timer);
    n->timer=0;
    n->transaction->timer_action=TRANSACTION_TIMER_STOP;
    n->transaction->timer_revision++;
    return OBJECT_EDIT_CHANGED;
  }

  char* end;
  strtol(val,&end,10);
  if(*end) return OBJECT_EDIT_FAILED;
  value* replacement=value_new(val);
  if(!replacement) return OBJECT_EDIT_FAILED;
  value_free(n->timer);
  n->timer=replacement;
  n->transaction->timer_action=TRANSACTION_TIMER_SET;
  n->transaction->timer_revision++;
  return OBJECT_EDIT_CHANGED;
}

/* These helpers operate on one direct property key. They preserve values as
   interned items and never serialise property contents to text and parse them again. */
static bool direct_property_key(char* path, char* key, size_t capacity){
  if(!path || !*path || find_unescaped_colon(path)) return false;
  size_t length=strlen(path);
  if(length>=capacity) return false;
  memcpy(key,path,length+1);
  remove_char_in_place(key,'\\');
  return *key && !is_metadata_key(key);
}

static size_t property_value_count(item* i){
  if(item_is_type(i,ITEM_VALUE)) return 1;
  if(item_is_type(i,ITEM_LIST))  return list_size((list*)i);
  return (size_t)-1;
}

static item* property_value_at(item* i, size_t index){
  if(item_is_type(i,ITEM_VALUE)) return index==1? i: 0;
  if(item_is_type(i,ITEM_LIST))  return (item*)list_get_n((list*)i,index);
  return 0;
}

static bool property_item_matches_values(item* previous,
                                         const char* const values[],
                                         size_t count){
  if(!count) return !previous;
  if(!previous) return false;
  size_t length=property_value_count(previous);
  if(length==(size_t)-1 || length!=count) return false;
  for(size_t i=1; i<=count; i++){
    item* current=property_value_at(previous,i);
    if(!item_is_type(current,ITEM_VALUE) ||
       strcmp(value_string((value*)current),values[i-1])) return false;
  }
  return true;
}

static object_edit_result replace_property_item(object* n, char* key, item* replacement){
  item* previous=(item*)properties_get(n->properties,key);
  if(previous && item_equal(previous,replacement)){
    item_free(replacement);
    return OBJECT_EDIT_UNCHANGED;
  }
  if(!properties_set(n->properties,key,replacement)){
    item_free(replacement);
    return OBJECT_EDIT_FAILED;
  }
  item_free(previous);
  save_and_notify(n);
  return OBJECT_EDIT_CHANGED;
}

/* Copy the source property value or list to a direct destination property.
   The copied item owns its own references and independent list storage. */
object_edit_result object_property_copy(object* n, char* source_path, char* destination_path){
  char key[MAX_PATH_LEN];
  if(!n || !source_path || !direct_property_key(destination_path,key,sizeof(key)))
    return OBJECT_EDIT_FAILED;
  if(!object_mutation_allowed(n)){
    NOT_IN_EVAL(n, "Editing", "E!", destination_path, source_path)
    return OBJECT_EDIT_FAILED;
  }
  item* source=property_item(n,source_path,n,true);
  if(!item_is_type(source,ITEM_VALUE) && !item_is_type(source,ITEM_LIST))
    return OBJECT_EDIT_FAILED;
  item* replacement=item_copy(source);
  if(!replacement) return OBJECT_EDIT_FAILED;
  return replace_property_item(n,key,replacement);
}

/* Set a direct property from an array of values. Zero values deletes the
   property; one value is stored as a value; multiple values as a list.
   Identical property contents succeed without changing insertion order or Ver. */
object_edit_result object_property_set_values(object* n, char* path,
                                              const char* const values[], size_t count){
  char key[MAX_PATH_LEN];
  if(!n || !direct_property_key(path,key,sizeof(key)) || (count && !values))
    return OBJECT_EDIT_FAILED;
  if(!object_mutation_allowed(n)){
    NOT_IN_EVAL(n, "Editing", "E!", path, count==1? values[0]: "<multiple values>")
    return OBJECT_EDIT_FAILED;
  }

  for(size_t i=0; i<count; i++){
    if(!values[i] || !*values[i]) return OBJECT_EDIT_FAILED;
    for(const char* p=values[i]; *p; p++)
      if(isspace((unsigned char)*p)) return OBJECT_EDIT_FAILED;
  }

  item* previous=(item*)properties_get(n->properties,key);
  if(property_item_matches_values(previous,values,count))
    return OBJECT_EDIT_UNCHANGED;

  if(!count){
    if(!previous) return OBJECT_EDIT_UNCHANGED;
    item_free(properties_del(n->properties,key));
    save_and_notify(n);
    return OBJECT_EDIT_CHANGED;
  }

  item* replacement=0;
  if(count==1){
    replacement=(item*)value_new((char*)values[0]);
  }
  else{
    list* values_list=list_new();
    if(!values_list) return OBJECT_EDIT_FAILED;
    for(size_t i=0; i<count; i++){
      value* v=value_new((char*)values[i]);
      if(!v || !list_add(values_list,v)){
        value_free(v);
        list_free(values_list,true);
        return OBJECT_EDIT_FAILED;
      }
    }
    replacement=(item*)values_list;
  }
  if(!replacement) return OBJECT_EDIT_FAILED;
  return replace_property_item(n,key,replacement);
}

/* Compare property contents by position. An unindexed value and its :1 path
   resolve to the same value; two absent properties also compare equal. */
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

object_edit_result object_property_edit(object* n, char* path, char* val, uint8_t mode) {
  if(!n){
    log_write("null object passed to object_property_edit(%s %s %d)\n", path, val, mode);
    return OBJECT_EDIT_FAILED;
  }
  if(!path || !*path) return OBJECT_EDIT_FAILED;
  if(!object_mutation_allowed(n)){
    NOT_IN_EVAL(n, "Editing", "E!", path, val);
    return OBJECT_EDIT_FAILED;
  }
  if(mode!=LIST_EDIT_MODE_DELETE && (!val || !*val)) return OBJECT_EDIT_FAILED;
  if(n->transaction && transaction_metadata_path(path)) return OBJECT_EDIT_FAILED;
  if(!strcmp(path, "Timer")){
    if(!(mode==LIST_EDIT_MODE_SET || mode==LIST_EDIT_MODE_DELETE)) return OBJECT_EDIT_FAILED;
    if(n->transaction) return transaction_timer_edit(n,val,mode);
    bool zero=val && !strcmp(val, "0");
    if(zero) return zero_timer(n)? OBJECT_EDIT_CHANGED: OBJECT_EDIT_FAILED;
    if(mode==LIST_EDIT_MODE_DELETE)
      return n->timer? (stop_timer(n)? OBJECT_EDIT_CHANGED: OBJECT_EDIT_FAILED):
                      OBJECT_EDIT_UNCHANGED;
    return set_timer(n, val)? OBJECT_EDIT_CHANGED: OBJECT_EDIT_FAILED;
  }
  if(!strcmp(path, "Notifying")){
    if(!(mode==LIST_EDIT_MODE_APPEND || mode==LIST_EDIT_MODE_DELETE))
      return OBJECT_EDIT_FAILED;
    if(!is_uid(val)) return OBJECT_EDIT_FAILED;

    if(n->transaction){
      if(mode==LIST_EDIT_MODE_APPEND){
        bool existed=list_vals_has(n->notifies,val);
        if(!existed && !list_vals_set_add(n->notifies,val))
          return OBJECT_EDIT_FAILED;
        if(!transaction_notify_action_add(n,'+',val)){
          if(!existed) list_vals_set_del(n->notifies,val);
          return OBJECT_EDIT_FAILED;
        }
      }
      else {
        if(!list_vals_has(n->notifies,val)) return OBJECT_EDIT_UNCHANGED;
        if(!list_vals_set_del(n->notifies,val)) return OBJECT_EDIT_FAILED;
        if(!transaction_notify_action_add(n,'-',val)){
          list_vals_set_add(n->notifies,val);
          return OBJECT_EDIT_FAILED;
        }
      }
      return OBJECT_EDIT_CHANGED;
    }

    value* uid=value_new(val);
    if(!uid) return OBJECT_EDIT_FAILED;
    if(mode==LIST_EDIT_MODE_APPEND){
      if(!add_notify(n, val)){
        value_free(uid);
        return OBJECT_EDIT_FAILED;
      }
      if(n->published) set_to_notify(uid, 0, n->uid, 0);
    }
    else {
      if(!list_vals_has(n->notifies, val)){
        value_free(uid);
        return OBJECT_EDIT_UNCHANGED;
      }
      if(!rem_notify(n, val)){
        value_free(uid);
        return OBJECT_EDIT_FAILED;
      }
      if(n->published) clear_to_notify(uid, 0, n->uid, 0);
    }
    value_free(uid);
    return OBJECT_EDIT_CHANGED;
  }
  if(find_unescaped_colon(path)){
    return nested_property_edit(n, path, 0, val, mode);
  }
  size_t m=strlen(path)+1;
  char key[m]; memcpy(key, path, m);
  remove_char_in_place(key, '\\');

  object_edit_result result=property_edit(n, key, val, mode);
  if(result==OBJECT_EDIT_CHANGED) save_and_notify(n);
  return result;
}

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

object_edit_result nested_property_edit(object* n, char* path, uint16_t index, char* val, uint8_t mode){

  if(mode!=LIST_EDIT_MODE_DELETE && (strchr(val, ' ') || strchr(val, '\n')))
    return OBJECT_EDIT_FAILED;

  size_t m=strlen(path)+1;
  char key[m]; memcpy(key, path, m);
  char* c=0;
  if(!index){
    c=find_unescaped_colon(key);
    if(!c) return OBJECT_EDIT_FAILED;
    *c=0; c++;
    char* e; index=(uint16_t)strtol(c,&e,10);
    if(*e || !index) return OBJECT_EDIT_FAILED;
  }
  remove_char_in_place(key, '\\');
  item* previous=(item*)properties_get(n->properties, key);
  object_edit_result result=OBJECT_EDIT_FAILED;

  if(!previous){
    if(mode==LIST_EDIT_MODE_DELETE) result=OBJECT_EDIT_UNCHANGED;
    else if(index==1){
      value* replacement=value_new(val);
      if(!replacement) return OBJECT_EDIT_FAILED;
      if(properties_set(n->properties, key, replacement))
        result=OBJECT_EDIT_CHANGED;
      else {
        value_free(replacement);
        result=OBJECT_EDIT_FAILED;
      }
    }
  }
  else switch(previous->type){
    case ITEM_VALUE:
      if(index==1) result=property_edit(n, key, val, mode);
      else if(mode==LIST_EDIT_MODE_DELETE) result=OBJECT_EDIT_UNCHANGED;
      break;

    case ITEM_LIST: {
      list* l=(list*)previous;
      switch(mode){
        case LIST_EDIT_MODE_SET: {
          item* old=(item*)list_get_n(l, index);
          if(!old) break;
          if(value_is((value*)old,val)){
            result=OBJECT_EDIT_UNCHANGED;
            break;
          }
          value* replacement=value_new(val);
          if(!replacement) break;
          if(!list_set_n(l, index, replacement)){
            value_free(replacement);
            break;
          }
          item_free(old);
          result=OBJECT_EDIT_CHANGED;
          break;
        }
        case LIST_EDIT_MODE_PREPEND:
        case LIST_EDIT_MODE_APPEND: {
          value* added=value_new(val);
          if(!added) break;
          size_t at=(mode==LIST_EDIT_MODE_PREPEND)? index: (size_t)index+1;
          if(list_ins_n(l, at, added))
            result=OBJECT_EDIT_CHANGED;
          else value_free(added);
          break;
        }
        case LIST_EDIT_MODE_DELETE: {
          item* old=(item*)list_get_n(l, index);
          if(!old || (val && *val &&
             (old->type!=ITEM_VALUE || !value_is((value*)old, val)))){
            result=OBJECT_EDIT_UNCHANGED;
            break;
          }
          if(!list_del_n(l, index)) break;
          item_free(old);
          result=OBJECT_EDIT_CHANGED;
          if(list_size(l)==1){
            item* remaining=(item*)list_get_n(l,1);
            if(properties_set(n->properties, key, remaining)){
              /* Transfer the final item out of the list into the property. */
              list_free(l, false);
            }
            else {
              result=OBJECT_EDIT_FAILED;
            }
          }
          break;
        }
      }
      break;
    }

    case ITEM_PROPERTIES:
      break;
  }

  if(result==OBJECT_EDIT_CHANGED) save_and_notify(n);
  return result;
}

// ------------------------------------------------------

object_edit_result object_property_set_list(object* n, char* path,
                                             ... /* char* val, ..., 0 */){
  if(!n || !path || !*path) return OBJECT_EDIT_FAILED;

  /* Direct properties can be replaced atomically. Preserve the indexed-path
     behaviour of the original variadic helper. */
  if(!find_unescaped_colon(path)){
    va_list args, copy;
    va_start(args, path);
    va_copy(copy, args);

    size_t count=0;
    while(va_arg(copy, char*)){
      if(count == SIZE_MAX / sizeof(const char*)){
        va_end(copy);
        va_end(args);
        return OBJECT_EDIT_FAILED;
      }
      count++;
    }
    va_end(copy);

    const char** values=count? mem_alloc(count * sizeof(*values)): 0;
    if(count && !values){
      va_end(args);
      return OBJECT_EDIT_FAILED;
    }
    for(size_t i=0; i<count; i++) values[i]=va_arg(args, char*);
    va_end(args);

    object_edit_result result=object_property_set_values(n, path, values, count);
    if(values) mem_free((void*)values);
    return result;
  }

  object_edit_result result=object_property_set(n, path, 0);
  if(result==OBJECT_EDIT_FAILED) return result;

  char* val;
  va_list valist;
  va_start(valist, path);
  while((val = va_arg(valist, char*))){
    object_edit_result added=object_property_add(n, path, val);
    if(added==OBJECT_EDIT_FAILED){
      result=OBJECT_EDIT_FAILED;
      break;
    }
    if(added==OBJECT_EDIT_CHANGED) result=OBJECT_EDIT_CHANGED;
  }
  va_end(valist);
  return result;
}

object_edit_result object_property_add_list(object* n, char* path,
                                             ... /* char* val, ..., 0 */){
  object_edit_result result=OBJECT_EDIT_UNCHANGED;
  char* val;
  va_list valist;
  va_start(valist, path);
  while((val = va_arg(valist, char*))){
    object_edit_result added=object_property_add(n, path, val);
    if(added==OBJECT_EDIT_FAILED){
      result=OBJECT_EDIT_FAILED;
      break;
    }
    if(added==OBJECT_EDIT_CHANGED) result=OBJECT_EDIT_CHANGED;
  }
  va_end(valist);
  return result;
}

object_edit_result object_property_set_fmt(object* n, char* path, char* fmt,
                                           ... /* <any> val, ... */){
  char valbuf[1024];
  va_list args;
  va_start(args, fmt);
  int written=vsnprintf(valbuf, sizeof(valbuf), fmt, args);
  va_end(args);
  if(written<0 || (size_t)written>=sizeof(valbuf)) return OBJECT_EDIT_FAILED;
  return object_property_set(n, path, valbuf);
}

// ------------------------------------------------------

#define TO_NOTIFY_FREE    0
#define TO_NOTIFY_NONE    1
#define TO_NOTIFY_DATA    2
#define TO_NOTIFY_ALERTED 3
#define TO_NOTIFY_TIMEOUT 4

char* to_notify_string(uint8_t type){
  switch(type){
    case TO_NOTIFY_FREE:    return "free";
    case TO_NOTIFY_NONE:    return "none";
    case TO_NOTIFY_DATA:    return "data";
    case TO_NOTIFY_ALERTED: return "alerted";
    case TO_NOTIFY_TIMEOUT: return "timeout";
    default: return "-";
  }
}

typedef struct notification {
  uint8_t type;
  value*  uid;
  union {
    void*    data;
    value*   alerted;
    uint64_t timeout;
  } details;
} notification;

static volatile notification to_notify[MAX_TO_NOTIFY];
static volatile int highest_to_notify=0;

void ONN_TIMER_IRAM_ATTR just_wake_up(void*){}

void start_timer_for_soonest_timeout_if_in_future() {
  uint64_t soonest=0;
  for(uint16_t n=0; n<MAX_TO_NOTIFY; n++){
    if(to_notify[n].type!=TO_NOTIFY_TIMEOUT) continue;
    uint64_t t=to_notify[n].details.timeout;
    if(!soonest || t<soonest) soonest=t;
  }
  if(soonest){
    int32_t t=soonest-time_ms();
    if(t>=0) time_once(just_wake_up, 0, t);
    // else ; REVISIT: how did we get an extant expired timer?
    // should we reject in the loop to only get upcoming?
  }
}

static CRITICAL_SECTION cs;

void set_to_notify(value* uid, void* data, value* alerted, uint64_t timeout){

  CRITICAL_SECTION_ENTER(cs);

  uint16_t n=0;
  uint16_t h= -1;
  bool new_soonest=true;
  for(; n<MAX_TO_NOTIFY; n++){
    if(to_notify[n].type==TO_NOTIFY_FREE) continue;
    h=n;
    if(timeout && to_notify[n].type==TO_NOTIFY_TIMEOUT){
      if(to_notify[n].details.timeout<timeout) new_soonest=false;
    }
    if(!value_equal(to_notify[n].uid, uid)) continue;

    if(!data && !alerted && !timeout && to_notify[n].type==TO_NOTIFY_NONE) break;
    if( data &&                         to_notify[n].type==TO_NOTIFY_DATA &&                to_notify[n].details.data==data) break;
    if(          alerted &&             to_notify[n].type==TO_NOTIFY_ALERTED && value_equal(to_notify[n].details.alerted, alerted)) break; // REVISIT: aggregate alerted into list
    if(                      timeout && to_notify[n].type==TO_NOTIFY_TIMEOUT){              to_notify[n].details.timeout = timeout; /* reset timeout! */ break; }
  }
  if(n==MAX_TO_NOTIFY){
    highest_to_notify=h;
    for(n=0; n<MAX_TO_NOTIFY; n++){
      if(to_notify[n].type!=TO_NOTIFY_FREE) continue;
      value* uid_ref=value_ref(uid);
      value* alerted_ref=alerted? value_ref(alerted): 0;
      if(!uid_ref || (alerted && !alerted_ref)){
        value_free(uid_ref);
        value_free(alerted_ref);
        log_write("could not retain notification values\n");
        break;
      }
      ;            to_notify[n].uid=uid_ref; // Publish type last for thread safety.
      if(data){    to_notify[n].details.data    = data;       to_notify[n].type=TO_NOTIFY_DATA;    }
      else
      if(alerted){ to_notify[n].details.alerted = alerted_ref; to_notify[n].type=TO_NOTIFY_ALERTED; }
      else
      if(timeout){ to_notify[n].details.timeout = timeout;    to_notify[n].type=TO_NOTIFY_TIMEOUT; }
      else {
                   to_notify[n].details.timeout=0;            to_notify[n].type=TO_NOTIFY_NONE;
      }
      if(n>highest_to_notify) highest_to_notify=n;
      break;
    }
    if(n==MAX_TO_NOTIFY){ log_write("no free notification entries\n"); }
    else
    if(timeout && new_soonest){
      int32_t t=timeout-time_ms();
      if(t>=0) time_once(just_wake_up, 0, t);
    }
  }
  else{
    // found, but may have reset timeout above
    if(timeout) start_timer_for_soonest_timeout_if_in_future();
  }

  CRITICAL_SECTION_EXIT(cs);
}

static void remove_to_notify(char* rem_uid){

  CRITICAL_SECTION_ENTER(cs);

  for(uint16_t n=0; n< MAX_TO_NOTIFY; n++){

  ; if(to_notify[n].type == TO_NOTIFY_FREE) continue;

    char* uid=value_string(to_notify[n].uid);
  ; if(strcmp(uid, rem_uid)) continue;

    log_write("removing %s %s\n", uid, to_notify_string(to_notify[n].type));

    value* uid_ref=(value*)to_notify[n].uid;
    value* alerted_ref=to_notify[n].type==TO_NOTIFY_ALERTED?
                       (value*)to_notify[n].details.alerted: 0;
    to_notify[n].details.data=0;
    to_notify[n].details.alerted=0;
    to_notify[n].details.timeout=0;
    to_notify[n].uid=0;
    to_notify[n].type = TO_NOTIFY_FREE;
    value_free(uid_ref);
    value_free(alerted_ref);
  }

  CRITICAL_SECTION_EXIT(cs);
}

static bool clear_to_notify(value* rem_uid, void* data, value* alerted, uint64_t timeout){

  bool found = false;

  CRITICAL_SECTION_ENTER(cs);

  for(uint16_t n=0; n < MAX_TO_NOTIFY; n++){

  ; if(to_notify[n].type == TO_NOTIFY_FREE) continue;

  ; if(!value_equal(to_notify[n].uid, rem_uid)) continue;

    bool f = false;

    if(!data && !alerted && !timeout && to_notify[n].type==TO_NOTIFY_NONE                                                           ) f = true;
    if( data &&                         to_notify[n].type==TO_NOTIFY_DATA    &&             to_notify[n].details.data    == data    ) f = true;
    if(          alerted &&             to_notify[n].type==TO_NOTIFY_ALERTED && value_equal(to_notify[n].details.alerted,   alerted)) f = true;
    if(                      timeout && to_notify[n].type==TO_NOTIFY_TIMEOUT &&             to_notify[n].details.timeout == timeout ) f = true;

    if(f){
      found = true;
      value* uid_ref=(value*)to_notify[n].uid;
      value* alerted_ref=to_notify[n].type==TO_NOTIFY_ALERTED?
                         (value*)to_notify[n].details.alerted: 0;
      to_notify[n].details.data=0;
      to_notify[n].details.alerted=0;
      to_notify[n].details.timeout=0;
      to_notify[n].uid=0;
      to_notify[n].type=TO_NOTIFY_FREE;
      value_free(uid_ref);
      value_free(alerted_ref);
    }
  }

  CRITICAL_SECTION_EXIT(cs);

  return found;
}

/* Report only ONN notifications ready for dispatch. The public onn_loop()
   return value also includes unrelated keep-awake requests from persistence,
   ONP and logging, so it cannot be used to detect evaluator-queue quiescence.
   Deadlines in the future are deliberately not considered pending work. */
bool onn_has_pending_evaluator_work(void) {
  uint64_t curtime=time_ms();
  bool pending=false;

  CRITICAL_SECTION_ENTER(cs);
  for(uint16_t n=0; n<MAX_TO_NOTIFY; n++){
    uint8_t type=to_notify[n].type;
    if(type==TO_NOTIFY_FREE) continue;
    if(type==TO_NOTIFY_TIMEOUT && to_notify[n].details.timeout>curtime)
      continue;
    pending=true;
    break;
  }
  CRITICAL_SECTION_EXIT(cs);

  return pending;
}

bool run_any_evaluators() {
//if(highest_to_notify < 0) return false;

  bool keep_awake=false;

  uint64_t curtime=time_ms();

  for(uint16_t n=0; n< MAX_TO_NOTIFY; n++){

    uint8_t type=to_notify[n].type;

    if(type==TO_NOTIFY_FREE) continue;
    if(type==TO_NOTIFY_TIMEOUT && to_notify[n].details.timeout>curtime) continue;

    keep_awake=true;

    char* uid=value_string(to_notify[n].uid);
    object* o=onn_get_from_cache(uid);

    switch(type){
      case(TO_NOTIFY_NONE): {
        value* uid_ref=(value*)to_notify[n].uid;
        to_notify[n].type=TO_NOTIFY_FREE;
        run_evaluators(o, 0, 0, false); // REVISIT: same as TO_NOTIFY_DATA
        value_free(uid_ref);
        break;
      }
      case(TO_NOTIFY_DATA): {
        value* uid_ref=(value*)to_notify[n].uid;
        void* data = to_notify[n].details.data;
        to_notify[n].type=TO_NOTIFY_FREE;
        run_evaluators(o, data, 0, false); // REVISIT: same as TO_NOTIFY_NONE
        value_free(uid_ref);
        break;
      }
      case(TO_NOTIFY_ALERTED): {
        value* uid_ref=(value*)to_notify[n].uid;
        value* alerted = (value*)to_notify[n].details.alerted;
        to_notify[n].type=TO_NOTIFY_FREE;
        if(object_is_local(o)){
          run_evaluators(o, 0, alerted, false);
        }
        else{
          /* Remote targets are owned elsewhere. Forward the changed object
             instead of evaluating this device's replica. */
          onp_send_object(value_string(alerted), o? value_string(list_get_n(o->devices, 1)): "all");
        }
        value_free(alerted);
        value_free(uid_ref);
        break;
      }
      case(TO_NOTIFY_TIMEOUT): {
        value* uid_ref=(value*)to_notify[n].uid;
        to_notify[n].type=TO_NOTIFY_FREE;
        start_timer_for_soonest_timeout_if_in_future();
        run_evaluators(o, 0, 0, true);
        value_free(uid_ref);
        break;
      }
    }
  }
  return keep_awake;
}

void onn_show_notify(){
  log_write("onn_show_notify\n");
  for(uint16_t n=0; n< MAX_TO_NOTIFY; n++){
    uint8_t type=to_notify[n].type;
  ; if(type==TO_NOTIFY_FREE) continue;
    char* uid=value_string(to_notify[n].uid);
    switch(type){
      case(TO_NOTIFY_NONE): {
        log_write("%s %s\n", uid, to_notify_string(type));
        break;
      }
      case(TO_NOTIFY_DATA): {
        void* data = to_notify[n].details.data;
        log_write("%s %s %p\n", uid, to_notify_string(type), data);
        break;
      }
      case(TO_NOTIFY_ALERTED): {
        value* alerted = to_notify[n].details.alerted;
        log_write("%s %s %s\n", uid, to_notify_string(type), value_string(alerted));
        break;
      }
      case(TO_NOTIFY_TIMEOUT): {
        uint64_t timeout = to_notify[n].details.timeout;
        log_write("%s %s %ld\n", uid, to_notify_string(type), (int32_t)timeout-(int32_t)time_ms());
        break;
      }
    }
  }
}

bool add_notify(object* o, char* notifyuid){
  if(list_vals_has(o->notifies, notifyuid)){
    transaction_staged_object_observe(o,notifyuid);
    return true;
  }
  if(list_vals_set_add(o->notifies, notifyuid)){
    if(o->published) persistence_save(o, true);
    transaction_staged_object_observe(o,notifyuid);
    return true;
  }
  log_write("****** can't add notify uid %s to %s\n", notifyuid, value_string(o->uid));
  show_notifies(o); // REVISIT: drop all this and bool return with expanding lists
  return false;
}

bool rem_notify(object* o, char* notifyuid){
  if(list_vals_set_del(o->notifies, notifyuid)){
    if(o->published) persistence_save(o, true);
    return true;
  }
  return false;
}

static void persist_and_notify(object* o){
  persistence_save(o, false);
  for(int i=1; i<=list_size(o->notifies); i++){
    set_to_notify(list_get_n(o->notifies,i), 0, o->uid, 0);
  }
}

void save_and_notify(object* o){

  if(!o || o->transaction || !o->published) return;

  if(object_is_local(o)){
    int32_t v = value_int32(o->version);
    value* replacement=value_new_fmt("%ld", (long)v+1);
    if(replacement){
      value* previous=o->version;
      o->version=replacement;
      value_free(previous);
    }
  }

  persist_and_notify(o);
}

/* Transaction equality includes property insertion order. The ordinary
   properties_equal() API deliberately ignores it, but ONN serialisation and
   indexed property access preserve it. */
static bool properties_same_order(properties* left, properties* right);

static bool item_same_order(item* left, item* right){
  if(!left || !right) return left==right;
  if(((item*)left)->type != ((item*)right)->type) return false;
  switch(((item*)left)->type){
    case ITEM_VALUE:
      return value_equal((value*)left, (value*)right);
    case ITEM_LIST:
      return list_vals_equal((list*)left, (list*)right);
    case ITEM_PROPERTIES:
      return properties_same_order((properties*)left, (properties*)right);
  }
  return false;
}

static bool properties_same_order(properties* left, properties* right){
  if(!left || !right) return left==right;
  size_t size=properties_size(left);
  if(size!=properties_size(right)) return false;
  for(size_t i=1; i<=size; i++){
    char* left_key=properties_key_n(left,i);
    char* right_key=properties_key_n(right,i);
    if(!left_key || !right_key || strcmp(left_key,right_key)) return false;
    if(!item_same_order((item*)properties_get_n(left,i),
                        (item*)properties_get_n(right,i))) return false;
  }
  return true;
}

static bool transaction_notify_realert_effective(list* before, list* after,
                                                  list* previous_actions,
                                                  list* actions){
  size_t first_action=list_size(previous_actions)+1;
  for(size_t i=first_action; i<=list_size(actions); i++){
    char* action=value_string((value*)list_get_n(actions,i));
    if(!action || action[0]!='+' || !action[1]) continue;
    char* uid=action+1;
    if(!list_vals_has(before,uid) || !list_vals_has(after,uid)) continue;

    bool seen=false;
    for(size_t j=first_action; j<i; j++){
      char* previous=value_string((value*)list_get_n(actions,j));
      if(previous && previous[0]=='+' && !strcmp(previous+1,uid)){
        seen=true;
        break;
      }
    }
    if(!seen) return true;
  }
  return false;
}

static void transaction_shadow_discard(object* shadow){
  properties_free(shadow->properties,true);
  value_free(shadow->timer);
  list_free(shadow->notifies,true);
  if(shadow->transaction){
    list_free(shadow->transaction->notify_actions,true);
    transaction_staged_objects_discard(shadow->transaction->staged_objects);
  }
}

static void commit_transaction_notify_actions(object* n, list* actions){
  for(size_t i=1; i<=list_size(actions); i++){
    char* action=value_string((value*)list_get_n(actions,i));
    if(!action || !action[0] || !action[1]) continue;

    char* uid=action+1;
    bool seen=false, added=false, removed=false;
    for(size_t j=1; j<=list_size(actions); j++){
      char* previous=value_string((value*)list_get_n(actions,j));
      if(!previous || !previous[0] || strcmp(previous+1,uid)) continue;
      if(j<i) seen=true;
      if(previous[0]=='+') added=true;
      if(previous[0]=='-') removed=true;
    }
    if(seen) continue;

    if(list_vals_has(n->notifies,uid)){
      if(added){
        value* notify_uid=value_new(uid);
        if(notify_uid){
          set_to_notify(notify_uid,0,n->uid,0);
          value_free(notify_uid);
        }
      }
    }
    else if(removed){
      value* notify_uid=value_new(uid);
      if(notify_uid){
        clear_to_notify(notify_uid,0,n->uid,0);
        value_free(notify_uid);
      }
    }
  }
}

static void commit_transaction_timer(object* n, uint8_t action){
  if(action==TRANSACTION_TIMER_SET && n->timer){
    char* end;
    uint32_t timeout=(uint32_t)strtol(value_string(n->timer),&end,10);
    if(!*end) set_to_notify(n->uid,0,0,time_ms()+timeout);
  }
}

static bool evaluator_owns_object(object* target){
  return target && object_is_local(target) && active_evaluators &&
         value_equal(active_evaluators->target->uid,target->uid);
}

static bool evaluator_owns_helper(object* target){
  object* owner=active_evaluators? active_evaluators->target: 0;
  return target && object_is_local(target) && !target->evaluator &&
         target->sub_of && owner &&
         value_equal(owner->uid,target->sub_of);
}

static bool object_transaction_allowed(object* target){
  if(!target->live) return true;
  return evaluator_owns_object(target) || evaluator_owns_helper(target);
}

static bool object_transaction_is_active(object* target){
  for(active_transaction* run=active_transactions; run; run=run->previous)
    if(value_equal(run->target->uid,target->uid)) return true;
  return false;
}

static bool object_is_active_transaction_shadow(object* target){
  for(active_transaction* run=active_transactions; run; run=run->previous)
    if(run->shadow==target) return true;
  return false;
}

static bool evaluator_has_active_helper_transaction(void){
  if(!active_evaluators) return false;
  for(active_transaction* run=active_transactions; run; run=run->previous)
    if(run->target &&
       !value_equal(run->target->uid,active_evaluators->target->uid))
      return true;
  return false;
}

static object_transaction_result object_transaction_internal(
    object* n, object_transaction_mutator mutate, void* context,
    bool staged_outer_transaction){
  if(!n || !n->properties || !mutate || !object_transaction_allowed(n))
    return OBJECT_TRANSACTION_FAILED;

  bool nested=n->transaction!=0;
  if(!nested && object_transaction_is_active(n))
    return OBJECT_TRANSACTION_FAILED;

  transaction_context transaction={0};
  if(nested && !transaction_context_copy(&transaction,n->transaction))
    return OBJECT_TRANSACTION_FAILED;
  transaction_context* owner_context=active_evaluator_transaction();
  bool staged_working=staged_object_find_working(owner_context,n)!=0;

  object shadow=*n;
  shadow.transaction=&transaction;
  shadow.properties=properties_copy(n->properties);
  shadow.timer=n->timer? value_ref(n->timer): 0;
  shadow.notifies=transaction_value_list_copy(n->notifies);
  if(!shadow.properties || !shadow.notifies ||
     (nested && n->transaction->notify_actions && !transaction.notify_actions) ||
     (nested && n->transaction->staged_objects && !transaction.staged_objects)){
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_FAILED;
  }
  if(n->timer && !shadow.timer){
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_FAILED;
  }

  active_transaction frame={n,&shadow,active_transactions};
  active_transactions=&frame;
  bool mutation_succeeded=mutate(&shadow,context);
  active_transactions=frame.previous;
  if(!mutation_succeeded){
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_FAILED;
  }

  uint32_t previous_timer_revision=
    nested? n->transaction->timer_revision: 0;
  bool properties_changed=
    !properties_same_order(n->properties,shadow.properties);
  bool notifies_changed=
    !list_vals_equal(n->notifies,shadow.notifies);
  bool timer_changed=
    previous_timer_revision!=transaction.timer_revision;
  bool notify_realert=
    transaction_notify_realert_effective(
      n->notifies,shadow.notifies,
      nested? n->transaction->notify_actions: 0,
      transaction.notify_actions);
  bool staged_objects_changed=
    transaction.staged_revision!=(nested? n->transaction->staged_revision: 0);
  bool changed=properties_changed || notifies_changed ||
               timer_changed || notify_realert ||
               transaction.timer_expired || staged_objects_changed;
  uint8_t timer_action=transaction.timer_action;
  bool timer_needs_save=timer_changed &&
    (timer_action==TRANSACTION_TIMER_ZERO ||
     timer_action==TRANSACTION_TIMER_STOP);
  bool save_and_notify=properties_changed || timer_needs_save ||
                       transaction.timer_expired;
  value* staged_next_version=0;
  if(nested && staged_outer_transaction && save_and_notify &&
     object_is_local(n)){
    int32_t version=value_int32(n->version);
    if(version==INT32_MAX){
      log_write("ONN staged helper transaction version overflow for %s\n",
                value_string(n->uid));
      transaction_shadow_discard(&shadow);
      return OBJECT_TRANSACTION_FAILED;
    }
    staged_next_version=value_new_fmt("%ld",(long)version+1);
    if(!staged_next_version){
      transaction_shadow_discard(&shadow);
      return OBJECT_TRANSACTION_FAILED;
    }
  }
  if(!changed){
    value_free(staged_next_version);
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_UNCHANGED;
  }

  if(nested){
    properties_free(n->properties,true);
    n->properties=shadow.properties;
    shadow.properties=0;
    value_free(n->timer);
    n->timer=shadow.timer;
    shadow.timer=0;
    list_free(n->notifies,true);
    n->notifies=shadow.notifies;
    shadow.notifies=0;
    list_free(n->transaction->notify_actions,true);
    n->transaction->notify_actions=transaction.notify_actions;
    transaction.notify_actions=0;
    n->transaction->timer_action=transaction.timer_action;
    n->transaction->timer_revision=transaction.timer_revision;
    n->transaction->timer_expired=transaction.timer_expired;
    transaction_staged_objects_discard(n->transaction->staged_objects);
    n->transaction->staged_objects=transaction.staged_objects;
    transaction.staged_objects=0;
    n->transaction->staged_revision=transaction.staged_revision;
    if(staged_next_version){
      value* previous_version=n->version;
      n->version=staged_next_version;
      staged_next_version=0;
      value_free(previous_version);
    }
    if(staged_working){
      transaction_context* current_owner_context=active_evaluator_transaction();
      if(current_owner_context) current_owner_context->staged_revision++;
    }
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_CHANGED;
  }

  value* next_version=0;
  if(save_and_notify && object_is_local(n) && n->published){
    int32_t version=value_int32(n->version);
    if(version==INT32_MAX){
      log_write("ONN transaction version overflow for %s\n", value_string(n->uid));
      transaction_shadow_discard(&shadow);
      return OBJECT_TRANSACTION_FAILED;
    }
    next_version=value_new_fmt("%ld",(long)version+1);
    if(!next_version){
      transaction_shadow_discard(&shadow);
      return OBJECT_TRANSACTION_FAILED;
    }
  }

  if(!transaction_staged_objects_prepare(n,&transaction)){
    value_free(next_version);
    transaction_shadow_discard(&shadow);
    return OBJECT_TRANSACTION_FAILED;
  }

  properties* previous_properties=n->properties;
  n->properties=shadow.properties;
  shadow.properties=0;
  properties_free(previous_properties,true);

  value_free(n->timer);
  n->timer=shadow.timer;
  shadow.timer=0;
  list_free(n->notifies,true);
  n->notifies=shadow.notifies;
  shadow.notifies=0;

  if(timer_changed && n->published) commit_transaction_timer(n,timer_action);

  if(notifies_changed && n->published) persistence_save(n,true);
  if(n->published) commit_transaction_notify_actions(n,transaction.notify_actions);

  if(next_version){
    value* previous_version=n->version;
    n->version=next_version;
    value_free(previous_version);
  }
  if(save_and_notify && n->published) persist_and_notify(n);

  transaction_staged_objects_commit(n,&transaction);
  transaction.staged_objects=0;
  transaction_shadow_discard(&shadow);
  return OBJECT_TRANSACTION_CHANGED;
}

object_transaction_result object_transaction(
    object* n, object_transaction_mutator mutate, void* context){
  if(!n || !mutate) return OBJECT_TRANSACTION_FAILED;
  transaction_context* owner_context=active_evaluator_transaction();
  if(owner_context && active_evaluators &&
     value_equal(n->uid,active_evaluators->target->uid) &&
     evaluator_has_active_helper_transaction())
    return OBJECT_TRANSACTION_FAILED;
  if(owner_context && active_evaluators && evaluator_owns_helper(n) &&
     object_is_active_transaction_shadow(n))
    return object_transaction_internal(n,mutate,context,false);
  if(owner_context && active_evaluators &&
     !value_equal(n->uid,active_evaluators->target->uid) &&
     evaluator_owns_helper(n)){
    staged_object* staged=staged_object_find(owner_context,value_string(n->uid));
    bool created=false;
    if(!staged){
      object* working=object_copy_for_staging(n);
      if(!working) return OBJECT_TRANSACTION_FAILED;
      working->transaction=0;
      if(!staged_object_add(owner_context,n,working)){
        object_free(working);
        return OBJECT_TRANSACTION_FAILED;
      }
      staged=staged_object_find(owner_context,value_string(n->uid));
      if(!staged) return OBJECT_TRANSACTION_FAILED;
      created=true;
    }
    if(object_transaction_is_active(staged->working)){
      if(created){
        staged_object** link=&owner_context->staged_objects;
        while(*link && *link!=staged) link=&(*link)->next;
        if(*link){
          *link=staged->next;
          staged->next=0;
          transaction_staged_objects_discard(staged);
        }
      }
      return OBJECT_TRANSACTION_FAILED;
    }
    object_transaction_result result=
      object_transaction_internal(staged->working,mutate,context,true);
    if(created && result!=OBJECT_TRANSACTION_CHANGED){
      staged_object** link=&owner_context->staged_objects;
      while(*link && *link!=staged) link=&(*link)->next;
      if(*link){
        *link=staged->next;
        staged->next=0;
        transaction_staged_objects_discard(staged);
      }
    }
    return result;
  }
  transaction_context* current_context=active_evaluator_transaction();
  staged_object* staged=staged_object_find(current_context,value_string(n->uid));
  if(staged) n=staged->working;
  return object_transaction_internal(n,mutate,context,false);
}

object_transaction_result object_transaction_linked(
    object* root, char* path,
    object_transaction_mutator mutate, void* context){
  if(!root || !path || !*path || !mutate || !active_evaluators ||
     !value_equal(active_evaluators->target->uid,root->uid))
    return OBJECT_TRANSACTION_FAILED;
  char* uid=object_property(root,path);
  if(!is_uid(uid)) return OBJECT_TRANSACTION_FAILED;
  object* target=0;
  if(root->transaction && value_is(root->uid,uid)){
    if(!list_vals_set_add(root->notifies,value_string(root->uid)))
      return OBJECT_TRANSACTION_FAILED;
    target=root;
  }
  else target=find_object(uid,value_string(root->uid),true);
  if(!target) return OBJECT_TRANSACTION_FAILED;
  return object_transaction(target,mutate,context);
}

void show_notifies(object* o) {
  log_write("notifies of %s\n", value_string(o->uid));
  for(int i=1; i<=list_size(o->notifies); i++){
    log_write("%s ", value_string(list_get_n(o->notifies,i)));
  }
  log_write("\n--------------\n");
}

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

  CRITICAL_SECTION_INIT(cs);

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

bool add_to_cache(object* n) {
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

static bool transaction_staged_objects_prepare(object* owner,
                                               transaction_context* context){
  if(!owner || !context) return false;
  for(staged_object* staged=context->staged_objects; staged; staged=staged->next){
    object* working=staged->working;
    if(!working || !is_uid(value_string(working->uid))) return false;
    if(staged->target){
      object* target=staged->target;
      if(!target->published || properties_get(objects_cache,value_string(target->uid))!=target ||
         target->evaluator || !target->sub_of ||
         !value_equal(target->sub_of,owner->uid) ||
         !value_equal(target->uid,working->uid))
        return false;
      staged->properties_changed=
        !properties_same_order(target->properties,working->properties);
      staged->notifies_changed=
        !list_vals_equal(target->notifies,working->notifies);
      staged->timer_changed=staged->context.timer_revision!=0;
      bool timer_needs_save=staged->timer_changed &&
        (staged->context.timer_action==TRANSACTION_TIMER_ZERO ||
         staged->context.timer_action==TRANSACTION_TIMER_STOP);
      bool version_changed=!value_equal(target->version,working->version);
      staged->save_and_notify=staged->properties_changed || timer_needs_save ||
                              staged->context.timer_expired || version_changed;
    }
    else{
      if(working->published || working->live || working->evaluator ||
         !working->sub_of || !value_equal(working->sub_of,owner->uid) ||
         properties_get(objects_cache,value_string(working->uid)))
        return false;
    }
    for(staged_object* other=staged->next; other; other=other->next)
      if(value_equal(working->uid,other->working->uid)) return false;
  }

  for(staged_object* staged=context->staged_objects; staged; staged=staged->next){
    if(staged->target) continue;
    if(!add_to_cache(staged->working)){
      for(staged_object* rollback=context->staged_objects; rollback; rollback=rollback->next){
        if(!rollback->added_to_cache) continue;
        properties_del(objects_cache,value_string(rollback->working->uid));
        rollback->working->published=false;
        rollback->added_to_cache=false;
      }
      return false;
    }
    staged->added_to_cache=true;
  }
  return true;
}

static void transaction_staged_objects_commit(object* owner,
                                              transaction_context* context){
  if(!owner || !context) return;
  staged_object* staged=context->staged_objects;
  for(staged_object* item=staged; item; item=item->next){
    object* working=item->working;
    if(item->target){
      object* target=item->target;
      properties_free(target->properties,true);
      target->properties=working->properties;
      working->properties=0;
      value_free(target->timer);
      target->timer=working->timer;
      working->timer=0;
      list_free(target->notifies,true);
      target->notifies=working->notifies;
      working->notifies=0;
      value* previous_version=target->version;
      target->version=working->version;
      working->version=0;
      value_free(previous_version);
    }
    else{
      working->transaction=0;
      working->live=true;
    }
  }

  for(staged_object* item=staged; item; item=item->next){
    object* working=item->working;
    if(item->target){
      object* target=item->target;
      if(item->timer_changed)
        commit_transaction_timer(target,item->context.timer_action);
      if(item->notifies_changed) persistence_save(target,true);
      commit_transaction_notify_actions(target,item->context.notify_actions);
      if(item->save_and_notify) persist_and_notify(target);
    }
    else{
      persistence_save(working,true);
      for(size_t i=1; i<=list_size(working->notifies); i++)
        set_to_notify(list_get_n(working->notifies,i),0,working->uid,0);
      if(working->timer) run_timer(working);
    }
  }

  context->staged_objects=0;
  while(staged){
    staged_object* next=staged->next;
    if(staged->target){
      staged->working->transaction=0;
      object_free(staged->working);
    }
    else{
      staged->working->transaction=0;
      staged->working=0;
    }
    list_free(staged->context.notify_actions,true);
    transaction_staged_objects_discard(staged->context.staged_objects);
    mem_free(staged);
    staged=next;
  }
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
  if(!o || !add_to_cache(o)){
    object_free(o);
    return 0;
  }
  if(object_is_local(o)) object_activate(o);
  return o;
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

static properties* evaluators=0;

#define MAX_EVALS 7

void onn_set_evaluators(char* name, ...) {
  if(!evaluators) evaluators = properties_new();
  list* evals = (list*)properties_get(evaluators, name);
  if(!evals){
    evals = list_new();
    properties_set(evaluators, name, evals);
  }
  else list_clear(evals, false);

  onn_evaluator evaluator;
  va_list valist;
  va_start(valist, name);
  while((evaluator = va_arg(valist, onn_evaluator))){
    list_add(evals, evaluator);
  }
  va_end(valist);
}

void onn_run_evaluators(char* uid, void* data){
  if(!uid) return;
  object* o=onn_get_from_cache(uid);
  if(!o) return;
  set_to_notify(o->uid, data, 0, 0);
}

typedef struct {
  onn_evaluator evaluator;
  void* data;
} evaluator_transaction_context;

static bool run_evaluator_transaction(object* shadow, void* context){
  evaluator_transaction_context* run=(evaluator_transaction_context*)context;
  return run->evaluator(shadow,run->data);
}

static bool expire_timer_transaction(object* shadow, void* context){
  (void)context;
  if(object_property_set(shadow,"Timer","0")==OBJECT_EDIT_FAILED)
    return false;
  shadow->transaction->timer_expired=true;
  return true;
}

void run_evaluators(object* o, void* data, value* alerted, bool timedout){
  /* Evaluators belong to the owning ONX. Remote replicas are data only;
     ALERTED notifications for them are forwarded to the owner through ONP. */
  if(!o || !o->evaluator || !object_is_local(o)) return;
  if(evaluator_is_running(o)){
    IN_EVAL(o);
    return;
  }

  evaluator_run frame={o,active_evaluators};
  active_evaluators=&frame;
  o->alerted=alerted? alerted: 0;

  if(timedout &&
     object_transaction(o,expire_timer_transaction,0)==OBJECT_TRANSACTION_FAILED)
    log_write("ONN timer expiry transaction failed for %s\n",value_string(o->uid));

  list* evals=(list*)properties_get(evaluators,value_string(o->evaluator));
  for(int i=1; i<=list_size(evals); i++){
    evaluator_transaction_context run={
      .evaluator=(onn_evaluator)list_get_n(evals,i),
      .data=data
    };
    object_transaction_result result=
      object_transaction(o,run_evaluator_transaction,&run);
    if(result==OBJECT_TRANSACTION_FAILED){
      log_write("ONN evaluator transaction failed for %s\n",value_string(o->uid));
      break;
    }
  }

  o->alerted=0;
  active_evaluators=frame.previous;
}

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
  if(object_is_local_device(o)) onn_device_object = o;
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

static void persistence_save(object* o, bool saving_metadata) {

  if(!objects_to_save || !persistence_mounted() || !o) return;

  char* uid=value_string(o->uid);
  if(!saving_metadata){
    char* p=object_get_persist(o);
    if(p && !strcmp(p, "none")) return;
  }
  if(properties_get(objects_to_save, uid)) return;       // already dirty
  if(!properties_set(objects_to_save, uid, uid)){
    log_write("onn_persist: dirty list full, %s will NOT be saved\n", uid);
  }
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

    object_to_text(o, persist_buf, MAX_OBJ_TEXT_LEN, OBJECT_TO_TEXT_PERSIST);
    size_t len=strlen(persist_buf);
    if(len >= MAX_OBJ_TEXT_LEN-1){                      // object_to_text truncates silently
      log_write("onn_persist: %s does not fit in MAX_OBJ_TEXT_LEN, NOT SAVED\n", uid);
      properties_del(objects_to_save, uid);
      continue;
    }

    char* cch=object_get_cache(o);
    uint8_t flags=(cch && !strcmp(cch, "keep-active"))? DB_FLAG_KEEP_ACTIVE: 0;

    int rc=database_put(ds, uid, (uint32_t)value_int32(o->version), flags,
                        (uint8_t*)persist_buf, (uint16_t)(len+1));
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
    ITEM_SWAP(o,n,properties);

    list_free(o->devices,true);
    o->devices=merged_devices;
    list_free(o->notifies,true);
    o->notifies=merged_notifies;

    object_free(n);
  }
  o->live=true;
  if(object_is_remote_device(o)){
    add_notify(o, value_string(onn_device_object->uid));
    add_notify(onn_device_object, value_string(o->uid));
  }
  save_and_notify(o);
}

// -----------------------------------------------------------------------

