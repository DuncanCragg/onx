#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user-2d-internal.h"
#include "para-merge.h"

#define EDIT_RULE_LEN 256
#define PARA_INTENT_RETRY_MS 2000

typedef enum {
  PARA_SET_TEXT,
  PARA_PREPEND_TEXT,
  PARA_APPEND_TEXT,
  PARA_INSERT_TEXT,
  PARA_DELETE_TEXT,
  PARA_DELETE_EXPECTING_TEXT
} para_text_operation;

static bool para_pathpair_fits(const char* target_path, const char* property);

static bool para_request_values_equal(object* root, char* request_path,
                                      char* property1, char* property2) {
  uint16_t left_count=object_pathpair_length(root,request_path,property1);
  uint16_t right_count=object_pathpair_length(root,request_path,property2);
  if(left_count!=right_count){
    return false;
  }
  for(uint16_t i=1;i<=left_count;i++){
    char* left=object_pathpair_get_n(root,request_path,property1,i);
    char* right=object_pathpair_get_n(root,request_path,property2,i);
    if(!left || !right || strcmp(left,right)){
      return false;
    }
  }
  return true;
}

static char* para_request_peek(object* root, char* request_path,
                               char* property) {
  if(!para_pathpair_fits(request_path,property)){
    return 0;
  }
  char path[MAX_PATH_LEN];
  size_t request_len=strlen(request_path);
  size_t property_len=strlen(property);
  memcpy(path,request_path,request_len);
  path[request_len]=':';
  memcpy(path+request_len+1,property,property_len+1);
  return object_property_peek(root,path);
}

static bool para_sequence_from_request_path(para_sequence* sequence,
                                            object* root,
                                            char* request_path,
                                            char* property) {
  if(!sequence || !root || !para_pathpair_fits(request_path,property)){
    return false;
  }
  sequence->n=object_pathpair_length(root,request_path,property);
  if(sequence->n>PARA_MERGE_MAX){
    return false;
  }
  for(uint16_t i=0;i<sequence->n;i++){
    char* word=object_pathpair_get_n(root,request_path,property,i+1);
    if(!word){ sequence->n=0; return false; }
    sequence->words[i]=word;
  }
  return true;
}


static bool para_sequence_from_text(para_sequence* sequence, const char* text,
                                    char* storage, size_t storage_size) {
  if(!sequence || !snprintf_ok(storage, storage_size, "%s", text? text: "")){
    return false;
  }
  sequence->n = 0;
  char* save = 0;
  for(char* token = strtok_r(storage, " \t\n\r\f\v", &save); token;
      token = strtok_r(0, " \t\n\r\f\v", &save)) {
    if(sequence->n == PARA_MERGE_MAX){
      return false;
    }
    sequence->words[sequence->n++] = token;
  }
  return true;
}

typedef struct {
  const para_sequence* sequence;
} para_text_update;

static bool set_para_text_sequence(object* shadow, void* context) {
  const para_text_update* update = context;
  return object_property_set_values(shadow, "text",
                                    update->sequence->words,
                                    update->sequence->n);
}

