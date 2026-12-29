#include "user-2d-internal.h"

#define TEXT_EDIT_CURSOR_WIDTH 3

static bool text_scrolled = false;

void text_word_ev(bool down, int16_t dx, int16_t dy,
                  uint16_t pending, uint16_t word_index){
  if(down){
    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){
      case G2D_AXIS_VERTICAL:
        if(!text_scrolled){
          editor_commit();
        }
        page.editor.follow = false;
        page.editor.scroll_y += dy;
        text_scrolled = true;
        break;
      case G2D_AXIS_HORIZONTAL:
        if(!text_scrolled){
          editor_commit();
        }
        text_scrolled = true;
        break;
      default:
        break;
    }
    return;
  }
  g2d_axis_lock_reset(&page.axis_lock);
  if(!text_scrolled && word_index && !pending){
    editor_place_cursor(word_index);
  }
  text_scrolled = false;
}

uint32_t text_layout_key(int16_t width, uint32_t extra_key){
  text_editor* editor = &page.editor;
  uint32_t key = (uint32_t)object_property_int32(user(), "viewing:Ver");
  key = key * 31 + width;
  key = key * 31 + editor->word_index;
  for(uint8_t i = 0; i < editor->len; i++) key = key * 31 + editor->word[i];
  key = key * 31 + extra_key;
  return key;
}

typedef struct {
  uint16_t     scroll_g2d_node;
  int16_t      width;
  uint16_t     x;
  uint16_t     y;
  uint16_t     text_colour;
  bool         editable;
  text_metrics metrics;
} text_flow;

static void draw_text_cursor(uint16_t g2d_node, uint16_t x, uint16_t line){
  if(g2d_node){
    g2d_node_rectangle(g2d_node, x, line * TEXT_EDIT_LINE_HEIGHT,
                       TEXT_EDIT_CURSOR_WIDTH, TEXT_EDIT_LINE_HEIGHT,
                       G2D_MAGENTA, G2D_DEFAULT_CORNER_RADIUS);
  }
}

static void flow_text_word(text_flow* flow, char* word,
                           uint16_t before, uint16_t tap,
                           bool edit_slot, bool cursor_here){
  text_editor* editor = &page.editor;
  int16_t available_width = flow->width - flow->x;
  uint16_t word_width = word? WORD_SPACING + g2d_text_width(word, 2):
                             available_width;

  if(flow->x && word_width > available_width){
    if(flow->scroll_g2d_node){
      g2d_node_create(flow->scroll_g2d_node,
                      flow->x, flow->y * TEXT_EDIT_LINE_HEIGHT,
                      available_width, TEXT_EDIT_LINE_HEIGHT,
                      text_word_ev, flow->editable? 0: 2, before);
    }
    if(cursor_here && !edit_slot){
      flow->metrics.cursor_line = flow->y;
      draw_text_cursor(flow->scroll_g2d_node, flow->x, flow->y);
      cursor_here = false;
    }
    flow->x = 0;
    flow->y++;
  }

  if(cursor_here){
    flow->metrics.cursor_line = flow->y;
    draw_text_cursor(flow->scroll_g2d_node,
                     edit_slot? flow->x + 6 + g2d_text_width(editor->word, 2): flow->x,
                     flow->y);
  }

  if(flow->scroll_g2d_node && (word || flow->editable)){
    uint16_t word_g2d_node = g2d_node_create(
      flow->scroll_g2d_node,
      flow->x, flow->y * TEXT_EDIT_LINE_HEIGHT,
      word_width, TEXT_EDIT_LINE_HEIGHT,
      text_word_ev,
      flow->editable? (edit_slot? 1: 0): 2,
      flow->editable? tap: 0
    );
    if(word_g2d_node){
      g2d_node_text(word_g2d_node, 6, 2, flow->text_colour, 2, "%s", word? word: "");
    }
  }
  flow->x += word_width;
}

