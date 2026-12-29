#include "user-2d-internal.h"

// -------------------- Link types --------------------------

static char* testlinktypes[] = {
               "user",
               "battery",
               "touch",
               "button",
               "light",
               "clock",
               "watchface",
               "watch",
               "para",
               "about",
               "list", // REVISIT: ??
               "" // REVISIT: :-O
};

void get_linktypes(char* path){
  page.links.num=0;
  char link_type_path[64];
  for(uint8_t i=0; i<NUM_LINK_TYPES; i++){
    snprintf(link_type_path, 64, "%s:type", testlinktypes[i]);
    if(object_pathpair_contains(user(), path, link_type_path, testlinktypes[i])){
      page.links.types[page.links.num++]=testlinktypes[i];
    }
  }
}

// -------------------- Page slide gesture --------------------------
//
// Shared by the page and what's revealed behind it (the links). At rest, a
// drag slides the page aside. Once it's aside the touch is the content's, as
// in a list: a drag along the slide's axis pulls the page back, and one across
// it swipes an item.

void view_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){

  if(down){

    if(g2d_slide_drag(&page.slide, dx, dy)){
      return;   // sliding the page, or pulling it back
    }

    // slid aside, and the touch is on its content

    g2d_axis axis=g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy);

    if(g2d_slide_pull(&page.slide, axis, dx, dy)){
      return;
    }

    if(axis==G2D_AXIS_HORIZONTAL && index && dx){
      g2d_swipe_drag(&page.swipe, control, index, dx);
    }

    return;
  }

  g2d_axis_lock_reset(&page.axis_lock);

  // up; let go after sliding or pulling

  if(g2d_slide_release(&page.slide, G2D_WIDTH, G2D_HEIGHT)){
    return;
  }

  // up; on the content: either a swipe or a touch

  if(swipe_release()){
    return;
  }

  act_tap(0, 0, index);
}

// -------------------- Swipe feedback and links --------------------------

static const g2d_swipe_zones swipe_zones = {
  DELETE_SWIPE_DISTANCE,
  GRAB_SWIPE_DISTANCE,
  DROP_SWIPE_DISTANCE
};

// What a swipe turns into when the finger lifts: grab and delete put the item
// in the inventory (delete also removes it); drop puts the top inventory item
// into it. The swipe state is left as it is (and reset after the next draw)
// so the item stays displaced until what was done to it shows.

bool swipe_release(void){

  if(!g2d_swipe_active(&page.swipe)){
    return false;
  }

  g2d_swipe_zone zone = g2d_swipe_zone_at(&page.swipe, &swipe_zones);

  if(zone==G2D_SWIPE_ZONE_GRAB || zone==G2D_SWIPE_ZONE_DELETE){
    if(page.swipe.control){
      act_grab_control();
    }
    else{
      act_grab_index(page.swipe.index, zone==G2D_SWIPE_ZONE_DELETE);
    }
  }
  else
  if(zone==G2D_SWIPE_ZONE_DROP){
    if(page.swipe.control){
      act_drop_control(page.swipe.control);
    }
    else{
      act_drop_index(page.swipe.index);
    }
  }
  else{
    g2d_swipe_reset(&page.swipe);
  }

  return true;
}

