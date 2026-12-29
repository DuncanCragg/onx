
#include "user-2d-internal.h"

/*
 * draw-document: "type: para list" or "type: document" (synonyms).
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
 * A "para" is anything with "para" in its "type", and not "list".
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
        if(dy){
          g2d_scroll_drag(&page.scroll, dy);
        }
        break;

      case G2D_AXIS_HORIZONTAL:
        if(dx){
          if(page.slide.x + dx > 0){
            dx = -page.slide.x;   // nothing to reveal to the right
          }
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

  if(g2d_scroll_release(&page.scroll)){
    return;
  }

  if(dragged){
    g2d_slide_release(&page.slide, G2D_WIDTH, G2D_HEIGHT);  // snaps aside or back
    return;
  }

  if(index){
    act_tap(0, 0, index);
  }
}

static const text_wrap_style document_text_style = {
  .x = DOC_SIDE_PAD,
  .y = DOC_VERT_PAD,
  .line_height = DOC_LINE_HEIGHT,
  .font_size = DOC_FONT_SIZE,
  .colour = G2D_BLACK
};

static uint16_t item_height(char* child_path, uint16_t max_chars){
  if(!is_para(child_path)){
    return DOC_OTHER_HEIGHT + DOC_BORDER;
  }
  uint16_t lines = text_wrap_object(child_path, 0, max_chars, &document_text_style);
  if(!lines){
    lines = 1;
  }
  return lines * DOC_LINE_HEIGHT + 2 * DOC_VERT_PAD + DOC_BORDER;
}

// -------------------- The page --------------------

static void draw_document_page(char* path, uint16_t container_g2d_node){

  int16_t view_width=g2d_node_width(container_g2d_node);
  int16_t view_height=g2d_node_height(container_g2d_node);

  int16_t available_width=view_width - 2*DOC_SIDE_PAD;
  uint16_t max_chars = available_width < DOC_CHAR_WIDTH? 1: available_width / DOC_CHAR_WIDTH;
  if(max_chars > TEXT_WRAP_LINE_BUF-1){
    max_chars=TEXT_WRAP_LINE_BUF-1;
  }

  uint16_t item_count=object_pathpair_length(user(), path, "list");
  if(item_count > DOC_MAX_PARAS){
    item_count=DOC_MAX_PARAS;
  }

  // heights first: the scroll limit depends on the total

  uint32_t content_height=DOC_BOTTOM_MARGIN;
  for(uint16_t item_index=1; item_index<=item_count; item_index++){
    char child_path[USER_2D_PATH_LEN];
    uint16_t item_height_px=0;
    if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, item_index)){
      item_height_px=item_height(child_path, max_chars);
    }
    para_heights[item_index-1]=item_height_px;
    content_height+=item_height_px;
  }
  if(content_height > DOC_MAX_HEIGHT){
    content_height=DOC_MAX_HEIGHT;
  }

  // before positioning the content, as it settles an out-of-bounds offset
  int16_t bottom_limit=(int16_t)view_height - (int16_t)content_height;
  g2d_scroll_update(&page.scroll, bottom_limit < 0? bottom_limit: 0);

  // one node over the whole page, so a touch anywhere (between paras, below
  // the last) scrolls and slides rather than falling through to the slidable
  uint16_t content_g2d_node=g2d_node_create(container_g2d_node, 0,0, view_width,view_height, doc_ev,0,0);
  if(!content_g2d_node){
    return;
  }

  g2d_node_rectangle(content_g2d_node, 0,0, view_width,view_height, G2D_WHITE, G2D_DEFAULT_CORNER_RADIUS);

  int32_t content_y=page.scroll.offset;

  for(uint16_t item_index=1; item_index<=item_count; item_index++){

    uint16_t item_height_px=para_heights[item_index-1];

    if(item_height_px && content_y+item_height_px > 0){

      uint16_t para_g2d_node=g2d_node_create(content_g2d_node, 0,(int16_t)content_y, view_width,item_height_px, doc_ev,0,item_index);

      if(para_g2d_node){
        char child_path[USER_2D_PATH_LEN];
        if(path_printf(child_path, sizeof child_path, "%s:list:%d", path, item_index)){

          if(is_para(child_path)){
            text_wrap_object(child_path, para_g2d_node, max_chars, &document_text_style);
          }
          else{
            // no callback of its own, so touches fall to the para node
            uint16_t item_g2d_node=g2d_node_create(para_g2d_node, 0,0, view_width,item_height_px-DOC_BORDER, 0,0,0);
            if(item_g2d_node){
              draw_by_type(child_path, item_g2d_node);
            }
          }
        }
        if(item_index<item_count){
          g2d_node_rectangle(para_g2d_node, 0,item_height_px-DOC_BORDER, view_width,DOC_BORDER, G2D_GREY_1D, G2D_DEFAULT_CORNER_RADIUS);
        }
      }
    }
    content_y+=item_height_px;
    if(content_y >= view_height){
      break;   // the rest is below the screen
    }
  }
}

void draw_document(char* path, uint16_t g2d_node){

  if(is_thumbnail(g2d_node)){
    char* title = object_pathpair(user(), path, "title:1");
    if(!title){
      title="Document";
    }
    uint8_t s, m;
    thumbnail_begin(g2d_node, G2D_WHITE, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", title);
    return;
  }

  slidable page_view = draw_slidable_begin(path, g2d_node, false);   // no links page below

  if(page_view.g2d_node){
    draw_document_page(path, page_view.g2d_node);
  }

  draw_slidable_end_with(path, g2d_node, &page_view, draw_list);   // the plain list view underneath, not raw
}