static bool para_apply_ui_edit(object* root, char* request_path,
                               para_text_operation operation,
                               uint16_t index, const char* value,
                               const char* expected) {
  para_sequence current = {0}, incoming = {0}, result = {0};
  char incoming_storage[EDIT_RULE_LEN];
  if(!para_sequence_from_request_path(&current,root,request_path,"text")){
    return false;
  }

  if((operation == PARA_SET_TEXT || operation == PARA_PREPEND_TEXT ||
      operation == PARA_APPEND_TEXT || operation == PARA_INSERT_TEXT ||
      operation == PARA_DELETE_EXPECTING_TEXT) &&
     !para_sequence_from_text(&incoming,
       operation == PARA_DELETE_EXPECTING_TEXT? expected: value,
       incoming_storage, sizeof(incoming_storage))){
    return false;
  }

  switch(operation) {
    case PARA_SET_TEXT:
      if(!para_sequence_append(&result, &incoming, 0, incoming.n)){
        return false;
      }
      break;

    case PARA_PREPEND_TEXT:
      if(!para_sequence_append(&result, &incoming, 0, incoming.n) ||
         !para_sequence_append(&result, &current, 0, current.n)){
        return false;
      }
      break;

    case PARA_APPEND_TEXT:
      if(!para_sequence_append(&result, &current, 0, current.n) ||
         !para_sequence_append(&result, &incoming, 0, incoming.n)){
        return false;
      }
      break;

    case PARA_INSERT_TEXT: {
      uint16_t at = index? index - 1: 0;
      if(at > current.n){
        at = current.n;
      }
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &incoming, 0, incoming.n) ||
         !para_sequence_append(&result, &current, at, current.n - at)){
        return false;
      }
      break;
    }

    case PARA_DELETE_TEXT: {
      if(!index){
        break; /* index zero deletes the whole sequence */
      }
      if(index > current.n){
        return false;
      }
      uint16_t at = index - 1;
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &current, at + 1,
                               current.n - at - 1)){
        return false;
      }
      break;
    }

    case PARA_DELETE_EXPECTING_TEXT: {
      if(!index || index > current.n || !incoming.n ||
         (uint32_t)index - 1 + incoming.n > current.n){
        return false;
      }
      uint16_t at = index - 1;
      for(uint16_t i = 0; i < incoming.n; i++)
        if(strcmp(current.words[at + i], incoming.words[i])){
          return false;
        }
      if(!para_sequence_append(&result, &current, 0, at) ||
         !para_sequence_append(&result, &current, at + incoming.n,
                               current.n - at - incoming.n)){
        return false;
      }
      break;
    }
  }

  para_text_update update = { &result };
  return object_transaction_linked(root,request_path,set_para_text_sequence,&update) !=
         OBJECT_TRANSACTION_FAILED;
}

typedef struct {
  const para_sequence* base;
  const para_sequence* desired;
  const char* version;
  const char* target_uid;
} para_intent_update;

static bool update_para_intent(object* shadow, void* context) {
  const para_intent_update* update = context;
  if(!object_property_set_values(shadow, "base-text",
                                update->base->words, update->base->n) ||
     !object_property_set_values(shadow, "text",
                                update->desired->words, update->desired->n) ||
     !object_property_set(shadow, "base-ver-edit", (char*)update->version)){
    return false;
  }
  if(update->target_uid &&
     !object_property_set(shadow, "target-uid", (char*)update->target_uid)){
    return false;
  }
  return object_property_set(shadow, "edit-error", 0);
}

static bool para_update_intent(object* root, char* request_path,
                               const para_sequence* base,
                               const para_sequence* desired,
                               const char* version, const char* target_uid) {
  para_intent_update update = { base, desired, version, target_uid };
  return object_transaction_linked(root,request_path,update_para_intent,&update) !=
         OBJECT_TRANSACTION_FAILED;
}

typedef struct {
  const char* error;
} para_edit_error_update;

static bool set_para_edit_error(object* shadow, void* context) {
  const para_edit_error_update* update = context;
  return object_property_set(shadow, "edit-error", (char*)update->error);
}

static void para_mark_edit_error(object* root, char* request_path,
                                 const char* error) {
  para_edit_error_update update = { error };
  (void)object_transaction_linked(root,request_path,set_para_edit_error,&update);
}

static bool para_pathpair_fits(const char* target_path, const char* property) {
  if(!target_path || !property){
    return false;
  }
  size_t path_len = strlen(target_path);
  size_t property_len = strlen(property);
  return property_len + 1 < MAX_PATH_LEN &&
         path_len < MAX_PATH_LEN - property_len - 1;
}

static bool para_sequence_from_target_path(para_sequence* sequence,
                                           object* root,
                                           char* target_path) {
  if(!sequence || !root || !para_pathpair_fits(target_path, "text")){
    return false;
  }
  sequence->n = object_pathpair_length(root, target_path, "text");
  if(sequence->n > PARA_MERGE_MAX){
    return false;
  }
  for(uint16_t i = 0; i < sequence->n; i++) {
    char* word = object_pathpair_get_n(root, target_path, "text", i + 1);
    if(!word) { sequence->n = 0; return false; }
    sequence->words[i] = word;
  }
  return true;
}

static char* para_target_version_at_path(object* root, char* target_path) {
  if(!root || !para_pathpair_fits(target_path, "ver-edit")){
    return 0;
  }
  return object_pathpair(root, target_path, "ver-edit");
}

