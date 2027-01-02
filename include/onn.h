#ifndef ONN_H
#define ONN_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include <lib/items.h> // only for list

// -----------------------------------------------------------------------
// REVISIT: check these are enough!

#define MAX_UID_LEN 128
#define MAX_VER_LEN  16
#define MAX_CCH_LEN  32

#define MAX_OBJ_TEXT_LEN 2048
#define MAX_PATH_LEN      256
#define MAX_OBJECTS       128
#define MAX_DB_OBJECTS   1024
#define MAX_TO_NOTIFY      64

#define OBJECT_MAX_NOTIFIES 32
#define OBJECT_MAX_DEVICES  32

/** The actual Object. */
typedef struct object object;

/** Result of an ONN mutation. FAILED is zero; either successful result is non-zero. */
typedef enum {
  OBJECT_RESULT_FAILED,
  OBJECT_RESULT_UNCHANGED,
  OBJECT_RESULT_CHANGED
} object_result;

typedef object_result object_edit_result;
typedef object_result object_transaction_result;

#define OBJECT_EDIT_FAILED     OBJECT_RESULT_FAILED
#define OBJECT_EDIT_UNCHANGED  OBJECT_RESULT_UNCHANGED
#define OBJECT_EDIT_CHANGED    OBJECT_RESULT_CHANGED

/* Keep the transaction-specific names as aliases for existing callers. */
#define OBJECT_TRANSACTION_FAILED     OBJECT_RESULT_FAILED
#define OBJECT_TRANSACTION_UNCHANGED  OBJECT_RESULT_UNCHANGED
#define OBJECT_TRANSACTION_CHANGED    OBJECT_RESULT_CHANGED

/** Mutate the supplied working copy; return false to discard the transaction. */
typedef bool (*object_transaction_mutator)(object* shadow, void* context);

/** Return false to roll back this evaluator transaction and stop the chain.
    Evaluators run only for objects owned by this ONX. */
typedef bool (*onn_evaluator)(struct object* n, void* data);

/** value struct for passing around OBS: message data. */
typedef struct {
  char* uid;
  char* dev;
} observe;

// --------------------------------------------------------------------

/** create a new local Object.
    uid:       if any (will generate one otherwise)
    evaluator: name of callback function, set in onn_set_evaluators(), to get and set values on this Object
    type:       space-separated type tags (e.g. "light button")
 */
object* object_new(char* uid, char* evaluator, char* type);

/** Construct a local object without inserting it into the ONN cache or
    persistence. The caller owns the object until publication or explicit free. */
object* object_new_unpublished(char* uid, char* evaluator, char* type);

/** Publish a locally constructed, unpublished object into the ONN cache and
    persistence. On success ONN owns the object; it must still be constructing. */
bool object_publish(object* n);

/** create a new local Object from text. */
object* object_new_from(char* text);

/** Mark an object live and request an evaluator run.
    The request is coalesced with an identical pending request, so callers may
    use activation to ensure an evaluation is queued even when the object is
    already live. It must be called on the owning object, not a transaction
    shadow. Objects restored from persistence are activated by ONN. */
bool object_activate(object* n);

/** As above, but pass caller-supplied data to the evaluator run. */
bool object_activate_with_data(object* n, void* data);

/** Query whether an object has entered its live phase. */
bool object_is_live(object* n);

/** The local configuration setters object_set_evaluator(),
    object_set_cache() and object_set_persist() operate on canonical object
    pointers, not transaction shadows. They are privileged ONN control-plane
    operations rather than property edits: they may be used while constructing
    or live, apply immediately, and are not part of evaluator transaction
    commit or rollback. Changes to published objects queue persistence of the
    updated metadata. */

/** Read an object's Owner UID, or null if it is absent or invalid. Property
    edits cannot change it; ownership transfer is not implemented yet. Received
    replicas without a valid Owner are rejected. */
char* object_get_owner(object* n);

/** Set or clear the local evaluator callback without queuing an evaluation. */
void object_set_evaluator(object* n, char* evaluator);

/** Assign an immutable, persisted direct evaluator-parent relationship to a
    local helper. The helper inherits the parent's Owner; Sub-Of stays local. */
