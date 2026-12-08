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
  s->axis=G2D_AXIS_UNDECIDED;
  s->slid=false;
}

// Follow the finger along the locked axis only. Back within the dead zone of
// the start, the axis is up for decision again.
static void follow(g2d_slide* s, int16_t dx, int16_t dy){

  if(s->axis==G2D_AXIS_HORIZONTAL){
    s->x+=dx;
    s->y=0;
    if(abs(s->x) < G2D_SLIDE_DWELL) s->axis=G2D_AXIS_UNDECIDED;
  }
  else{
    s->x=0;
    s->y+=dy;
    if(abs(s->y) < G2D_SLIDE_DWELL) s->axis=G2D_AXIS_UNDECIDED;
  }
}

bool g2d_slide_drag(g2d_slide* s, int16_t dx, int16_t dy){

  if(s->slid) return false;   // the revealed content's touch

  if(s->axis!=G2D_AXIS_UNDECIDED){
    follow(s, dx, dy);
    return true;
  }

  // still deciding: follow on both axes until it's gone far enough to lock

  s->x+=dx;
  s->y+=dy;

  if(abs(s->x) > G2D_SLIDE_DWELL || abs(s->y) > G2D_SLIDE_DWELL){
    s->axis = abs(s->x) > abs(s->y)? G2D_AXIS_HORIZONTAL: G2D_AXIS_VERTICAL;
    follow(s, 0,0);           // squares the page up onto that axis
  }
  return true;
}

bool g2d_slide_pull(g2d_slide* s, g2d_axis axis, int16_t dx, int16_t dy){

  if(!s->slid || axis!=s->axis) return false;

  s->slid=false;              // being dragged again, from where it was
  follow(s, dx, dy);
  return true;
}

bool g2d_slide_release(g2d_slide* s, int16_t width, int16_t height){

  if(s->slid) return false;   // was a touch on the revealed content

  if(abs(s->x) > width/2){
    s->x = (s->x < 0)? -width: width;
    s->y = 0;
    s->axis = G2D_AXIS_HORIZONTAL;
    s->slid = true;
  }
  else
  if(abs(s->y) > height/2){
    s->x = 0;
    s->y = (s->y < 0)? -height: height;
    s->axis = G2D_AXIS_VERTICAL;
    s->slid = true;
  }
  else g2d_slide_reset(s);

  return true;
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
