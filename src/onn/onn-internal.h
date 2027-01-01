#ifndef ONN_INTERNAL_H
#define ONN_INTERNAL_H

#include <onn.h>
#include <lib/items.h>

/* These switches control the optional evaluator property-read diagnostics. */
#define NO_PROP_READ_CHECK            // DO_PROP_READ_CHECK
#define NO_PROP_READ_CHECK_STACK_DUMP // DO_PROP_READ_CHECK_STACK_DUMP

/* Shared low-level property-map edit modes used during construction and mutation. */
#define LIST_EDIT_MODE_SET     1
#define LIST_EDIT_MODE_PREPEND 2
#define LIST_EDIT_MODE_APPEND  3
#define LIST_EDIT_MODE_DELETE  4

typedef struct transaction_context transaction_context;

/* ============================================================================
   1. OBJECT CORE — onn.c
   Object representation, lifecycle, construction, persistence and serialisation.
   ============================================================================ */

struct object {
  // --------- on-wire props ---------
  value*      uid;
  value*      version;
  value*      owner;
  list*       devices;
  list*       notifies;
  properties* properties;
  // --------- local props ---------
  bool        live;
  bool        published;
  value*      sub_of;
  value*      evaluator;
  value*      alerted;
  value*      cache;
  value*      persist;
  value*      timer;
  transaction_context* transaction;
};

object* onn_get_from_cache(char* uid);
object* new_shell(value* uid);
bool add_to_cache_and_persist(object* n);
void persistence_save(object* o, bool saving_metadata);
object_edit_result property_edit(object* n, char* key, char* val, uint8_t mode);

/* ============================================================================
   2. OBSERVATION — onn-obs.c
   Linked-path resolution and observing/non-observing property inspection.
   ============================================================================ */

object* find_object(char* uid, char* nuid, bool notify);
item* property_item(object* n, char* path, object* t, bool notify);
size_t property_value_count(item* i);
item* property_value_at(item* i, size_t index);

/* ============================================================================
   3. TRANSACTIONS AND EVALUATORS — onn-txn.c
   Property mutation, atomic commit, notifications, timers and evaluator dispatch.
   ============================================================================ */

struct transaction_context {
  uint8_t timer_action;
  uint32_t timer_revision;
  bool timer_expired;
  list* notify_actions;
};

void set_to_notify(value* uid, void* data, value* alerted, uint64_t timeout);
void remove_to_notify(char* rem_uid);
bool add_notify(object* o, char* notifyuid);
void save_and_notify(object* o);
bool run_any_evaluators(void);
void onn_notification_init(void);
void onn_check_property_read(object* n, char* path, object* root);

#endif
