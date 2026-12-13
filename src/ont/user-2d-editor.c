
#include "user-2d-internal.h"

void editor_reset(text_editor* e){
  *e = (text_editor){ .word_index = 1, .follow = true };
}

bool editor_commit(void){
  text_editor* e = &page.editor;
  if(!e->len) return false;

  char* viewing_uid = object_property(user, "viewing");
  if(e->title){
    edit_set(viewing_uid, "title", e->word);
    e->title = false;
  }
  else{
    uint16_t words = object_property_length(user, "viewing:text");
    if(e->word_index > words + 1) e->word_index = words + 1;
    if(e->word_index > words) edit_list_append(viewing_uid, "text", e->word);
    else                      edit_list_insert(viewing_uid, "text", e->word_index, e->word);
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

  uint16_t words = object_property_length(user, "viewing:text");
  if(e->word_index > words + 1) e->word_index = words + 1;
  if(e->word_index == 1) return;

  char* word = object_property_get_n(user, "viewing:text", e->word_index - 1);
  if(!word) return;
  snprintf(e->word, EDIT_WORD_MAX, "%s", word);
  edit_delete(object_property(user, "viewing"), "text", e->word_index - 1);
  e->word_index--;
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
