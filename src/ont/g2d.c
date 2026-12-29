
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>

#include <font57.h>
#include <lib/maths.h>

// ------------

#include <sync-and-mem.h>

#include <onx/log.h>
#include <onx/mem.h>

#include <g2d.h>
#include <g2d-disp.h>

// ------------

#define G2D_TEXT_POOL_SIZE 8192

typedef enum {
  G2D_NODE_CONTAINER = 0,
  G2D_NODE_RECTANGLE,
  G2D_NODE_TEXT
} g2d_node_type;

typedef struct g2d_node {
  int16_t xtl;
  int16_t ytl;
  int16_t xbr;
  int16_t ybr;

  uint16_t clip_xtl;
  uint16_t clip_ytl;
  uint16_t clip_xbr;
  uint16_t clip_ybr;

  g2d_node_ev cb;
  uint16_t cb_control;
  uint16_t cb_data;

  uint16_t parent;
  uint8_t  type;

  uint16_t colour;
  uint8_t  corner_radius;
  uint8_t  text_size;
  uint8_t  text_length;
  uint16_t text_offset;

} g2d_node;


#define MAX_NODES 1024u
/* Node IDs 1 .. MAX_NODES - 1; zero means failure/no node/no more nodes. */
static g2d_node scenegraph[MAX_NODES];

static volatile uint16_t next_node = 1;

/*
 * Text is copied into this arena because g2d_node_text() receives
 * a temporary formatted string. Nodes store offsets into the arena.
 * The arena is reset whenever a new scene begins, in g2d_scene_begin().
 */
static char text_pool[G2D_TEXT_POOL_SIZE];
static size_t text_pool_used = 0;

static int32_t min_i32(int32_t a, int32_t b)
{
  return a < b ? a : b;
}

static int32_t max_i32(int32_t a, int32_t b)
{
  return a > b ? a : b;
}


static uint16_t last_node_id(void)
{
  return next_node ? (uint16_t)(next_node - 1u) : MAX_NODES - 1;
}

static uint8_t* line_cache = 0;
static int16_t  last_y = -1;

void g2d_init() {

  g2d_disp_init();

  line_cache = mem_alloc_align(G2D_WIDTH * G2D_BPP_SAMPLED);

  log_write("memory used for scenegraph of %d nodes: %d\n", MAX_NODES, sizeof(scenegraph));
}

void g2d_loop(){
  g2d_disp_loop();
}

/*
 * Internal allocator shared by containers and drawable nodes.
 * A parent_id of 0 is only for the root, from g2d_scene_begin().
 * Coordinates are relative to the parent's top-left.
 * Stored coordinates and clipping rectangles are absolute.
 */
static uint16_t node_allocate(
  uint16_t parent_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  g2d_node_ev cb,
  uint16_t cb_control,
  uint16_t cb_data,
  g2d_node_type type
) {

  if (next_node == 0){
    return 0;
  }

  int32_t parent_xtl = 0;
  int32_t parent_ytl = 0;

  int32_t parent_clip_xtl = 0;
  int32_t parent_clip_ytl = 0;
  int32_t parent_clip_xbr = 32000;
  int32_t parent_clip_ybr = 32000;

  if (parent_id != 0) {
    if (parent_id >= next_node){
      return 0;
    }

    const g2d_node *parent = &scenegraph[parent_id];

    parent_xtl = parent->xtl;
    parent_ytl = parent->ytl;

    parent_clip_xtl = parent->clip_xtl;
    parent_clip_ytl = parent->clip_ytl;
    parent_clip_xbr = parent->clip_xbr;
    parent_clip_ybr = parent->clip_ybr;
  }

  const int32_t xtl = parent_xtl + x;
  const int32_t ytl = parent_ytl + y;
  const int32_t xbr = xtl + w;
  const int32_t ybr = ytl + h;

  /* Node geometry is half-open: [left,right) and [top,bottom). */
  if (xtl >= parent_clip_xbr ||
    ytl >= parent_clip_ybr ||
    xbr <= parent_clip_xtl ||
    ybr <= parent_clip_ytl) {
    return 0;
  }

  /* Node coordinates are stored as signed 16-bit values. */
  if (xtl < -32768 || xtl > 32767 ||
    ytl < -32768 || ytl > 32767 ||
    xbr < -32768 || xbr > 32767 ||
    ybr < -32768 || ybr > 32767) {
    return 0;
  }

  const int32_t clip_xtl =
    max_i32(parent_clip_xtl, max_i32(xtl, 0));

  const int32_t clip_ytl =
    max_i32(parent_clip_ytl, max_i32(ytl, 0));

  const int32_t clip_xbr =
    min_i32(parent_clip_xbr, max_i32(xbr, 0));

  const int32_t clip_ybr =
    min_i32(parent_clip_ybr, max_i32(ybr, 0));

  if (clip_xtl >= clip_xbr || clip_ytl >= clip_ybr){
    return 0;
  }

  const uint16_t id = next_node;
  g2d_node *node = &scenegraph[id];

  node->xtl = (int16_t)xtl;
  node->ytl = (int16_t)ytl;
  node->xbr = (int16_t)xbr;
  node->ybr = (int16_t)ybr;

  node->clip_xtl = (uint16_t)clip_xtl;
  node->clip_ytl = (uint16_t)clip_ytl;
  node->clip_xbr = (uint16_t)clip_xbr;
  node->clip_ybr = (uint16_t)clip_ybr;

  node->cb = cb;
  node->cb_control = cb_control;
  node->cb_data = cb_data;
  node->parent = parent_id;

  node->type = (uint8_t)type;
  node->colour = 0;
  node->corner_radius = 0;
  node->text_size = 0;
  node->text_length = 0;
  node->text_offset = 0;

  next_node = (id == MAX_NODES - 1)? 0: (id + 1);

  return id;
}

