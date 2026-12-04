
#include "user-2d-internal.h"

// -------------------- Link types --------------------------

#define NUM_LINK_TYPES 11 // REVISIT: :-O
static char* testlinktypes[] = {
               "user",
               "battery",
               "touch",
               "button",
               "light",
               "clock",
               "watchface",
               "watch",
               "text",
               "about",
               "list", // REVISIT: ??
               "" // REVISIT: :-O
};
char*    linktypes[NUM_LINK_TYPES];
uint8_t  numlinktypes=0;

void get_linktypes(char* path){
  numlinktypes=0;
  char linktypeis[64];
  for(uint8_t i=0; i<NUM_LINK_TYPES; i++){
    snprintf(linktypeis, 64, "%s:is", testlinktypes[i]);
    if(object_pathpair_contains(user, path, linktypeis, testlinktypes[i])){
      linktypes[numlinktypes++]=testlinktypes[i];
    }
  }
}

// -------------------- Page slide gesture --------------------------

void view_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){

  if(down){

    if(view_sliding_direction==VIEW_SLID_NOWHERE &&
        (abs(view_offset_x) > SLIDE_DWELL ||
         abs(view_offset_y) > SLIDE_DWELL   )           ){

      bool sliding_horizontally = abs(view_offset_x) > abs(view_offset_y);

      if(sliding_horizontally){
        if(view_offset_x < -SLIDE_DWELL) view_sliding_direction=VIEW_SLIDING_LEFT;
        else
        if(view_offset_x >  SLIDE_DWELL) view_sliding_direction=VIEW_SLIDING_RIGHT;
      }
      else {
        if(view_offset_y < -SLIDE_DWELL) view_sliding_direction=VIEW_SLIDING_UP;
        else
        if(view_offset_y >  SLIDE_DWELL) view_sliding_direction=VIEW_SLIDING_DOWN;
      }
    }

    // down; view_sliding_direction set if outside dwell

    if(view_sliding_direction==VIEW_SLIDING_LEFT ||
       view_sliding_direction==VIEW_SLIDING_RIGHT  ){

      view_offset_x+=dx;
      view_offset_y=0;

      if(abs(view_offset_x) < SLIDE_DWELL) view_sliding_direction=VIEW_SLID_NOWHERE;

      return;
    }
    if(view_sliding_direction==VIEW_SLIDING_UP   ||
       view_sliding_direction==VIEW_SLIDING_DOWN   ){

      view_offset_x=0;
      view_offset_y+=dy;

      if(abs(view_offset_y) < SLIDE_DWELL) view_sliding_direction=VIEW_SLID_NOWHERE;

      return;
    }

    // down; view_sliding_direction not set or set to slid-in-place

    if(view_sliding_direction < VIEW_SLID_IN_PLACE){

      view_offset_x+=dx;
      view_offset_y+=dy;

      return;
    }

    // down; slid-in-place so touching something on that view now

    if(!swipe.index){

      bool vertical = abs(dy) > abs(dx);

      if(view_sliding_direction==VIEW_SLID_UP && dy && vertical){
        view_offset_y+=dy;
        view_sliding_direction=VIEW_SLIDING_UP;
        return;
      }
      if(view_sliding_direction==VIEW_SLID_LEFT && dx && !vertical){
        view_offset_x+=dx;
        view_sliding_direction=VIEW_SLIDING_LEFT;
        return;
      }
    }

    // down; slid-in-place; not back to sliding again

    if(index && dx) g2d_swipe_drag(&swipe, control, index, dx);

    return;
  }

  // up; either let go after sliding or after in-page action

  if(view_sliding_direction < VIEW_SLID_IN_PLACE){

    if(abs(view_offset_x) <= (G2D_WIDTH/2) &&
       abs(view_offset_y) <= (G2D_HEIGHT/2)    ){

      view_offset_x=0;
      view_offset_y=0;
      view_sliding_direction=VIEW_SLID_NOWHERE;
      return;
    }
    if(view_offset_x > (G2D_WIDTH/2)){
      view_offset_x= G2D_WIDTH;
      view_sliding_direction=VIEW_SLID_RIGHT;
      return;
    }
    if(view_offset_x < -(G2D_WIDTH/2)){
      view_offset_x= -G2D_WIDTH;
      view_sliding_direction=VIEW_SLID_LEFT;
      return;
    }
    if(view_offset_y > (G2D_HEIGHT/2)){
      view_offset_y= G2D_HEIGHT;
      view_sliding_direction=VIEW_SLID_DOWN;
      return;
    }
    if(view_offset_y < -(G2D_HEIGHT/2)){
      view_offset_y= -G2D_HEIGHT;
      view_sliding_direction=VIEW_SLID_UP;
      return;
    }
  }

  // up; slid-in-place; either horiz swipe or touch

  if(swipe_release()) return;

  // up; touched

  intent.list_selected_index=index;
}

// -------------------- Swipe feedback and links --------------------------

static const g2d_swipe_zones swipe_zones = {
  DELETE_SWIPE_DISTANCE,
  GRAB_SWIPE_DISTANCE,
  DROP_SWIPE_DISTANCE
};

