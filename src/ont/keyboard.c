#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <ctype.h>

#include <g2d.h>

#include "user-2d-internal.h"
#include "keyboard-layouts.h"

// Another screen gets its own table in keyboard-layouts.h, picked here
static const kbd_layout* layout = G2D_WIDTH >= 480? &tab5_layout: &watch_layout;

#define KBD_HANDLE_H 20 // grab bar above the keys
#define KBD_TAB_H    24 // all that shows while hidden
#define KEY_GAP_X     7
#define KEY_GAP_Y     2
#define POP_MARGIN   14

static const kbd_pg* current_pg(void){
  return &layout->pages[page.editor.kbd_page];
}

static const kbd_key* key_at(uint16_t ki){
  return &current_pg()->rows[ki / KBD_ROW_MAX][ki % KBD_ROW_MAX];
}

static char key_char(const kbd_key* k){
  bool lower = current_pg()->letters && !page.editor.kbd_shift;
  return lower? tolower(k->glyph): k->glyph;
}

uint16_t keyboard_height(void){
  return page.editor.kbd_hidden? KBD_TAB_H: KBD_HANDLE_H + layout->rows * layout->key_h;
}

static int16_t pressed_ki = -1;

static void key_hit(bool down,
                    int16_t dx, int16_t dy,
                    uint16_t cb_control, uint16_t ki){

  static int16_t moved_x = 0;
  static int16_t moved_y = 0;

  if(down){
    moved_x += dx;
    moved_y += dy;
  }
  bool dragged = abs(moved_x) > AXIS_SLOP || abs(moved_y) > AXIS_SLOP;
  pressed_ki = (down && !dragged)? ki: -1;
  if(down) return;

  moved_x = 0;
  moved_y = 0;
  if(dragged) return;

  text_editor*   e = &page.editor;
  const kbd_pg*  p = current_pg();
  const kbd_key* k = key_at(ki);

  switch(k->role){
    case KEY_SHIFT:  e->kbd_shift = !e->kbd_shift; break;
    case KEY_FLIP:   e->kbd_page = p->flip;        break;
    case KEY_MODE:   e->kbd_page = p->mode;        break;
    case KEY_DELETE: editor_backspace();           break;
    default:
      editor_type(key_char(k));
      if(p->letters) e->kbd_shift = false;
      e->kbd_page = p->after;
  }
}

// The grab bar when shown, and the tab when hidden: tap to toggle, or drag down / up

static void handle_ev(bool down, int16_t dx, int16_t dy, uint16_t c, uint16_t d){

  static int16_t moved = 0;

  if(down){
    moved += dy;
    return;
  }
  text_editor* e = &page.editor;
  bool hide = (moved > AXIS_SLOP)? true:
              (moved < -AXIS_SLOP)? false: !e->kbd_hidden;
  moved = 0;
  if(hide && !e->kbd_hidden) editor_commit();
  e->kbd_hidden = hide;
  e->follow = true;
}

static void draw_grab_bar(uint16_t g2d_node, int16_t w, int16_t h){
  g2d_node_rectangle(g2d_node, (w - 40) / 2, (h - 4) / 2, 40, 4, G2D_GREY_1A, G2D_DEFAULT_CORNER_RADIUS);
}

void show_keyboard(uint16_t g2d_node, int16_t page_h){

  text_editor* e = &page.editor;

  int16_t w   = g2d_node_width(g2d_node);
  int16_t h   = keyboard_height();
  int16_t top = page_h - h;

  uint16_t kbd_g2d_node = g2d_node_create(g2d_node, 0, top, w, h, 0,0,0);
  if(!kbd_g2d_node) return;

  g2d_node_rectangle(kbd_g2d_node, 0,0, w,h, G2D_GREY_F, G2D_DEFAULT_CORNER_RADIUS);

  uint16_t handle_g2d_node = g2d_node_create(kbd_g2d_node,
                                             0, 0, w, e->kbd_hidden? h: KBD_HANDLE_H,
                                             handle_ev, 0,0);
  if(handle_g2d_node) draw_grab_bar(handle_g2d_node, w, e->kbd_hidden? h: KBD_HANDLE_H);

  if(e->kbd_hidden) return;

  const kbd_pg* p = current_pg();

  unsigned char popup = 0;
  int16_t popup_x = 0, popup_w = 0, popup_y = 0;

  for(uint8_t r = 0; r < layout->rows; r++){

    int16_t ky = KBD_HANDLE_H + r * layout->key_h;
    uint8_t units = 0;

    for(uint8_t c = 0; c < KBD_ROW_MAX; c++){

      const kbd_key* key = &p->rows[r][c];
      if(!key->units) break;

      uint16_t ki = r * KBD_ROW_MAX + c;

      int16_t x0 = w * units / layout->units;
      units += key->units;
      int16_t kw = (w * units / layout->units) - x0;

      uint16_t key_g2d_node = g2d_node_create(kbd_g2d_node,
                                              x0, ky, kw, layout->key_h,
                                              key_hit, 0, ki);

      bool lit = (ki == pressed_ki)
              || (key->role == KEY_SHIFT && e->kbd_shift)
              || (key->role == KEY_FLIP  && p->alt);

      g2d_node_rectangle(key_g2d_node,
                         KEY_GAP_X / 2, KEY_GAP_Y / 2,
                         kw - KEY_GAP_X, layout->key_h - KEY_GAP_Y,
                         lit? KEY_HILITE: G2D_GREY_1A, G2D_DEFAULT_CORNER_RADIUS);

      char shown = (key->role == KEY_CHAR)? key_char(key): key->glyph;
      if(shown == ' ') continue;

      char s[2] = { shown, 0 };
      g2d_node_text(key_g2d_node,
                    (kw - g2d_text_width(s, layout->text_size)) / 2,
                    (layout->key_h - 7 * layout->text_size) / 2, // glyphs are 7 high
                    G2D_BLACK, layout->text_size, "%c", shown);

      if(ki == pressed_ki && key->role == KEY_CHAR){
        popup = shown;
        popup_x = x0;
        popup_w = kw;
        popup_y = top + ky;
      }
    }
  }

  if(popup){
    uint8_t pop_text = layout->text_size + 2;
    int16_t pw = popup_w + POP_MARGIN;
    int16_t ph = layout->key_h + POP_MARGIN;
    int16_t x  = popup_x + (popup_w - pw) / 2;
    int16_t y  = popup_y - ph - 4;
    if(x > w - pw) x = w - pw;
    if(x < 0) x = 0;
    if(y < 0) y = 0;

    uint16_t pop_g2d_node = g2d_node_create(g2d_node, x, y, pw, ph, 0, 0, 0);
    if(pop_g2d_node){
      char s[2] = { popup, 0 };
      g2d_node_rectangle(pop_g2d_node, 0, 0, pw, ph, KEY_HILITE, G2D_DEFAULT_CORNER_RADIUS);
      g2d_node_text(pop_g2d_node,
                    (pw - g2d_text_width(s, pop_text)) / 2,
                    (ph - 7 * pop_text) / 2,
                    G2D_BLACK, pop_text, "%c", popup);
    }
  }
}