text_metrics text_layout_words(char* path, uint16_t scroll_g2d_node, int16_t width,
                               uint16_t word_count, uint16_t text_colour,
                               bool editable, text_word_getter get_word,
                               void* context){
  text_editor* editor = &page.editor;
  text_flow flow = {
    .scroll_g2d_node = scroll_g2d_node,
    .width = width,
    .text_colour = text_colour,
    .editable = editable
  };
  uint16_t cursor = editor->word_index > word_count + 1?
                    word_count + 1: editor->word_index;
  bool typing = editable && editor->len > 0;
  bool typed = false;
  uint16_t seen = 0;

  for(uint16_t i = 1; i <= word_count; i++){
    uint16_t before = seen + 1;
    if(typing && !typed && before == cursor){
      flow_text_word(&flow, editor->word, cursor, cursor, true, true);
      typed = true;
    }
    char* word = get_word? get_word(path, i, context): 0;
    flow_text_word(&flow, word, before, before, false,
                   editable && !typing && before == cursor);
    seen++;
  }

  uint16_t end = seen + 1;
  if(typing && !typed){
    flow_text_word(&flow, editor->word, end, end, true, true);
  }
  else if(editable){
    flow_text_word(&flow, 0, end, end, false, !typing && cursor == end);
  }

  flow.metrics.lines = flow.y + 1;
  return flow.metrics;
}

void text_settle_scroll(text_editor* editor, text_metrics metrics, int16_t height){
  int16_t cursor_y = metrics.cursor_line * TEXT_EDIT_LINE_HEIGHT;
  int16_t min_y = height - metrics.lines * TEXT_EDIT_LINE_HEIGHT;
  if(min_y > 0){
    min_y = 0;
  }
  if(editor->follow){
    if(editor->scroll_y + cursor_y < 0){
      editor->scroll_y = -cursor_y;
    }
    else if(editor->scroll_y + cursor_y + TEXT_EDIT_LINE_HEIGHT > height){
      editor->scroll_y = height - TEXT_EDIT_LINE_HEIGHT - cursor_y;
    }
  }
  if(editor->scroll_y < min_y){
    editor->scroll_y = min_y;
  }
  if(editor->scroll_y > 0){
    editor->scroll_y = 0;
  }
}

/* Shared collection-view word wrapping. A zero G2D node handle measures only. */
uint16_t text_wrap_object(char* path, uint16_t g2d_node, uint16_t max_chars,
                          const text_wrap_style* style){
  if(!path || !style || !max_chars){
    return 0;
  }
  if(max_chars >= TEXT_WRAP_LINE_BUF){
    max_chars = TEXT_WRAP_LINE_BUF - 1;
  }
  uint16_t words = object_pathpair_length(user(), path, "text");
  char line[TEXT_WRAP_LINE_BUF];
  size_t length = 0;
  uint16_t lines = 0;

  for(uint16_t i = 1; i <= words; i++){
    char* word = object_pathpair_get_n(user(), path, "text", i);
    if(!word || !*word){
      continue;
    }
    size_t word_length = strlen(word);
    while(word_length > max_chars){
      if(length){
        if(g2d_node){
          g2d_node_text(g2d_node, style->x, style->y + lines * style->line_height,
                        style->colour, style->font_size, "%.*s",
                        (int)length, line);
        }
        lines++;
        length = 0;
      }
      if(g2d_node){
        g2d_node_text(g2d_node, style->x, style->y + lines * style->line_height,
                      style->colour, style->font_size, "%.*s",
                      max_chars, word);
      }
      lines++;
      word += max_chars;
      word_length -= max_chars;
    }
    if(length && length + 1 + word_length > max_chars){
      if(g2d_node){
        g2d_node_text(g2d_node, style->x, style->y + lines * style->line_height,
                      style->colour, style->font_size, "%.*s",
                      (int)length, line);
      }
      lines++;
      length = 0;
    }
    if(length){
      line[length++] = ' ';
    }
    memcpy(line + length, word, word_length);
    length += word_length;
  }
  if(length){
    if(g2d_node){
      g2d_node_text(g2d_node, style->x, style->y + lines * style->line_height,
                    style->colour, style->font_size, "%.*s",
                    (int)length, line);
    }
    lines++;
  }
  return lines;
}