bool object_set_sub_of(object* n, char* parent_uid);

/** Return the helper's direct evaluator-parent object UID, or null. */
char* object_get_sub_of(object* n);

/** Set or unset the Cache: keep-active restart flag. */
void object_set_cache(object* n, char* cache);

/** read Cache: (keep-active) flag. */
char* object_get_cache(object* n);

/** Set the persistence policy: unset writes on the next flush, "sync" writes
    at once, and a number N saves content at every Nth Ver. */
void object_set_persist(object* n, char* persist);

/** read persist prop */
char* object_get_persist(object* n);

/* ------------------- property mutation -------------------------------------- */
/* Direct property edits are permitted while an object is constructing. Once
   live, edits require a transaction on the object's own evaluator target, or
   on an evaluator-less helper owned by that evaluator through Sub-Of. */

/** Set a property value; an empty value deletes at path. FAILED means invalid or
    unsuccessful, UNCHANGED means the requested state already holds, and
    CHANGED means the mutation or requested side effect was performed. */
object_edit_result object_property_set(object* n, char* path, char* val);

/** Remove this value. A missing value is a successful UNCHANGED result. */
object_edit_result object_property_remove(object* n, char* path, char* val);

/** Append a value to a property. */
object_edit_result object_property_add(object* n, char* path, char* val);
#define object_property_append(n, path, val) object_property_add(n, path, val)

/** Insert a value into a property; an unindexed path prepends it. */
object_edit_result object_property_insert(object* n, char* path, char* val);
#define object_property_prepend(n, path, val) object_property_insert(n, path, val)

/** Ensure a value is present. An existing ordinary value returns UNCHANGED.
    Inserting an existing Notifying UID requests a re-alert and returns CHANGED. */
object_edit_result object_property_setwise_insert(object* n, char* path, char* val);

/** Set a value at an index in a property. */
object_edit_result object_property_set_n(object* n, char* path, uint16_t index, char* val);

/** Set a top-level rule property whose literal key is key or key:index.
    Unlike object_property_set_n(), index is part of the property key, not an
    index into a list-valued property. */
object_edit_result object_property_set_key_index(object* n, const char* key,
                                                 uint16_t index, char* val);

/** Set a property value using a printf format string. */
object_edit_result object_property_set_fmt(object* n, char* path, char* fmt, ... /* <any> val, ... */);

/** Replace the values at path; supports direct and indexed paths. Identical
    contents return UNCHANGED. Finish the argument list with 0! */
object_edit_result object_property_set_list(object* n, char* path, ... /* char* val, ..., 0 */); // REVISIT: do array trick

/** Append one or more values to a property; if absent, the first creates it.
    Finish the argument list with 0! */
object_edit_result object_property_add_list(object* n, char* path, ... /* char* val, ..., 0 */); // REVISIT: do array trick

/** Copy the source property value or list to a direct destination property.
    The copied item owns its own references and independent list storage. */
object_edit_result object_property_copy(object* n, char* source_path, char* destination_path);

/** Set a direct property from an array of values. Zero values deletes the
    property; one value is stored as a value; multiple values as a list.
    Identical property contents succeed without changing insertion order or Ver. */
object_edit_result object_property_set_values(object* n, char* path,
                                const char* const values[], size_t count);
/* ------------------------------------------------------------------------------ */

/** Apply ordinary property edits atomically to a private shadow copy.
    The callback must mutate only the supplied shadow and return false to abort.
    UID, Ver, Devices, Notify, Eval, Cache, Persist, Alerted and Owner are not editable.
    Timer and Notifying edits are staged and applied when the transaction commits;
    subscription actions are coalesced at commit. A successful no-op does not
    commit; ordinary property changes increment Ver once and are persisted/notified
    once. Nested transactions are savepoints; linked-object reads observe
    their targets at every transaction depth unless an explicit peek API is used.
    Live targets are restricted to their own evaluator or an owned,
    evaluator-less helper. */
object_transaction_result object_transaction(object* n,
                                             object_transaction_mutator mutate,
                                             void* context);

/** Resolve a UID-valued link from the active evaluator object and transact
    on its target. The path traversal and target resolution establish the
    normal ONN observations. root must be the active evaluator object or
    its transaction shadow. */