/*
 * Starts a new scene, discarding the last one, and returns its root: a
 * container covering the whole screen, which everything else hangs off.
 */
uint16_t g2d_scene_begin(void) {

  next_node = 1;
  text_pool_used = 0;

  return node_allocate(
    0, 0, 0, G2D_WIDTH, G2D_HEIGHT,
    NULL, 0, 0,
    G2D_NODE_CONTAINER
  );
}


uint16_t g2d_node_create(
  uint16_t parent_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  g2d_node_ev cb,
  uint16_t cb_control,
  uint16_t cb_data
) {
  /*
   * Zero is "no node": what a failed create returns, and so what a caller
   * may innocently pass as a parent (a child of a node that isn't there
   * isn't there either). It must not start a new scene: see g2d_scene_begin().
   */
  if (parent_id == 0){
    return 0;
  }

  return node_allocate(
    parent_id, x, y, w, h,
    cb, cb_control, cb_data,
    G2D_NODE_CONTAINER
  );
}


void g2d_node_rectangle(
  uint16_t node_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  uint16_t colour,
  uint8_t corner_radius
) {
  if (node_id == 0){
    return;
  }

  const uint16_t id = node_allocate(
    node_id, x, y, w, h,
    NULL, 0, 0,
    G2D_NODE_RECTANGLE
  );

  if (id == 0){
    return;
  }

  scenegraph[id].colour = colour;
  scenegraph[id].corner_radius = corner_radius;
}


void g2d_node_text(
  uint16_t node_id,
  int16_t x,
  int16_t y,
  uint16_t colour,
  uint8_t size,
  char *fmt,
  ...
) {
  if (node_id == 0 || fmt == NULL || size == 0){
    return;
  }

  char text[128];

  va_list args;
  va_start(args, fmt);
  const int format_result = vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);

  if (format_result < 0){
    return;
  }

  text[sizeof(text) - 1] = '\0';

  const size_t length = strlen(text);

  if (length == 0 || length > 127){
    return;
  }

  if (length + 1 > G2D_TEXT_POOL_SIZE - text_pool_used){
    return;
  }

  const uint32_t width = (uint32_t)length * 6u * size;
  const uint32_t height = (uint32_t)8u * size;

  if (width > 65535u || height > 65535u){
    return;
  }

  const uint16_t id = node_allocate(
    node_id,
    x,
    y,
    (uint16_t)width,
    (uint16_t)height,
    NULL, 0, 0,
    G2D_NODE_TEXT
  );

  if (id == 0){
    return;
  }

  g2d_node *node = &scenegraph[id];

  node->colour = colour;
  node->text_size = size;
  node->text_length = (uint8_t)length;
  node->text_offset = (uint16_t)text_pool_used;

  memcpy(&text_pool[text_pool_used], text, length + 1);
  text_pool_used += length + 1;
}

void g2d_render(bool g2d_to_display){
  g2d_disp_render(g2d_to_display);
}

