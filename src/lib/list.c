#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stddef.h>

#include <lib/items.h>
#include <onx/mem.h>
#include <onx/log.h>

/* A conventional dynamically-grown vector. Growth is geometric, so append is
   amortised O(1); indexed access is O(1), while insertion/deletion is O(n). */
typedef struct list {
  item_type type;
  size_t    capacity;
  size_t    size;
  void**    vals;
} list;

#define LIST_INITIAL_CAPACITY 4

static bool list_reserve(list* li, size_t needed) {
  if(!li) return false;
  if(needed <= li->capacity) return true;
  if(needed > SIZE_MAX / sizeof(*li->vals)) return false;

  size_t capacity = li->capacity? li->capacity: LIST_INITIAL_CAPACITY;
  while(capacity < needed) {
    if(capacity > SIZE_MAX / 2) {
      capacity = needed;
      break;
    }
    capacity *= 2;
  }
  if(capacity > SIZE_MAX / sizeof(*li->vals)) return false;

  void** vals = mem_alloc(capacity * sizeof(*vals));
  if(!vals) return false;
  if(li->size) memcpy(vals, li->vals, li->size * sizeof(*vals));
  mem_free(li->vals);
  li->vals = vals;
  li->capacity = capacity;
  return true;
}

list* list_new(void) {
  list* li = mem_alloc(sizeof(*li));
  if(!li) return 0;
  li->type = ITEM_LIST;
  li->capacity = 0;
  li->size = 0;
  li->vals = 0;
  return li;
}

/* Parse whitespace-separated values without strtok's process-global state.
   The returned list owns one reference to each interned value. */
list* list_vals_new_from(char* text) {
  list* li = list_new();
  if(!li) return 0;
  if(!text || !*text) return li;

  char* copy = mem_strdup(text);
  if(!copy) {
    list_free(li, true);
    return 0;
  }

  char* p = copy;
  while(*p) {
    while(*p && isspace((unsigned char)*p)) p++;
    if(!*p) break;

    char* token = p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p) *p++ = 0;

    value* v = value_new(token);
    if(!v || !list_add(li, v)) {
      value_free(v);
      list_free(li, true);
      mem_freestr(copy);
      return 0;
    }
  }

  mem_freestr(copy);
  return li;
}

/* Copy a caller-owned pointer array. Ownership of its elements is unchanged. */
list* list_new_from_array(void** items, size_t count) {
  if(count && !items) return 0;
  list* li = list_new();
  if(!li) return 0;
  if(!list_reserve(li, count)) {
    list_free(li, false);
    return 0;
  }
  if(count) memcpy(li->vals, items, count * sizeof(*li->vals));
  li->size = count;
  return li;
}

/* Historical list_copy is intentionally shallow: it copies pointer slots only. */
list* list_copy(list* li) {
  if(!li) return 0;
  return list_new_from_array(li->vals, li->size);
}

/* Deep-copy a value sequence. Values are immutable and interned, so only
   their references need to be retained; the list storage itself is distinct. */
list* list_vals_copy(list* li) {
  if(!li) return 0;
  list* copy = list_new();
  if(!copy) return 0;
  for(size_t i = 0; i < li->size; i++) {
    value* v = (value*)li->vals[i];
    if(!item_is_type(v, ITEM_VALUE)) {
      list_free(copy, true);
      return 0;
    }
    value* ref = value_ref(v);
    if(!ref || !list_add(copy, ref)) {
      value_free(ref);
      list_free(copy, true);
      return 0;
    }
  }
  return copy;
}

/* list_add transfers the supplied pointer to the list. NULL is permitted for
   the generic pointer-list use of list_new_from(). */
bool list_add(list* li, void* val) {
  if(!li || li->size == SIZE_MAX || !list_reserve(li, li->size + 1)) return false;
  li->vals[li->size++] = val;
  return true;
}

bool list_vals_add(list* li, char* v) {
  if(!li || !v) return false;
  value* item = value_new(v);
  if(!item) return false;
  if(!list_add(li, item)) {
    value_free(item);
    return false;
  }
  return true;
}

/* Append v as a value if it is not already present. */
bool list_vals_set_add(list* li, char* v) {
  if(!li || !v) return false;
  if(list_vals_has(li, v)) return true;
  return list_vals_add(li, v);
}

/* Merge value lists by retaining a reference for each newly-added value.
   The source and destination therefore remain independently ownable. */
