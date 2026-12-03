
#include "user-2d-internal.h"

static void show_touch_point(uint8_t g2d_node){ // REVISIT: assumptions about "user_in"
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

void draw_notes(char* path, uint8_t g2d_node) {

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){
    char* word1=object_pathpair(user, path, "text:1");
    char* word2=object_pathpair(user, path, "text:2");
    char* word3=object_pathpair(user, path, "text:3");
    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_GREEN);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    uint8_t n=m+g2d_text_width(word1,s)+10;
    uint8_t o=n+g2d_text_width(word2,s)+10;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", word1? word1: "");
    g2d_node_text(g2d_node, n,m, G2D_BLACK, s, "%s", word2? word2: "");
    g2d_node_text(g2d_node, o,m, G2D_BLACK, s, "%s", word3? word3: "");
    return;
  }

  #define SIDE_MARGIN  20
  #define TOP_MARGIN   30
  #define LINE_HEIGHT  20
  #define CURSOR_WIDTH  3

  get_linktypes(path);

  uint16_t container_height = g2d_node_height(g2d_node);

  container_height += CHILD_HEIGHT * numlinktypes;
  container_height += CHILD_HEIGHT;

  int16_t offx = abs(view_offset_x) < SLIDE_DWELL? 0: view_offset_x;
  int16_t offy = abs(view_offset_y) < SLIDE_DWELL? 0: view_offset_y;

  uint8_t container_g2d_node = g2d_node_create(g2d_node, offx, offy,
                                               g2d_node_width(g2d_node),
                                               container_height,
                                               view_ev,0,0);
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 10,5, G2D_BLUE, 2,
                "fps: %02d (%d,%d)",
                      fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"

  int16_t wd=g2d_node_width(g2d_node)-2*SIDE_MARGIN;
  int16_t ht=g2d_node_height(g2d_node)-2*TOP_MARGIN;
  if(wd<0 || ht<0) return;

  uint8_t text_container_g2d_node = g2d_node_create(container_g2d_node,
                                                    SIDE_MARGIN,TOP_MARGIN, wd,ht,
                                                    word_ev,0,0);
  if(text_container_g2d_node){

  uint16_t words=object_pathpair_length(user, path, "text");

  uint16_t lines=(words/2)+1;
  uint16_t scroll_height=lines*LINE_HEIGHT;

  if(in_word){
    word_index=words+1;
  }

  uint8_t text_scroll_g2d_node = g2d_node_create(text_container_g2d_node,
                                                 0, text_scroll_offset,
                                                 wd, scroll_height,
                                                 word_ev,0,0);
  if(text_scroll_g2d_node){

  uint16_t k=0;
  uint16_t j=0;
  for(uint16_t w=1; w<=words+1; w++){

    int16_t available_width = wd-k;

    char*    word = 0;
    uint16_t word_width=available_width;
    if(w<=words){
      word = object_pathpair_get_n(user, path, "text", w);
      word_width=WORD_SPACING+g2d_text_width(word, 2);
    }
    if(k && word_width > available_width){
      // not fab way to "extend" the prev word out to full width for cursor
      g2d_node_create(text_scroll_g2d_node,
                      k, j*LINE_HEIGHT,
                      available_width, LINE_HEIGHT,
                      word_ev,0,(w-1));
      k=0;
      j++;
    }
    if(w==word_index){
      g2d_node_rectangle(text_scroll_g2d_node,
                         k, j*LINE_HEIGHT,
                         CURSOR_WIDTH, LINE_HEIGHT,
                         G2D_MAGENTA);
    }

    uint8_t word_g2d_node = g2d_node_create(text_scroll_g2d_node,
                                            k, j*LINE_HEIGHT,
                                            word_width, LINE_HEIGHT,
                                            word_ev,0,w);

    char* word_to_show = word? word: (in_word? edit_word: "");
    g2d_node_text(word_g2d_node, 6,2, G2D_BLACK, 2, "%s", word_to_show);
    k+=word_width;
  }

  } // if(text_scroll_g2d_node)

  show_keyboard(container_g2d_node);

  show_touch_point(container_g2d_node);

  } // if(text_container_g2d_node)

  if(offy < 0) draw_links(path, container_g2d_node);

  } // if(container_g2d_node)

  if(offx < 0) draw_raw_offset(path, g2d_node, offx);
}
