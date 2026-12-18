#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "edit-merge.h"
#include "edit-rebase.h"

#define DIFF_MAX_HUNKS (EDIT_REBASE_MAX + 1)

typedef struct {
  uint16_t start, end, replacement_start, replacement_count;
} diff_hunk;

/* Hirschberg LCS uses linear scratch space rather than a 257x257 matrix, which
   would be an unreasonable allocation on the smaller ONX devices. The editor
   runs on the normal single-threaded ONN loop, so this scratch is non-reentrant. */
static uint16_t lcs_prev[EDIT_REBASE_MAX + 1];
static uint16_t lcs_next[EDIT_REBASE_MAX + 1];
static uint16_t lcs_forward[EDIT_REBASE_MAX + 1];
static uint16_t match_base[EDIT_REBASE_MAX];
static uint16_t match_other[EDIT_REBASE_MAX];
static uint16_t match_count;
static diff_hunk remote_hunks[DIFF_MAX_HUNKS];
static diff_hunk local_hunks[DIFF_MAX_HUNKS];
static bool skip_local[DIFF_MAX_HUNKS];

static bool same_word(const char* a, const char* b) {
  return a && b && !strcmp(a, b);
}

static void lcs_row(const edit_sequence* a, uint16_t a_start, uint16_t a_end,
                    const edit_sequence* b, uint16_t b_start, uint16_t b_end,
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

static void lcs_pairs(const edit_sequence* a, uint16_t a_start, uint16_t a_end,
                      const edit_sequence* b, uint16_t b_start, uint16_t b_end) {
  uint16_t n = a_end - a_start;
  uint16_t m = b_end - b_start;
  if(!n || !m || match_count >= EDIT_REBASE_MAX) return;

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

static bool make_diff(const edit_sequence* from, const edit_sequence* to,
                      diff_hunk* hunks, uint16_t* nhunks) {
  if(from->n > EDIT_REBASE_MAX || to->n > EDIT_REBASE_MAX) return false;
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

static bool replacement_equal(const diff_hunk* a, const edit_sequence* av,
                              const diff_hunk* b, const edit_sequence* bv) {
  if(a->replacement_count != b->replacement_count) return false;
  for(uint16_t i = 0; i < a->replacement_count; i++)
    if(!same_word(av->words[a->replacement_start + i],
                  bv->words[b->replacement_start + i])) return false;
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

static bool append_words(edit_sequence* out, const edit_sequence* from,
                         uint16_t start, uint16_t count) {
  if((uint32_t)out->n + count > EDIT_REBASE_MAX) return false;
  for(uint16_t i = 0; i < count; i++) out->words[out->n++] = from->words[start + i];
  return true;
}

edit_rebase_result edit_sequence_merge3(const edit_sequence* base,
                                        const edit_sequence* desired,
                                        const edit_sequence* current,
                                        edit_sequence* merged) {
  uint16_t nr = 0, nl = 0;
  memset(skip_local, 0, sizeof(skip_local));
  if(!make_diff(base, current, remote_hunks, &nr) ||
     !make_diff(base, desired, local_hunks, &nl)) return EDIT_REBASE_LIMIT;

  diff_hunk* remote = remote_hunks;
  diff_hunk* local = local_hunks;
  for(uint16_t i = 0; i < nl; i++) {
    for(uint16_t j = 0; j < nr; j++) {
      if(local[i].start == remote[j].start && local[i].end == remote[j].end &&
         replacement_equal(&local[i], desired, &remote[j], current)) {
        skip_local[i] = true; /* remote already made exactly this change */
        break;
      }
      if(ranges_overlap(&local[i], &remote[j])) return EDIT_REBASE_CONFLICT;
    }
  }

  /* Merge ordered changes by their base coordinates. Remote insertions at the
     same anchor are emitted first, then local insertions, retaining both. */
  uint16_t ri = 0, li = 0, cursor = 0;
  merged->n = 0;
  while(ri < nr || li < nl) {
    bool take_remote = li >= nl || skip_local[li] ||
      (ri < nr && (remote[ri].start < local[li].start ||
       (remote[ri].start == local[li].start && remote[ri].start == remote[ri].end)));
    if(take_remote && ri >= nr) take_remote = false;
    if(take_remote) {
      diff_hunk* h = &remote[ri++];
      if(h->start < cursor || !append_words(merged, base, cursor, h->start - cursor) ||
         !append_words(merged, current, h->replacement_start, h->replacement_count))
        return EDIT_REBASE_LIMIT;
      cursor = h->end;
      continue;
    }

    if(li < nl && skip_local[li]) { li++; continue; }
    if(li >= nl) continue;
    diff_hunk* h = &local[li++];
    if(h->start < cursor || !append_words(merged, base, cursor, h->start - cursor) ||
       !append_words(merged, desired, h->replacement_start, h->replacement_count))
      return EDIT_REBASE_LIMIT;
    cursor = h->end;
  }
  if(cursor > base->n || !append_words(merged, base, cursor, base->n - cursor))
    return EDIT_REBASE_LIMIT;
  return EDIT_REBASE_MERGED;
}

bool edit_sequence_diff(const edit_sequence* from, const edit_sequence* to,
                        edit_change* changes, uint16_t capacity,
                        uint16_t* count) {
  uint16_t n = 0;
  /* The remote hunk array is scratch here; callers do not need a prior merge
     result after requesting a standalone diff. */
  if(!make_diff(from, to, remote_hunks, &n) || n > capacity) return false;
  for(uint16_t i = 0; i < n; i++) {
    changes[i] = (edit_change){ remote_hunks[i].start, remote_hunks[i].end,
                                remote_hunks[i].replacement_start,
                                remote_hunks[i].replacement_count };
  }
  *count = n;
  return true;
}

bool edit_sequence_equal(const edit_sequence* a, const edit_sequence* b) {
  if(a->n != b->n) return false;
  for(uint16_t i = 0; i < a->n; i++)
    if(!same_word(a->words[i], b->words[i])) return false;
  return true;
}

static bool seq_insert(edit_sequence* seq, uint16_t at, char* word,
                       char* storage, uint16_t storage_size,
                       uint16_t* storage_used) {
  if(seq->n >= EDIT_REBASE_MAX) return false;
  size_t len = strlen(word) + 1;
  if((uint32_t)*storage_used + len > storage_size) return false;
  char* copy = storage + *storage_used;
  memcpy(copy, word, len);
  *storage_used += (uint16_t)len;
  if(at > seq->n) at = seq->n;
  memmove(&seq->words[at + 1], &seq->words[at], (seq->n - at) * sizeof(seq->words[0]));
  seq->words[at] = copy;
  seq->n++;
  return true;
}

static void seq_delete(edit_sequence* seq, uint16_t at, uint16_t count) {
  if(at >= seq->n) return;
  if(count > seq->n - at) count = seq->n - at;
  memmove(&seq->words[at], &seq->words[at + count],
          (seq->n - at - count) * sizeof(seq->words[0]));
  seq->n -= count;
}

bool edit_sequence_apply(edit_sequence* seq, char* keypath, char* rule,
                         char* storage, uint16_t storage_size,
                         uint16_t* storage_used) {
  char tmp[RULE_LEN], base[KEYPATH_LEN];
  if(!edit_fmt(tmp, sizeof(tmp), "%s", rule)) return false;
  uint16_t index = edit_split_keypath(keypath, base, sizeof(base));
  char* tokens[128];
  uint16_t nt = 0, arrow = 0, atdot = 0;
  char* save = 0;
  for(char* t = strtok_r(tmp, " ", &save); t; t = strtok_r(0, " ", &save)) {
    if(nt == 128) return false;
    tokens[nt] = t;
    nt++;
  }
  if(!nt) return false;
  for(uint16_t i = 0; i < nt; i++) {
    if(!strcmp(tokens[i], "=>")) { arrow = i + 1; break; }
  }
  if(!arrow) return false;
  for(uint16_t i = arrow; i < nt; i++) {
    if(!strcmp(tokens[i], "@.")) { atdot = i + 1; break; }
  }
  uint16_t lhs = arrow - 1;
  uint16_t rhs[128], nrhs = 0, before = 0;
  for(uint16_t i = arrow; i < nt; i++) {
    if(atdot && i + 1 == atdot) { before = nrhs; continue; }
    rhs[nrhs++] = i;
  }
  if(!atdot) before = nrhs;

  if(index > seq->n + 1) index = seq->n + 1;
  uint16_t at = index? index - 1: 0;

  /* Empty LHS and no @. sets the complete property. A bare indexed => is
     the editor's single-item deletion; an unindexed bare => clears the list. */
  if(!lhs && !atdot) {
    if(!nrhs) {
      if(index) seq_delete(seq, at, 1);
      else seq->n = 0;
      return true;
    }
    bool delete_property = nrhs == 1 && !strcmp(tokens[rhs[0]], "#");
    if(delete_property) {
      if(index) seq_delete(seq, at, 1);
      else seq->n = 0;
      return true;
    }
    if(index) seq_delete(seq, at, 1);
    else seq->n = 0;
    for(uint16_t i = 0; i < nrhs; i++) {
      char* word = tokens[rhs[i]];
      if(word[0] == '\\') word++;
      else if(word[0] == '@' && word[1]) return false;
      if(!seq_insert(seq, index? (uint16_t)(at + i): seq->n,
                     word, storage, storage_size, storage_used)) return false;
    }
    return true;
  }

  /* Unindexed append and prepend; indexed insertion uses the same @. form. */
  if(!lhs && atdot) {
    uint16_t insert_at;
    if(index) insert_at = before? at: (uint16_t)(at + 1);
    else insert_at = before? 0: seq->n;
    for(uint16_t i = 0; i < nrhs; i++) {
      char* word = tokens[rhs[i]];
      if(word[0] == '\\') word++;
      else if(word[0] == '@' && word[1]) return false;
      if(!seq_insert(seq, insert_at++, word, storage, storage_size, storage_used)) return false;
    }
    return true;
  }

  /* Guarded indexed insert-at-end. This is the wire form used to make an
     append idempotent: the slot must still be absent, and the rule must not
     replay after a successful insertion. */
  if(index && lhs == 1 && !strcmp(tokens[0], "#")) {
    if(at != seq->n || atdot) return false;
    for(uint16_t i = 0; i < nrhs; i++) {
      char* word = tokens[rhs[i]];
      if(word[0] == '\\') word++;
      if(word[0] == '@' && word[1]) return false;
      if(!seq_insert(seq, seq->n, word, storage, storage_size, storage_used)) return false;
    }
    return true;
  }

  /* Guarded delete/replacement or insertion anchored on an existing token.
     Indexed editor deletes must still find exactly the words the user selected;
     an @. marker preserves those matched words while inserting around them. */
  if(index) {
    if(at + lhs > seq->n) return false;
    for(uint16_t i = 0; i < lhs; i++) {
      char* want = tokens[i];
      if(want[0] == '\\') want++;
      if(!same_word(seq->words[at + i], want)) return false;
    }
    if(atdot) {
      for(uint16_t i = 0; i < before; i++) {
        char* word = tokens[rhs[i]];
        if(word[0] == '\\') word++;
        if(word[0] == '@' && word[1]) return false;
        if(!seq_insert(seq, at + i, word, storage, storage_size, storage_used)) return false;
      }
      for(uint16_t i = before; i < nrhs; i++) {
        char* word = tokens[rhs[i]];
        if(word[0] == '\\') word++;
        if(word[0] == '@' && word[1]) return false;
        if(!seq_insert(seq, at + before + lhs + (i - before), word,
                       storage, storage_size, storage_used)) return false;
      }
      return true;
    }
    seq_delete(seq, at, lhs);
    for(uint16_t i = 0; i < nrhs; i++) {
      char* word = tokens[rhs[i]];
      if(word[0] == '\\') word++;
      if(word[0] == '@' && word[1]) return false;
      if(!seq_insert(seq, at + i, word, storage, storage_size, storage_used)) return false;
    }
    return true;
  }

  /* Unindexed guarded replacement applies to every non-overlapping match, as ONR does. */
  if(!lhs) return false;
  uint16_t atpos = 0;
  while(atpos + lhs <= seq->n) {
    bool match = true;
    for(uint16_t i = 0; i < lhs && match; i++) {
      char* want = tokens[i];
      if(want[0] == '\\') want++;
      match = same_word(seq->words[atpos + i], want);
    }
    if(!match) { atpos++; continue; }
    seq_delete(seq, atpos, lhs);
    for(uint16_t i = 0; i < nrhs; i++) {
      char* word = tokens[rhs[i]];
      if(word[0] == '\\') word++;
      if(word[0] == '@' && word[1]) return false;
      if(!seq_insert(seq, atpos + i, word, storage, storage_size, storage_used)) return false;
    }
    atpos += nrhs;
  }
  return true;
}