bool list_vals_set_add_all(list* li, list* lj) {
  if(!li) return false;
  if(!lj || !lj->size) return true;
  for(size_t i = 0; i < lj->size; i++) {
    value* v = (value*)lj->vals[i];
    if(!item_is_type(v, ITEM_VALUE)) return false;
    if(list_vals_has(li, value_string(v))) continue;
    value* ref = value_ref(v);
    if(!ref || !list_add(li, ref)) {
      value_free(ref);
      return false;
    }
  }
  return true;
}

bool list_ins_n(list* li, size_t index, void* val) {
  if(!li || index == 0 || index - 1 > li->size ||
     li->size == SIZE_MAX || !list_reserve(li, li->size + 1)) return false;

  size_t at = index - 1;
  for(size_t i = li->size; i > at; i--) li->vals[i] = li->vals[i - 1];
  li->vals[at] = val;
  li->size++;
  return true;
}

/* Insert v as a value at the front if it is not already present. */
bool list_vals_set_ins(list* li, char* v) {
  if(!li || !v) return false;
  if(list_vals_has(li, v)) return true;
  value* item = value_new(v);
  if(!item) return false;
  if(!list_ins_n(li, 1, item)) {
    value_free(item);
    return false;
  }
  return true;
}

bool list_vals_set_del(list* li, char* v) {
  if(!li || !v) return false;
  size_t index = list_vals_has(li, v);
  if(!index) return false;
  value_free((value*)list_del_n(li, index));
  return true;
}

void* list_items_del(list* li, item* it) {
  return list_del_n(li, list_items_find(li, it));
}

bool list_set_n(list* li, size_t index, void* val) {
  if(!li || index == 0 || index > li->size) return false;
  li->vals[index - 1] = val;
  return true;
}

void* list_get_n(list* li, size_t index) {
  if(!li || index == 0 || index > li->size) return 0;
  return li->vals[index - 1];
}

void* list_del_n(list* li, size_t index) {
  if(!li || index == 0 || index > li->size) return 0;
  size_t at = index - 1;
  void* item = li->vals[at];
  for(size_t i = at; i + 1 < li->size; i++) li->vals[i] = li->vals[i + 1];
  li->vals[--li->size] = 0;
  return item;
}

size_t list_size(list* li) {
  return li? li->size: 0;
}

bool list_vals_equal(list* l1, list* l2) {
  if(!l1) return !l2;
  if(!l2) return false;
  if(l1 == l2) return true;
  if(l1->size != l2->size) return false;
  for(size_t i = 0; i < l1->size; i++) {
    if(!item_is_type(l1->vals[i], ITEM_VALUE) ||
       !item_is_type(l2->vals[i], ITEM_VALUE) ||
       !value_equal((value*)l1->vals[i], (value*)l2->vals[i])) return false;
  }
  return true;
}

/* Return the one-based index if a value list contains v. */
size_t list_vals_has(list* li, char* v) {
  if(!li || !v) return 0;
  for(size_t i = 0; i < li->size; i++) {
    if(!item_is_type(li->vals[i], ITEM_VALUE)) return 0;
    if(value_is((value*)li->vals[i], v)) return i + 1;
  }
  return 0;
}

size_t list_items_find(list* li, item* it) {
  if(!li || !it) return 0;
  for(size_t i = 0; i < li->size; i++) {
    if(item_equal((item*)li->vals[i], it)) return i + 1;
  }
  return 0;
}

void list_clear(list* li, bool free_items) {
  if(!li) return;
  if(free_items) {
    for(size_t i = 0; i < li->size; i++) item_free((item*)li->vals[i]);
  }
  if(li->vals && li->size) memset(li->vals, 0, li->size * sizeof(*li->vals));
  li->size = 0;
}

void list_free(list* li, bool free_items) {
  if(!li) return;
  list_clear(li, free_items);
  mem_free(li->vals);
  mem_free(li);
}

char* list_to_text(list* li, char* b, uint16_t s) {
  if(!b || !s) return b;
  if(!li) { *b = 0; return b; }
  *b = 0;
  if(!li->size) return b;

  size_t ln = 0;
  for(size_t i = 0; i < li->size; i++) {
    if(ln >= s) { *b = 0; return b; }
    size_t n = strlen(item_to_text(li->vals[i], b + ln, (uint16_t)(s - ln)));
    if(n >= s - ln) { *b = 0; return b; }
    ln += n;
    if(i + 1 < li->size) {
      if(ln + 1 >= s) { *b = 0; return b; }
      b[ln++] = ' ';
      b[ln] = 0;
    }
  }
  return b;
}

void list_log(list* li) {
  if(!li) return;
  char buf[512];
  log_write("[%s]\n", list_to_text(li, buf, sizeof(buf)));
}
