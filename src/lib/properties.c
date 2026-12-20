#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

#include <lib/items.h>
#include <onx/mem.h>
#include <onx/log.h>

typedef struct hash_item hash_item;

struct properties {
  item_type type;
  char* func;
  uint32_t line;
  size_t size;
  size_t entry_capacity;
  size_t bucket_count;
  hash_item** buckets;
  hash_item** entries; /* insertion order */
};

struct hash_item {
  hash_item* next;
  char* key;
  void* item;
};

#define PROPERTIES_INITIAL_BUCKETS 8
#define PROPERTIES_INITIAL_ENTRIES 4

/* FNV-1a 32-bit hash. Keys remain case-sensitive, matching strcmp below. */
static uint32_t string_hash(const char* s) {
  uint32_t hash = UINT32_C(2166136261);
  while(*s) {
    hash ^= (unsigned char)*s++;
    hash *= UINT32_C(16777619);
  }
  return hash;
}

properties* properties_new_(char* func, uint32_t line) {
  properties* op = mem_alloc(sizeof(*op));
  if(!op) return 0;
  op->type = ITEM_PROPERTIES;
  op->func = func;
  op->line = line;
  op->size = 0;
  op->entry_capacity = 0;
  op->bucket_count = 0;
  op->buckets = 0;
  op->entries = 0;
  return op;
}

static bool properties_reserve_entries(properties* op, size_t needed) {
  if(needed <= op->entry_capacity) return true;
  if(needed > SIZE_MAX / sizeof(*op->entries)) return false;

  size_t capacity = op->entry_capacity? op->entry_capacity: PROPERTIES_INITIAL_ENTRIES;
  while(capacity < needed) {
    if(capacity > SIZE_MAX / 2) {
      capacity = needed;
      break;
    }
    capacity *= 2;
  }
  if(capacity > SIZE_MAX / sizeof(*op->entries)) return false;

  hash_item** entries = mem_alloc(capacity * sizeof(*entries));
  if(!entries) return false;
  if(op->size) memcpy(entries, op->entries, op->size * sizeof(*entries));
  mem_free(op->entries);
  op->entries = entries;
  op->entry_capacity = capacity;
  return true;
}

/* Rebuild the bucket array while preserving the separate insertion-order
   array. Nodes themselves are not moved, so pointers returned by get_n remain
   stable until that property is deleted or replaced. */
static bool properties_rehash(properties* op, size_t bucket_count) {
  if(!op || bucket_count == 0 ||
     bucket_count > SIZE_MAX / sizeof(*op->buckets)) return false;

  hash_item** buckets = mem_alloc(bucket_count * sizeof(*buckets));
  if(!buckets) return false;
  memset(buckets, 0, bucket_count * sizeof(*buckets));

  for(size_t i = 0; i < op->size; i++) {
    hash_item* entry = op->entries[i];
    size_t slot = string_hash(entry->key) % bucket_count;
    entry->next = buckets[slot];
    buckets[slot] = entry;
  }

  mem_free(op->buckets);
  op->buckets = buckets;
  op->bucket_count = bucket_count;
  return true;
}

static hash_item* properties_find(properties* op, const char* key) {
  if(!op || !key || !op->bucket_count) return 0;
  size_t slot = string_hash(key) % op->bucket_count;
  hash_item* entry = op->buckets[slot];
  while(entry && strcmp(entry->key, key)) entry = entry->next;
  return entry;
}

bool properties_set(properties* op, char* key, void* item_value) {
  if(!op || !key || !item_value) return false;

  hash_item* existing = properties_find(op, key);
  if(existing) {
    /* Replacement ownership stays with the caller, as in the original API. */
    existing->item = item_value;
    return true;
  }

  if(op->size == SIZE_MAX) return false;
  hash_item* entry = mem_alloc(sizeof(*entry));
  if(!entry) return false;
  entry->key = mem_strdup(key);
  if(!entry->key) {
    mem_free(entry);
    return false;
  }
  entry->item = item_value;
  entry->next = 0;

  if(!properties_reserve_entries(op, op->size + 1)) {
    mem_freestr(entry->key);
    mem_free(entry);
    return false;
  }

  size_t new_size = op->size + 1;
  size_t bucket_count = op->bucket_count;
  if(!bucket_count) bucket_count = PROPERTIES_INITIAL_BUCKETS;
  /* Keep separate chaining below a 0.75 load factor. */
  if(new_size > bucket_count - bucket_count / 4) {
    if(bucket_count > SIZE_MAX / 2) {
      mem_freestr(entry->key);
      mem_free(entry);
      return false;
    }
    bucket_count *= 2;
  }
  if(bucket_count != op->bucket_count && !properties_rehash(op, bucket_count)) {
    mem_freestr(entry->key);
    mem_free(entry);
    return false;
  }

  size_t slot = string_hash(entry->key) % op->bucket_count;
  entry->next = op->buckets[slot];
  op->buckets[slot] = entry;
  op->entries[op->size++] = entry;

  if((op->size % 64) == 0) {
    log_write("%s:%lu{%s:%lu}\n", op->func, (unsigned long)op->line,
              key, (unsigned long)op->size);
  }
  return true;
}

void* properties_get(properties* op, char* key) {
  hash_item* entry = properties_find(op, key);
  return entry? entry->item: 0;
}

