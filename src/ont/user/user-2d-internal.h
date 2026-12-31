#ifndef USER_2D_INTERNAL_H
#define USER_2D_INTERNAL_H

/*
 * Private to the user-2d module: included by user-2d*.c only.
 * Anything other modules need goes in user-2d.h.
 */

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

#include <lib/items.h>
#include <lib/colours.h>
#include <lib/lib.h>

#include <onx/mem.h>
#include <onx/time.h>
#include <onx/log.h>

#include <onx/user-in.h>

#include <onn.h>

#include <lib/maths.h>

#include <g2d.h>
#include <g2d-gesture.h>

#include "onx-u.h"
#include "user-2d.h"
#include "user-2d-util.h"

// The user evaluator's transaction shadow; null outside evaluate_user_2d()
object* user(void);

// -------------------- Defined elsewhere (keyboard etc.) --------------------

#define KEY_HILITE G2D_GREEN // shift key when on, and the key (and pop-up) being pressed
#define PENDING_COLOUR 0x8410 // mid grey (RGB565): swap for the one in colours.h

#define EDIT_WORD_MAX 64
#define PARA_VIEW_MAX 300

typedef struct {
  uint16_t lines;
  uint16_t cursor_line;
} text_metrics;

typedef char* (*text_word_getter)(char* path, uint16_t index, void* context);

typedef struct {
  uint16_t x;
  uint16_t y;
  uint16_t line_height;
  uint8_t  font_size;
  uint16_t colour;
} text_wrap_style;

#define TEXT_WRAP_LINE_BUF 128
#define TEXT_EDIT_LINE_HEIGHT 20

typedef struct {

  char     word[EDIT_WORD_MAX]; // the pending word: being typed, or the title being edited
  uint8_t  len;                 // its length: the word is pending while this is > 0
  uint16_t word_index;          // where it goes in the text, and where the cursor is drawn
  bool     title;               // editing the title rather than the text
  int16_t  scroll_y;            // text scroll within the para
  bool     follow;              // keep the cursor on screen, until the person scrolls away

  uint8_t  kbd_page;
  bool     kbd_shift;
  bool     kbd_hidden;

  text_metrics metrics;     // from the last measure pass
  uint32_t     metrics_key; // what that was measured against; 0 = not yet

} text_editor;

void show_keyboard(uint16_t g2d_node, int16_t page_h);

uint16_t keyboard_height(void);

extern uint32_t loop_time;

// -------------------- Shared constants --------------------

#define LIST_ADD_NEW_TOP 1
#define LIST_ADD_NEW_BOT 2
#define LIST_BACKGROUND  3
#define RAW_HEAD         4

#define BCS_B 1
#define BCS_C 2
#define BCS_S 3

#define DELETE_SWIPE_DISTANCE -140
#define GRAB_SWIPE_DISTANCE   (DELETE_SWIPE_DISTANCE/2)
#define DROP_SWIPE_DISTANCE     90

#define CHILD_HEIGHT 70
#define LIST_EL_WIDTH (G2D_WIDTH - 40)

#define TITLE_HEIGHT 50

// How far the finger moves before a touch on a list, or on the content of a
// slid-aside page, becomes a drag, and which way. Bigger forgives a shakier
// tap but delays the scroll/swipe/pull.
#define AXIS_SLOP 10

#define WORD_SPACING  7 // was defined inside draw_para() but draw_raw() uses it too

// Longest path built to draw a child: "viewing:list:3:list:2:..." (ONN itself allows MAX_PATH_LEN).
// It's on the stack, so it costs this much per level of drawing nested inside drawing.
#define USER_2D_PATH_LEN 128

// -------------------- State of the page being viewed --------------------
//
// Everything about how the current page is being shown or handled, as opposed
// to what's in the objects. It belongs to the page, so it's all cleared
// together when navigating to another (page_reset() in user-2d.c).
// Set by the *_ev handlers, read by the draw_*s and the act_*s.

#define NUM_LINK_TYPES 11 // REVISIT: :-O

// Slider changes made while processing touch events. Taps and swipes are acted
// on straight away (see act_*() below), but a drag makes many small changes, so
// only the latest is kept, and applied once when all the queued touch events
// have been processed.

typedef struct {

  uint16_t control;   // which slider (BCS_B/C/S) changed, or 0
  uint8_t  brightness;
  uint8_t  colour;
  uint8_t  softness;

} bcs_change;