void g2d_display(void* buf, uint16_t y, uint16_t h){
  g2d_disp_display(buf, y, h);
}

/*
 * Fill a clipped rectangle in the current chunk buffer.
 *
 *  - the row range is clipped to the chunk once
 *  - the colour is converted to its byte pattern once
 *  - the first row of the span is filled once (memset, a tight loop for
 *    narrow spans, or a doubling memcpy for wide ones)
 *  - every other row is a single memcpy of that first row
 *
 */
static void IRAM_ATTR draw_rectangle(uint16_t first_y, uint16_t rows, uint8_t bpp,
                                     uint16_t cxtl, uint16_t cytl,
                                     uint16_t cxbr, uint16_t cybr,
                                     uint16_t colour){

  if(bpp != 2 && bpp != 3) return;

  /* Clip once: rows to the chunk, columns to the screen. */
  const uint32_t y0 = (cytl > first_y) ? cytl : first_y;
  const uint32_t chunk_ybr = (uint32_t)first_y + rows;
  const uint32_t y1 = (cybr < chunk_ybr) ? cybr : chunk_ybr;
  const uint32_t x1 = (cxbr < G2D_WIDTH) ? cxbr : G2D_WIDTH;

  if(cxtl >= x1 || y0 >= y1) return;

  /* Colour -> bytes, once. */
  uint8_t pix[3];

  if(bpp == 2){
#if G2D_DISP_BIG_END
    pix[0] = colour >> 8;
    pix[1] = colour & 0xff;
#else
    pix[0] = colour & 0xff;
    pix[1] = colour >> 8;
#endif
  }else{
#if G2D_DISP_BGR
    pix[0] = RGB565_TO_B(colour);
    pix[1] = RGB565_TO_G(colour);
    pix[2] = RGB565_TO_R(colour);
#else
    pix[0] = RGB565_TO_R(colour);
    pix[1] = RGB565_TO_G(colour);
    pix[2] = RGB565_TO_B(colour);
#endif
  }

  const uint32_t width  = x1 - cxtl;
  const uint32_t span   = width * bpp;                 /* bytes per row of fill */
  const uint32_t stride = (uint32_t)G2D_WIDTH * bpp;   /* bytes per buffer row  */

  // sample/cache pointer value g2d_buf which is an expression:
  char* g2d_buf_p = g2d_buf;

  uint8_t* row0 = (uint8_t*)g2d_buf_p + (y0 - first_y) * stride + (uint32_t)cxtl * bpp;

  /* Fill the first row of the rectangle. */
  const bool uniform = (pix[0] == pix[1]) && (bpp == 2 || pix[1] == pix[2]);

  if(uniform){
    memset(row0, pix[0], span);
  }
  else if(width <= 8){
    /* Narrow (e.g. glyph blocks): a plain loop beats the memcpy overhead. */
    uint8_t* p = row0;
    for(uint32_t i = 0; i < width; i++){
      p[0] = pix[0];
      p[1] = pix[1];
      if(bpp == 3) p[2] = pix[2];
      p += bpp;
    }
  }
  else{
    /* Seed one pixel, then double the filled region with memcpy. */
    row0[0] = pix[0];
    row0[1] = pix[1];
    if(bpp == 3) row0[2] = pix[2];

    uint32_t filled = bpp;
    while(filled < span){
      uint32_t n = span - filled;
      if(n > filled) n = filled;
      memcpy(row0 + filled, row0, n);   /* source and dest never overlap */
      filled += n;
    }
  }

  /* Every remaining row is a straight copy of the first. */
  uint8_t* dst = row0 + stride;
  for(uint32_t y = y0 + 1; y < y1; y++, dst += stride){
    memcpy(dst, row0, span);
  }
}


/*
 * Return the horizontal inset for one scanline of a rounded corner.
 * Pixel centres are tested against the quarter-circle, avoiding floating
 * point and keeping the inner loop small for the usual 4-pixel radius.
 */
static uint8_t IRAM_ATTR rounded_corner_inset(uint8_t row, uint8_t radius)
{
  const int32_t diameter = 2 * (int32_t)radius;
  const int32_t diameter_sq = diameter * diameter;
  const int32_t dy = 2 * (int32_t)row + 1 - diameter;
  const int32_t dy_sq = dy * dy;

  for (uint16_t x = 0; x < radius; x++) {
    const int32_t dx = 2 * (int32_t)x + 1 - diameter;
    if (dx * dx + dy_sq <= diameter_sq){
      return (uint8_t)x;
    }
  }

  return radius;
}

