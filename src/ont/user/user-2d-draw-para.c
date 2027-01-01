
#include "user-2d-internal.h"

#define SIDE_MARGIN  20
#define TOP_MARGIN   30

static void show_touch_point(uint16_t g2d_node){ // REVISIT: assumptions about "user_in"
  g2d_node_rectangle(g2d_node, 0,user_in.touch_y, G2D_WIDTH,1, G2D_MAGENTA, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_rectangle(g2d_node, user_in.touch_x,0, 1,G2D_HEIGHT, G2D_MAGENTA, G2D_DEFAULT_CORNER_RADIUS);
}

static uint32_t para_edit_key(char* target_uid){
  return para_edit_intent_version(target_uid);
}

static char* para_word_at(char* path, uint16_t index, void* context){
  return para_text_view_word((para_text_view*)context, path, index);
}

void draw_para(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    char* word1=object_pathpair(user(), path, "text:1");
    char* word2=object_pathpair(user(), path, "text:2");
    char* word3=object_pathpair(user(), path, "text:3");
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_GREEN, &s, &m);
    uint16_t n = m + g2d_text_width(word1, s) + 10;
    uint16_t o = n + g2d_text_width(word2, s) + 10;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", word1? word1: "");
    g2d_node_text(g2d_node, n,m, G2D_BLACK, s, "%s", word2? word2: "");
    g2d_node_text(g2d_node, o,m, G2D_BLACK, s, "%s", word3? word3: "");
    return;
  }

  slidable page_view = draw_slidable_begin(path, g2d_node, true);
  text_editor* editor = &page.editor;
  bool can_edit = user_can_change_path(path, "editable");

  uint16_t container_g2d_node = page_view.g2d_node;
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 10,5, G2D_BLUE, 2,
                "fps: %02d (%d,%d)",
                      fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"

  int16_t width=g2d_node_width(g2d_node) - 2 * SIDE_MARGIN;
  int16_t height=g2d_node_height(g2d_node) - TOP_MARGIN;
  if(can_edit) {
    height -= keyboard_height();
  }

  if(width <= 0 || height <= 0){
    draw_slidable_end(path, g2d_node, &page_view);
    return;
  }

  uint16_t text_container_g2d_node = g2d_node_create(container_g2d_node,
                                                     SIDE_MARGIN, TOP_MARGIN, width, height,
                                                     text_word_ev, 0, 0);
  if(text_container_g2d_node){

  para_text_view_maintain(path);
  para_text_view* para_view = para_text_view_of(path);

  uint16_t text_colour = (para_view->conflict || para_view->error)? G2D_MAGENTA:
                         (para_view->pending? PENDING_COLOUR: G2D_BLACK);
  uint32_t key = text_layout_key(width, para_edit_key(object_property(user(), "viewing")));
  if(key != editor->metrics_key || can_edit != editor->metrics_editable){
    editor->metrics = text_layout_words(path, 0, width, para_view->n, text_colour,
                                   can_edit, para_word_at, para_view);
    editor->metrics_key = key;
    editor->metrics_editable = can_edit;
  }
  text_settle_scroll(editor, editor->metrics, height);

  uint16_t scroll_g2d_node = g2d_node_create(text_container_g2d_node,
                                                  0, editor->scroll_y,
                                                  width, editor->metrics.lines * TEXT_EDIT_LINE_HEIGHT,
                                                  text_word_ev, 0, 0);
  if(scroll_g2d_node){
    text_layout_words(path, scroll_g2d_node, width, para_view->n, text_colour,
                      can_edit, para_word_at, para_view);
  }

  if(can_edit) {
    show_keyboard(container_g2d_node, g2d_node_height(g2d_node));
  }

#define NO_SHOW_CROSSHAIRS // DO_SHOW_CROSSHAIRS
#ifdef DO_SHOW_CROSSHAIRS
  show_touch_point(container_g2d_node);
#endif

  } // if(text_container_g2d_node)

  } // if(container_g2d_node)

  draw_slidable_end(path, g2d_node, &page_view);
}

