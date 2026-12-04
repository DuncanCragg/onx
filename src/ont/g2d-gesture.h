#ifndef G2D_GESTURE_H
#define G2D_GESTURE_H

/*
 * Reusable gesture state for g2d node callbacks (g2d_node_ev).
 *
 * Each helper is a small state struct plus functions that a callback calls
 * as touch events arrive. They know nothing about what the touched thing
 * *is*: that's the app's job, e.g. turning a finished swipe into an action.
 *
 * All of this runs on the main loop (g2d_pending() dispatches the callbacks),
 * so no locking is needed. A single touch means a single gesture at a time,
 * so one instance of each struct per screen is normally enough.
 */

#include <stdint.h>
#include <stdbool.h>

// -------------------- Vertical scroll --------------------
//
// offset is where the scrolled content's top edge sits: 0 at rest, negative
// when scrolled down the content. Dragging past either end is allowed but
// stretches at a third of the speed, and snaps back on release.
//
// The drawer, which knows the content size, calls g2d_scroll_update() every
// frame; the callback calls _drag() on each move and _release() on lift.
//
//   draw:      g2d_scroll_update(&s, -content_height + view_height);
//   callback:  down: if(dy) g2d_scroll_drag(&s, dy);
//              up:   if(g2d_scroll_release(&s)) return;   // was a scroll, not a tap

typedef struct {
  int16_t offset;
  int16_t bot_lim;    // lowest offset the content may rest at (<= 0)
  bool    past_top;   // offset > 0: stretched beyond the top
  bool    past_bot;   // offset < bot_lim: stretched beyond the bottom
  bool    scrolling;  // a drag is in progress
} g2d_scroll;

void g2d_scroll_reset(g2d_scroll* s);
void g2d_scroll_update(g2d_scroll* s, int16_t bot_lim);
void g2d_scroll_drag(g2d_scroll* s, int16_t dy);
bool g2d_scroll_release(g2d_scroll* s);  // true if a scroll was in progress (and so wasn't a tap)

// -------------------- Horizontal swipe with zones --------------------
//
// Dragging a node sideways moves it by offset, and the further it goes the
// more it "commits" to an action: the zones are bands of offset. The app
// picks what each zone means and what to do on release.
//
// (control, index) is the identity of the thing being swiped, as passed to
// the callback: control for buttons/headers, index for list items.
//
//   callback:  down: if(dx) g2d_swipe_drag(&s, control, index, dx);
//              up:   if(g2d_swipe_active(&s)){
//                      switch(g2d_swipe_zone_at(&s, &zones)){ ... }
//                    }

typedef struct {
  uint16_t control;
  uint16_t index;
  int16_t  offset;
} g2d_swipe;

typedef struct {
  int16_t delete_at;  // offset below this: DELETE   (negative: leftwards)
  int16_t grab_at;    // offset below this: GRAB     (negative; nearer zero than delete_at)
  int16_t drop_at;    // offset above this: DROP     (positive: rightwards)
} g2d_swipe_zones;

typedef enum {
  G2D_SWIPE_ZONE_NONE,
  G2D_SWIPE_ZONE_DROP,
  G2D_SWIPE_ZONE_GRAB,
  G2D_SWIPE_ZONE_DELETE
} g2d_swipe_zone;

void           g2d_swipe_reset(g2d_swipe* s);
void           g2d_swipe_drag(g2d_swipe* s, uint16_t control, uint16_t index, int16_t dx);
bool           g2d_swipe_active(const g2d_swipe* s);
g2d_swipe_zone g2d_swipe_zone_at(const g2d_swipe* s, const g2d_swipe_zones* z);

#endif