/*
 * Draw a rounded rectangle using the ordinary rectangle filler for its
 * central band and one-row spans for the curved top and bottom edges.
 * Clipping is still supplied by the node's precomputed scenegraph clip.
 */
static void IRAM_ATTR draw_rounded_rectangle(
  uint16_t first_y, uint16_t rows, uint8_t bpp,
  int16_t xtl, int16_t ytl, int16_t xbr, int16_t ybr,
  uint8_t corner_radius,
  uint16_t cxtl, uint16_t cytl, uint16_t cxbr, uint16_t cybr,
  uint16_t colour)
{
  const int32_t width = (int32_t)xbr - xtl;
  const int32_t height = (int32_t)ybr - ytl;
  if (width <= 0 || height <= 0) return;

  uint16_t radius = corner_radius;
  if (radius > width / 2) radius = (uint16_t)(width / 2);
  if (radius > height / 2) radius = (uint16_t)(height / 2);

  if (radius == 0) {
    draw_rectangle(first_y, rows, bpp, cxtl, cytl, cxbr, cybr, colour);
    return;
  }

  /* The middle band has no curved edges. */
  const int32_t middle_top_bound = (int32_t)ytl + radius;
  const int32_t middle_bottom_bound = (int32_t)ybr - radius;
  const int32_t middle_top = (int32_t)cytl > middle_top_bound? cytl: middle_top_bound;
  const int32_t middle_bottom = (int32_t)cybr < middle_bottom_bound? cybr: middle_bottom_bound;
  if (middle_top < middle_bottom) {
    draw_rectangle(first_y, rows, bpp,
                   cxtl, (uint16_t)middle_top,
                   cxbr, (uint16_t)middle_bottom,
                   colour);
  }

  /* Top-left and top-right corner scanlines. */
  const int32_t top_end_bound = (int32_t)ytl + radius;
  const int32_t top_first = (int32_t)cytl > ytl? cytl: ytl;
  const int32_t top_end = (int32_t)cybr < top_end_bound? cybr: top_end_bound;
  for (int32_t y = top_first; y < top_end; y++) {
    const uint8_t inset = rounded_corner_inset((uint8_t)(y - ytl), (uint8_t)radius);
    const int32_t left_bound = (int32_t)xtl + inset;
    const int32_t right_bound = (int32_t)xbr - inset;
    const int32_t left = (int32_t)cxtl > left_bound? cxtl: left_bound;
    const int32_t right = (int32_t)cxbr < right_bound? cxbr: right_bound;
    if (left < right) {
      draw_rectangle(first_y, rows, bpp,
                     (uint16_t)left, (uint16_t)y,
                     (uint16_t)right, (uint16_t)(y + 1),
                     colour);
    }
  }

  /* Bottom-left and bottom-right corner scanlines. */
  const int32_t bottom_first_bound = (int32_t)ybr - radius;
  const int32_t bottom_first = (int32_t)cytl > bottom_first_bound? cytl: bottom_first_bound;
  const int32_t bottom_end = (int32_t)cybr < ybr? cybr: ybr;
  for (int32_t y = bottom_first; y < bottom_end; y++) {
    const uint8_t row = (uint8_t)((int32_t)ybr - 1 - y);
    const uint8_t inset = rounded_corner_inset(row, (uint8_t)radius);
    const int32_t left_bound = (int32_t)xtl + inset;
    const int32_t right_bound = (int32_t)xbr - inset;
    const int32_t left = (int32_t)cxtl > left_bound? cxtl: left_bound;
    const int32_t right = (int32_t)cxbr < right_bound? cxbr: right_bound;
    if (left < right) {
      draw_rectangle(first_y, rows, bpp,
                     (uint16_t)left, (uint16_t)y,
                     (uint16_t)right, (uint16_t)(y + 1),
                     colour);
    }
  }
}

