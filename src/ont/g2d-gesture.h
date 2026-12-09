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

// -------------------- Axis lock --------------------
//
// Decides whether a drag that could go either way (e.g. scrolling a list vs
// swiping one of its items) is vertical or horizontal.
//
// Nothing is reported until the finger has moved slop pixels on either axis,
// then the axis is chosen and stays chosen until the touch ends. Vertical
// wins unless the horizontal movement is more than twice the vertical.
//
// On the call that decides, dx and dy are replaced with everything moved
// since the touch began, so content catches up with the finger and nothing
// is lost; after that they pass through untouched. Until then they're zeroed.
//
//   callback:  down: switch(g2d_axis_lock_move(&lock, slop, &dx, &dy)){
//                      case G2D_AXIS_VERTICAL:   scroll by dy; break;
//                      case G2D_AXIS_HORIZONTAL: swipe by dx;  break;
//                      default: break;                          // still deciding
//                    }
//              up:   g2d_axis_lock_reset(&lock);
//
// A touch that lifts before deciding is a tap (or a wobble too small to be
// a drag), so a larger slop tolerates a shakier finger but delays dragging.

typedef enum {
  G2D_AXIS_UNDECIDED,
  G2D_AXIS_VERTICAL,
  G2D_AXIS_HORIZONTAL
} g2d_axis;

typedef struct {
  g2d_axis axis;
  int16_t  dx;   // total moved since the touch began, until decided
  int16_t  dy;
} g2d_axis_lock;

void     g2d_axis_lock_reset(g2d_axis_lock* l);
g2d_axis g2d_axis_lock_move(g2d_axis_lock* l, int16_t slop, int16_t* dx, int16_t* dy);

// -------------------- Vertical scroll --------------------
//
// offset is where the scrolled content's top edge sits: 0 at rest, negative
// when scrolled down the content. Dragging past either end is allowed but
// stretches at a third of the speed, and snaps back on release.
//
// The drawer, which knows the content size, calls g2d_scroll_update() every
// frame, before it positions the content; the callback calls _drag() on each
// move and _release() on lift. When nobody is dragging, update() also moves an
// offset that's out of bounds (the content shrank, or it was restored from
// somewhere) back inside them.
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

// -------------------- Edge swipe --------------------
//
// A drag that begins in a thin strip at a screen edge, e.g. "back". It counts
// ("confirmed") once it has travelled at least a quarter of the width, mostly
// horizontally, over at least G2D_EDGE_SWIPE_MIN_MS of movement, so a stray
// flick or a graze of the edge does nothing.
//
// Whether it counts depends only on the state, not on the clock, so what the
// drawer shows as armed is exactly what release will do.
//
// The strip is a node whose callback gets the drag, so it only ever sees
// touches that started in it.
//
//   callback:  down: g2d_edge_swipe_drag(&s, dx, dy, now);
//              up:   if(g2d_edge_swipe_release(&s, G2D_WIDTH)) ...do it
//   draw:      if(g2d_edge_swipe_confirmed(&s, G2D_WIDTH)) ...show it's armed

#define G2D_EDGE_SWIPE_ZONE    20
#define G2D_EDGE_SWIPE_MIN_MS 300

typedef struct {
  bool     active;
  int16_t  dx;          // total moved since the touch began
  int16_t  dy;
  uint32_t started_ms;
  uint32_t last_ms;     // when it last moved
} g2d_edge_swipe;

void g2d_edge_swipe_reset(g2d_edge_swipe* s);
void g2d_edge_swipe_drag(g2d_edge_swipe* s, int16_t dx, int16_t dy, uint32_t now_ms);
bool g2d_edge_swipe_confirmed(const g2d_edge_swipe* s, int16_t width);
bool g2d_edge_swipe_release(g2d_edge_swipe* s, int16_t width);   // true if confirmed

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

// -------------------- Slide-aside page --------------------
//
// A full-screen page that can be dragged aside, in any of four directions,
// to reveal something behind it. (user-2d: up reveals links, left the raw view.)
//
// At rest, movement within G2D_SLIDE_DWELL of the start is ignored, so a tap
// or a wobble doesn't move the page. Past it the page locks to whichever axis
// has moved furthest and follows the finger along it. Let go past half the
// screen and it snaps fully aside ("slid"); otherwise it snaps back.
//
// Once slid, touches belong to the revealed content, as for any node. Content
// that should pull the page back calls g2d_slide_pull() with the axis its own
// axis lock decided on: a drag along the axis the page slid on pulls it back,
// anything across it (e.g. swiping an item) stays the content's. Then
// g2d_slide_drag() carries on following the finger, and release snaps the
// page back or fully aside again.
//
//   callback:  down: if(g2d_slide_drag(&s, dx, dy)) return;            // sliding, or being pulled back
//                    axis=g2d_axis_lock_move(&lock, slop, &dx, &dy);   // else the content's touch
//                    if(g2d_slide_pull(&s, axis, dx, dy)) return;
//                    ...a gesture across the slide: the content's own
//              up:   g2d_axis_lock_reset(&lock);
//                    if(g2d_slide_release(&s, G2D_WIDTH, G2D_HEIGHT)) return;
//   draw:      node at (g2d_slide_x(&s), g2d_slide_y(&s))

#define G2D_SLIDE_DWELL 20

typedef struct {
  int16_t  x;
  int16_t  y;
  g2d_axis axis;   // the axis it's locked to, once decided; UNDECIDED at rest
  bool     slid;   // finger up, snapped fully aside
} g2d_slide;

static inline bool g2d_slide_is_slid(const g2d_slide* s){ return s->slid; }

void    g2d_slide_reset(g2d_slide* s);
bool    g2d_slide_drag(g2d_slide* s, int16_t dx, int16_t dy);                 // true if the slide used the movement
bool    g2d_slide_pull(g2d_slide* s, g2d_axis axis, int16_t dx, int16_t dy);  // true if it was a drag back along the slide
bool    g2d_slide_release(g2d_slide* s, int16_t width, int16_t height);       // true if it was a slide (not a touch on the content)
int16_t g2d_slide_x(const g2d_slide* s);  // where to draw the page: 0 while within the dead zone
int16_t g2d_slide_y(const g2d_slide* s);

// -------------------- Slider --------------------
//
// A horizontal slider over 0..width, mapped to a 0..255 value.
// offset is -1 until set from the current value, so a slider you haven't
// been allowed to edit (or haven't been drawn yet) ignores drags.
//
// wrap makes it circular (for hue): dragging off one end comes in the other.
//
//   draw:      g2d_slider_set_width(&s, w);
//              if(editable) g2d_slider_sync(&s, value);
//              thumb_x = g2d_slider_offset_of(&s, value);
//   callback:  if(g2d_slider_drag(&s, dx, wrap, &new_value)) ...apply new_value

typedef struct {
  int16_t  offset;
  uint16_t width;
} g2d_slider;

void    g2d_slider_reset(g2d_slider* s);
void    g2d_slider_set_width(g2d_slider* s, uint16_t width);
int16_t g2d_slider_offset_of(const g2d_slider* s, uint8_t value);
void    g2d_slider_sync(g2d_slider* s, uint8_t value);
bool    g2d_slider_drag(g2d_slider* s, int16_t dx, bool wrap, uint8_t* value);

#endif
