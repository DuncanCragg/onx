
#include <g2d-gesture.h>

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