static void IRAM_ATTR draw_text(uint16_t first_y, uint16_t rows, uint8_t bpp,
                                int16_t ox, int16_t oy,
                                uint16_t cxtl, uint16_t cytl,
                                uint16_t cxbr, uint16_t cybr,
                                char* text,
                                uint16_t colour, uint8_t size){

    if(!text || !size) return;

    const size_t text_length = strlen(text);

    for(uint16_t p = 0; p < text_length; p++){

        int16_t xx = ox + (p * 6 * size);

        unsigned char c = text[p];

        if(c < 32 || c >= 127) c = ' ';

        for(uint8_t i = 0; i < 6; i++){

            uint8_t line = (i < 5)? font57[c * 5 + i]: 0;

            int16_t rx = xx + i * size;

            int32_t rx_end = rx + size;

        ;   if(rx_end <= cxtl || rx >= cxbr) continue;

            int32_t px_start = (rx < cxtl) ? cxtl : rx;
            int32_t px_end   = (rx_end > cxbr) ? cxbr : rx_end;

            for(uint8_t j = 0; j < 8; j++, line >>= 1){

            ;   if(!(line & 1)) continue;

                int32_t ry = (int32_t)oy + (int32_t)j * size;
                int32_t ry_end = ry + size;

            ;   if(ry_end <= cytl || ry >= cybr) continue;

                int32_t py_start = (ry < cytl) ? cytl : ry;
                int32_t py_end = (ry_end > cybr) ? cybr : ry_end;

                draw_rectangle(first_y, rows, bpp,
                               (uint16_t)px_start, (uint16_t)py_start,
                               (uint16_t)px_end,   (uint16_t)py_end,
                               colour);
            }
        }
    }
}

void IRAM_ATTR g2d_render_rows(uint16_t first_y, uint16_t rows, uint8_t bpp) {

  if (rows == 0 || first_y >= G2D_HEIGHT) return;

  if (rows > (uint16_t)(G2D_HEIGHT - first_y)){
      rows = (uint16_t)(G2D_HEIGHT - first_y);
  }

  memset(g2d_buf, 0xff, (G2D_WIDTH * bpp) * rows);

  const uint16_t last = last_node_id();

  const uint32_t chunk_ybr = (uint32_t)first_y + rows;

  for (uint16_t id = 1; id <= last; ++id) {

    const g2d_node *node = &scenegraph[id];

    /*
     * Intersect the node's existing screen clipping rectangle with
     * this chunk and the physical screen bounds.
     */
    const uint16_t clip_xtl = node->clip_xtl;
    const uint16_t clip_xbr =
      (node->clip_xbr < G2D_WIDTH) ? node->clip_xbr : G2D_WIDTH;

    const uint16_t clip_ytl =
      (node->clip_ytl > first_y) ? node->clip_ytl : first_y;

    uint16_t clip_ybr = node->clip_ybr;

    if ((uint32_t)clip_ybr > chunk_ybr){
      clip_ybr = (uint16_t)chunk_ybr;
    }

    if (clip_xtl >= clip_xbr || clip_ytl >= clip_ybr){
      continue;
    }

    switch ((g2d_node_type)node->type) {
    case G2D_NODE_RECTANGLE:
      /*
       * Draw only the part of this rectangle that intersects
       * the current chunk.
       */
      draw_rounded_rectangle(
        first_y, rows, bpp,
        node->xtl, node->ytl, node->xbr, node->ybr,
        node->corner_radius,
        clip_xtl, clip_ytl, clip_xbr, clip_ybr,
        node->colour
      );
      break;

    case G2D_NODE_TEXT:
      if (node->text_length != 0) {
        /*
         * Preserve the text's original screen position, but constrain
         * its drawing clip to this chunk.
         */
        draw_text(
          first_y, rows, bpp,
          node->xtl,
          node->ytl,
          clip_xtl,
          clip_ytl,
          clip_xbr,
          clip_ybr,
          &text_pool[node->text_offset],
          node->colour,
          node->text_size
        );
      }
      break;

    case G2D_NODE_CONTAINER:
    default:
      /* Containers hold layout, clipping and event information only. */
      break;
    }
  }
}

const uint8_t* g2d_scene_sample(uint16_t x, uint16_t y) {

  if(x >= G2D_WIDTH || y >= G2D_HEIGHT) return 0;

  static const uint8_t* g2d_buf_p = 0;

  if(!g2d_buf_p) g2d_buf_p = (const uint8_t*)g2d_buf;

  return g2d_buf_p + ((uint32_t)y * G2D_WIDTH + x) * G2D_BPP_SAMPLED;
}

const uint8_t* g2d_rowcache_get(uint16_t y){

  if(!line_cache || y >= G2D_HEIGHT) return 0;

  if(y == last_y) return line_cache;

  size_t row_len = G2D_WIDTH * G2D_BPP_SAMPLED;

  memcpy(line_cache, g2d_buf + y * row_len, row_len);

  last_y = y;

  return line_cache;
}

