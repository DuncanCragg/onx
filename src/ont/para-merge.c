#include <string.h>
#include <stdlib.h>
#include <stdio.h>


#include "para-merge.h"

static para_sequence_workspace shared_para_sequence_work;

para_sequence_workspace* para_sequence_work(void) {
  return &shared_para_sequence_work;
}

bool para_sequence_from_property(para_sequence* sequence, object* o,
                                 char* path) {
  if(!sequence || !o || !path) return false;
  sequence->n = object_property_length(o, path);
  if(sequence->n > PARA_MERGE_MAX) return false;
  for(uint16_t i = 0; i < sequence->n; i++) {
    char* word = object_property_get_n(o, path, i + 1);
    if(!word) { sequence->n = 0; return false; }
    sequence->words[i] = word;
  }
  return true;
}

static uint64_t para_fingerprint_add_byte(uint64_t hash, uint8_t byte) {
  hash ^= byte;
  return hash * UINT64_C(1099511628211);
}

/* Encode lengths in a fixed byte order before values. This makes the hash
   independent of ambiguous concatenations and of any delimiter in a word. */
static uint64_t para_fingerprint_add_u32(uint64_t hash, uint32_t value) {
  hash = para_fingerprint_add_byte(hash, (uint8_t)(value >> 24));
  hash = para_fingerprint_add_byte(hash, (uint8_t)(value >> 16));
  hash = para_fingerprint_add_byte(hash, (uint8_t)(value >> 8));
  return para_fingerprint_add_byte(hash, (uint8_t)value);
}

static uint64_t para_fingerprint_add_string(uint64_t hash, const char* text) {
  if(!text) return para_fingerprint_add_u32(hash, UINT32_MAX);
  size_t length = strlen(text);
  hash = para_fingerprint_add_u32(hash, (uint32_t)length);
  for(size_t i = 0; i < length; i++)
    hash = para_fingerprint_add_byte(hash, (uint8_t)text[i]);
  return hash;
}

static uint64_t para_fingerprint_path(uint64_t hash, object* intent,
                                      const char* path) {
  hash = para_fingerprint_add_string(hash, path);
  uint16_t count = object_property_length(intent, (char*)path);
  hash = para_fingerprint_add_u32(hash, count);
  for(uint16_t i = 1; i <= count; i++)
    hash = para_fingerprint_add_string(
      hash, object_property_get_n(intent, (char*)path, i));
  return hash;
}

uint64_t para_intent_fingerprint(object* intent) {
  if(!intent) return 0;
  uint64_t hash = UINT64_C(14695981039346656037);
  hash = para_fingerprint_add_string(hash, "ONX paragraph intent fingerprint v1");
  hash = para_fingerprint_path(hash, intent, "target-uid");
  hash = para_fingerprint_path(hash, intent, "base-ver-edit");
  hash = para_fingerprint_path(hash, intent, "base-text");
  hash = para_fingerprint_path(hash, intent, "text");
  return hash;
}

#define PARA_INTENT_RECEIPT_PROPERTY "para-intent-receipts"
#define PARA_INTENT_RECEIPT_ENTRY_LEN (MAX_UID_LEN + 32)

/* ONN evaluates and draws on its single loop. Keep this temporary list storage
   static rather than putting several kilobytes on an embedded evaluator stack. */
static char para_receipt_entries[PARA_INTENT_RECEIPTS_MAX]
                                [PARA_INTENT_RECEIPT_ENTRY_LEN];
static const char* para_receipt_values[PARA_INTENT_RECEIPTS_MAX];

static const char* para_intent_receipt_status_text(
  para_intent_receipt_status status) {
  switch(status) {
    case PARA_INTENT_RECEIPT_ACCEPTED: return "accepted";
    case PARA_INTENT_RECEIPT_CONFLICT: return "conflict";
    case PARA_INTENT_RECEIPT_LIMIT: return "limit";
    default: return 0;
  }
}

