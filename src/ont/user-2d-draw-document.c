
#include "user-2d-internal.h"

/*
 * draw-document: "is: para list" or "is: document" (synonyms).
 *
 * A list of paragraphs shown with their full text, each para as tall as its
 * text needs, black on white, with a 1-pixel G2D_GREY_1D line between paras.
 *
 *   - Vertical drag scrolls.
 *   - Drag left slides the page aside to reveal the ordinary list view of the
 *     same object (the same slide as the other full-screen pages, via
 *     draw_slidable_*).
 *   - Tapping a para (or anything else in the list) views it, as in lists.
 *
 * g2d has a max nodes per scene, so text is wrapped into lines here and
 * each line is one text node (not one per word), and only paras on screen get
 * any nodes at all.
 *
 * A "para" is anything with "para" in its "is", and not "list".
 * Other things in the list are drawn as their thumbnail.
 */

#define DOC_FONT_SIZE     2
#define DOC_CHAR_WIDTH    (6*DOC_FONT_SIZE)
#define DOC_LINE_HEIGHT   20
#define DOC_SIDE_PAD      10
#define DOC_VERT_PAD       8
#define DOC_BORDER         1
#define DOC_BOTTOM_MARGIN 20
#define DOC_OTHER_HEIGHT  (CHILD_HEIGHT-10)   // a non-para item in the list
#define DOC_MAX_PARAS     200
#define DOC_MAX_HEIGHT    30000               // keeps scroll limits within int16

// REVISIT: paras beyond DOC_MAX_PARAS aren't shown
static uint16_t para_heights[DOC_MAX_PARAS];

// -------------------- Detecting a document --------------------

static bool is_para(char* path){ return is_a(path, "para !list"); }

// -------------------- Touch --------------------
//
// Vertical scrolls; horizontal, leftwards only, slides the page aside. A touch
// that never became a drag is a tap on the para (index) it started on.

static void doc_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){

  if(down){

    switch(g2d_axis_lock_move(&page.axis_lock, AXIS_SLOP, &dx, &dy)){

      case G2D_AXIS_VERTICAL:
        if(dy) g2d_scroll_drag(&page.scroll, dy);
        break;

      case G2D_AXIS_HORIZONTAL:
        if(dx){
          if(page.slide.x + dx > 0) dx = -page.slide.x;   // nothing to reveal to the right
          g2d_slide_drag(&page.slide, dx, 0);
        }
        break;

      default: // still deciding
        break;
    }
    return;
  }

  bool dragged = (page.axis_lock.axis != G2D_AXIS_UNDECIDED);
  g2d_axis_lock_reset(&page.axis_lock);

  if(g2d_scroll_release(&page.scroll)) return;

  if(dragged){
    g2d_slide_release(&page.slide, G2D_WIDTH, G2D_HEIGHT);  // snaps aside or back
    return;
  }

  if(index) act_tap(0, 0, index);
}

static const text_wrap_style document_text_style = {
  .x = DOC_SIDE_PAD,
  .y = DOC_VERT_PAD,
  .line_height = DOC_LINE_HEIGHT,
  .font_size = DOC_FONT_SIZE,
  .colour = G2D_BLACK
};

static uint16_t item_height(char* child_path, uint16_t max_chars){
  if(!is_para(child_path)) return DOC_OTHER_HEIGHT + DOC_BORDER;
  uint16_t lines = text_wrap_object(child_path, 0, max_chars, &document_text_style);
  if(!lines) lines = 1;
  return lines * DOC_LINE_HEIGHT + 2 * DOC_VERT_PAD + DOC_BORDER;
}

// -------------------- The page --------------------

static void draw_document_page(char* path, uint16_t container_g2d_node){

  int16_t view_w=g2d_node_width(container_g2d_node);
  int16_t view_h=g2d_node_height(container_g2d_node);

  int16_t avail=view_w - 2*DOC_SIDE_PAD;
  uint16_t max_chars = avail < DOC_CHAR_WIDTH? 1: avail / DOC_CHAR_WIDTH;
  if(max_chars > TEXT_WRAP_LINE_BUF-1) max_chars=TEXT_WRAP_LINE_BUF-1;

  uint16_t ll=object_pathpair_length(user, path, "list");
  if(ll > DOC_MAX_PARAS) ll=DOC_MAX_PARAS;

  // heights first: the scroll limit depends on the total

  uint32_t content_h=DOC_BOTTOM_MARGIN;
  for(uint16_t i=1; i<=ll; i++){
    char child_path[USER_2D_PATH_LEN];
    uint16_t h=0;
    if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, i)){
      h=item_height(child_path, max_chars);
    }
    para_heights[i-1]=h;
    content_h+=h;
  }
  if(content_h > DOC_MAX_HEIGHT) content_h=DOC_MAX_HEIGHT;

  // before positioning the content, as it settles an out-of-bounds offset
  int16_t bot_lim=(int16_t)view_h - (int16_t)content_h;
  g2d_scroll_update(&page.scroll, bot_lim < 0? bot_lim: 0);

  // one node over the whole page, so a touch anywhere (between paras, below
  // the last) scrolls and slides rather than falling through to the slidable
  uint16_t doc_g2d_node=g2d_node_create(container_g2d_node, 0,0, view_w,view_h, doc_ev,0,0);
  if(!doc_g2d_node) return;

  g2d_node_rectangle(doc_g2d_node, 0,0, view_w,view_h, G2D_WHITE, G2D_DEFAULT_CORNER_RADIUS);

  int32_t y=page.scroll.offset;

  for(uint16_t i=1; i<=ll; i++){

    uint16_t h=para_heights[i-1];

    if(h && y+h > 0){

      uint16_t para_g2d_node=g2d_node_create(doc_g2d_node, 0,(int16_t)y, view_w,h, doc_ev,0,i);

      if(para_g2d_node){
        char child_path[USER_2D_PATH_LEN];
        if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, i)){

          if(is_para(child_path)){
            text_wrap_object(child_path, para_g2d_node, max_chars, &document_text_style);
          }
          else{
            // no callback of its own, so touches fall to the para node
            uint16_t item_g2d_node=g2d_node_create(para_g2d_node, 0,0, view_w,h-DOC_BORDER, 0,0,0);
            if(item_g2d_node) draw_by_type(child_path, item_g2d_node);
          }
        }
        if(i<ll) g2d_node_rectangle(para_g2d_node, 0,h-DOC_BORDER, view_w,DOC_BORDER, G2D_GREY_1D, G2D_DEFAULT_CORNER_RADIUS);
      }
    }
    y+=h;
    if(y >= view_h) break;   // the rest is below the screen
  }
}

void draw_document(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* title = object_pathpair(user, path, "title:1");
    if(!title) title="Document";
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_WHITE, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", title);
    return;
  }

  slidable pg = draw_slidable_begin(path, g2d_node, false);   // no links page below

  if(pg.node) draw_document_page(path, pg.node);

  draw_slidable_end_with(path, g2d_node, &pg, draw_list);   // the plain list view underneath, not raw
}