static void draw_swipe_feedback(uint16_t scroll_g2d_node, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                uint16_t del_col,  uint16_t grab_col,  uint16_t drop_col,
                                char*    del_text, char*    grab_text, char*    drop_text){

  uint16_t c;
  char*    s;
  uint16_t tx;

  switch(g2d_swipe_zone_at(&page.swipe, &swipe_zones)){
    case G2D_SWIPE_ZONE_DELETE: c=del_col;   s=del_text;  tx=(G2D_WIDTH-110); break;
    case G2D_SWIPE_ZONE_GRAB:   c=grab_col;  s=grab_text; tx=(G2D_WIDTH-110); break;
    case G2D_SWIPE_ZONE_DROP:   c=drop_col;  s=drop_text; tx=30;              break;
    default:                    c=G2D_GREY_7; s="";       tx=0;               break;
  }

  g2d_node_rectangle(scroll_g2d_node, x,y, w,h, c, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_text(scroll_g2d_node, tx,y+15, G2D_BLACK, 4, "%s", s);
}

void draw_inv_swipe_feedback(uint16_t g2d_node, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                             uint16_t del_col,  uint16_t grab_col,
                             char*    del_text, char*    grab_text){

  uint16_t droppables=object_property_length(user(), "inventory:list");
  uint16_t drop_col  = droppables? G2D_BLUE: G2D_GREY_7;
  char*    drop_text = droppables? "O->": "---";

  draw_swipe_feedback(g2d_node, x,y, w,h,
                      del_col,  grab_col,  drop_col,
                      del_text, grab_text, drop_text);
}

void draw_links(char* path, uint16_t container_g2d_node){

  uint16_t y=G2D_HEIGHT;

  for(uint8_t i=1; i<=page.links.num; i++){

    if(i==page.swipe.index){
      draw_inv_swipe_feedback(container_g2d_node, 20,y, LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                                  G2D_RED, G2D_GREEN_18,
                                                  "<-X",   "<-O");
    }
    uint16_t child_g2d_node = g2d_node_create(container_g2d_node,
                                              (i==page.swipe.index? page.swipe.offset: 0)+20,y,
                                              LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                              view_ev,0,i);
    if(child_g2d_node){
      char child_path[USER_2D_PATH_LEN];
      if(path_printf(child_path, sizeof child_path, "%s:%s", path, page.links.types[i-1])){
        draw_by_type(child_path, child_g2d_node);
      }
    }
    y+=CHILD_HEIGHT;
  }
}

// -------------------- Thumbnails --------------------------

bool is_thumbnail(uint16_t g2d_node){
  return g2d_node_height(g2d_node) < G2D_HEIGHT;
}

void thumbnail_begin(uint16_t g2d_node, uint16_t colour, uint8_t* s, uint8_t* m){

  g2d_node_rectangle(g2d_node,
                     0,0,
                     g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                     colour, G2D_DEFAULT_CORNER_RADIUS);

  *s=g2d_node_height(g2d_node) < 60? 2: 3;
  *m=(g2d_node_height(g2d_node)-8*(*s))/2;
}

// -------------------- Back gesture --------------------------
//
// A drag in from the left edge pulls out a list of actions, led by the finger:
// the right-hand edge of the elements follows touch at a greater pace. For now
// just "<<" for "back", with a dummy element above and below to show it's a list.
// Once it's been pulled far enough to count, the element is highlighted; Slide
// it back in to cancel

#define BACK_EL_R_MARGIN           20
#define BACK_EL_W                  LIST_EL_WIDTH
#define BACK_EL_H                  (CHILD_HEIGHT-10)
#define BACK_SWIPE_CONFIRMED_WIDTH (G2D_WIDTH / 16)
#define BACK_SWIPE_STOP            (G2D_WIDTH / 4)
#define BACK_SWIPE_PULL_OUT_BOOST(x) ((x) * 11 / 4)

static void back_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){

  if(down){
    g2d_edge_swipe_drag(&page.back_swipe, dx, dy, (uint32_t)time_ms());
    return;
  }
  if(g2d_edge_swipe_release(&page.back_swipe, BACK_SWIPE_CONFIRMED_WIDTH)){
    act_back();
  }
}

static void draw_back_element(uint16_t g2d_node, int16_t x, int16_t y, uint16_t colour, char* text){
  uint16_t back_el_g2d_node=g2d_node_create(g2d_node, x,y, BACK_EL_W,BACK_EL_H, 0,0,0);
  if(!back_el_g2d_node){
    return;   // not on screen yet
  }
  g2d_node_rectangle(back_el_g2d_node, 0,0, BACK_EL_W,BACK_EL_H, colour, G2D_DEFAULT_CORNER_RADIUS);
  if(text){
    g2d_node_text(back_el_g2d_node, BACK_EL_W-g2d_text_width(text, 4)-10,15, G2D_BLACK, 4, "%s", text);
  }
}

