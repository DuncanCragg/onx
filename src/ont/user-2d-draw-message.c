#include "user-2d-internal.h"

#define MESSAGE_SIDE_MARGIN  20
#define MESSAGE_TOP_MARGIN   30
#define MESSAGE_LINE_HEIGHT  20
#define MESSAGE_CURSOR_WIDTH  3

static bool message_scrolled = false;

static void message_word_ev(bool down, int16_t dx, int16_t dy,
                            uint16_t pending, uint16_t wi){
  if(down){
    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){
      case G2D_AXIS_VERTICAL:
        if(!message_scrolled) editor_commit();
        page.editor.follow = false;
        page.editor.scroll_y += dy;
        message_scrolled = true;
        break;

      case G2D_AXIS_HORIZONTAL:
        if(!message_scrolled) editor_commit();
        message_scrolled = true;
        break;

      default:
        break;
    }
    return;
  }

  g2d_axis_lock_reset(&page.axis_lock);
  if(!message_scrolled && wi && !pending) editor_place_cursor(wi);
  message_scrolled = false;
}

static uint32_t message_layout_key(int16_t width){
  text_editor* e = &page.editor;
  uint32_t key = (uint32_t)object_property_int32(user, "viewing:Ver");
  key = key * 31 + width;
  key = key * 31 + e->word_index;
  for(uint8_t i = 0; i < e->len; i++) key = key * 31 + e->word[i];
  return key;
}

typedef struct {
  uint16_t     scroll_node; // zero means measure only
  int16_t      width;
  uint16_t     x;           // across the line
  uint16_t     y;           // down the lines
  para_metrics metrics;
} message_flow;

static void draw_message_cursor(uint16_t node, uint16_t x, uint16_t line){
  if(node){
    g2d_node_rectangle(node, x, line * MESSAGE_LINE_HEIGHT,
                       MESSAGE_CURSOR_WIDTH, MESSAGE_LINE_HEIGHT,
                       G2D_MAGENTA, G2D_DEFAULT_CORNER_RADIUS);
  }
}

static void message_flow_word(message_flow* flow, char* word,
                              uint16_t before, uint16_t tap,
                              bool edit_slot, bool cursor_here){
  text_editor* e = &page.editor;
  int16_t available_width = flow->width - flow->x;
  uint16_t word_width = word? WORD_SPACING + g2d_text_width(word, 2):
                             available_width;

  if(flow->x && word_width > available_width){
    if(flow->scroll_node){
      g2d_node_create(flow->scroll_node,
                      flow->x, flow->y * MESSAGE_LINE_HEIGHT,
                      available_width, MESSAGE_LINE_HEIGHT,
                      message_word_ev, 0, before);
    }
    if(cursor_here && !edit_slot){
      flow->metrics.cursor_line = flow->y;
      draw_message_cursor(flow->scroll_node, flow->x, flow->y);
      cursor_here = false;
    }
    flow->x = 0;
    flow->y++;
  }

  if(cursor_here){
    flow->metrics.cursor_line = flow->y;
    draw_message_cursor(flow->scroll_node,
                        edit_slot? flow->x + 6 + g2d_text_width(e->word, 2): flow->x,
                        flow->y);
  }

  if(flow->scroll_node){
    uint16_t word_node = g2d_node_create(flow->scroll_node,
                                         flow->x, flow->y * MESSAGE_LINE_HEIGHT,
                                         word_width, MESSAGE_LINE_HEIGHT,
                                         message_word_ev, edit_slot? 1: 0, tap);
    g2d_node_text(word_node, 6, 2, G2D_BLACK, 2, "%s", word? word: "");
  }
  flow->x += word_width;
}

static para_metrics layout_message(char* path, uint16_t scroll_node, int16_t width){
  text_editor* e = &page.editor;
  message_flow flow = { scroll_node, width, 0, 0, { 0, 0 } };

  uint16_t words = object_pathpair_length(user, path, "text");
  uint16_t cursor = e->word_index > words + 1? words + 1: e->word_index;
  bool typing = e->len > 0;
  bool typed = false;
  uint16_t seen = 0;

  for(uint16_t i = 1; i <= words; i++){
    uint16_t before = seen + 1;
    if(typing && !typed && before == cursor){
      message_flow_word(&flow, e->word, cursor, cursor, true, true);
      typed = true;
    }
    message_flow_word(&flow, object_pathpair_get_n(user, path, "text", i),
                      before, before, false, !typing && before == cursor);
    seen++;
  }

  uint16_t end = seen + 1;
  if(typing && !typed){
    message_flow_word(&flow, e->word, end, end, true, true);
  }
  else{
    message_flow_word(&flow, 0, end, end, false, !typing && cursor == end);
  }

  flow.metrics.lines = flow.y + 1;
  return flow.metrics;
}

static void settle_message_scroll(text_editor* editor, para_metrics metrics,
                                  int16_t height){
  int16_t cursor_y = metrics.cursor_line * MESSAGE_LINE_HEIGHT;
  int16_t min_y = height - metrics.lines * MESSAGE_LINE_HEIGHT;
  if(min_y > 0) min_y = 0;

  if(editor->follow){
    if(editor->scroll_y + cursor_y < 0) editor->scroll_y = -cursor_y;
    else if(editor->scroll_y + cursor_y + MESSAGE_LINE_HEIGHT > height)
      editor->scroll_y = height - MESSAGE_LINE_HEIGHT - cursor_y;
  }

  if(editor->scroll_y < min_y) editor->scroll_y = min_y;
  if(editor->scroll_y > 0) editor->scroll_y = 0;
}

void draw_message(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* word1 = object_pathpair(user, path, "text:1");
    char* word2 = object_pathpair(user, path, "text:2");
    char* word3 = object_pathpair(user, path, "text:3");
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
  uint16_t container_node = page_view.node;
  object* message = onn_get_from_cache(object_property(user, path));
  bool editable = message && object_is_local(message);

  if(container_node){
    int16_t width = g2d_node_width(g2d_node) - 2 * MESSAGE_SIDE_MARGIN;
    int16_t height = g2d_node_height(g2d_node) - MESSAGE_TOP_MARGIN;
    if(editable) height -= keyboard_height();

    if(width > 0 && height > 0){
      uint16_t text_container = g2d_node_create(container_node,
                                                MESSAGE_SIDE_MARGIN, MESSAGE_TOP_MARGIN,
                                                width, height,
                                                message_word_ev, 0, 0);
      if(text_container){
        uint32_t key = message_layout_key(width);
        if(key != editor->metrics_key){
          editor->metrics = layout_message(path, 0, width);
          editor->metrics_key = key;
        }
        settle_message_scroll(editor, editor->metrics, height);

        uint16_t scroll_node = g2d_node_create(text_container,
                                               0, editor->scroll_y,
                                               width, editor->metrics.lines * MESSAGE_LINE_HEIGHT,
                                               message_word_ev, 0, 0);
        if(scroll_node) layout_message(path, scroll_node, width);
      }
    }

    if(editable) show_keyboard(container_node, g2d_node_height(g2d_node));
  }

  draw_slidable_end(path, g2d_node, &page_view);
}