/* Entries are one ONN list value each: <uid-length>#<uid>#<hash>#<outcome>.
   The explicit UID length keeps parsing unambiguous even if UID syntax grows. */
static bool para_receipt_entry_parts(const char* entry, const char* intent_uid,
                                     const char** hash,
                                     const char** outcome) {
  if(!entry || !intent_uid || !hash || !outcome) return false;
  const char* p = entry;
  uint32_t uid_length = 0;
  if(*p < '0' || *p > '9') return false;
  while(*p >= '0' && *p <= '9') {
    uint32_t digit = (uint32_t)(*p - '0');
    if(uid_length > (MAX_UID_LEN - digit) / 10u) return false;
    uid_length = uid_length * 10u + digit;
    p++;
  }
  size_t actual_uid_length = strlen(intent_uid);
  if(*p++ != '#' || uid_length != actual_uid_length ||
     strncmp(p, intent_uid, actual_uid_length) || p[actual_uid_length] != '#')
    return false;
  p += actual_uid_length + 1;
  if(strlen(p) < 17 || p[16] != '#') return false;
  *hash = p;
  *outcome = p + 17;
  return **outcome != 0;
}

static bool para_receipt_entry_has_uid(const char* entry,
                                       const char* intent_uid) {
  const char* hash;
  const char* outcome;
  return para_receipt_entry_parts(entry, intent_uid, &hash, &outcome);
}

para_intent_receipt_status para_intent_receipt_get(object* target,
                                                     const char* intent_uid,
                                                     uint64_t fingerprint) {
  if(!target || !intent_uid) return PARA_INTENT_RECEIPT_NONE;
  char expected[17];
  snprintf(expected, sizeof(expected), "%016llx",
           (unsigned long long)fingerprint);
  uint16_t count = object_property_length(target, PARA_INTENT_RECEIPT_PROPERTY);
  for(uint16_t i = count; i > 0; i--) {
    const char* entry = object_property_get_n(
      target, PARA_INTENT_RECEIPT_PROPERTY, i);
    const char* stored_hash;
    const char* outcome;
    if(!para_receipt_entry_parts(entry, intent_uid, &stored_hash, &outcome))
      continue;
    if(strncmp(stored_hash, expected, 16)) return PARA_INTENT_RECEIPT_NONE;
    if(!strcmp(outcome, "accepted")) return PARA_INTENT_RECEIPT_ACCEPTED;
    if(!strcmp(outcome, "conflict")) return PARA_INTENT_RECEIPT_CONFLICT;
    if(!strcmp(outcome, "limit")) return PARA_INTENT_RECEIPT_LIMIT;
    return PARA_INTENT_RECEIPT_NONE;
  }
  return PARA_INTENT_RECEIPT_NONE;
}

bool para_intent_receipt_set(object* shadow, const char* intent_uid,
                             uint64_t fingerprint,
                             para_intent_receipt_status status) {
  if(!shadow || !intent_uid || !is_uid((char*)intent_uid) ||
     strlen(intent_uid) >= MAX_UID_LEN) return false;
  const char* status_text = para_intent_receipt_status_text(status);
  if(!status_text) return false;

  char newest[PARA_INTENT_RECEIPT_ENTRY_LEN];
  int n = snprintf(newest, sizeof(newest), "%u#%s#%016llx#%s",
                   (unsigned)strlen(intent_uid), intent_uid,
                   (unsigned long long)fingerprint, status_text);
  if(n < 0 || (size_t)n >= sizeof(newest)) return false;

  uint16_t retained_count = 0;
  uint16_t count = object_property_length(shadow, PARA_INTENT_RECEIPT_PROPERTY);
  for(uint16_t i = 1; i <= count; i++) {
    const char* old = object_property_get_n(
      shadow, PARA_INTENT_RECEIPT_PROPERTY, i);
    if(!old || para_receipt_entry_has_uid(old, intent_uid)) continue;
    size_t old_length = strlen(old);
    if(old_length >= sizeof(para_receipt_entries[0])) continue;
    if(retained_count == PARA_INTENT_RECEIPTS_MAX - 1) {
      memmove(para_receipt_entries, para_receipt_entries + 1,
              (PARA_INTENT_RECEIPTS_MAX - 2) * sizeof(para_receipt_entries[0]));
      retained_count--;
    }
    memcpy(para_receipt_entries[retained_count], old, old_length + 1);
    retained_count++;
  }

  size_t newest_length = strlen(newest);
  memcpy(para_receipt_entries[retained_count], newest, newest_length + 1);
  retained_count++;
  for(uint16_t i = 0; i < retained_count; i++)
    para_receipt_values[i] = para_receipt_entries[i];

  return object_property_set_values(shadow, PARA_INTENT_RECEIPT_PROPERTY,
                                    para_receipt_values, retained_count) != OBJECT_RESULT_FAILED;
}

