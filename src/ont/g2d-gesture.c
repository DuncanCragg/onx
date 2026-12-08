
#include <stdlib.h>

#include <g2d-gesture.h>

// -------------------- Axis lock --------------------

void g2d_axis_lock_reset(g2d_axis_lock* l){
  l->axis=G2D_AXIS_UNDECIDED;
  l->dx=0;
  l->dy=0;
}

g2d_axis g2d_axis_lock_move(g2d_axis_lock* l, int16_t slop, int16_t* dx, int16_t* dy){

  if(l->axis != G2D_AXIS_UNDECIDED) return l->axis;

  l->dx += *dx;
  l->dy += *dy;

  if(abs(l->dx) < slop && abs(l->dy) < slop){
    *dx=0;
    *dy=0;
    return G2D_AXIS_UNDECIDED;
  }

  l->axis = (abs(2*l->dy) >= abs(l->dx))? G2D_AXIS_VERTICAL: G2D_AXIS_HORIZONTAL;

  *dx=l->dx;
  *dy=l->dy;

  return l->axis;
}

// -------------------- Vertical scroll --------------------

void g2d_scroll_reset(g2d_scroll* s){
  s->offset=0;
  s->bot_lim=0;
  s->past_top=false;
  s->past_bot=false;
  s->scrolling=false;
}

void g2d_scroll_update(g2d_scroll* s, int16_t bot_lim){
  s->bot_lim=bot_lim;
  s->past_top=(s->offset > 0);
  s->past_bot=(s->offset < bot_lim);

  if(!s->scrolling){   // nobody's holding it stretched, so it comes to rest within bounds
    if(s->past_top){ s->offset=0;       s->past_top=false; }
    if(s->past_bot){ s->offset=bot_lim; s->past_bot=false; }
  }
}

void g2d_scroll_drag(g2d_scroll* s, int16_t dy){
  s->scrolling=true;
  bool stretching = (s->past_top && dy>0) ||
                    (s->past_bot && dy<0);
  s->offset+= stretching? dy/3: dy;
}

bool g2d_scroll_release(g2d_scroll* s){
  if(!s->scrolling) return false;
  if(s->past_top) s->offset=0;
  if(s->past_bot) s->offset=s->bot_lim;
  s->scrolling=false;
  return true;
}

// -------------------- Edge swipe --------------------

void g2d_edge_swipe_reset(g2d_edge_swipe* s){
  s->active=false;
  s->dx=0;
  s->dy=0;
  s->started_ms=0;
}

void g2d_edge_swipe_drag(g2d_edge_swipe* s, int16_t dx, int16_t dy, uint32_t now_ms){
  if(!s->active){            // first 'down' of the touch (it has dx=dy=0)
    s->active=true;
    s->dx=0;
    s->dy=0;
    s->started_ms=now_ms;
  }
  s->dx+=dx;
  s->dy+=dy;
}

bool g2d_edge_swipe_confirmed(const g2d_edge_swipe* s, int16_t width, uint32_t now_ms){
  return s->active &&
         s->dx >= width/4 &&
         s->dx >= abs(s->dy) &&
         (now_ms - s->started_ms) >= G2D_EDGE_SWIPE_MIN_MS;
}

bool g2d_edge_swipe_release(g2d_edge_swipe* s, int16_t width, uint32_t now_ms){
  bool confirmed=g2d_edge_swipe_confirmed(s, width, now_ms);
  g2d_edge_swipe_reset(s);
  return confirmed;
}

// -------------------- Horizontal swipe with zones --------------------

void g2d_swipe_reset(g2d_swipe* s){
  s->control=0;
  s->index=0;
  s->offset=0;
}

void g2d_swipe_drag(g2d_swipe* s, uint16_t control, uint16_t index, int16_t dx){
  s->control=control;
  s->index=index;
  s->offset+=dx;
}

bool g2d_swipe_active(const g2d_swipe* s){
  return s->control || s->index;
}

g2d_swipe_zone g2d_swipe_zone_at(const g2d_swipe* s, const g2d_swipe_zones* z){
  if(s->offset < z->delete_at) return G2D_SWIPE_ZONE_DELETE;
  if(s->offset < z->grab_at)   return G2D_SWIPE_ZONE_GRAB;
  if(s->offset > z->drop_at)   return G2D_SWIPE_ZONE_DROP;
  return G2D_SWIPE_ZONE_NONE;
}

