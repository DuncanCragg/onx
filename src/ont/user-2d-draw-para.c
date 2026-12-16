
#include "user-2d-internal.h"

#define SIDE_MARGIN  20
#define TOP_MARGIN   30
#define LINE_HEIGHT  20
#define CURSOR_WIDTH  3

static void show_touch_point(uint16_t g2d_node){ // REVISIT: assumptions about "user_in"
  g2d_node_rectangle(g2d_node, 0,user_in.touch_y, G2D_WIDTH,1, G2D_MAGENTA);
  g2d_node_rectangle(g2d_node, user_in.touch_x,0, 1,G2D_HEIGHT, G2D_MAGENTA);
}

static void word_ev(bool down, int16_t dx, int16_t dy, uint16_t pending, uint16_t wi){
  static bool scrolled = false;
  if(down){
    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){

      case G2D_AXIS_VERTICAL:
        if(!scrolled) editor_commit();
        page.editor.follow = false;
        page.editor.scroll_y += dy;
        scrolled = true;
        break;

      case G2D_AXIS_HORIZONTAL:
        if(!scrolled) editor_commit();
        scrolled = true;
        break;

      default: // still deciding
        break;
    }
    return;
  }
  g2d_axis_lock_reset(&page.axis_lock);

  if(!scrolled && wi && !pending) editor_place_cursor(wi);
  scrolled = false;
}

static uint32_t layout_key(int16_t wd){
  text_editor* e = &page.editor;
  uint32_t key = object_property_int32(user, "viewing:Ver");
  key = key * 31 + wd;
  key = key * 31 + e->word_index;
  for(uint8_t i = 0; i < e->len; i++) key = key * 31 + e->word[i];
  key = key * 31 + edit_pending_stamp(object_property(user, "viewing"));
  return key;
}

static para_metrics lay_out(char* path, edit_view* v, uint16_t text_scroll_g2d_node, int16_t wd);

static void settle_scroll(text_editor* e, para_metrics m, int16_t ht);

static void draw_cursor(uint16_t g2d_node, uint16_t x, uint16_t line){
  if(g2d_node) g2d_node_rectangle(g2d_node, x, line * LINE_HEIGHT, CURSOR_WIDTH, LINE_HEIGHT, G2D_MAGENTA);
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

  slidable pg = draw_slidable_begin(path, g2d_node, true);
  text_editor* e = &page.editor;

  uint16_t container_g2d_node = pg.node;
  if(container_g2d_node){

  g2d_node_text(container_g2d_node, 10,5, G2D_BLUE, 2,
                "fps: %02d (%d,%d)",
                      fps, user_in.touch_x, user_in.touch_y); // REVISIT: assumptions about "user_in"

  int16_t wd=g2d_node_width(g2d_node) - 2 * SIDE_MARGIN;
  int16_t ht=g2d_node_height(g2d_node) - TOP_MARGIN - keyboard_height();

  if(wd <= 0 || ht <= 0){
    draw_slidable_end(path, g2d_node, &pg);
    return;
  }

  uint16_t text_container_g2d_node = g2d_node_create(container_g2d_node,
                                                     SIDE_MARGIN, TOP_MARGIN, wd, ht,
                                                     word_ev, 0, 0);
  if(text_container_g2d_node){

  edit_view* v = edit_view_of(path);

  uint32_t key = layout_key(wd);
  if(key != e->metrics_key){
    e->metrics = lay_out(path, v, 0, wd);
    e->metrics_key = key;
  }
  settle_scroll(e, e->metrics, ht);

  uint16_t text_scroll_g2d_node = g2d_node_create(text_container_g2d_node,
                                                  0, e->scroll_y,
                                                  wd, e->metrics.lines * LINE_HEIGHT,
                                                  word_ev, 0, 0);
  if(text_scroll_g2d_node){
    lay_out(path, v, text_scroll_g2d_node, wd);
  }

  show_keyboard(container_g2d_node, g2d_node_height(g2d_node));

#define NO_SHOW_CROSSHAIRS // DO_SHOW_CROSSHAIRS
#ifdef DO_SHOW_CROSSHAIRS
  show_touch_point(container_g2d_node);
#endif

  } // if(text_container_g2d_node)

  } // if(container_g2d_node)

  draw_slidable_end(path, g2d_node, &pg);
}

/* One pass over the words: draws if given the scroll node, only measures if given 0
 */
typedef struct {
  uint16_t     scroll_node; // 0: only measuring
  int16_t      wd;
  uint16_t     k;           // across the line
  uint16_t     j;           // down the lines
  para_metrics m;
} flow;