/* ------------ Node dimensions ------------ */

uint16_t g2d_node_width(uint16_t node_id) {
  if(node_id == 0) return 0;
  return (uint16_t)(scenegraph[node_id].xbr - scenegraph[node_id].xtl);
}

uint16_t g2d_node_height(uint16_t node_id) {
  if (node_id == 0) return 0;
  return (uint16_t)(scenegraph[node_id].ybr - scenegraph[node_id].ytl);
}

/* ------------ Hit testing and events ------------ */

static bool is_inside(uint16_t n, int16_t x, int16_t y) {

  const g2d_node *node = &scenegraph[n];

  if (x < node->clip_xtl || x >= node->clip_xbr) return false;
  if (y < node->clip_ytl || y >= node->clip_ybr) return false;

  return true;
}

/*
 * Touch input is split in two halves so that the scenegraph and the
 * user-2d state are only ever touched from the main loop:
 *
 *   producer: g2d_touch_event(), called from the touch interrupt/driver
 *             context. It only copies the raw (down, x, y) into a small
 *             single-producer/single-consumer ring buffer.
 *
 *   consumer: g2d_touch_process(), called by whoever owns the UI state
 *             (the user evaluator), because the node callbacks may change
 *             ONN objects, which ONN only allows inside an evaluator.
 *             It drains the ring, computes deltas, hit-tests, captures
 *             the callback and dispatches it.
 *
 * The main loop uses g2d_pending() to learn that there's something to
 * process, and then runs the evaluator, which calls g2d_touch_process().
 *
 * Deltas are computed from absolute positions at drain time, so dropping
 * an intermediate move event under overload loses nothing but the path:
 * the next move that gets through carries the full displacement.
 *
 * The ring holds TOUCH_QUEUE_SIZE events; head and tail are free-running
 * uint32_t counters (unsigned wrap-around makes head - tail correct).
 * Each index is written by exactly one side. Acquire/release ordering
 * makes it safe on dual-core parts too.
 */

#define TOUCH_QUEUE_SIZE 32   /* must be a power of two */
#define TOUCH_QUEUE_MASK (TOUCH_QUEUE_SIZE - 1)

typedef struct {
  uint16_t x;
  uint16_t y;
  bool     down;
} touch_event;

static touch_event touch_queue[TOUCH_QUEUE_SIZE];
static uint32_t    touch_head = 0;   /* written by g2d_touch_event only            */
static uint32_t    touch_tail = 0;   /* written by the consumer side (main loop)   */

void g2d_touch_event(bool down, uint16_t tx, uint16_t ty)
{
  /* Producer-only state: was the previous raw event a 'down'? */
  static bool prev_down = false;

  /*
   * Continuation moves are expendable; the first 'down' and every 'up'
   * are not, so a nearly-full queue is reserved for them.
   */
  const bool is_move = down && prev_down;
  prev_down = down;

  const uint32_t head = __atomic_load_n(&touch_head, __ATOMIC_RELAXED);
  const uint32_t tail = __atomic_load_n(&touch_tail, __ATOMIC_ACQUIRE);

  const uint32_t used  = head - tail;
  const uint32_t limit = is_move ? TOUCH_QUEUE_SIZE - 1 : TOUCH_QUEUE_SIZE;

  if (used >= limit) return;   /* overloaded: drop */

  touch_event *e = &touch_queue[head & TOUCH_QUEUE_MASK];

  e->x = tx;
  e->y = ty;
  e->down = down;

  __atomic_store_n(&touch_head, head + 1, __ATOMIC_RELEASE);
}

/*
 * Consumer side: runs on the main loop, in the same context that
 * rebuilds the scenegraph, so hit-testing always sees a complete tree.
 */

static bool     touch_have_last = false;
static uint16_t touch_last_tx = 0;
static uint16_t touch_last_ty = 0;

static uint16_t    touch_cb_node = 0;
static g2d_node_ev touch_drag_cb = NULL;
static uint16_t    touch_drag_cb_control = 0;
static uint16_t    touch_drag_cb_data = 0;

static bool touch_in_process = false;
static bool touch_flush_requested = false;

