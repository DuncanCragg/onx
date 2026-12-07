
#include "user-2d-internal.h"

static void raw_ev(bool down, int16_t dx, int16_t dy, uint16_t p_index, uint16_t l_index){

  if(down){
    if(dy) g2d_scroll_drag(&page.scroll, dy);
    return;
  }

  if(g2d_scroll_release(&page.scroll)) return;

  act_tap(0, p_index, l_index);
}

static void head_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){
  if(down){
    if(dx) g2d_swipe_drag(&page.swipe, control, index, dx);
    return;
  }
  swipe_release();
}

#define PROP_HEIGHT 38
#define PROP_MARGIN 5
#define PROP_WIDTH (G2D_WIDTH*10/24)
#define VAL_WIDTH  (G2D_WIDTH - PROP_WIDTH)

void draw_raw(char* path, uint8_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_RGB256(190,190,230), &s, &m);
    uint16_t ll=object_pathpair_length(user, path, "is");
    uint16_t vx=m;
    for(uint8_t i=1; i<=ll; i++){
      char* is=object_pathpair_get_n(user, path, "is", i);
      uint16_t word_width=WORD_SPACING+g2d_text_width(is, s);
      g2d_node_text(g2d_node, vx,m, G2D_BLACK, s, "%s", is);
      vx+=word_width+WORD_SPACING;
    }
    return;
  }

  draw_inv_swipe_feedback(g2d_node, 0,0, G2D_WIDTH,TITLE_HEIGHT,
                                    G2D_GREEN_18, G2D_GREEN_18,
                                    "<-O",        "<-O");

  uint8_t title_g2d_node = g2d_node_create(g2d_node,
                                           page.swipe.offset,0,
                                           g2d_node_width(g2d_node),
                                           TITLE_HEIGHT,
                                           head_ev,RAW_HEAD,0);
  if(!title_g2d_node) return;

  g2d_node_rectangle(title_g2d_node, 0,0,
                     g2d_node_width(title_g2d_node),g2d_node_height(title_g2d_node),
                     G2D_GREY_1D);

  g2d_node_text(title_g2d_node, 30,15, G2D_BLACK, 1, "%s", object_pathpair(user, path, "UID"));

  uint8_t list_container_g2d_node = g2d_node_create(g2d_node,
                                                    0,TITLE_HEIGHT,
                                                    g2d_node_width(g2d_node),
                                                    g2d_node_height(g2d_node)-TITLE_HEIGHT,
                                                    0,0,0);
  if(!list_container_g2d_node) return;

  char viewpath[USER_2D_PATH_LEN];
  if(!path_printf(viewpath, sizeof viewpath, "%s:", path)) return;
  int16_t ol = object_property_size(user, viewpath);
  if(ol<0) return;

  uint16_t num_rows=0;
  for(uint16_t p=1; p<=ol; p++){
    char  propnameesc[64]; object_property_key_esc(user, viewpath, p, propnameesc, 64);
    uint16_t ll=object_pathpair_length(user, path, propnameesc);
    num_rows+=ll;
  }
  uint16_t content_height=10+num_rows*PROP_HEIGHT+10;
  uint16_t scroll_height=max(content_height, G2D_HEIGHT*4/3);

  // Keep the rows within reach, before positioning them: scrolling stops when the
  // last row reaches the bottom (and not at all if they all fit), it stretches
  // beyond that while dragged and springs back, and an offset that no longer
  // fits (restored on going back, or the object lost properties) settles inside.
  g2d_scroll_update(&page.scroll, min(0, g2d_node_height(list_container_g2d_node) - content_height));

  uint8_t scroll_g2d_node = g2d_node_create(list_container_g2d_node,
                                            0,page.scroll.offset,
                                            g2d_node_width(list_container_g2d_node),
                                            scroll_height,
                                            raw_ev,0,0);
  if(!scroll_g2d_node) return;

  uint16_t vy=PROP_MARGIN;

  for(uint16_t p=1; p<=ol; p++){

    char  propnameesc[64]; object_property_key_esc(user, viewpath, p, propnameesc, 64);
    uint16_t ll=object_pathpair_length(user, path, propnameesc);

    uint8_t propname_g2d_node = g2d_node_create(scroll_g2d_node,
                                                PROP_MARGIN,vy,
                                                PROP_WIDTH,PROP_HEIGHT*ll-PROP_MARGIN, 0,0,0);

    char* propname = object_property_key(user, viewpath, p);

    g2d_node_rectangle(propname_g2d_node, 0,0,
                       g2d_node_width(propname_g2d_node),g2d_node_height(propname_g2d_node),
                       G2D_CYAN);
    g2d_node_text(propname_g2d_node, 7,7, G2D_BLACK, 2, "%s", propname);

    uint16_t vx=PROP_MARGIN+PROP_WIDTH+PROP_MARGIN;
    for(uint8_t i=1; i<=ll; i++){

      char* propvalue=object_pathpair_get_n(user, path, propnameesc, i);
      bool isuid=is_uid(propvalue);

      uint8_t propvalue_g2d_node = g2d_node_create(scroll_g2d_node,
                                                   vx,vy,
                                                   VAL_WIDTH, PROP_HEIGHT-PROP_MARGIN,
                                                   raw_ev,p,i);
      if(isuid){
        char child_path[USER_2D_PATH_LEN];
        if(path_printf(child_path, sizeof child_path, "%s:%s:%d", path, propnameesc, i)){
          draw_by_type(child_path, propvalue_g2d_node);
        }
      }
      else{
        g2d_node_rectangle(propvalue_g2d_node, 0,0,
                           g2d_node_width(propvalue_g2d_node),
                           g2d_node_height(propvalue_g2d_node),
                           G2D_GREY_1D);
        g2d_node_text(propvalue_g2d_node, 7,7, G2D_BLACK, 2, "%s", propvalue);
      }
      vy+=PROP_HEIGHT;
    }
  }
}

void draw_raw_offset(char* path, uint8_t g2d_node, int16_t offx){

  uint8_t raw_container_g2d_node = g2d_node_create(g2d_node,
                                                   G2D_WIDTH+offx,0,
                                                   -offx,
                                                   g2d_node_height(g2d_node),
                                                   view_ev,0,0);
  if(!raw_container_g2d_node) return;

  uint8_t raw_g2d_node = g2d_node_create(raw_container_g2d_node,
                                         -(G2D_WIDTH+offx),0,
                                         G2D_WIDTH, g2d_node_height(g2d_node),
                                         view_ev,0,0);
  if(!raw_g2d_node) return;

  draw_raw(path, raw_g2d_node);
}