#define DIFF_MAX_HUNKS (PARA_MERGE_MAX + 1)

typedef struct {
  uint16_t start, end, replacement_start, replacement_count;
} diff_hunk;

/* Hirschberg LCS uses linear scratch space rather than a 257x257 matrix, which
   would be an unreasonable allocation on the smaller ONX devices. The editor
   runs on the normal single-threaded ONN loop, so this scratch is non-reentrant. */
static uint16_t lcs_prev[PARA_MERGE_MAX + 1];
static uint16_t lcs_next[PARA_MERGE_MAX + 1];
static uint16_t lcs_forward[PARA_MERGE_MAX + 1];
static uint16_t match_base[PARA_MERGE_MAX];
static uint16_t match_other[PARA_MERGE_MAX];
static uint16_t match_count;
static diff_hunk remote_hunks[DIFF_MAX_HUNKS];
static diff_hunk local_hunks[DIFF_MAX_HUNKS];
static bool skip_local[DIFF_MAX_HUNKS];
static bool skip_remote[DIFF_MAX_HUNKS];

static bool same_word(const char* a, const char* b) {
  return a && b && !strcmp(a, b);
}

static void lcs_row(const para_sequence* a, uint16_t a_start, uint16_t a_end,
                    const para_sequence* b, uint16_t b_start, uint16_t b_end,
                    bool reverse_a, bool reverse_b, uint16_t* result) {
  uint16_t n = a_end - a_start;
  uint16_t m = b_end - b_start;
  memset(lcs_prev, 0, (m + 1) * sizeof(uint16_t));
  for(uint16_t i = 0; i < n; i++) {
    lcs_next[0] = 0;
    const char* aw = a->words[reverse_a? a_end - i - 1: a_start + i];
    for(uint16_t j = 1; j <= m; j++) {
      const char* bw = b->words[reverse_b? b_end - j: b_start + j - 1];
      if(same_word(aw, bw)) lcs_next[j] = lcs_prev[j - 1] + 1;
      else lcs_next[j] = lcs_prev[j] > lcs_next[j - 1]? lcs_prev[j]: lcs_next[j - 1];
    }
    memcpy(lcs_prev, lcs_next, (m + 1) * sizeof(uint16_t));
  }
  if(result) memcpy(result, lcs_prev, (m + 1) * sizeof(uint16_t));
}