object_transaction_result object_transaction_linked(object* root,
                                                    char* path,
                                                    object_transaction_mutator mutate,
                                                    void* context);

// -------------- getters --------------------------------------------------

/* Property reads should target the active evaluator object, one of its declared
   helpers, or an object reached by linked-path traversal. Objects still constructing
   and the local root are exempt. UID is always readable, and evaluator shadows match
   their canonical object by UID. Defining DO_PROP_READ_CHECK logs direct property
   reads outside these cases. */

/** return single property value or nothing if it's a list. */
char* object_property(object* n, char* path);

/** Build path1:path2 from non-empty, already-encoded path components.
    An unescaped trailing colon on path1 is treated as the separator. The result
    must fit both path_size and MAX_PATH_LEN. */
bool object_pathpair_build(char* path, size_t path_size,
                           const char* path1, const char* path2);

/** Append an unescaped list index to an already-encoded path. An unescaped
    trailing colon is treated as the separator. Index zero is invalid. The
    result must fit both path_size and MAX_PATH_LEN. */
bool object_path_index_build(char* path, size_t path_size,
                             const char* base_path, uint16_t index);

/** Build the path to a linked object at an index in a list. An unescaped
    trailing colon on base_path is treated as the separator. The result ends
    with a colon so subsequent components address properties of that object. */
bool object_path_index_link_build(char* path, size_t path_size,
                                  const char* base_path, uint16_t index);

/** Escape literal colons in a property key so it is safe as one ONN path
    component. The result must fit both key_size and MAX_PATH_LEN. */
bool object_path_key_escape(char* escaped_key, size_t key_size,
                            const char* key);

/** Path-pair variants combine non-empty path1:path2 and fail closed if
    either component is null/empty or the complete path cannot fit in
    MAX_PATH_LEN. Invalid paths return the neutral result for the return type. */
char* object_pathpair(object* n, char* path1, char* path2);

/** return property value or nothing if it's a list; don't observe any sub-objects on the path. */
char* object_property_peek(object* n, char* path);

/** As object_pathpair, without observing linked objects on the path. */
char* object_pathpair_peek(object* n, char* path1, char* path2);

/** Return whether the object referenced at path is local. This is a normal
    linked read and observes the referenced object. Returns false when path
    does not resolve to an object UID. */
bool object_path_is_local(object* n, char* path);

/** Comparison predicates accept full ONN paths, including nested and indexed paths.
    For *_is and *_contains, a null or empty expected value matches an absent
    property. Pass a non-empty expected value when absence must not match. */

/** Return whether path resolves to one value equal to expected. */
bool  object_property_is(object* n, char* path, char* expected);

/** As object_property_is, using the combined path path1:path2. */
bool  object_pathpair_is(object* n, char* path1, char* path2, char* expected);

/** As object_property_is, without observing linked objects on the path. */
bool  object_property_is_peek(object* n, char* path, char* expected);

/** Return whether expected is present in the value or list at path. */
bool  object_property_contains(object* n, char* path, char* expected);

/** As object_property_contains, using the combined path path1:path2. */
bool  object_pathpair_contains(object* n, char* path1, char* path2, char* expected);

/** As object_property_contains, without observing linked objects on the path. */
bool  object_property_contains_peek(object* n, char* path, char* expected);

/** Compare the ordered values exposed by two property paths. An unindexed
    single value and its :1 path refer to the same value; two absent properties
    also compare equal. */
bool object_property_values_equal(object* n, char* path1, char* path2);

/** return 32-bit signed integer parsed from string; returns 0 for all failure cases. */
int32_t object_property_int32(object* n, char* path);

/** return 32-bit signed integer parsed from string; returns 0 for all failure cases; two-part path list */
int32_t object_pathpair_int32(object* n, char* path1, char* path2);

/** return how many items there are at a path. */
uint16_t object_property_length(object* n, char* path);

/** return how many items there are at a path; two-part path list */
uint16_t object_pathpair_length(object* n, char* path1, char* path2);

/** return property value at path and index into list; index 1 also addresses a
    single value. */
char* object_property_get_n(object* n, char* path, uint16_t index);

/** return property value at path and index into list; index 1 also addresses a
    single value; two-part path list */
