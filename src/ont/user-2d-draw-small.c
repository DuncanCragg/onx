
#include "user-2d-internal.h"

void draw_about(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_CYAN, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,   "%dfps %ldms",     fps, loop_time);
 // g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%.0ffps %ldms", max_fps, loop_time);
    return;
  }

  slidable pg = draw_slidable_begin(path, g2d_node, true);

  uint16_t container_g2d_node = pg.g2d_node;
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 20,  40, G2D_BLUE, 2, "%d/%.1ffps (%d,%d)",
                          fps, max_fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"
  g2d_node_text(container_g2d_node, 10, 110, G2D_BLUE, 3, "cpu: %s",   object_pathpair(user(), path, "cpu"));
  g2d_node_text(container_g2d_node, 10, 140, G2D_BLUE, 2, "mem: %s",   object_pathpair(user(), path, "mem"));
  g2d_node_text(container_g2d_node, 10, 190, G2D_BLUE, 1, "build: %s", object_pathpair(user(), path, "build-info"));

  } // if(container_g2d_node)

  draw_slidable_end(path, g2d_node, &pg);
}

void draw_button(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_CYAN, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,
                      "%s", object_pathpair_is(user(), path, "state", "down")? "down": "up");
    return;
  }
  draw_raw(path, g2d_node);
}

void draw_light(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){

    char* colour = object_pathpair(user(), path, "colour");
    colours_rgb rgb = colours_parse_string(colour);
    if(rgb.r + rgb.g + rgb.b < 20){
      rgb = (colours_rgb){128,128,128};
    }

    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_RGB256(rgb.r,rgb.g,rgb.b), &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s,
                      "%s", object_pathpair_is(user(), path, "light", "on")? "on": "off");
    return;
  }
  draw_raw(path, g2d_node);
}

void draw_device(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_CYAN, &s, &m);
    char* t = object_pathpair(user(), path, "name");
    if(!t){
      t="device";
    }
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", t);
    return;
  }
  draw_raw(path, g2d_node);
}
