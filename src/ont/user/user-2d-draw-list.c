#include "user-2d-internal.h"

static void list_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){

  editor_commit();

  if(down){

    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){

      case G2D_AXIS_VERTICAL:
        if(!g2d_swipe_active(&page.swipe) && dy){
          g2d_scroll_drag(&page.scroll, dy);
        }
        break;

      case G2D_AXIS_HORIZONTAL:
        if(!page.scroll.scrolling && dx && control!=LIST_BACKGROUND){
          g2d_swipe_drag(&page.swipe, control, index, dx);
        }
        break;

      default: // still deciding
        break;
    }
    return;
  }
  g2d_axis_lock_reset(&page.axis_lock);

  if(g2d_scroll_release(&page.scroll)) return;

  if(swipe_release()) return;

  if(control!=LIST_BACKGROUND){
    act_tap(control, 0, index);
  }
}

static void title_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){
  if(!down || page.editor.title) return;
  editor_begin_title(object_pathpair(user(), "viewing", "title:1"));
}

static uint16_t make_in_scroll_button(uint16_t scroll_g2d_node,
                                      uint16_t y, uint16_t control, char* text){

  if(control==page.swipe.control){
    draw_inv_swipe_feedback(scroll_g2d_node, 20,y, LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                             G2D_GREEN_18, G2D_GREEN_18,
                                             "<-O",        "<-O");
  }

  uint16_t n=g2d_node_create(scroll_g2d_node,
                             (control==page.swipe.control? page.swipe.offset: 0)+20,y,
                             LIST_EL_WIDTH,CHILD_HEIGHT-10,
                             list_ev,control,0);

  g2d_node_rectangle(n, 0,0, g2d_node_width(n),g2d_node_height(n), G2D_GREY_F, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_text(n, 10,15, G2D_BLACK, 4, "%s", text);

  return n;
}

#define BOTTOM_MARGIN 20

void draw_list(char* path, uint16_t g2d_node) {

  char* title = object_pathpair(user(), path, "title:1");
  if(!title) title="List";

  // -------------------------------------------------------

  if(is_thumbnail(g2d_node)){
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_GREY_1A, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", title);
    return;
  }

  // -------------------------------------------------------

  bool can_change = user_can_change_path(path, "changeable");

  uint16_t title_g2d_node = g2d_node_create(g2d_node,
                                            0,0,
                                            g2d_node_width(g2d_node),
                                            TITLE_HEIGHT,
                                            can_change? title_ev: 0,0,0);
  if(!title_g2d_node) return;

  g2d_node_rectangle(title_g2d_node, 0,0,
                     g2d_node_width(title_g2d_node),g2d_node_height(title_g2d_node),
                     page.editor.title? G2D_GREY_1D: G2D_GREY_1D/2, G2D_DEFAULT_CORNER_RADIUS);

  g2d_node_text(title_g2d_node, 30,15, G2D_BLACK, 2, "%s", page.editor.title? page.editor.word: title);

  // -------------------------------------------------------

  uint16_t list_container_g2d_node = g2d_node_create(g2d_node,
                                                     0,TITLE_HEIGHT,
                                                     g2d_node_width(g2d_node),
                                                     g2d_node_height(g2d_node)-TITLE_HEIGHT,
                                                     0,0,0);
  if(!list_container_g2d_node) return;

  // -------------------------------------------------------

  uint16_t ll = object_pathpair_length(user(), path, "list");

  uint16_t scroll_height=max(10+(ll+2)*CHILD_HEIGHT+10, G2D_HEIGHT*4/3);

  // before positioning the content, as it settles an out-of-bounds offset
  g2d_scroll_update(&page.scroll, -scroll_height + G2D_HEIGHT - BOTTOM_MARGIN);

  uint16_t scroll_g2d_node = g2d_node_create(list_container_g2d_node,
                                             0, page.scroll.offset,
                                             g2d_node_width(list_container_g2d_node),
                                             scroll_height,
                                             list_ev,LIST_BACKGROUND,0);
  if(!scroll_g2d_node) return;

  uint16_t stretch_height=g2d_node_height(list_container_g2d_node)/3;
  if(page.scroll.past_top) g2d_node_rectangle(list_container_g2d_node,
                                    20,0,
                                    LIST_EL_WIDTH,stretch_height, G2D_GREY_7, G2D_DEFAULT_CORNER_RADIUS);
  if(page.scroll.past_bot) g2d_node_rectangle(list_container_g2d_node,
                                    20,2*stretch_height,
                                    LIST_EL_WIDTH,stretch_height, G2D_GREY_7, G2D_DEFAULT_CORNER_RADIUS);

  uint16_t y=CHILD_HEIGHT-10+20;

  if(can_change) {
    make_in_scroll_button(scroll_g2d_node, 10, LIST_ADD_NEW_TOP, "+");
  }

  for(uint16_t i=1; i<=ll; i++){

    if(i==page.swipe.index){
      draw_inv_swipe_feedback(scroll_g2d_node, 20,y, LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                               can_change? G2D_RED: G2D_GREY_7, G2D_GREEN_18,
                                               can_change? "<-X": "", "<-O");
    }
    uint16_t child_g2d_node = g2d_node_create(scroll_g2d_node,
                                              (i==page.swipe.index? page.swipe.offset: 0)+20,y,
                                              LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                              list_ev,0,i);
    if(child_g2d_node){
      char child_path[USER_2D_PATH_LEN];
      if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, i)){
        draw_by_type(child_path, child_g2d_node);
      }
    }
    y+=CHILD_HEIGHT;
  }
  if(can_change) {
    make_in_scroll_button(scroll_g2d_node, y, LIST_ADD_NEW_BOT, "+");
  }

  if(page.editor.title && can_change){
    show_keyboard(g2d_node, g2d_node_height(g2d_node));
  }
}