char* object_pathpair_get_n(object* n, char* path1, char* path2, uint16_t index);

/** return how many properties there are at a path, or -1 if it's not a properties there. */
int16_t object_property_size(object* n, char* path);

/** return property key at path and index into properties. */
char* object_property_key(object* n, char* path, uint16_t index);

/** return property value at path and index into properties. */
char* object_property_val(object* n, char* path, uint16_t index);

/** as object_property_key but escape any colons. */
char* object_property_key_esc(object* n, char* path, uint16_t index, char* keyesc, uint8_t len);

/* for style argument of object_to_text; bigger numbers more verbose. */
#define OBJECT_TO_TEXT_NETWORK 1
#define OBJECT_TO_TEXT_PERSIST 2
#define OBJECT_TO_TEXT_LOG     3

/** Object to text; supply your own buffer, b, of length s, which is returned. */
char* object_to_text(object* n, char* b, uint16_t s, int style);

/** Object uid to text; supply your own buffer, b, of length s. */
char* object_uid_to_text(char* uid, char* b, uint16_t s, int style);

/** make an OBS: string in this buffer. */
char* observe_uid_to_text(char* uid, char* b, uint16_t s);

/** OBS from text. */
observe observe_from_text(char* u);

/** log out the Object */
void object_log(object* n);

/** true if it's a UID. */
bool is_uid(char* uid);

/** true if it's a local Object (hosted/animated in this ONX). */
bool is_local(char* uid);

/** true if it's a local Object (hosted/animated in this ONX). */
bool object_is_local(object* o);

/** true if it's a remote Object. */
bool object_is_remote(object* o);

bool is_shell(char* uid);

bool object_is_shell(object* o);

bool object_is_device(object* o);

bool object_is_local_device(object* o);

bool object_is_remote_device(object* o);

/** free Object and properties */
void object_free(object* n);

// --------------------------------------------------------------------

/** the device Object for this device. */
extern object* onn_device_object;

// --------------------------------------------------------------------

/** set things up. */
void onn_init();

/** get direct access to the "local root" object of your object graph.
  * returns the local root, restores it from persistence when necessary
  * returns null when no local root exists, unless you set make_if_none */
object* onn_local_root(bool make_if_none);

/** Request an object's evaluator chain, passing data to each evaluator.
    Remote replicas are not evaluated on this ONX. */
void onn_run_evaluators(char* uid, void* data);

/** True when an ONN notification is ready for dispatch. Future timers and
    unrelated platform keep-awake activity are excluded. */
bool onn_has_pending_evaluator_work(void);

/** set the evaluator mapping from name to evaluator function chain. must finish list with 0! */
void onn_set_evaluators(char* name, ... /* onn_evaluator evaluator, ..., 0 */); // REVISIT: do array trick

/** call this to give CPU to ONN.
    returns true if the main loop cannot sleep yet */
bool onn_loop();

/** log out all the objects in the cache. */
void onn_show_cache();

/** log out all the notifies pending. */
void onn_show_notify();

/** remove Object from the cache. */
void onn_un_cache(char* uid);

/** remove all Objects from the cache; flushes to persistence first. */
void onn_clear_cache();

/** force immediate persist of pending object changes */
void onn_persist_flush();

// --------------------------------------------------------------------

/** sector size and count for the database storage implementation. */
extern const uint16_t onn_database_storage_sector_size;
extern const uint16_t onn_database_storage_sector_count;

/** UIDs generated as "uid-<prefix>-xxxx-xxxx-xxxx" */
extern const char* onn_test_uid_prefix;

/** flag to clear the database prior to testing, etc. */
extern const bool  onn_test_clear_db;

/** for testing */
void onn_persist_reload();
void onn_persist_wipe();
void onn_persist_show();

// "flash", "test", "null" are current choices
char* onn_persist_type();

// --------------------------------------------------------------------

/** Copy a property value or its non-UID scalar list elements into caller storage.
    List elements are returned space-separated. Returns buffer, or NULL if there
    is no printable value or the complete result does not fit. */
char* object_property_values_into(object* n, char* path,
                                  char* buffer, size_t size);

// --------------------------------------------------------------------

#endif
