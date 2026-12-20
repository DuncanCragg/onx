
#include "user-2d-internal.h"

object* get_or_make_response_for(char*       target_uid,
                                 const char* prefix,
                                 const char* type,
                                 uint8_t     max_props,
                                 bool        create    ) {
  char key[MAX_UID_LEN + 32];
  if(!vsnprintf_ok(key, sizeof(key), "%s%s", prefix, target_uid)) return 0;

  char* uid = object_property(responses, key);
  object* response = uid? onn_get_from_cache(uid): 0;

  if(!response && create){
    response = object_new(0, 0, (char*)type, max_props);
    if(!response) return 0;
    if(!object_property_setwise_insert(response, "Notifying", target_uid)) return 0;
    char response_uid[MAX_UID_LEN];
    snprintf(response_uid, sizeof(response_uid), "%s", object_property(response, "UID"));
    if(!object_property_set(responses, key, response_uid)) return 0;
  }
  return response;
}