static void lcs_pairs(const para_sequence* a, uint16_t a_start, uint16_t a_end,
                      const para_sequence* b, uint16_t b_start, uint16_t b_end) {
  uint16_t n = a_end - a_start;
  uint16_t m = b_end - b_start;
  if(!n || !m || match_count >= PARA_MERGE_MAX) return;

  if(n == 1) {
    for(uint16_t j = b_start; j < b_end; j++) {
      if(same_word(a->words[a_start], b->words[j])) {
        match_base[match_count] = a_start;
        match_other[match_count] = j;
        match_count++;
        break;
      }
    }
    return;
  }

  uint16_t a_mid = a_start + n / 2;
  lcs_row(a, a_start, a_mid, b, b_start, b_end, false, false, lcs_forward);
  /* The reverse row is consumed immediately from lcs_prev; only the forward
     row needs a separate retained buffer. This saves one MAX_LIST_SIZE row. */
  lcs_row(a, a_mid, a_end, b, b_start, b_end, true, true, 0);

  uint16_t split = 0, best = 0;
  for(uint16_t j = 0; j <= m; j++) {
    uint16_t score = lcs_forward[j] + lcs_prev[m - j];
    if(score > best) { best = score; split = j; }
  }

  lcs_pairs(a, a_start, a_mid, b, b_start, b_start + split);
  lcs_pairs(a, a_mid, a_end, b, b_start + split, b_end);
}

static bool make_diff(const para_sequence* from, const para_sequence* to,
                      diff_hunk* hunks, uint16_t* nhunks) {
  if(from->n > PARA_MERGE_MAX || to->n > PARA_MERGE_MAX) return false;
  match_count = 0;
  lcs_pairs(from, 0, from->n, to, 0, to->n);

  uint16_t ai = 0, bi = 0, count = 0;
  for(uint16_t m = 0; m < match_count; m++) {
    uint16_t ma = match_base[m], mb = match_other[m];
    if(ma > ai || mb > bi) {
      if(count == DIFF_MAX_HUNKS) return false;
      hunks[count++] = (diff_hunk){ ai, ma, bi, (uint16_t)(mb - bi) };
    }
    ai = ma + 1;
    bi = mb + 1;
  }
  if(ai < from->n || bi < to->n) {
    if(count == DIFF_MAX_HUNKS) return false;
    hunks[count++] = (diff_hunk){ ai, from->n, bi, (uint16_t)(to->n - bi) };
  }
  *nhunks = count;
  return true;
}

static bool replacement_equal(const diff_hunk* a, const para_sequence* av,
                              const diff_hunk* b, const para_sequence* bv) {
  if(a->replacement_count != b->replacement_count) return false;
  for(uint16_t i = 0; i < a->replacement_count; i++)
    if(!same_word(av->words[a->replacement_start + i],
                  bv->words[b->replacement_start + i])) return false;
  return true;
}

/* True when the first replacement is an exact token prefix of the second.
   A longer remote replacement can therefore already contain the user's whole
   requested replacement, with only a later append added by another editor. */
static bool replacement_is_prefix(const diff_hunk* prefix,
                                  const para_sequence* prefix_value,
                                  const diff_hunk* full,
                                  const para_sequence* full_value) {
  if(!prefix->replacement_count ||
     prefix->replacement_count > full->replacement_count) return false;
  for(uint16_t i = 0; i < prefix->replacement_count; i++)
    if(!same_word(prefix_value->words[prefix->replacement_start + i],
                  full_value->words[full->replacement_start + i])) return false;
  return true;
}

/* True when the first replacement is an exact token suffix of the second.
   The remote replacement may already contain the local requested insertion
   at its end, or vice versa. */
static bool replacement_is_suffix(const diff_hunk* suffix,
                                  const para_sequence* suffix_value,
                                  const diff_hunk* full,
                                  const para_sequence* full_value) {
  if(!suffix->replacement_count ||
     suffix->replacement_count > full->replacement_count) return false;
  uint16_t offset = full->replacement_count - suffix->replacement_count;
  for(uint16_t i = 0; i < suffix->replacement_count; i++)
    if(!same_word(suffix_value->words[suffix->replacement_start + i],
                  full_value->words[full->replacement_start + offset + i])) return false;
  return true;
}

static bool ranges_overlap(const diff_hunk* a, const diff_hunk* b) {
  bool ai = a->start == a->end;
  bool bi = b->start == b->end;
  if(ai && bi) return false; /* independent inserts at one anchor are retained */
  if(ai) return a->start >= b->start && a->start <= b->end;
  if(bi) return b->start >= a->start && b->start <= a->end;
  return a->start < b->end && b->start < a->end;
}

