
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <ctype.h>

#include <g2d.h>

#include "user-2d-internal.h"

// The pairing trick (^= 1) relies on the enum order, so keep each A/B pair
// adjacent if you add pages

static unsigned char kbd_pages[KBD_PAGES][21] = {

  [KBD_LETTERS_1] = { "ERTIO"
                      "ASDGH"
                      "CBNM>"
                      "^#  ^" },

  [KBD_LETTERS_2] = { "QWYUP"
                      "FJKL "
                      " ZXV<"
                      "^#  ^" },

  [KBD_SYMBOLS_1] = { "+ ()-"
                      "/'#@*"
                      "%!;:>"
                      "^#,.~" },

  [KBD_SYMBOLS_2] = { "^&[]_"
                      " \"{}~"
                      " ?<><"
                      "^#,.~" },

  [KBD_NUMBERS_1] = { "+123-"
                      "/456*"
                      "%789>"
                      "^#0.=" },

  [KBD_NUMBERS_2] = { "^123e"
                      " 456 "
                      " 789<"
                      "^#0.=" }
};

static bool letter_page(void){
  uint8_t p = page.editor.kbd_page;
  return p == KBD_LETTERS_1 || p == KBD_LETTERS_2;
}

static unsigned char kbd_key(uint16_t ki){
  unsigned char c = kbd_pages[page.editor.kbd_page][ki];
  return (letter_page() && !page.editor.kbd_shift)? tolower(c): c;
}

enum { KEY_PAGE = 14, KEY_TYPE = 15, KEY_DELETE = 16, KEY_SHIFT = 19 };

// pages come in A/B pairs, so KEY_PAGE flips the low bit

static const uint8_t type_next[KBD_PAGES] = {
  KBD_SYMBOLS_1,
  KBD_SYMBOLS_1,
  KBD_NUMBERS_1,
  KBD_NUMBERS_1,
  KBD_LETTERS_1,
  KBD_LETTERS_1
};

static const uint8_t after_key[KBD_PAGES] = {
  KBD_LETTERS_1,
  KBD_LETTERS_1,
  KBD_LETTERS_1,
  KBD_LETTERS_1,
  KBD_NUMBERS_1,
  KBD_NUMBERS_1
};


static int16_t pressed_ki = -1;

static bool types_char(uint16_t ki){
  return ki != KEY_PAGE &&
         ki != KEY_TYPE &&
         ki != KEY_DELETE &&
         !(ki == KEY_SHIFT && letter_page());
}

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

  text_editor* e = &page.editor;

  if(ki == KEY_SHIFT && letter_page()){
    e->kbd_shift = !e->kbd_shift;
    return;
  }
  switch(ki){
    case KEY_TYPE:   e->kbd_page = type_next[e->kbd_page]; break;
    case KEY_PAGE:   e->kbd_page ^= 1;                     break;
    case KEY_DELETE: editor_backspace();                   break;
    default:
      editor_type(kbd_key(ki));
      if(letter_page()) e->kbd_shift = false;
      e->kbd_page = after_key[e->kbd_page];
  }
}

#define KEY_SIZE  41
#define KEY_H_SPACE 7
#define KEY_V_SPACE 1

static void kbd_drag(bool down, int16_t dx, int16_t dy, uint16_t c, uint16_t d){
  if(!down || dx+dy==0) return;
  if(dx*dx>dy*dy) page.editor.kbd_x += dx;
  else            page.editor.kbd_y += dy;
}

void show_keyboard(uint16_t g2d_node){

  uint16_t kbd_g2d_node = g2d_node_create(g2d_node,
                                          page.editor.kbd_x, page.editor.kbd_y,
                                          g2d_node_width(g2d_node), 215,
                                          kbd_drag,0,0);
  if(!kbd_g2d_node) return;

  g2d_node_rectangle(kbd_g2d_node, 0,0,
                     g2d_node_width(kbd_g2d_node),g2d_node_height(kbd_g2d_node),
                     G2D_GREY_F);

  text_editor* e = &page.editor;

  unsigned char popup = 0;
  uint16_t popup_x = 0, popup_y = 0;

  uint16_t kx=0;
  uint16_t ky=30;

  for(uint8_t j=0; j<4; j++){
    for(uint8_t i=0; i<5; i++){

      uint16_t ki = i + j*5;

      unsigned char key = kbd_key(ki);

      uint16_t key_g2d_node = g2d_node_create(kbd_g2d_node,
                                              kx, ky,
                                              KEY_SIZE+KEY_H_SPACE,
                                              KEY_SIZE+KEY_V_SPACE,
                                              key_hit, 0,ki);

      bool lit = (ki == pressed_ki)
              || (ki == KEY_SHIFT && e->kbd_shift && letter_page())
              || (ki == KEY_PAGE  && (e->kbd_page & 1));

      uint16_t key_bg = lit? KEY_HILITE: G2D_GREY_1A;

      if(ki == pressed_ki && types_char(ki) && key != ' '){
        popup = key;
        popup_x = kx;
        popup_y = ky;
      }

      g2d_node_rectangle(key_g2d_node,
                         KEY_H_SPACE/2,KEY_V_SPACE/2,
                         KEY_SIZE,KEY_SIZE, key_bg);

      g2d_node_text(key_g2d_node, 13,7, G2D_BLACK, 4, "%c", key);

      kx+=KEY_SIZE+KEY_H_SPACE;
    }
    kx=0;
    ky+=KEY_SIZE+KEY_V_SPACE;
  }

  #define POP_W    (KEY_SIZE + 14)
  #define POP_H    (KEY_SIZE + 14)
  #define POP_TEXT 6

  if(popup){
    int16_t x = e->kbd_x + popup_x + KEY_H_SPACE / 2 - (POP_W - KEY_SIZE) / 2;
    int16_t y = e->kbd_y + popup_y - POP_H - 4;
    int16_t max_x = g2d_node_width(g2d_node) - POP_W;
    if(x > max_x) x = max_x;
    if(x < 0) x = 0;
    if(y < 0) y = 0;

    uint16_t pop_g2d_node = g2d_node_create(g2d_node, x, y, POP_W, POP_H, 0, 0, 0);
    if(pop_g2d_node){
      char s[2] = { popup, 0 };
      g2d_node_rectangle(pop_g2d_node, 0, 0, POP_W, POP_H, KEY_HILITE);
      g2d_node_text(pop_g2d_node,
                    (POP_W - g2d_text_width(s, POP_TEXT)) / 2,
                    (POP_H - 7 * POP_TEXT) / 2, // glyphs are 7 high
                    G2D_BLACK, POP_TEXT, "%c", popup);
    }
  }

}