static void draw_back_list(uint16_t g2d_node){

  const g2d_edge_swipe* s = &page.back_swipe;

  if(!s->active || s->dx <= 0){
    return;
  }

  int16_t sdx = BACK_SWIPE_PULL_OUT_BOOST(s->dx);
  if(sdx > BACK_SWIPE_STOP){
    sdx = BACK_SWIPE_STOP;
  }

  uint16_t back_swipe_g2d_node = g2d_node_create(g2d_node,
                                                 (sdx - BACK_EL_W),0,
                                                  BACK_EL_W + BACK_EL_R_MARGIN,G2D_HEIGHT,
                                                  0,0,0);
  if(!back_swipe_g2d_node){
    return;
  }
  g2d_node_rectangle(back_swipe_g2d_node, 0,0, BACK_EL_W + BACK_EL_R_MARGIN,G2D_HEIGHT, G2D_GREY_1C, G2D_DEFAULT_CORNER_RADIUS);

  int16_t y = (G2D_HEIGHT - BACK_EL_H) / 2;

  uint16_t c = g2d_edge_swipe_confirmed(s, BACK_SWIPE_CONFIRMED_WIDTH)? G2D_LEMON: G2D_GREY_F;

  draw_back_element(back_swipe_g2d_node, 0, y - CHILD_HEIGHT, G2D_GREY_F, 0);   // dummy
  draw_back_element(back_swipe_g2d_node, 0, y, c, "<<");
  draw_back_element(back_swipe_g2d_node, 0, y + CHILD_HEIGHT, G2D_GREY_F, 0);   // dummy
}

// Call last in the frame: the newest node wins the hit-test, so the strip
// sits over whatever page is drawn beneath it.
void draw_back_edge(uint16_t g2d_node){

  g2d_node_create(g2d_node, 0,0, G2D_EDGE_SWIPE_ZONE,G2D_HEIGHT, back_ev,0,0);

  draw_back_list(g2d_node);
}

// -------------------- Slidable pages --------------------------

slidable draw_slidable_begin(char* path, uint16_t g2d_node, bool with_links){

  slidable pg;
  pg.with_links = with_links;

  uint16_t container_height = g2d_node_height(g2d_node);

  if(with_links){
    get_linktypes(path);

    container_height += CHILD_HEIGHT * page.links.num;
    container_height += CHILD_HEIGHT;
  }

  pg.offx = g2d_slide_x(&page.slide);
  pg.offy = g2d_slide_y(&page.slide);

  pg.g2d_node = g2d_node_create(g2d_node, pg.offx, pg.offy,
                            g2d_node_width(g2d_node),
                            container_height,
                            view_ev,0,0);
  return pg;
}

// The page has slid left by offx (negative). The view beneath is drawn at full
// width in a node that's uncovered from the right edge by as much as the page
// has moved, so it stays still while it's revealed.

void draw_aside_offset(char* path, uint16_t g2d_node, int16_t offx, draw_fn aside){

  uint16_t aside_container_g2d_node = g2d_node_create(g2d_node,
                                                      G2D_WIDTH+offx,0,
                                                      -offx,
                                                      g2d_node_height(g2d_node),
                                                      view_ev,0,0);
  if(!aside_container_g2d_node){
    return;
  }

  uint16_t aside_g2d_node = g2d_node_create(aside_container_g2d_node,
                                            -(G2D_WIDTH+offx),0,
                                            G2D_WIDTH, g2d_node_height(g2d_node),
                                            view_ev,0,0);
  if(!aside_g2d_node){
    return;
  }

  aside(path, aside_g2d_node);
}

void draw_slidable_end_with(char* path, uint16_t g2d_node, slidable* pg, draw_fn aside){

  if(pg->g2d_node && pg->with_links && pg->offy < 0){
    draw_links(path, pg->g2d_node);
  }

  if(pg->offx < 0){
    draw_aside_offset(path, g2d_node, pg->offx, aside);
  }
}

void draw_slidable_end(char* path, uint16_t g2d_node, slidable* pg){

  draw_slidable_end_with(path, g2d_node, pg, draw_raw);
}
