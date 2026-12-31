
#include "user-2d-internal.h"

void editor_reset(text_editor* e){
  *e = (text_editor){ .word_index = 1, .follow = true };
}

static bool editor_is_message(void){
  return is_a("viewing", "message");
}

static bool message_edit_word(const char* word, uint16_t index, bool deleting) {
  char* uid = object_property(user(), "viewing");
  char* local_owner = object_get_owner(onn_device_object);
  if(!is_uid(uid)) {
    return false;
  }
  if(!is_uid(local_owner)) {
    return false;
  }
  if(!object_path_is_owned_by(user(), "viewing", local_owner)) {
    return false;
  }
  if(deleting && !word) {
    return false;
  }

  uint16_t count = object_pathpair_length(user(), "viewing", "text");
  if(count > PARA_VIEW_MAX || (!deleting && count >= PARA_VIEW_MAX)) return false;

  if(deleting){
    if(!index || index > count) return false;
    char* current = object_pathpair_get_n(user(), "viewing", "text", index);
    if(!current || strcmp(current, word)) return false;
    change_delete_this(user(), "viewing", "message", "text", index, (char*)word);
  }
  else if(index > count){
    change_list_append(user(), "viewing", "message", "text", (char*)word);
  }
  else{
    if(!index) return false;
    change_list_insert(user(), "viewing", "message", "text", index, (char*)word);
  }

  return true;
}

bool editor_commit(void){
  text_editor* e = &page.editor;
  if(!e->len) return false;

  if(e->title){
    char* target_type = is_a("viewing", "chat group")?
                        "chat group": object_property_get_n(user(), "viewing:type", 1);
    if(user_can_change_path("viewing", "changeable")) {
      change_set(user(), "viewing", target_type, "title", e->word);
    }
    e->title = false;
  }
  else if(editor_is_message()){
    (void)message_edit_word(e->word, e->word_index, false);
    e->word_index++;
  }
  else{
    para_text_view* v = para_text_view_of("viewing");
    if(e->word_index > v->n) para_edit_append(user(), "viewing", e->word);
    else                     para_edit_insert(user(), "viewing", e->word_index, e->word);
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
    uint16_t words = object_pathpair_length(user(), "viewing", "text");
    if(e->word_index > words + 1) e->word_index = words + 1;
    if(e->word_index == 1) return;
    char* word = object_pathpair_get_n(user(), "viewing", "text", e->word_index - 1);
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
    para_edit_delete_this(user(), "viewing", e->word_index - 1, e->word);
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