bool para_sequence_append(para_sequence* to, const para_sequence* from,
                          uint16_t start, uint16_t count) {
  if(!to || !from || to->n > PARA_MERGE_MAX ||
     from->n > PARA_MERGE_MAX ||
     (uint32_t)start + count > from->n ||
     (uint32_t)to->n + count > PARA_MERGE_MAX) return false;
  for(uint16_t i = 0; i < count; i++) to->words[to->n++] = from->words[start + i];
  return true;
}

para_merge_result para_sequence_merge3(const para_sequence* base,
                                        const para_sequence* desired,
                                        const para_sequence* current,
                                        para_sequence* merged) {
  uint16_t nr = 0, nl = 0;
  memset(skip_local, 0, sizeof(skip_local));
  memset(skip_remote, 0, sizeof(skip_remote));
  if(!make_diff(base, current, remote_hunks, &nr) ||
     !make_diff(base, desired, local_hunks, &nl)) return PARA_MERGE_LIMIT;

  diff_hunk* remote = remote_hunks;
  diff_hunk* local = local_hunks;
  for(uint16_t i = 0; i < nl; i++) {
    for(uint16_t j = 0; j < nr; j++) {
      if(local[i].start == remote[j].start && local[i].end == remote[j].end) {
        if(replacement_equal(&local[i], desired, &remote[j], current) ||
           replacement_is_prefix(&local[i], desired, &remote[j], current) ||
           replacement_is_suffix(&local[i], desired, &remote[j], current)) {
          /* The remote side made the same change, or already contains the
             desired replacement at either end of its replacement. */
          skip_local[i] = true;
          break;
        }
        if(replacement_is_prefix(&remote[j], current, &local[i], desired) ||
           replacement_is_suffix(&remote[j], current, &local[i], desired)) {
          /* The local replacement already contains the remote insertion. */
          skip_remote[j] = true;
          break;
        }
      }
      if(ranges_overlap(&local[i], &remote[j])) return PARA_MERGE_CONFLICT;
    }
  }

  /* Merge ordered changes by their base coordinates. Remote insertions at the
     same anchor are emitted first, then local insertions, retaining both. */
  uint16_t ri = 0, li = 0, cursor = 0;
  merged->n = 0;
  while(ri < nr || li < nl) {
    if(ri < nr && skip_remote[ri]) { ri++; continue; }
    bool take_remote = li >= nl || skip_local[li] ||
      (ri < nr && (remote[ri].start < local[li].start ||
       (remote[ri].start == local[li].start && remote[ri].start == remote[ri].end)));
    if(take_remote && ri >= nr) take_remote = false;
    if(take_remote) {
      diff_hunk* h = &remote[ri++];
      if(h->start < cursor || !para_sequence_append(merged, base, cursor, h->start - cursor) ||
         !para_sequence_append(merged, current, h->replacement_start, h->replacement_count))
        return PARA_MERGE_LIMIT;
      cursor = h->end;
      continue;
    }

    if(li < nl && skip_local[li]) { li++; continue; }
    if(li >= nl) continue;
    diff_hunk* h = &local[li++];
    if(h->start < cursor || !para_sequence_append(merged, base, cursor, h->start - cursor) ||
       !para_sequence_append(merged, desired, h->replacement_start, h->replacement_count))
      return PARA_MERGE_LIMIT;
    cursor = h->end;
  }
  if(cursor > base->n || !para_sequence_append(merged, base, cursor, base->n - cursor))
    return PARA_MERGE_LIMIT;
  return PARA_MERGE_OK;
}


bool para_sequence_equal(const para_sequence* a, const para_sequence* b) {
  if(a->n != b->n) return false;
  for(uint16_t i = 0; i < a->n; i++)
    if(!same_word(a->words[i], b->words[i])) return false;
  return true;
}
