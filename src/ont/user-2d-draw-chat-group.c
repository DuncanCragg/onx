#include "user-2d-internal.h"

/*
 * A chat group is a chronological list of message objects. For this prototype
 * the first message is right-aligned, the second left-aligned, and so on.
 * The sender/profile distinction can replace this parity rule later.
 */

#define CHAT_FONT_SIZE       2
#define CHAT_CHAR_WIDTH      (6 * CHAT_FONT_SIZE)
#define CHAT_LINE_HEIGHT     20
#define CHAT_SIDE_MARGIN     10
#define CHAT_BUBBLE_PAD_X    10
#define CHAT_BUBBLE_PAD_Y     8
#define CHAT_MESSAGE_GAP     16
#define CHAT_BOTTOM_MARGIN   20
#define CHAT_LINE_BUF       128
#define CHAT_MAX_MESSAGES   200
#define CHAT_MAX_HEIGHT   30000

static uint16_t message_heights[CHAT_MAX_MESSAGES];

static bool is_message(char* path){
  return is_a(path, "message");
}

static void chat_group_ev(bool down, int16_t dx, int16_t dy,
                          uint16_t control, uint16_t index){
  if(down){
    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){
      case G2D_AXIS_VERTICAL:
        if(dy) g2d_scroll_drag(&page.scroll, dy);
        break;

      case G2D_AXIS_HORIZONTAL:
        if(dx){
          if(page.slide.x + dx > 0) dx = -page.slide.x;
          g2d_slide_drag(&page.slide, dx, 0);
        }
        break;

      default:
        break;
    }
    return;
  }

  bool dragged = page.axis_lock.axis != G2D_AXIS_UNDECIDED;
  g2d_axis_lock_reset(&page.axis_lock);

  if(g2d_scroll_release(&page.scroll)) return;
  if(dragged){
    g2d_slide_release(&page.slide, G2D_WIDTH, G2D_HEIGHT);
    return;
  }
  if(index) act_tap(0, 0, index);
}

static uint16_t emit_message_line(uint16_t node, uint16_t line,
                                  const char* text, size_t length){
  if(node){
    g2d_node_text(node,
                  CHAT_BUBBLE_PAD_X,
                  CHAT_BUBBLE_PAD_Y + line * CHAT_LINE_HEIGHT,
                  G2D_BLACK, CHAT_FONT_SIZE, "%.*s", (int)length, text);
  }
  return line + 1;
}

/* Count wrapped lines when node is zero; otherwise emit one text node per line. */
static uint16_t wrap_message(char* path, uint16_t node, uint16_t max_chars){
  uint16_t words = object_pathpair_length(user, path, "text");
  char line[CHAT_LINE_BUF];
  size_t length = 0;
  uint16_t lines = 0;

  for(uint16_t i = 1; i <= words; i++){
    char* word = object_pathpair_get_n(user, path, "text", i);
    if(!word || !*word) continue;
    size_t word_length = strlen(word);

    while(word_length > max_chars){
      if(length){
        lines = emit_message_line(node, lines, line, length);
        length = 0;
      }
      lines = emit_message_line(node, lines, word, max_chars);
      word += max_chars;
      word_length -= max_chars;
    }

    if(length && length + 1 + word_length > max_chars){
      lines = emit_message_line(node, lines, line, length);
      length = 0;
    }
    if(length) line[length++] = ' ';
    memcpy(line + length, word, word_length);
    length += word_length;
  }

  if(length) lines = emit_message_line(node, lines, line, length);
  return lines;
}

static uint16_t message_bubble_width(int16_t view_width){
  int16_t width = (int16_t)(view_width * 3 / 4);
  int16_t maximum = view_width - 2 * CHAT_SIDE_MARGIN;
  if(width > maximum) width = maximum;
  if(width < 2 * CHAT_BUBBLE_PAD_X + CHAT_CHAR_WIDTH)
    width = maximum;
  return width > 0? (uint16_t)width: 1;
}