void* properties_del(properties* op, char* key) {
  if(!op || !key || !op->bucket_count) return 0;

  size_t slot = string_hash(key) % op->bucket_count;
  hash_item** link = &op->buckets[slot];
  while(*link && strcmp((*link)->key, key)) link = &(*link)->next;
  if(!*link) return 0;

  hash_item* entry = *link;
  size_t index = 0;
  while(index < op->size && op->entries[index] != entry) index++;
  if(index == op->size) {
    log_write("properties index invariant failed for %s\n", key);
    return 0;
  }

  *link = entry->next;
  for(size_t i = index; i + 1 < op->size; i++) op->entries[i] = op->entries[i + 1];
  op->entries[--op->size] = 0;

  void* item_value = entry->item;
  mem_freestr(entry->key);
  mem_free(entry);
  return item_value;
}

char* properties_key_n(properties* op, size_t index) {
  if(!op || index == 0 || index > op->size) return 0;
  return op->entries[index - 1]->key;
}

void* properties_get_n(properties* op, size_t index) {
  if(!op || index == 0 || index > op->size) return 0;
  return op->entries[index - 1]->item;
}

void* properties_del_n(properties* op, size_t index) {
  char* key = properties_key_n(op, index);
  return key? properties_del(op, key): 0;
}

/* Use list_vals_set_ins() on this property key. */
bool properties_set_ins(properties* op, char* key, char* value) {
  if(!op || !key || !value) return false;
  item* current = (item*)properties_get(op, key);
  if(!current) {
    list* values = list_vals_new_from(value);
    if(!values) return false;
    if(!properties_set(op, key, values)) {
      list_free(values, true);
      return false;
    }
    return true;
  }
  if(!item_is_type(current, ITEM_LIST)) return false;
  return list_vals_set_ins((list*)current, value);
}

bool properties_set_del(properties* op, char* key, char* value) {
  if(!op || !key || !value) return false;
  item* current = (item*)properties_get(op, key);
  if(!item_is_type(current, ITEM_LIST)) return false;
  return list_vals_set_del((list*)current, value);
}

void properties_clear(properties* op, bool free_items) {
  if(!op) return;
  while(op->size) {
    char* key = op->entries[op->size - 1]->key;
    void* item_value = properties_del(op, key);
    if(free_items) item_free((item*)item_value);
  }
}

void properties_free(properties* op, bool free_items) {
  if(!op) return;
  properties_clear(op, free_items);
  mem_free(op->entries);
  mem_free(op->buckets);
  mem_free(op);
}

/* Copy supported property items recursively. Values are immutable/interned;
   lists and property maps receive independent containers. */
item* item_copy(item* i) {
  if(!i) return 0;
  switch(i->type) {
    case ITEM_VALUE:      return (item*)value_ref((value*)i);
    case ITEM_LIST:       return (item*)list_vals_copy((list*)i);
    case ITEM_PROPERTIES: return (item*)properties_copy((properties*)i);
    default:              return 0;
  }
}

properties* properties_copy(properties* op) {
  if(!op) return 0;
  properties* copy = properties_new();
  if(!copy) return 0;
  for(size_t i = 1; i <= op->size; i++) {
    char* key = properties_key_n(op, i);
    if(!key) {
      properties_free(copy, true);
      return 0;
    }
    item* copied_item = item_copy((item*)properties_get(op, key));
    if(!copied_item || !properties_set(copy, key, copied_item)) {
      item_free(copied_item);
      properties_free(copy, true);
      return 0;
    }
  }
  return copy;
}

/* Property maps are equal by key/value content, independent of insertion order
   and spare capacity. */
bool properties_equal(properties* op1, properties* op2) {
  if(!op1) return !op2;
  if(!op2) return false;
  if(op1 == op2) return true;
  if(op1->size != op2->size) return false;
  for(size_t i = 1; i <= op1->size; i++) {
    char* key = properties_key_n(op1, i);
    if(!key) return false;
    void* left = properties_get(op1, key);
    void* right = properties_get(op2, key);
    if(!left || !right || !item_equal((item*)left, (item*)right)) return false;
  }
  return true;
}

size_t properties_size(properties* op) {
  return op? op->size: 0;
}

#define PROP_TO_TXT_CHK if(ln>=s){ *b = 0; return b; }

char* properties_to_text(properties* op, char* b, uint16_t s) {
  if(!b || !s) return b;
  size_t ln = 0;
  if(!op) {
    ln += snprintf(b + ln, s - ln, "{ }\n"); PROP_TO_TXT_CHK
    return b;
  }
  ln += snprintf(b + ln, s - ln, "{\n"); PROP_TO_TXT_CHK
  for(size_t i = 0; i < op->size; i++) {
    ln += snprintf(b + ln, s - ln, "  "); PROP_TO_TXT_CHK
    ln += snprintf(b + ln, s - ln, "%s", op->entries[i]->key); PROP_TO_TXT_CHK
    ln += snprintf(b + ln, s - ln, ": "); PROP_TO_TXT_CHK
    ln += strlen(item_to_text(op->entries[i]->item, b + ln, (uint16_t)(s - ln))); PROP_TO_TXT_CHK
    ln += snprintf(b + ln, s - ln, "\n"); PROP_TO_TXT_CHK
  }
  ln += snprintf(b + ln, s - ln, "}\n"); PROP_TO_TXT_CHK
  return b;
}

void properties_log(properties* op) {
  if(!op) return;
  char buf[4096];
  log_write("%s:%lu\n%s\n", op->func, (unsigned long)op->line,
            properties_to_text(op, buf, sizeof(buf)));
}
