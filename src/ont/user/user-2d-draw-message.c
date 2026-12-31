#include "user-2d-internal.h"

#define MESSAGE_SIDE_MARGIN  20
#define MESSAGE_TOP_MARGIN   30

static char* message_word_at(char* path, uint16_t index, void* context){
  (void)context;
  return object_pathpair_get_n(user(), path, "text", index);
}

void draw_message(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* word1 = object_pathpair(user(), path, "text:1");
    char* word2 = object_pathpair(user(), path, "text:2");
    char* word3 = object_pathpair(user(), path, "text:3");
    uint8_t size, margin;
    thumbnail_begin(g2d_node, G2D_GREY_1D, &size, &margin);
    uint16_t x = margin;
    g2d_node_text(g2d_node, x, margin, G2D_BLACK, size, "%s", word1? word1: "");
    x += g2d_text_width(word1, size) + 8;
    g2d_node_text(g2d_node, x, margin, G2D_BLACK, size, "%s", word2? word2: "");
    x += g2d_text_width(word2, size) + 8;
    g2d_node_text(g2d_node, x, margin, G2D_BLACK, size, "%s", word3? word3: "");
    return;
  }

  slidable page_view = draw_slidable_begin(path, g2d_node, true);
  text_editor* editor = &page.editor;
  uint16_t container_g2d_node = page_view.g2d_node;
  char* local_owner=object_get_owner(onn_device_object);
  bool can_edit=is_uid(local_owner) &&
                object_path_is_owned_by(user(), path, local_owner);

  if(container_g2d_node){
    int16_t width = g2d_node_width(g2d_node) - 2 * MESSAGE_SIDE_MARGIN;
    int16_t height = g2d_node_height(g2d_node) - MESSAGE_TOP_MARGIN;
    if(can_edit) height -= keyboard_height();

    if(width > 0 && height > 0){
      uint16_t text_container_g2d_node = g2d_node_create(container_g2d_node,
                                                MESSAGE_SIDE_MARGIN, MESSAGE_TOP_MARGIN,
                                                width, height,
                                                text_word_ev, 0, 0);
      if(text_container_g2d_node){
        uint16_t word_count = object_pathpair_length(user(), path, "text");
        uint32_t key = text_layout_key(width, 0);
        if(key != editor->metrics_key){
          editor->metrics = text_layout_words(path, 0, width, word_count,
                                              G2D_BLACK, can_edit,
                                              message_word_at, 0);
          editor->metrics_key = key;
        }
        text_settle_scroll(editor, editor->metrics, height);

        uint16_t scroll_g2d_node = g2d_node_create(text_container_g2d_node,
                                               0, editor->scroll_y,
                                               width, editor->metrics.lines * TEXT_EDIT_LINE_HEIGHT,
                                               text_word_ev, 0, 0);
        if(scroll_g2d_node){
          text_layout_words(path, scroll_g2d_node, width, word_count,
                            G2D_BLACK, can_edit, message_word_at, 0);
        }
      }
    }

    if(can_edit) show_keyboard(container_g2d_node, g2d_node_height(g2d_node));
  }

  draw_slidable_end(path, g2d_node, &page_view);
}
