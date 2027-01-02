#include "user-2d-internal.h"

typedef struct {
  char* key;
  char* uid;
} response_mapping;

static bool set_response_mapping(object* shadow, void* context) {
  const response_mapping* mapping = context;
  return object_property_set(shadow, mapping->key, mapping->uid);
}

bool get_or_make_response_path(object* user,
                               char* target_uid,
                               const char* prefix,
                               const char* type,
                               bool create,
                               char* path,
                               size_t path_size) {
  if(!user || !is_uid(target_uid) || !prefix || !type || !path || !path_size){
    return false;
  }

  char key[MAX_UID_LEN + 32];
  if(!snprintf_ok(key, sizeof(key), "%s%s", prefix, target_uid)) return false;
  if(!object_pathpair_build(path, path_size, "responses", key)) return false;

  char* user_uid = object_property(user, "UID");

  char* response_uid = object_property(user, path);
  if(response_uid) return object_path_is_local(user, path);
  if(!create) return false;

  object* response = object_new_unpublished(0, 0, (char*)type);
  if(!response) return false;
  if(!object_set_sub_of(response, user_uid)){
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
  if(object_transaction_linked(user, "responses", set_response_mapping, &mapping) ==
     OBJECT_TRANSACTION_FAILED) return false;
  return object_activate(response);
}