// word: 0 for the stretch at the end. before: where the cursor would be to put it before this
// word. tap: where a tap on it puts the cursor, 0 if it can't (a pending delete)

static void flow_word(flow* f, char* word, uint8_t flags, uint16_t before, uint16_t tap,
                      bool edit_slot, bool cursor_here){

  text_editor* e = &page.editor;

  int16_t  available_width = f->wd - f->k;
  uint16_t word_width = word? WORD_SPACING + g2d_text_width(word, 2): available_width;

  if(f->k && word_width > available_width){
    if(f->scroll_node){
      // not fab way to "extend" the prev word out to full width for cursor
      g2d_node_create(f->scroll_node,
                      f->k, f->j * LINE_HEIGHT,
                      available_width, LINE_HEIGHT,
                      word_ev, 0, before);
    }
    if(cursor_here && !edit_slot){
      f->m.cursor_line = f->j;
      draw_cursor(f->scroll_node, f->k, f->j);
      cursor_here = false;
    }
    f->k = 0;
    f->j++;
  }
  if(cursor_here){
    f->m.cursor_line = f->j;
    draw_cursor(f->scroll_node, edit_slot? f->k + 6 + g2d_text_width(e->word, 2): f->k, f->j);
  }
  if(f->scroll_node){

    if(e->flash_until && !edit_slot && !(flags & VIEW_DEL) && before == e->flash_at &&
       (int32_t)((uint32_t)time_ms() - e->flash_until) < 0){
      g2d_node_rectangle(f->scroll_node, f->k, f->j * LINE_HEIGHT, CURSOR_WIDTH, LINE_HEIGHT, G2D_RED);
    }
    uint16_t word_g2d_node = g2d_node_create(f->scroll_node,
                                             f->k, f->j * LINE_HEIGHT,
                                             word_width, LINE_HEIGHT,
                                             word_ev, edit_slot? 1: 0, tap);
    bool pending = flags & (VIEW_ADD | VIEW_DEL);
    g2d_node_text(word_g2d_node, 6, 2, pending? PENDING_COLOUR: G2D_BLACK, 2, "%s", word? word: "");
    if(flags & VIEW_DEL){
      g2d_node_rectangle(word_g2d_node, 6, LINE_HEIGHT / 2, word_width - WORD_SPACING, 1, PENDING_COLOUR);
    }
  }
  f->k += word_width;
}

/* One pass over the words, as they'll be once what's pending has landed: draws if given
 * the scroll node, only measures if given 0
 */
static para_metrics lay_out(char* path, edit_view* v, uint16_t text_scroll_g2d_node, int16_t wd){

  text_editor* e = &page.editor;
  flow f = { text_scroll_g2d_node, wd, 0, 0, { 0, 0 } };

  uint16_t cur = e->word_index > v->logical + 1? v->logical + 1: e->word_index;
  bool     typing = e->len > 0;
  bool     typed = false; // the word being typed is already in
  uint16_t seen = 0;      // words so far that aren't deleted

  for(uint16_t i = 0; i < v->n; i++){

    view_word* w = &v->words[i];
    bool     del = w->flags & VIEW_DEL;
    uint16_t before = seen + 1;

    if(typing && !typed && !del && before == cur){
      flow_word(&f, e->word, 0, cur, cur, true, true);
      typed = true;
    }
    flow_word(&f, edit_view_text(v, path, w), w->flags, before, del? 0: before,
              false, !typing && !del && before == cur);
    if(!del) seen++;
  }
  uint16_t end = seen + 1;
  if(typing && !typed) flow_word(&f, e->word, 0, end, end, true, true);
  else                 flow_word(&f, 0, 0, end, end, false, !typing && cur == end);

  f.m.lines = f.j + 1;
  return f.m;
}

// Show the cursor if we're following it, then never let the text roll right off
static void settle_scroll(text_editor* e, para_metrics m, int16_t ht){
  int16_t cursor_y = m.cursor_line * LINE_HEIGHT;
  int16_t min_y = ht - m.lines * LINE_HEIGHT;
  if(min_y > 0) min_y = 0;
  if(e->follow){
    if(e->scroll_y + cursor_y < 0) e->scroll_y = -cursor_y;
    else
    if(e->scroll_y + cursor_y + LINE_HEIGHT > ht) e->scroll_y = ht - LINE_HEIGHT - cursor_y;
  }
  if(e->scroll_y < min_y) e->scroll_y = min_y;
  if(e->scroll_y > 0) e->scroll_y = 0;
}