static uint16_t message_bubble_height(char* path, uint16_t max_chars){
  uint16_t lines = wrap_message(path, 0, max_chars);
  if(!lines) lines = 1;
  return lines * CHAT_LINE_HEIGHT + 2 * CHAT_BUBBLE_PAD_Y;
}

static void draw_chat_group_page(char* path, uint16_t container_node){
  int16_t view_width = g2d_node_width(container_node);
  int16_t view_height = g2d_node_height(container_node);
  uint16_t bubble_width = message_bubble_width(view_width);
  uint16_t text_width = bubble_width > 2 * CHAT_BUBBLE_PAD_X?
                        bubble_width - 2 * CHAT_BUBBLE_PAD_X: 1;
  uint16_t max_chars = text_width / CHAT_CHAR_WIDTH;
  if(!max_chars) max_chars = 1;
  if(max_chars > CHAT_LINE_BUF - 1) max_chars = CHAT_LINE_BUF - 1;

  uint16_t count = object_pathpair_length(user, path, "list");
  if(count > CHAT_MAX_MESSAGES) count = CHAT_MAX_MESSAGES;

  uint32_t content_height = CHAT_BOTTOM_MARGIN;
  for(uint16_t i = 1; i <= count; i++){
    char child_path[USER_2D_PATH_LEN];
    uint16_t height = CHILD_HEIGHT - 10;
    if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, i) &&
       is_message(child_path)){
      height = message_bubble_height(child_path, max_chars);
    }
    message_heights[i-1] = height;
    content_height += height;
    if(i < count) content_height += CHAT_MESSAGE_GAP;
  }
  if(content_height > CHAT_MAX_HEIGHT) content_height = CHAT_MAX_HEIGHT;

  int16_t bottom_limit = (int16_t)view_height - (int16_t)content_height;
  g2d_scroll_update(&page.scroll, bottom_limit < 0? bottom_limit: 0);

  uint16_t chat_node = g2d_node_create(container_node, 0, 0,
                                       view_width, view_height,
                                       chat_group_ev, 0, 0);
  if(!chat_node) return;

  g2d_node_rectangle(chat_node, 0, 0, view_width, view_height,
                     G2D_WHITE, G2D_DEFAULT_CORNER_RADIUS);

  int32_t y = page.scroll.offset;

  for(uint16_t i = 1; i <= count; i++){
    uint16_t height = message_heights[i-1];
    if(height && y + height > 0){
      char child_path[USER_2D_PATH_LEN];
      if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, i)){
        if(is_message(child_path)){
          bool right = (i & 1u) != 0;
          int16_t x = right?
            view_width - CHAT_SIDE_MARGIN - bubble_width:
            CHAT_SIDE_MARGIN;
          uint16_t bubble_node = g2d_node_create(
            chat_node, x, (int16_t)y, bubble_width, height,
            chat_group_ev, 0, i
          );
          if(bubble_node){
            g2d_node_rectangle(
              bubble_node, 0, 0, bubble_width, height,
              right? G2D_GREY_1E: G2D_GREY_1D,
              G2D_DEFAULT_CORNER_RADIUS
            );
            wrap_message(child_path, bubble_node, max_chars);
          }
        }
        else{
          uint16_t item_node = g2d_node_create(
            chat_node, CHAT_SIDE_MARGIN, (int16_t)y,
            view_width - 2 * CHAT_SIDE_MARGIN, height,
            chat_group_ev, 0, i
          );
          if(item_node) draw_by_type(child_path, item_node);
        }
      }
    }

    y += height;
    if(i < count) y += CHAT_MESSAGE_GAP;
    if(y >= view_height) break;
  }
}

void draw_chat_group(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* title = object_pathpair(user, path, "title:1");
    if(!title) title = "Chat";
    uint8_t size, margin;
    thumbnail_begin(g2d_node, G2D_GREY_1A, &size, &margin);
    g2d_node_text(g2d_node, margin, margin, G2D_BLACK, size, "%s", title);
    return;
  }

  slidable page_view = draw_slidable_begin(path, g2d_node, false);
  if(page_view.node) draw_chat_group_page(path, page_view.node);
  draw_slidable_end_with(path, g2d_node, &page_view, draw_list);
}
