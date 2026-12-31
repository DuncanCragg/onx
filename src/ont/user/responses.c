#include "user-2d-internal.h"

typedef struct {
  char* key;
  char* uid;
} response_mapping;

static bool set_response_mapping(object* shadow, void* context) {
  const response_mapping* mapping = context;
  return object_property_set(shadow, mapping->key, mapping->uid);
}

bool get_or_make_response_path(object* root,
                               char* target_uid,
                               const char* prefix,
                               const char* type,
                               bool create,
                               char* path,
                               size_t path_size) {
  if(!root || !is_uid(target_uid) || !prefix || !type || !path || !path_size){
    return false;
  }

  char key[MAX_UID_LEN + 32];
  if(!snprintf_ok(key, sizeof(key), "%s%s", prefix, target_uid)) return false;
  if(!snprintf_ok(path, path_size, "responses:%s", key)) return false;

  char* parent_uid = object_property(root, "UID");
  if(!is_uid(parent_uid)) return false;

  char* response_uid = object_property(root, path);
  if(response_uid) return object_path_is_local(root, path);
  if(!create) return false;

  object* response = object_new_unpublished(0, 0, (char*)type);
  if(!response) return false;
  if(!object_set_sub_of(response, parent_uid)){
    object_free(response);
    return false;
  }
  if(!object_property_setwise_insert(response, "Notifying", target_uid)){
    object_free(response);
    return false;
  }

  char new_response_uid[MAX_UID_LEN];
  char* new_uid=object_property(response,"UID");
  if(!is_uid(new_uid)){
    object_free(response);
    return false;
  }
  if(!snprintf_ok(new_response_uid,sizeof(new_response_uid),"%s",new_uid)){
    object_free(response);
    return false;
  }
  if(!object_publish(response)){
    object_free(response);
    return false;
  }
  response_mapping mapping = { key, new_response_uid };
  if(object_transaction_linked(root, "responses", set_response_mapping, &mapping) ==
     OBJECT_TRANSACTION_FAILED) return false;
  return object_activate(response);
}