// What a swipe turns into when the finger lifts: grab and delete put the item
// in the inventory (delete also removes it); drop puts the top inventory item
// into it. The user-2d dispatcher then applies the intent.

bool swipe_release(void){

  if(!g2d_swipe_active(&swipe)) return false;

  g2d_swipe_zone zone = g2d_swipe_zone_at(&swipe, &swipe_zones);

  if(zone==G2D_SWIPE_ZONE_GRAB || zone==G2D_SWIPE_ZONE_DELETE){
    if(swipe.control){
      intent.inv_grab_control=swipe.control;
    }
    else{
      intent.inv_grab_index=swipe.index;
      if(zone==G2D_SWIPE_ZONE_DELETE) intent.inv_delete=true;
    }
  }
  else
  if(zone==G2D_SWIPE_ZONE_DROP){
    if(swipe.control) intent.inv_drop_control=swipe.control;
    else              intent.inv_drop_index=swipe.index;
  }
  else g2d_swipe_reset(&swipe);

  return true;
}

static void draw_swipe_feedback(uint8_t scroll_g2d_node, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                uint16_t del_col,  uint16_t grab_col,  uint16_t drop_col,
                                char*    del_text, char*    grab_text, char*    drop_text){

  uint16_t c;
  char*    s;
  uint16_t tx;

  switch(g2d_swipe_zone_at(&swipe, &swipe_zones)){
    case G2D_SWIPE_ZONE_DELETE: c=del_col;   s=del_text;  tx=(G2D_WIDTH-110); break;
    case G2D_SWIPE_ZONE_GRAB:   c=grab_col;  s=grab_text; tx=(G2D_WIDTH-110); break;
    case G2D_SWIPE_ZONE_DROP:   c=drop_col;  s=drop_text; tx=30;              break;
    default:                    c=G2D_GREY_7; s="";       tx=0;               break;
  }

  g2d_node_rectangle(scroll_g2d_node, x,y, w,h, c);
  g2d_node_text(scroll_g2d_node, tx,y+15, G2D_BLACK, 4, "%s", s);
}

void draw_inv_swipe_feedback(uint8_t g2d_node, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                             uint16_t del_col,  uint16_t grab_col,
                             char*    del_text, char*    grab_text){

  uint16_t droppables=object_property_length(user, "inventory:list");
  uint16_t drop_col  = droppables? G2D_BLUE: G2D_GREY_7;
  char*    drop_text = droppables? "O->": "---";

  draw_swipe_feedback(g2d_node, x,y, w,h,
                      del_col,  grab_col,  drop_col,
                      del_text, grab_text, drop_text);
}

void draw_links(char* path, uint8_t container_g2d_node){

  uint16_t y=G2D_HEIGHT;

  for(uint8_t i=1; i<=numlinktypes; i++){

    if(i==swipe.index){
      draw_inv_swipe_feedback(container_g2d_node, 20,y, LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                                  G2D_RED, G2D_GREEN_18,
                                                  "<-X",   "<-O");
    }
    uint8_t child_g2d_node = g2d_node_create(container_g2d_node,
                                             (i==swipe.index? swipe.offset: 0)+20,y,
                                             LIST_EL_WIDTH,CHILD_HEIGHT-10,
                                             view_ev,0,i);
    if(child_g2d_node){
      static char pathbufrec[64];
      snprintf(pathbufrec, 64, "%s:%s", path, linktypes[i-1]);
      draw_by_type(pathbufrec, child_g2d_node);
    }
    y+=CHILD_HEIGHT;
  }
}

// -------------------- Thumbnails --------------------------

bool is_thumbnail(uint8_t g2d_node){
  return g2d_node_height(g2d_node) < G2D_HEIGHT;
}

void thumbnail_begin(uint8_t g2d_node, uint16_t colour, uint8_t* s, uint8_t* m){

  g2d_node_rectangle(g2d_node,
                     0,0,
                     g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                     colour);

  *s=g2d_node_height(g2d_node) < 60? 2: 3;
  *m=(g2d_node_height(g2d_node)-8*(*s))/2;
}

// -------------------- Slidable pages --------------------------

slidable draw_slidable_begin(char* path, uint8_t g2d_node, bool with_links){

  slidable pg;
  pg.with_links = with_links;

  uint16_t container_height = g2d_node_height(g2d_node);

  if(with_links){
    get_linktypes(path);

    container_height += CHILD_HEIGHT * numlinktypes;
    container_height += CHILD_HEIGHT;
  }

  pg.offx = abs(view_offset_x) < SLIDE_DWELL? 0: view_offset_x;
  pg.offy = abs(view_offset_y) < SLIDE_DWELL? 0: view_offset_y;

  pg.node = g2d_node_create(g2d_node, pg.offx, pg.offy,
                            g2d_node_width(g2d_node),
                            container_height,
                            view_ev,0,0);
  return pg;
}

void draw_slidable_end(char* path, uint8_t g2d_node, slidable* pg){

  if(pg->node && pg->with_links && pg->offy < 0) draw_links(path, pg->node);

  if(pg->offx < 0) draw_raw_offset(path, g2d_node, pg->offx);
}