// -------------------- Slide-aside page --------------------

void g2d_slide_reset(g2d_slide* s){
  s->x=0;
  s->y=0;
  s->dir=G2D_SLIDE_NOWHERE;
}

bool g2d_slide_drag(g2d_slide* s, int16_t dx, int16_t dy){

  if(s->dir==G2D_SLIDE_NOWHERE &&
      (abs(s->x) > G2D_SLIDE_DWELL ||
       abs(s->y) > G2D_SLIDE_DWELL   )           ){

    bool sliding_horizontally = abs(s->x) > abs(s->y);

    if(sliding_horizontally){
      if(s->x < -G2D_SLIDE_DWELL) s->dir=G2D_SLIDING_LEFT;
      else
      if(s->x >  G2D_SLIDE_DWELL) s->dir=G2D_SLIDING_RIGHT;
    }
    else {
      if(s->y < -G2D_SLIDE_DWELL) s->dir=G2D_SLIDING_UP;
      else
      if(s->y >  G2D_SLIDE_DWELL) s->dir=G2D_SLIDING_DOWN;
    }
  }

  // direction locked: follow the finger on that axis only

  if(s->dir==G2D_SLIDING_LEFT ||
     s->dir==G2D_SLIDING_RIGHT  ){

    s->x+=dx;
    s->y=0;

    if(abs(s->x) < G2D_SLIDE_DWELL) s->dir=G2D_SLIDE_NOWHERE;

    return true;
  }
  if(s->dir==G2D_SLIDING_UP   ||
     s->dir==G2D_SLIDING_DOWN   ){

    s->x=0;
    s->y+=dy;

    if(abs(s->y) < G2D_SLIDE_DWELL) s->dir=G2D_SLIDE_NOWHERE;

    return true;
  }

  // not locked yet: still deciding, so follow on both axes

  if(!g2d_slide_is_slid(s)){

    s->x+=dx;
    s->y+=dy;

    return true;
  }

  return false;
}

bool g2d_slide_release(g2d_slide* s, int16_t width, int16_t height){

  if(g2d_slide_is_slid(s)) return false;  // was a touch on the revealed content

  if(abs(s->x) <= (width/2) &&
     abs(s->y) <= (height/2)    ){

    s->x=0;
    s->y=0;
    s->dir=G2D_SLIDE_NOWHERE;
    return true;
  }
  if(s->x > (width/2)){
    s->x= width;
    s->dir=G2D_SLID_RIGHT;
    return true;
  }
  if(s->x < -(width/2)){
    s->x= -width;
    s->dir=G2D_SLID_LEFT;
    return true;
  }
  if(s->y > (height/2)){
    s->y= height;
    s->dir=G2D_SLID_DOWN;
    return true;
  }
  if(s->y < -(height/2)){
    s->y= -height;
    s->dir=G2D_SLID_UP;
    return true;
  }
  return false;
}

int16_t g2d_slide_x(const g2d_slide* s){
  return abs(s->x) < G2D_SLIDE_DWELL? 0: s->x;
}

int16_t g2d_slide_y(const g2d_slide* s){
  return abs(s->y) < G2D_SLIDE_DWELL? 0: s->y;
}

// -------------------- Slider --------------------

void g2d_slider_reset(g2d_slider* s){
  s->offset=-1;
  s->width=0;
}

void g2d_slider_set_width(g2d_slider* s, uint16_t width){
  s->width=width;
}

int16_t g2d_slider_offset_of(const g2d_slider* s, uint8_t value){
  return value * s->width / 255;
}

void g2d_slider_sync(g2d_slider* s, uint8_t value){
  if(s->offset == -1) s->offset = g2d_slider_offset_of(s, value);
}

bool g2d_slider_drag(g2d_slider* s, int16_t dx, bool wrap, uint8_t* value){

  if(s->offset == -1 || s->width == 0) return false;

  s->offset+=dx;

  if(!wrap){
    if(s->offset < 0)        s->offset = 0;
    if(s->offset > s->width) s->offset = s->width;
  }
  else {
    while(s->offset < 0)        s->offset += s->width;
    while(s->offset > s->width) s->offset -= s->width;
  }

  *value = (uint8_t)(s->offset * 255 / s->width);
  return true;
}
