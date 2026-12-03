
#include "user-2d-internal.h"

void draw_about(char* path, uint8_t g2d_node) {

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){
    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_CYAN);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,   "%dfps %ldms",     fps, loop_time);
 // g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%.0ffps %ldms", max_fps, loop_time);
    return;
  }

  get_linktypes(path);

  uint16_t container_height = g2d_node_height(g2d_node);

  container_height += CHILD_HEIGHT * numlinktypes;
  container_height += CHILD_HEIGHT;

  int16_t offx = abs(view_offset_x) < SLIDE_DWELL? 0: view_offset_x;
  int16_t offy = abs(view_offset_y) < SLIDE_DWELL? 0: view_offset_y;

  uint8_t container_g2d_node = g2d_node_create(g2d_node, offx, offy,
                                               g2d_node_width(g2d_node),
                                               container_height,
                                               view_ev,0,0);
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 20,  40, G2D_BLUE, 2, "%d/%.1ffps (%d,%d)",
                          fps, max_fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"
  g2d_node_text(container_g2d_node, 10, 110, G2D_BLUE, 3, "cpu: %s",   object_pathpair(user, path, "cpu"));
  g2d_node_text(container_g2d_node, 10, 140, G2D_BLUE, 2, "mem: %s",   object_pathpair(user, path, "mem"));
  g2d_node_text(container_g2d_node, 10, 190, G2D_BLUE, 1, "build: %s", object_pathpair(user, path, "build-info"));

  if(offy < 0) draw_links(path, container_g2d_node);

  } // if(container_g2d_node)

  if(offx < 0) draw_raw_offset(path, g2d_node, offx);
}

void draw_button(char* path, uint8_t g2d_node) {

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){
    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_CYAN);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,
                      "%s", object_pathpair_is(user, path, "state", "down")? "down": "up");
    return;
  }
  draw_raw(path, g2d_node);
}

void draw_light(char* path, uint8_t g2d_node) {

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){

    char* colour = object_pathpair(user, path, "colour");
    colours_rgb rgb = colours_parse_string(colour);
    if(rgb.r + rgb.g + rgb.b < 20) rgb = (colours_rgb){128,128,128};

    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_RGB256(rgb.r,rgb.g,rgb.b));
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,
                      "%s", object_pathpair_is(user, path, "light", "on")? "on": "off");
    return;
  }
  draw_raw(path, g2d_node);
}

void draw_device(char* path, uint8_t g2d_node) {

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){
    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_CYAN);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    char* t = object_pathpair(user, path, "name");
    if(!t) t="device";
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", t);
    return;
  }
  draw_raw(path, g2d_node);
}
