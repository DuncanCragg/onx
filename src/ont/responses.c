
#include "user-2d-internal.h"

typedef struct {
  char* key;
  char* uid;
} response_mapping;

static bool set_response_mapping(object* shadow, void* context) {
  const response_mapping* mapping = context;
  return object_property_set(shadow, mapping->key, mapping->uid);
}

object* get_or_make_response_for(char*       target_uid,
                                 const char* prefix,
                                 const char* type,
                                 bool        create    ) {
  char key[MAX_UID_LEN + 32];
  if(!snprintf_ok(key, sizeof(key), "%s%s", prefix, target_uid)) return 0;

  char* owner_uid = user? object_property(user, "UID"): 0;
  if(!is_uid(owner_uid)) return 0;

  char* uid = object_property(responses, key);
  object* response = uid? onn_get_from_cache(uid): 0;
  if(response && !object_set_sub_of(response, owner_uid)) return 0;

  if(!response && create){
    response = object_new(0, 0, (char*)type);
    if(!response || !object_set_sub_of(response, owner_uid)) return 0;
    if(!object_property_setwise_insert(response, "Notifying", target_uid)) return 0;
    char response_uid[MAX_UID_LEN];
    snprintf(response_uid, sizeof(response_uid), "%s", object_property(response, "UID"));
    response_mapping mapping = { key, response_uid };
    if(object_transaction(responses, set_response_mapping, &mapping) ==
       OBJECT_TRANSACTION_FAILED) return 0;
    if(!object_activate(response)) return 0;
  }
  return response;
}