static bool para_reset_base(object* root, char* target_path,
                            char* request_path, char* target_uid) {
  para_sequence text = {0};
  if(!para_sequence_from_target_path(&text, root, target_path)){
    return false;
  }
  char* version = para_target_version_at_path(root, target_path);
  if(!version){
    return false;
  }
  return para_update_intent(root,request_path,&text,&text,version,target_uid);
}

typedef enum {
  PARA_LOCAL_INTENT_PENDING,
  PARA_LOCAL_INTENT_SATISFIED,
  PARA_LOCAL_INTENT_REBASE,
  PARA_LOCAL_INTENT_CONFLICT,
  PARA_LOCAL_INTENT_STALE,
  PARA_LOCAL_INTENT_LIMIT
} para_local_intent_state;

/* Inspect the local intent against the paragraph visible on this device.
   The shared merge workspace is consumed immediately by the caller. */
static para_local_intent_state para_inspect_intent(
    object* root, char* target_path, char* request_path,
    para_sequence_workspace** workspace) {
  if(!root || !target_path || !request_path ||
     !object_pathpair(root,request_path,"base-ver-edit")){
    return PARA_LOCAL_INTENT_LIMIT;
  }

  para_sequence_workspace* work = para_sequence_work();
  if(workspace){
    *workspace = work;
  }

  int32_t age = para_intent_version_age_at_paths(root,target_path,request_path);
  if(!para_sequence_from_request_path(&work->base,root,request_path,"base-text") ||
     !para_sequence_from_request_path(&work->desired,root,request_path,"text") ||
     !para_sequence_from_target_path(&work->current, root, target_path)){
    return PARA_LOCAL_INTENT_LIMIT;
  }

  para_merge_result result = para_sequence_merge3(
    &work->base, &work->desired, &work->current, &work->merged);

  if(age < 0){
    return PARA_LOCAL_INTENT_STALE;
  }
  if(result == PARA_MERGE_LIMIT){
    return PARA_LOCAL_INTENT_LIMIT;
  }

  /* An intention already reflected in the visible paragraph is harmless
     to retire. It must not be rebased and applied again. */
  if(result == PARA_MERGE_OK &&
     para_sequence_equal(&work->merged, &work->current)){
    return PARA_LOCAL_INTENT_SATISFIED;
  }

  if(result == PARA_MERGE_CONFLICT){
    return PARA_LOCAL_INTENT_CONFLICT;
  }

  /* A version advance matters even when the text has returned to the exact
     same sequence. Rebase the outstanding intention onto that new version,
     so the target can accept the retry under its N=1 freshness window. */
  if(age > 0 || !para_sequence_equal(&work->base, &work->current)){
    return PARA_LOCAL_INTENT_REBASE;
  }
  return PARA_LOCAL_INTENT_PENDING;
}

static bool para_retry_due(object* root, char* request_path,
                            const char* target_version) {
  char* previous_version = para_request_peek(root,request_path,"retry-target-ver");
  if(!previous_version || strcmp(previous_version, target_version)){
    return true;
  }

  char* last_text = para_request_peek(root,request_path,"retry-at-ms");
  uint32_t last = last_text? (uint32_t)strtoul(last_text, 0, 10): 0;
  uint32_t now = (uint32_t)time_ms();
  return (uint32_t)(now - last) >= PARA_INTENT_RETRY_MS;
}

typedef struct {
  const char* target_version;
  uint32_t retry_at_ms;
} para_retry_update;

static bool increment_para_notify_ping(object* shadow, void* context) {
  const para_retry_update* update = context;
  uint32_t ping = (uint32_t)object_property_int32(shadow, "notify-ping") + 1;
  if(!ping){
    ping = 1;
  }
  return object_property_set_fmt(shadow, "notify-ping", "%lu", (unsigned long)ping) &&
         object_property_set_fmt(shadow, "retry-at-ms", "%lu",
                                 (unsigned long)update->retry_at_ms) &&
         object_property_set(shadow, "retry-target-ver",
                             (char*)update->target_version);
}

static void para_request_send(object* root, char* request_path,
                              char* target_uid,
                              const char* target_version, bool force) {
  (void)target_uid;
  if(!force && !para_retry_due(root,request_path,target_version)){
    return;
  }

  para_retry_update update = {
    .target_version = target_version,
    .retry_at_ms = (uint32_t)time_ms()
  };
  (void)object_transaction_linked(root,request_path,
                                  increment_para_notify_ping,&update);
}