static void touch_release_capture(void)
{
  touch_cb_node = 0;
  touch_drag_cb = NULL;
  touch_drag_cb_control = 0;
  touch_drag_cb_data = 0;
}

/* Returns true if a node callback was invoked. */
static bool touch_dispatch(bool down, uint16_t tx, uint16_t ty)
{
  int16_t dx = 0;
  int16_t dy = 0;

  if (down) {
    if (touch_have_last) {
      dx = (int16_t)((int32_t)tx - touch_last_tx);
      dy = (int16_t)((int32_t)ty - touch_last_ty);
    }

    touch_have_last = true;
    touch_last_tx = tx;
    touch_last_ty = ty;
  } else {
    touch_have_last = false;
    touch_last_tx = 0;
    touch_last_ty = 0;
  }

  if (down && touch_cb_node == 0) {
    const uint16_t last = last_node_id();

    for (uint16_t n = last; n > 0 && touch_cb_node == 0; --n) {

      if (!is_inside(n, (int16_t)tx, (int16_t)ty)){
        continue;
      }

      touch_cb_node = n;

      while (touch_cb_node && scenegraph[touch_cb_node].cb == NULL)
        touch_cb_node = scenegraph[touch_cb_node].parent;
    }
  }

  bool dispatched = false;

  if (touch_cb_node) {
    if (touch_drag_cb == NULL) {
      touch_drag_cb = scenegraph[touch_cb_node].cb;
      touch_drag_cb_control = scenegraph[touch_cb_node].cb_control;
      touch_drag_cb_data = scenegraph[touch_cb_node].cb_data;
    }

    touch_drag_cb(
      down, dx, dy,
      touch_drag_cb_control,
      touch_drag_cb_data
    );

    dispatched = true;
  }

  if (!down) touch_release_capture();

  return dispatched;
}

/*
 * True if touch events are waiting to be processed. Doesn't process them:
 * the main loop uses this to know when to run the evaluator, which then
 * calls g2d_touch_process().
 */
bool g2d_pending(void) {

  return __atomic_load_n(&touch_tail, __ATOMIC_RELAXED) !=
         __atomic_load_n(&touch_head, __ATOMIC_ACQUIRE);
}

/*
 * Drains queued touch events, running node callbacks as it goes. Call it
 * from the context that owns the state the callbacks change. Returns true
 * if any callback ran, i.e. the UI state may have changed.
 *
 * A callback may call g2d_touch_flush() or g2d_touch_cancel(), e.g. after
 * navigating to a different page: anything still queued was aimed at the
 * old page and would be hit-tested against the old scenegraph, so
 * processing stops there and the rest is discarded.
 */
bool g2d_touch_process(void) {

  if (touch_in_process) return false;   /* not re-entrant */
  touch_in_process = true;

  uint32_t tail = __atomic_load_n(&touch_tail, __ATOMIC_RELAXED);

  /* Snapshot head so a busy touch stream can't starve the main loop. */
  const uint32_t head = __atomic_load_n(&touch_head, __ATOMIC_ACQUIRE);

  bool dispatched = false;

  while (tail != head) {

    const touch_event e = touch_queue[tail & TOUCH_QUEUE_MASK];

    tail++;
    __atomic_store_n(&touch_tail, tail, __ATOMIC_RELEASE);

    if (touch_dispatch(e.down, e.x, e.y)) dispatched = true;

    if (touch_flush_requested) {
      touch_flush_requested = false;
      const uint32_t now = __atomic_load_n(&touch_head, __ATOMIC_ACQUIRE);
      __atomic_store_n(&touch_tail, now, __ATOMIC_RELEASE);
      break;
    }
  }

  touch_in_process = false;

  return dispatched;
}

/* Discard anything queued and not yet processed. */
void g2d_touch_flush(void) {

  if (touch_in_process) {
    touch_flush_requested = true;   /* the drain loop will stop and discard the rest */
    return;
  }
  const uint32_t head = __atomic_load_n(&touch_head, __ATOMIC_ACQUIRE);
  __atomic_store_n(&touch_tail, head, __ATOMIC_RELEASE);
}

/*
 * As g2d_touch_flush(), and also forget which node has the current touch,
 * so a finger still down starts afresh against the next scenegraph.
 */
void g2d_touch_cancel(void) {

  touch_release_capture();
  touch_have_last = false;
  touch_last_tx = 0;
  touch_last_ty = 0;

  g2d_touch_flush();
}

uint16_t g2d_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint32_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}