typedef struct {

  g2d_scroll     scroll;     // vertical scroll of the list / raw view
  g2d_edge_swipe back_swipe; // swipe in from the left edge, to go back
  g2d_swipe      swipe;      // item or button being swiped sideways
  g2d_slide      slide;      // page slid aside to reveal links (up) or the raw/list view (left)
  g2d_axis_lock  axis_lock;  // which way the touch on a list, or on slid-aside content, is going

  g2d_slider b_slider;  // BCS page sliders
  g2d_slider c_slider;
  g2d_slider s_slider;
  bcs_change bcs_set;   // the latest slider change, waiting to be applied

  struct {                          // what the page links to, as last drawn
    char*   types[NUM_LINK_TYPES];
    uint8_t num;
  } links;

  text_editor editor;

} page_state;

extern page_state page;

extern uint8_t  fps;
extern float    max_fps;

// -------------------- user-2d.c: what touching things does --------------------
//
// Called by the *_ev handlers. They run inside the user's evaluator (the
// touch queue is processed from there), so these can change ONN objects.

void act_tap(uint16_t control, uint16_t prop_index, uint16_t index);   // a button, a raw-view value, or a list item/link
void act_grab_control(void);                                           // swiped left past the grab line: viewed object into inventory
void act_grab_index(uint16_t index, bool delete_too);                  // ...an item into inventory, and removed if past the delete line
void act_drop_control(uint16_t control);                               // swiped right: top inventory item into the viewed object
void act_drop_index(uint16_t index);                                   // ...into the item
void act_back(void);                                                   // as the back button: closes a slid-aside page, else goes back

// --------------------------------------------------------

bool get_or_make_response_path(object* root,
                                char* target_uid,
                                const char* prefix,
                                const char* type,
                                bool create,
                                char* path,
                                size_t path_size);

// -------------------- user-2d-change.c --------------------
//
// Generic object edits: pass the root object and a linked path to the target.
// These create typed ONR edit rules guarded by uid-match/ver-match. Reading
// the target UID and version through the path establishes the normal observation.
void change_set(         object* root, char* target_path, char* target_type, char* key,                 char* val);
void change_set_int(     object* root, char* target_path, char* target_type, char* key,                 int   val);
void change_list_prepend(object* root, char* target_path, char* target_type, char* key,                 char* val);
void change_list_append( object* root, char* target_path, char* target_type, char* key,                 char* val);
void change_list_insert( object* root, char* target_path, char* target_type, char* key, uint16_t index, char* val);
void change_delete_at(   object* root, char* target_path, char* target_type, char* key, uint16_t index);
void change_delete_this( object* root, char* target_path, char* target_type, char* key, uint16_t index, char* val);

// ------------------- user-2d-para-edit.c ----------------------------
//
// Paragraph text edits use persistent semantic intent, not generic ONR rules.
// Pass the root object and linked target path so target reads establish the
// normal ONN observation without resolving the paragraph through the cache.
void     para_edit_set(        object* root, char* target_path,                 char* val);
void     para_edit_prepend(    object* root, char* target_path,                 char* val);
void     para_edit_append(     object* root, char* target_path,                 char* val);
void     para_edit_insert(     object* root, char* target_path, uint16_t index, char* val);
void     para_edit_delete_at(  object* root, char* target_path, uint16_t index);
void     para_edit_delete_this(object* root, char* target_path, uint16_t index, char* val);
uint32_t para_edit_intent_version(char* target_uid);

typedef struct {
  uint16_t n;
  bool pending;
  bool conflict;
  bool error;
} para_text_view;

void            para_text_view_maintain(char* path);
para_text_view* para_text_view_of(char* path);
char*           para_text_view_word(para_text_view* view, char* path, uint16_t index);

// -------------------- user-2d-editor.c --------------------

void editor_reset(text_editor* e);
void editor_type(char c);                 // a space commits the word
void editor_backspace(void);              // trims the pending word, or pulls the previous one in to trim
bool editor_commit(void);                 // pending word into the object; false if there wasn't one
void editor_begin_title(char* title);
void editor_place_cursor(uint16_t wi);    // commits first, then puts the cursor before word wi

// -------------------- Shared text layout/drawing --------------------

