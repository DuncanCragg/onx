
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <ctype.h>

#include <g2d.h>

#include "user-2d-internal.h"

bool     in_word = false;
bool     kbd_shift = false;

char     edit_word[64];
uint8_t  cursor=0;

uint8_t kbd_page=1;
int16_t kbd_x=0;
int16_t kbd_y=0;

int16_t text_scroll_offset=0;

static void del_char() {
  if(in_word){
    if(cursor) edit_word[--cursor] = 0;
    if(cursor == 0) in_word = false;
    return;
  }
  edit_previous_word();
}

static void add_char(unsigned char c) {
  if(c!=' '){
    if(cursor >= 62) return;
    in_word=true;
    edit_word[cursor++]=c;
    edit_word[cursor]=0;
    return;
  }
  commit_pending_edit();
}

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

static bool letter_page(){
  return kbd_page == KBD_LETTERS_1 ||
         kbd_page == KBD_LETTERS_2;
}

static unsigned char kbd_key(uint16_t ki){
  unsigned char c = kbd_pages[kbd_page][ki];
  return (letter_page() && !kbd_shift)? tolower(c): c;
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

static void key_hit(bool down,
                    int16_t dx, int16_t dy,
                    uint16_t cb_control, uint16_t ki){

  static int16_t moved_x = 0;
  static int16_t moved_y = 0;

  if(down){
    moved_x += dx;
    moved_y += dy;
    return;
  }
  bool dragged = abs(moved_x) > AXIS_SLOP || abs(moved_y) > AXIS_SLOP;
  moved_x = 0;
  moved_y = 0;

  if(dragged) return;

  if(ki == KEY_SHIFT && letter_page()){
    kbd_shift = !kbd_shift;
    return;
  }
  switch(ki){
    case KEY_TYPE:   kbd_page = type_next[kbd_page]; break;
    case KEY_PAGE:   kbd_page ^= 1;                  break; // see "pairing trick" comment
    case KEY_DELETE: del_char();                     break;
    default:
      add_char(kbd_key(ki));
      if(letter_page()) kbd_shift = false;
      kbd_page = after_key[kbd_page];
  }
}

#define KEY_SIZE  41
#define KEY_H_SPACE 7
#define KEY_V_SPACE 1

static void kbd_drag(bool down, int16_t dx, int16_t dy, uint16_t c, uint16_t d){
  if(!down || dx+dy==0) return;
  if(dx*dx>dy*dy) kbd_x+=dx;
  else            kbd_y+=dy;
}

void show_keyboard(uint16_t g2d_node){

  uint16_t kbd_g2d_node = g2d_node_create(g2d_node,
                                          kbd_x, kbd_y,
                                          g2d_node_width(g2d_node), 215,
                                          kbd_drag,0,0);
  if(!kbd_g2d_node) return;

  g2d_node_rectangle(kbd_g2d_node, 0,0,
                     g2d_node_width(kbd_g2d_node),g2d_node_height(kbd_g2d_node),
                     G2D_GREY_F);

  uint16_t kx=0;
  uint16_t ky=30;

  for(uint8_t j=0; j<4; j++){
    for(uint8_t i=0; i<5; i++){

      uint16_t ki = i + j*5;

      unsigned char key = kbd_key(ki);
      bool lit = (ki == KEY_SHIFT) && kbd_shift && letter_page();

      uint16_t key_g2d_node = g2d_node_create(kbd_g2d_node,
                                              kx, ky,
                                              KEY_SIZE+KEY_H_SPACE,
                                              KEY_SIZE+KEY_V_SPACE,
                                              key_hit, 0,ki);


      uint16_t key_bg = lit? G2D_GREEN: G2D_GREY_1A;
      g2d_node_rectangle(key_g2d_node,
                         KEY_H_SPACE/2,KEY_V_SPACE/2,
                         KEY_SIZE,KEY_SIZE, key_bg);

      g2d_node_text(key_g2d_node, 13,7, G2D_BLACK, 4, "%c", key);

      kx+=KEY_SIZE+KEY_H_SPACE;
    }
    kx=0;
    ky+=KEY_SIZE+KEY_V_SPACE;
  }
}


