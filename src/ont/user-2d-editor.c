
#include "user-2d-internal.h"

void editor_reset(text_editor* e){
  *e = (text_editor){ .word_index = 1, .follow = true };
}

static bool editor_is_message(void){
  return is_a("viewing", "message");
}

/* Message text uses the same generic ONR edit rules as other editable
   list-valued properties, so the request is visible under user responses. */
static bool message_edit_word(const char* word, uint16_t index, bool deleting){
  char* uid = object_property(user, "viewing");
  object* target = uid? onn_get_from_cache(uid): 0;
  if(!target || !object_is_local(target) || (deleting && !word)) return false;

  uint16_t count = object_property_length(target, "text");
  if(count > PARA_VIEW_MAX || (!deleting && count >= PARA_VIEW_MAX)) return false;

  if(deleting){
    if(!index || index > count) return false;
    char* current = object_property_get_n(target, "text", index);
    if(!current || strcmp(current, word)) return false;
    edit_delete_this(uid, "message", "text", index, (char*)word);
  }
  else if(index > count){
    edit_list_append(uid, "message", "text", (char*)word);
  }
  else{
    if(!index) return false;
    edit_list_insert(uid, "message", "text", index, (char*)word);
  }

  return true;
}

bool editor_commit(void){
  text_editor* e = &page.editor;
  if(!e->len) return false;

  char* viewing_uid = object_property(user, "viewing");
  if(e->title){
    char* target_type = is_a("viewing", "chat group")?
                        "chat group": object_property_get_n(user, "viewing:is", 1);
    edit_set(viewing_uid, target_type, "title", e->word);
    e->title = false;
  }
  else if(editor_is_message()){
    (void)message_edit_word(e->word, e->word_index, false);
    e->word_index++;
  }
  else{
    para_text_view* v = para_text_view_of("viewing");
    if(e->word_index > v->n) para_edit_append(viewing_uid, e->word);
    else                     para_edit_insert(viewing_uid, e->word_index, e->word);
    e->word_index++;
  }
  e->word[0] = 0;
  e->len = 0;
  e->follow = true;
  return true;
}

void editor_type(char c){
  text_editor* e = &page.editor;
  if(c == ' '){
    editor_commit();
    return;
  }
  if(e->len >= EDIT_WORD_MAX - 2) return;
  e->word[e->len++] = c;
  e->word[e->len] = 0;
  e->follow = true;
}

void editor_backspace(void){
  text_editor* e = &page.editor;
  e->follow = true;
  if(e->len){
    e->word[--e->len] = 0;
    return;
  }
  if(e->title) return;

  if(editor_is_message()){
    uint16_t words = object_pathpair_length(user, "viewing", "text");
    if(e->word_index > words + 1) e->word_index = words + 1;
    if(e->word_index == 1) return;
    char* word = object_pathpair_get_n(user, "viewing", "text", e->word_index - 1);
    if(!word) return;
    snprintf(e->word, EDIT_WORD_MAX, "%s", word);
    (void)message_edit_word(e->word, e->word_index - 1, true);
    e->word_index--;
  }
  else{
    para_text_view* v = para_text_view_of("viewing");
    if(e->word_index > v->n + 1) e->word_index = v->n + 1;
    if(e->word_index == 1) return;
    char* word = para_text_view_word(v, "viewing", e->word_index - 1);
    if(!word) return;
    snprintf(e->word, EDIT_WORD_MAX, "%s", word);
    para_edit_delete_this(object_property(user, "viewing"), e->word_index - 1, e->word);
    e->word_index--;
  }
  e->len = strlen(e->word);
  if(e->len) e->word[--e->len] = 0;
}

void editor_begin_title(char* title){
  text_editor* e = &page.editor;
  e->title = true;
  snprintf(e->word, EDIT_WORD_MAX, "%s", title? title: "List");
  e->len = strlen(e->word);
}

void editor_place_cursor(uint16_t wi){
  uint16_t at = page.editor.word_index;
  if(editor_commit() && wi >= at) wi++; // the commit pushed later words along
  page.editor.word_index = wi;
  page.editor.follow = true;
}