static void para_request_finish_update(object* root, char* target_path,
                                       char* request_path, char* target_uid) {
  if(para_request_values_equal(root,request_path,"base-text","text")){
    return;
  }
  char* version = para_target_version_at_path(root, target_path);
  if(version){
    para_request_send(root,request_path,target_uid,version,true);
  }
}

/* Reconcile the UI-owned intent against the paragraph currently visible here.
   The paragraph itself is the acknowledgement: a satisfied merge retires the
   local request. Any compatible unsatisfied request is rebased onto the latest
   visible version and retried; the target still enforces its N=1 acceptance
   window on each individual delivery. */
static void para_reconcile_intent(char* target_uid, object* root,
                                  char* target_path, char* request_path,
                                  bool send) {
  if(!target_uid || !root || !target_path || !request_path ||
     !object_pathpair(root,request_path,"base-ver-edit")){
    return;
  }

  para_sequence_workspace* work = 0;
  para_local_intent_state state =
    para_inspect_intent(root,target_path,request_path,&work);
  char* version = para_target_version_at_path(root,target_path);
  if(!version){
    return;
  }

  switch(state) {
    case PARA_LOCAL_INTENT_SATISFIED:
      if(!para_update_intent(root,request_path,&work->current,&work->current,version,0)){
        para_mark_edit_error(root,request_path,"update-failed");
      }
      return;

    case PARA_LOCAL_INTENT_STALE:
      para_mark_edit_error(root,request_path,"stale");
      return;

    case PARA_LOCAL_INTENT_LIMIT:
      para_mark_edit_error(root,request_path,"limit");
      return;

    case PARA_LOCAL_INTENT_CONFLICT:
      return;

    case PARA_LOCAL_INTENT_REBASE:
      if(!para_update_intent(root,request_path,&work->current,&work->merged,version,0)) {
        para_mark_edit_error(root,request_path,"update-failed");
        return;
      }
      if(send){
        para_request_send(root,request_path,target_uid,version,true);
      }
      return;

    case PARA_LOCAL_INTENT_PENDING:
      if(send && para_retry_due(root,request_path,version)){
        para_request_send(root,request_path,target_uid,version,false);
      }
      return;
  }
}

static void submit_para_edit(object* root, char* target_path,
                             para_text_operation operation, uint16_t index,
                             const char* value, const char* expected) {
  if(!root || !target_path){
    return;
  }
  char* target_uid = object_property(root,target_path);
  if(!is_uid(target_uid)){
    return;
  }

  char request_path[MAX_PATH_LEN];
  if(!get_or_make_response_path(root,target_uid,"para-edit-intent-",
                                "para edit intent",true,
                                request_path,sizeof(request_path))){
    return;
  }

  bool reset = object_pathpair(root,request_path,"edit-error") != 0;
  if(!reset && object_pathpair(root,request_path,"base-ver-edit")) {
    para_local_intent_state state =
      para_inspect_intent(root,target_path,request_path,0);
    reset = state == PARA_LOCAL_INTENT_CONFLICT ||
            state == PARA_LOCAL_INTENT_STALE ||
            state == PARA_LOCAL_INTENT_LIMIT;
  }

  if(reset) {
    if(!para_reset_base(root,target_path,request_path,target_uid)) {
      para_mark_edit_error(root,request_path,"limit");
      return;
    }
  }
  else {
    para_reconcile_intent(target_uid,root,target_path,request_path,false);
    if(object_pathpair(root,request_path,"edit-error") &&
       !para_reset_base(root,target_path,request_path,target_uid)) {
      para_mark_edit_error(root,request_path,"limit");
      return;
    }
  }

  bool fresh = !object_pathpair(root,request_path,"base-ver-edit") ||
               para_request_values_equal(root,request_path,"base-text","text");
  if(fresh && !para_reset_base(root,target_path,request_path,target_uid)) {
    para_mark_edit_error(root,request_path,"limit");
    return;
  }
  if(!para_apply_ui_edit(root,request_path,operation,index,value,expected)) {
    para_mark_edit_error(root,request_path,"limit");
    return;
  }

  para_request_finish_update(root,target_path,request_path,target_uid);
}

