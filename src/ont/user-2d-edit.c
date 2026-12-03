
#include "user-2d-internal.h"

static object* get_or_create_edit(char* uid) {

  object* edit;
  char* edit_uid=object_property(responses, uid);
  if(edit_uid){
    edit=onn_get_from_cache(edit_uid);
  }
  else{
    edit=object_new(0, 0, "edit rule", 5);

    object_property_set(edit, "edit-target", uid);
    object_property_set(edit, "edit-user",   useruid);
    object_property_add(edit, "Notifying",   uid);

    edit_uid=object_property(edit, "UID");
    object_property_set(responses, uid, edit_uid);
  }
  return edit;
}

static void set_edit_object(char* uid, char* key, uint16_t i, char* fmt, ...){

  #define MAX_UPDATE_PROPERTY_LEN 256
  char upd[MAX_UPDATE_PROPERTY_LEN];

  va_list args;
  va_start(args, fmt);
  int s=vsnprintf(upd, MAX_UPDATE_PROPERTY_LEN, fmt, args);
  va_end(args);
  if(s<0 || s>=MAX_UPDATE_PROPERTY_LEN){ log_write("edit o/f"); return; }

  object* edit=get_or_create_edit(uid);

  char keypath[32];
  if(i) snprintf(keypath, 32, "%s\\:%d", key, i);
  else  snprintf(keypath, 32, "%s",      key);

  // REVISIT: using 4 to index, and what about multiple props?
  // REVISIT: not supposed to run changes on "edit" as "user"
  char prevkey[64]; object_property_key_esc(edit, ":", 4, prevkey, 64);
  if(*prevkey) object_property_set(edit, prevkey, 0);

  object_property_set(edit, keypath, upd);
}

// -------------------- Named edits --------------------------
//
// The update strings ("=> %s @." etc) are the edit-rule syntax: "=>" sets,
// "@." stands for the existing values of the property.

void edit_set(char* target_uid, char* key, char* value){
  if(!target_uid || !value) return;
  set_edit_object(target_uid, key, 0, "=> %s", value);
}

void edit_set_int(char* target_uid, char* key, int value){
  if(!target_uid) return;
  set_edit_object(target_uid, key, 0, "=> %d", value);
}

void edit_list_prepend(char* target_uid, char* key, char* uid){
  if(!target_uid || !uid) return;
  set_edit_object(target_uid, key, 0, "=> %s @.", uid);
}

void edit_list_append(char* target_uid, char* key, char* uid){
  if(!target_uid || !uid) return;
  set_edit_object(target_uid, key, 0, "=> @. %s", uid);
}

void edit_delete(char* target_uid, char* key, uint16_t index){
  if(!target_uid) return;
  set_edit_object(target_uid, key, index, "=>");
}

void edit_inventory_add(char* uid){
  edit_list_prepend(inventoryuid, "list", uid);
}

void edit_inventory_remove_first(void){
  edit_delete(inventoryuid, "list", 1);
}

// -------------------- Object creation --------------------------

object* create_new_object_like_others() {

  char* newtype="list editable";

  if(object_property_contains(user, "viewing:is", "text")){
    newtype="text editable";
  }
  else{
    uint16_t ll = object_property_length(user, "viewing:list");
    if(ll==0){
      newtype="text editable";
    }
    else{
      if( object_property_contains(user, "viewing:list:1:is", "text") &&
         !object_property_contains(user, "viewing:list:1:is", "list")    ){

        newtype="text editable";
      }
    }
  }

  object* r=object_new(0, 0, newtype, 4);

  if(!strcmp(newtype, "text editable")){
    object_set_evaluator(r, "notes");
    object_property_set(r, "text", "--");
  }
  else{
    object_set_evaluator(r, "editable");
  //object_property_set(r, "list", "--");
  }

  if(r) onn_run_evaluators(object_property(r, "UID"), 0);

  return r;
}

void sprintf_propname_from_inv_is(char* propname, uint16_t len){
  if(!len) return;
  uint16_t ln=object_property_length(user, "inventory:list:1:is");
  uint16_t s=0;
  for(uint16_t j=1; j <= ln; j++){
    char* is=object_property_get_n(user, "inventory:list:1:is", j);
    if(!strcmp(is, "editable")) continue;
    s+=snprintf(propname+s, len-s, "%s", is);
    if(s>=len) break; // snprintf returns the untruncated length
    s+=snprintf(propname+s, len-s, "-");
    if(s>=len) break;
  }
  if(s==0)       propname[0]=0;     // nothing added: was a write before the buffer
  else if(s<len) propname[s-1]=0;   // strip the trailing "-"
  else           propname[len-1]=0; // truncated
}
