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
#define CHAT_TOP_MARGIN      12
#define CHAT_BOTTOM_MARGIN   20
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
        if(dy){
          g2d_scroll_drag(&page.scroll, dy);
        }
        break;

      case G2D_AXIS_HORIZONTAL:
        if(dx){
          if(page.slide.x + dx > 0){
            dx = -page.slide.x;
          }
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

  if(g2d_scroll_release(&page.scroll)){
    return;
  }
  if(dragged){
    g2d_slide_release(&page.slide, G2D_WIDTH, G2D_HEIGHT);
    return;
  }
  if(index){
    act_tap(0, 0, index);
  }
}

static const text_wrap_style chat_message_text_style = {
  .x = CHAT_BUBBLE_PAD_X,
  .y = CHAT_BUBBLE_PAD_Y,
  .line_height = CHAT_LINE_HEIGHT,
  .font_size = CHAT_FONT_SIZE,
  .colour = G2D_BLACK
};

static uint16_t message_bubble_width(int16_t view_width){
  int16_t width = (int16_t)(view_width * 3 / 4);
  int16_t maximum = view_width - 2 * CHAT_SIDE_MARGIN;
  if(width > maximum){
    width = maximum;
  }
  if(width < 2 * CHAT_BUBBLE_PAD_X + CHAT_CHAR_WIDTH){
    width = maximum;
  }
  return width > 0? (uint16_t)width: 1;
}

static uint16_t message_bubble_height(char* path, uint16_t max_chars){
  uint16_t lines = text_wrap_object(path, 0, max_chars, &chat_message_text_style);
  if(!lines){
    lines = 1;
  }
  uint16_t text_height = lines * CHAT_LINE_HEIGHT + 2 * CHAT_BUBBLE_PAD_Y;
  return text_height > CHILD_HEIGHT - 10? text_height: CHILD_HEIGHT - 10;
}

static void draw_chat_group_page(char* path, uint16_t container_g2d_node){
  int16_t view_width = g2d_node_width(container_g2d_node);
  int16_t view_height = g2d_node_height(container_g2d_node);
  uint16_t bubble_width = message_bubble_width(view_width);
  uint16_t text_width = bubble_width > 2 * CHAT_BUBBLE_PAD_X?
                        bubble_width - 2 * CHAT_BUBBLE_PAD_X: 1;
  uint16_t max_chars = text_width / CHAT_CHAR_WIDTH;
  if(!max_chars){
    max_chars = 1;
  }
  if(max_chars > TEXT_WRAP_LINE_BUF - 1){
    max_chars = TEXT_WRAP_LINE_BUF - 1;
  }

  uint16_t item_count = object_pathpair_length(user(), path, "list");
  if(item_count > CHAT_MAX_MESSAGES){
    item_count = CHAT_MAX_MESSAGES;
  }

  uint32_t content_height = CHAT_TOP_MARGIN + CHAT_BOTTOM_MARGIN;
  for(uint16_t item_index = 1; item_index <= item_count; item_index++){
    char child_path[USER_2D_PATH_LEN];
    uint16_t item_height_px = CHILD_HEIGHT - 10;
    if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, item_index) &&
       is_message(child_path)){
      item_height_px = message_bubble_height(child_path, max_chars);
    }
    message_heights[item_index-1] = item_height_px;
    content_height += item_height_px;
    if(item_index < item_count){
      content_height += CHAT_MESSAGE_GAP;
    }
  }
  if(content_height > CHAT_MAX_HEIGHT){
    content_height = CHAT_MAX_HEIGHT;
  }

  int16_t bottom_limit = (int16_t)view_height - (int16_t)content_height;
  g2d_scroll_update(&page.scroll, bottom_limit < 0? bottom_limit: 0);

  uint16_t content_g2d_node = g2d_node_create(container_g2d_node, 0, 0,
                                       view_width, view_height,
                                       chat_group_ev, 0, 0);
  if(!content_g2d_node){
    return;
  }

  g2d_node_rectangle(content_g2d_node, 0, 0, view_width, view_height,
                     G2D_WHITE, G2D_DEFAULT_CORNER_RADIUS);

  int32_t content_y = CHAT_TOP_MARGIN + page.scroll.offset;

  for(uint16_t item_index = 1; item_index <= item_count; item_index++){
    uint16_t item_height_px = message_heights[item_index-1];
    if(item_height_px && content_y + item_height_px > 0){
      char child_path[USER_2D_PATH_LEN];
      if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, item_index)){
        if(is_message(child_path)){
          bool right = (item_index & 1u) != 0;
          int16_t x = right?
            view_width - CHAT_SIDE_MARGIN - bubble_width:
            CHAT_SIDE_MARGIN;
          uint16_t bubble_g2d_node = g2d_node_create(
            content_g2d_node, x, (int16_t)content_y, bubble_width, item_height_px,
            chat_group_ev, 0, item_index
          );
          if(bubble_g2d_node){
            g2d_node_rectangle(
              bubble_g2d_node, 0, 0, bubble_width, item_height_px,
              right? G2D_RGB256(220, 235, 255): G2D_RGB256(220, 245, 220),
              G2D_DEFAULT_CORNER_RADIUS
            );
            text_wrap_object(child_path, bubble_g2d_node, max_chars, &chat_message_text_style);
          }
        }
        else{
          uint16_t item_g2d_node = g2d_node_create(
            content_g2d_node, CHAT_SIDE_MARGIN, (int16_t)content_y,
            view_width - 2 * CHAT_SIDE_MARGIN, item_height_px,
            chat_group_ev, 0, item_index
          );
          if(item_g2d_node){
            draw_by_type(child_path, item_g2d_node);
          }
        }
      }
    }

    content_y += item_height_px;
    if(item_index < item_count){
      content_y += CHAT_MESSAGE_GAP;
    }
    if(content_y >= view_height){
      break;
    }
  }
}

void draw_chat_group(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* title = object_pathpair(user(), path, "title:1");
    if(!title){
      title = "Chat";
    }
    uint8_t size, margin;
    thumbnail_begin(g2d_node, G2D_GREY_1A, &size, &margin);
    g2d_node_text(g2d_node, margin, margin, G2D_BLACK, size, "%s", title);
    return;
  }

  slidable page_view = draw_slidable_begin(path, g2d_node, false);
  if(page_view.g2d_node){
    draw_chat_group_page(path, page_view.g2d_node);
  }
  draw_slidable_end_with(path, g2d_node, &page_view, draw_list);
}