/* Explicit maintenance belongs to the UI evaluation/draw pass, not the
   read-only para_text_view_of() accessor. */
void para_text_view_maintain(char* path) {
  char* target_uid = object_property(user(),path);
  char request_path[MAX_PATH_LEN];
  if(target_uid &&
     get_or_make_response_path(user(),target_uid,"para-edit-intent-",
                               "para edit intent",false,
                               request_path,sizeof(request_path))){
    para_reconcile_intent(target_uid,user(),path,request_path,true);
  }
}

// ------------------------------------------------------------

void para_edit_set(object* root, char* target_path, char* val) {
  if(!root || !target_path || !val){
    return;
  }
  submit_para_edit(root,target_path,PARA_SET_TEXT,0,val,0);
}

void para_edit_prepend(object* root, char* target_path, char* val) {
  if(!root || !target_path || !val){
    return;
  }
  submit_para_edit(root,target_path,PARA_PREPEND_TEXT,0,val,0);
}

void para_edit_append(object* root, char* target_path, char* val) {
  if(!root || !target_path || !val){
    return;
  }
  submit_para_edit(root,target_path,PARA_APPEND_TEXT,0,val,0);
}

void para_edit_insert(object* root, char* target_path, uint16_t index, char* val) {
  if(!root || !target_path || !val){
    return;
  }
  submit_para_edit(root,target_path,PARA_INSERT_TEXT,index,val,0);
}

void para_edit_delete_at(object* root, char* target_path, uint16_t index) {
  if(!root || !target_path){
    return;
  }
  submit_para_edit(root,target_path,PARA_DELETE_TEXT,index,0,0);
}

void para_edit_delete_this(object* root, char* target_path,
                           uint16_t index, char* val) {
  if(!root || !target_path || !val){
    return;
  }
  submit_para_edit(root,target_path,PARA_DELETE_EXPECTING_TEXT,index,0,val);
}

// ------------------------------------------------------------

uint32_t para_edit_intent_version(char* target_uid) {
  if(!is_uid(target_uid)){
    return 0;
  }
  char request_path[MAX_PATH_LEN];
  if(!get_or_make_response_path(user(),target_uid,"para-edit-intent-",
                               "para edit intent",false,
                               request_path,sizeof(request_path))){
    return 0;
  }
  return (uint32_t)object_pathpair_int32(user(),request_path,"Ver");
}

static para_text_view the_para_view;

para_text_view* para_text_view_of(char* path) {
  char* target_uid = object_property(user(),path);
  char request_path[MAX_PATH_LEN];
  bool have_request=target_uid &&
    get_or_make_response_path(user(),target_uid,"para-edit-intent-",
                              "para edit intent",false,
                              request_path,sizeof(request_path));

  bool error = have_request && object_pathpair(user(),request_path,"edit-error");
  bool conflict = false;
  bool pending = have_request && !error &&
                 !para_request_values_equal(user(),request_path,"base-text","text");

  if(have_request && target_uid && pending && !error) {
    para_local_intent_state state =
      para_inspect_intent(user(),path,request_path,0);
    conflict = state == PARA_LOCAL_INTENT_CONFLICT;
    if(state == PARA_LOCAL_INTENT_STALE ||
       state == PARA_LOCAL_INTENT_LIMIT){
      error = true;
    }
  }

  uint16_t n = pending && !error?
    object_pathpair_length(user(),request_path,"text"):
    object_pathpair_length(user(),path,"text");
  if(n > PARA_VIEW_MAX){
    n = PARA_VIEW_MAX;
  }
  the_para_view.n = n;
  the_para_view.pending = pending && !error;
  the_para_view.conflict = conflict;
  the_para_view.error = error;
  return &the_para_view;
}

char* para_text_view_word(para_text_view* view, char* path, uint16_t index) {
  if(!view || !index || index > view->n){
    return 0;
  }
  if(view->pending) {
    char* target_uid = object_property(user(),path);
    char request_path[MAX_PATH_LEN];
    if(!target_uid ||
       !get_or_make_response_path(user(),target_uid,"para-edit-intent-",
                                  "para edit intent",false,
                                  request_path,sizeof(request_path))){
      return 0;
    }
    return object_pathpair_get_n(user(),request_path,"text",index);
  }
  return object_pathpair_get_n(user(),path,"text",index);
}
