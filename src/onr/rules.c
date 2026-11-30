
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

#define MAX_PENDING_REWRITES 8
#define RULE_STR_LEN 128

typedef struct {
  char key[RULE_STR_LEN];
  char value[RULE_STR_LEN];   /* empty string means delete the property */
} pending_rewrite;

/** Top-level rule keys that are not conditions on the target (cf. Java ignoreTopLevelNoise). */
static bool is_reserved_rule_key(const char* key) {
  return !strcmp(key,"is")       || !strcmp(key,"when")     ||
         !strcmp(key,"Rules")    || !strcmp(key,"Rule")     ||
         !strcmp(key,"watching") || !strcmp(key,"editable") ||
         !strcmp(key,"user");
}

/** Does target property `key` match rule values [from..to] (1-based, inclusive)
    of the rule property at `rulepath`? Pure check: reads only, writes nothing.

      #       target property is absent
      *       target property is present (any value)
      v1 v2.. target holds exactly these values, in order

    This is the single place new condition forms get added. */
static bool match_values(object* o, char* key, char* rulepath,
                         uint16_t from, uint16_t to) {

  uint16_t count=to-from+1;
  uint16_t have=object_property_length(o,key);

  if(count==1) {
    char* v=object_property_get_n(o,rulepath,from);
    if(v && !strcmp(v,"#")) return have==0;
    if(v && !strcmp(v,"*")) return have!=0;
  }

  if(have!=count) return false;

  for(uint16_t i=0; i<count; i++) {
    char* a=object_property_get_n(o,key,i+1);
    char* b=object_property_get_n(o,rulepath,from+i);
    if(!a || !b || strcmp(a,b)) return false;
  }
  return true;
}

/** Pass 1: check every condition and collect rewrites. Touches nothing on the target. */
static bool scan_literal_rule(object* o, char* rulepath,
                              pending_rewrite* pending, int* npending) {

  int16_t n=object_property_size(o, rulepath);

  for(int16_t i=1; i<=n; i++) {

    char key[RULE_STR_LEN];

    if(!object_property_key_esc(o, rulepath, i, key, sizeof(key)))
      continue;

    if(is_reserved_rule_key(key))
      continue;

    char path[MAX_PATH_LEN];
    snprintf(path, sizeof(path), "%s%s", rulepath, key);

    uint16_t len=object_property_length(o,path);
    if(len==0) return false;

    /* Find a "=>" among the values, if any. */

    uint16_t arrow=0;
    for(uint16_t j=1; j<=len; j++) {
      char* e=object_property_get_n(o,path,j);
      if(e && !strcmp(e,"=>")){ arrow=j; break; }
    }

    /* Plain condition. */

    if(!arrow) {
      if(!match_values(o,key,path,1,len)) return false;
      continue;
    }

    /* Rewrite: "=> rhs" or "lhs... => rhs" with a single-value rhs. */

    if(len!=arrow+1) return false;

    if(arrow>1 && !match_values(o,key,path,1,arrow-1)) return false;

    char* rhs=object_property_get_n(o,path,len);
    if(!rhs) return false;

    char resolved[RULE_STR_LEN];

    if(!strcmp(rhs,"#")) {
      resolved[0]=0;                       /* "=> #" deletes the target property */
      rhs=resolved;
    }
    else if(rhs[0]=='@') {
      char* v=object_property(o,rhs+1);
      if(!v) return false;
      snprintf(resolved,sizeof(resolved),"%s",v);
      rhs=resolved;
    }

    if(*npending>=MAX_PENDING_REWRITES) return false;

    pending_rewrite* pr=&pending[(*npending)++];
    snprintf(pr->key,  sizeof(pr->key),  "%s", key);
    snprintf(pr->value,sizeof(pr->value),"%s", rhs);
  }

  return true;
}

static void evaluate_literal_rule(object* o, char* rulepath) {

  if(!rule_is_applicable(o, rulepath)) return;

  pending_rewrite pending[MAX_PENDING_REWRITES];
  int npending=0;

  /* Pass 1: every condition must match; rewrites are only collected. */
  if(!scan_literal_rule(o, rulepath, pending, &npending)) return;

  /* Pass 2: whole rule matched, so apply the rewrites. */
  for(int i=0; i<npending; i++)
    object_property_set(o, pending[i].key, pending[i].value);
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

