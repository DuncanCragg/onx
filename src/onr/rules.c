
#include <stdio.h>
#include <string.h>

#include <onx/log.h>

#include <onn.h>
#include <onr.h>


static bool rule_is_applicable(object* o, char* rulepath) {

  char ispath[MAX_PATH_LEN];
  snprintf(ispath, sizeof(ispath), "%sis", rulepath);

  if(!object_property_contains(o, ispath, "rule"))
    return false;

  uint16_t n=object_property_length(o, ispath);

  for(uint16_t i=1; i<=n; i++) {
    char* type=object_property_get_n(o, ispath, i);

    if(!type || !strcmp(type,"rule") || !strcmp(type,"editable"))
      continue;

    if(!object_property_contains(o, "is", type))
      return false;
  }

  return true;
}

static void evaluate_literal_rule(object* o, char* rulepath) {

  if(!rule_is_applicable(o, rulepath)) return;

  int16_t n=object_property_size(o, rulepath);

  char key_to_set[128];
  char value_to_set[128];
  bool found=false;

  for(int16_t i=1; i<=n; i++) {

    char key[128];

    if(!object_property_key_esc(o, rulepath, i,
                                key, sizeof(key)))
      continue;

    if(!strcmp(key,"is") || !strcmp(key,"when") ||
       !strcmp(key,"Rules") || !strcmp(key,"Rule"))
      continue;

    if(found) return;

    char path[MAX_PATH_LEN];

    snprintf(path, sizeof(path), "%s%s", rulepath, key);

    uint16_t len=object_property_length(o,path);

    if(len!=2 && len!=3) return;

    char* lhs=0;
    char* op=0;
    char* rhs=0;

    if(len==2) {
      op =object_property_get_n(o,path,1);
      rhs=object_property_get_n(o,path,2);

      if(!op || strcmp(op,"=>")) return;
    }
    else if(len==3) {
      lhs=object_property_get_n(o,path,1);
      op =object_property_get_n(o,path,2);
      rhs=object_property_get_n(o,path,3);

      if(!lhs || !op || !rhs || strcmp(op,"=>"))
        return;

      if(object_property_length(o,key)!=1)
        return;

      char* actual=object_property_get_n(o,key,1);
      if(!actual || strcmp(actual,lhs))
        return;
    }
    else return;

    /* Resolve references. */

    char resolved[128];

    if(rhs[0]=='@') {


      char* v=object_property(o,rhs+1);


      if(!v) return;

      snprintf(resolved,sizeof(resolved),"%s",v);
      rhs=resolved;
    }

    snprintf(key_to_set,sizeof(key_to_set),"%s",key);
    snprintf(value_to_set,sizeof(value_to_set),"%s",rhs);

    found=true;
  }

  if(found)
    object_property_set(o,key_to_set,value_to_set);
}

bool evaluate_onr_rule(object* o, void* d) {

  uint16_t n=object_property_length(o,"Rules");

  for(uint16_t i=1; i<=n; i++) {

    char* uid=object_property_get_n(o, "Rules", i);
    if(!is_uid(uid)) continue;

    char rulepath[MAX_PATH_LEN];
    snprintf(rulepath,sizeof(rulepath),"Rules:%u:",i);

    evaluate_literal_rule(o,rulepath);
  }

  return true;
}