void         text_word_ev(bool down, int16_t dx, int16_t dy, uint16_t pending, uint16_t word_index);
uint32_t     text_layout_key(int16_t width, uint32_t extra_key);
text_metrics text_layout_words(char* path, uint16_t scroll_g2d_node, int16_t width,
                               uint16_t word_count, uint16_t text_colour,
                               bool editable, text_word_getter get_word, void* context);
void         text_settle_scroll(text_editor* editor, text_metrics metrics, int16_t height);
uint16_t     text_wrap_object(char* path, uint16_t g2d_node, uint16_t max_chars,
                              const text_wrap_style* style);


// -------------------- user-2d-widgets.c --------------------

// What draws a path into a node: draw_by_type, the draw_*s, and what can be
// shown slid aside beneath a page.
typedef void (*draw_fn)(char* path, uint16_t g2d_node);

void get_linktypes(char* path);

void view_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index);

// On lift: turns a swipe into a grab, delete or drop action depending on the
// zone it reached, or cancels it. False if there was no swipe in progress.
bool swipe_release(void);

// Swipe feedback bar behind an item being dragged; the right-swipe (drop)
// part reflects whether there's anything in the inventory to drop.
void draw_inv_swipe_feedback(uint16_t g2d_node, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                             uint16_t del_col,  uint16_t grab_col,
                             char*    del_text, char*    grab_text);

void draw_links(char* path, uint16_t container_g2d_node);

// Small version of a draw type, shown when it's a child inside a list etc
// (anything shorter than the full screen).
//
//   if(is_thumbnail(g2d_node)){
//     uint8_t s, m;
//     thumbnail_begin(g2d_node, colour, &s, &m);   // fills background, gives text size and margin
//     g2d_node_text(g2d_node, m,m, G2D_BLACK, s, ...);
//     return;
//   }
bool is_thumbnail(uint16_t g2d_node);
void thumbnail_begin(uint16_t g2d_node, uint16_t colour, uint8_t* s, uint8_t* m);

// Full-screen page that can be slid aside by view_ev: up to reveal the links,
// left to reveal another view of the same object (the raw view by default).
//
//   slidable pg = draw_slidable_begin(path, g2d_node, true);
//   uint16_t container_g2d_node = pg.g2d_node;
//   if(container_g2d_node){
//     ...draw the page into container_g2d_node...
//   }
//   draw_slidable_end(path, g2d_node, &pg);          // raw view underneath
//   draw_slidable_end_with(path, g2d_node, &pg, fn); // or fn's view underneath
//
// with_links false means no links page below (and get_linktypes() isn't called).
typedef struct {
  uint16_t g2d_node; // container G2D node; 0 if it couldn't be made
  int16_t  offx;
  int16_t  offy;
  bool     with_links;
} slidable;

slidable draw_slidable_begin(   char* path, uint16_t g2d_node, bool with_links);
void     draw_slidable_end(     char* path, uint16_t g2d_node, slidable* pg);
void     draw_slidable_end_with(char* path, uint16_t g2d_node, slidable* pg, draw_fn aside);

// The view revealed when a page is slid left by offx (negative): drawn full
// width by `aside`, but uncovered from the right edge as the page moves off.
void draw_aside_offset(char* path, uint16_t g2d_node, int16_t offx, draw_fn aside);

// -------------------- user-2d-draw*.c --------------------

void draw_by_type(char* path, uint16_t g2d_node);

// Whether path's "type" has every word of spec and none of the !words, eg "para list", "para !list".
bool is_a(char* path, char* spec);

void draw_list(      char* path, uint16_t g2d_node);
void draw_document(  char* path, uint16_t g2d_node);
void draw_para(      char* path, uint16_t g2d_node);
void draw_chat_group(char* path, uint16_t g2d_node);
void draw_message(   char* path, uint16_t g2d_node);
void draw_watch(     char* path, uint16_t g2d_node);
void draw_about(     char* path, uint16_t g2d_node);
void draw_button(    char* path, uint16_t g2d_node);
void draw_light(     char* path, uint16_t g2d_node);
void draw_bcs(       char* path, uint16_t g2d_node);
void draw_device(    char* path, uint16_t g2d_node);
void draw_raw_offset(char* path, uint16_t g2d_node, int16_t offx);
void draw_raw(       char* path, uint16_t g2d_node);
void draw_back_edge(             uint16_t g2d_node);

#endif
