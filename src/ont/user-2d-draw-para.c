
#include "user-2d-internal.h"

uint16_t word_index = 1;

static void show_touch_point(uint16_t g2d_node){ // REVISIT: assumptions about "user_in"
  g2d_node_rectangle(g2d_node, 0,user_in.touch_y, G2D_WIDTH,1, G2D_MAGENTA);
  g2d_node_rectangle(g2d_node, user_in.touch_x,0, 1,G2D_HEIGHT, G2D_MAGENTA);
}

static void word_ev(bool down, int16_t dx, int16_t dy, uint16_t c, uint16_t wi){
  static bool scrolled=false;
  if(!down){
    if(!scrolled && wi) word_index=wi;
    scrolled=false;
  }
  else
  if(dx+dy!=0){
    text_scroll_offset+=dy;
    scrolled=true;
  }
}

void draw_para(char* path, uint16_t g2d_node) {

  if(is_thumbnail(g2d_node)){
    char* word1=object_pathpair(user, path, "text:1");
    char* word2=object_pathpair(user, path, "text:2");
    char* word3=object_pathpair(user, path, "text:3");
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_GREEN, &s, &m);
    uint16_t n = m + g2d_text_width(word1, s) + 10;
    uint16_t o = n + g2d_text_width(word2, s) + 10;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", word1? word1: "");
    g2d_node_text(g2d_node, n,m, G2D_BLACK, s, "%s", word2? word2: "");
    g2d_node_text(g2d_node, o,m, G2D_BLACK, s, "%s", word3? word3: "");
    return;
  }

  #define SIDE_MARGIN  20
  #define TOP_MARGIN   30
  #define LINE_HEIGHT  20
  #define CURSOR_WIDTH  3

  slidable pg = draw_slidable_begin(path, g2d_node, true);

  uint16_t container_g2d_node = pg.node;
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 10,5, G2D_BLUE, 2,
                "fps: %02d (%d,%d)",
                      fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"

  int16_t wd=g2d_node_width(g2d_node)-2*SIDE_MARGIN;
  int16_t ht=g2d_node_height(g2d_node)-2*TOP_MARGIN;
  if(wd<0 || ht<0) return;

  uint16_t text_container_g2d_node = g2d_node_create(container_g2d_node,
                                                     SIDE_MARGIN,TOP_MARGIN, wd,ht,
                                                     word_ev,0,0);
  if(text_container_g2d_node){

  uint16_t words=object_pathpair_length(user, path, "text");
  uint16_t cur = word_index > words + 1? words + 1: word_index;

  uint16_t lines=(words/2)+1;
  uint16_t scroll_height=lines*LINE_HEIGHT;

  uint16_t text_scroll_g2d_node = g2d_node_create(text_container_g2d_node,
                                                  0, text_scroll_offset,
                                                  wd, scroll_height,
                                                  word_ev,0,0);
  if(text_scroll_g2d_node){

  bool     inserting = in_word && cur <= words;
  uint16_t slots = words + 1 + (inserting? 1: 0);

  uint16_t k = 0;
  uint16_t j = 0;
  for(uint16_t s = 1; s <= slots; s++){

    bool     edit_slot = inserting && s == cur;
    uint16_t w = (inserting && s > cur)? s - 1: s;

    int16_t available_width = wd - k;

    char*    word = 0;
    uint16_t word_width = available_width;
    if(edit_slot){
      word = edit_word;
      word_width = WORD_SPACING + g2d_text_width(word, 2);
    }
    else
    if(w <= words){
      word = object_pathpair_get_n(user, path, "text", w);
      word_width = WORD_SPACING + g2d_text_width(word, 2);
    }
    if(k && word_width > available_width){
      // not fab way to "extend" the prev word out to full width for cursor
      g2d_node_create(text_scroll_g2d_node,
                      k, j * LINE_HEIGHT,
                      available_width, LINE_HEIGHT,
                      word_ev, 0, (w - 1));
      k = 0;
      j++;
    }
    if(s == cur){
      g2d_node_rectangle(text_scroll_g2d_node,
                         k, j * LINE_HEIGHT,
                         CURSOR_WIDTH, LINE_HEIGHT,
                         G2D_MAGENTA);
    }

    uint16_t word_g2d_node = g2d_node_create(text_scroll_g2d_node,
                                             k, j*LINE_HEIGHT,
                                             word_width, LINE_HEIGHT,
                                             word_ev,0,w);

    char* word_to_show = word? word: ((in_word && !inserting)? edit_word: "");
    g2d_node_text(word_g2d_node, 6,2, G2D_BLACK, 2, "%s", word_to_show);
    k+=word_width;
  }

  } // if(text_scroll_g2d_node)

  show_keyboard(container_g2d_node);

  show_touch_point(container_g2d_node);

  } // if(text_container_g2d_node)

  } // if(container_g2d_node)

  draw_slidable_end(path, g2d_node, &pg);
}
