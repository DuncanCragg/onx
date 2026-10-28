
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>

#include <font57.h>

#ifdef ESP_PLATFORM        // REVISIT
#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h> // esp!!!
#endif

#include <onx/log.h>
#include <onx/mem.h>

#include <mathlib.h>

#if defined(__has_include)
#if __has_include("esp_attr.h")
#include "esp_attr.h"
#endif
#endif

#ifndef IRAM_ATTR
#define IRAM_ATTR
#define DMA_ATTR
#endif

#ifdef ESP_PLATFORM        // REVISIT
#include <esp_heap_caps.h>
#endif

#include <g2d.h>
#include <g2d-disp.h>

// ------------


#ifdef ESP_PLATFORM        // REVISIT
#define G2D_BUF_SIZE_PSRAM  (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)
#define G2D_BUF_SIZE_SRAM   (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)
#else
#define G2D_BUF_SIZE_SRAM   (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_DIRECT)
#endif

;        uint8_t* g2d_buf_psram = 0;
DMA_ATTR uint8_t  g2d_buf_sram[G2D_BUF_SIZE_SRAM + 4] __attribute__((aligned(64)));

bool g2d_buf_use_sram = true;

#define CACHE_ALIGNMENT 64u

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

  uint8_t parent;
  uint8_t type;

  uint16_t colour;
  uint8_t text_size;
  uint8_t text_length;
  uint16_t text_offset;

} g2d_node;


/* Node IDs 1..255; zero means failure/no node. */
static g2d_node scenegraph[256];

static volatile uint8_t next_node = 1;

/*
 * Text is copied into this arena because g2d_node_text() receives
 * a temporary formatted string. Nodes store offsets into the arena.
 * The arena is reset whenever a new root is created.
 */
static char text_pool[G2D_TEXT_POOL_SIZE];
static size_t text_pool_used = 0;

static volatile bool event_pending = false;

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
  return next_node ? (uint16_t)(next_node - 1u) : 255u;
}

static uint8_t* line_cache = 0;
static int16_t  last_y = -1;

void g2d_init() {

  g2d_disp_init();

#ifdef ESP_PLATFORM
  uint32_t alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);

  g2d_buf_psram = heap_caps_aligned_calloc(alignment, 1, G2D_BUF_SIZE_PSRAM,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if(!g2d_buf_psram) log_write("couldn't alloc g2d_buf_psram of %d\n", G2D_BUF_SIZE_PSRAM);

  line_cache = heap_caps_aligned_calloc(CACHE_ALIGNMENT, 1, G2D_WIDTH * G2D_BPP_SAMPLED,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
  line_cache = mem_alloc(G2D_WIDTH * G2D_BPP_DIRECT);
#endif
}

void g2d_loop(){
  g2d_disp_loop();
}

/*
 * Internal allocator shared by containers and drawable nodes.
 * Coordinates are relative to the parent's top-left.
 * Stored coordinates and clipping rectangles are absolute.
 */
static uint8_t node_allocate(
  uint8_t parent_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  g2d_node_ev cb,
  uint16_t cb_control,
  uint16_t cb_data,
  g2d_node_type type
) {
  if (parent_id == 0) {
    /* Starting a new tree invalidates its previous node contents. */
    next_node = 1;
    text_pool_used = 0;
  }

  if (next_node == 0)
    return 0;

  int32_t parent_xtl = 0;
  int32_t parent_ytl = 0;

  int32_t parent_clip_xtl = 0;
  int32_t parent_clip_ytl = 0;
  int32_t parent_clip_xbr = 32000;
  int32_t parent_clip_ybr = 32000;

  if (parent_id != 0) {
    if (parent_id >= next_node)
      return 0;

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

  if (clip_xtl >= clip_xbr || clip_ytl >= clip_ybr)
    return 0;

  const uint8_t id = next_node;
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
  node->text_size = 0;
  node->text_length = 0;
  node->text_offset = 0;

  next_node = (id == 255) ? 0 : (uint8_t)(id + 1u);

  return id;
}


uint8_t g2d_node_create(
  uint8_t parent_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  g2d_node_ev cb,
  uint16_t cb_control,
  uint16_t cb_data
) {
  return node_allocate(
    parent_id, x, y, w, h,
    cb, cb_control, cb_data,
    G2D_NODE_CONTAINER
  );
}


void g2d_node_rectangle(
  uint8_t node_id,
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  uint16_t colour
) {
  if (node_id == 0)
    return;

  const uint8_t id = node_allocate(
    node_id, x, y, w, h,
    NULL, 0, 0,
    G2D_NODE_RECTANGLE
  );

  if (id == 0)
    return;

  scenegraph[id].colour = colour;
}


void g2d_node_text(
  uint8_t node_id,
  int16_t x,
  int16_t y,
  uint16_t colour,
  uint8_t size,
  char *fmt,
  ...
) {
  if (node_id == 0 || fmt == NULL || size == 0)
    return;

  char text[128];

  va_list args;
  va_start(args, fmt);
  const int format_result = vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);

  if (format_result < 0)
    return;

  text[sizeof(text) - 1] = '\0';

  const size_t length = strlen(text);

  if (length == 0 || length > 127)
    return;

  if (length + 1 > G2D_TEXT_POOL_SIZE - text_pool_used)
    return;

  const uint32_t width = (uint32_t)length * 6u * size;
  const uint32_t height = (uint32_t)8u * size;

  if (width > 65535u || height > 65535u)
    return;

  const uint8_t id = node_allocate(
    node_id,
    x,
    y,
    (uint16_t)width,
    (uint16_t)height,
    NULL, 0, 0,
    G2D_NODE_TEXT
  );

  if (id == 0)
    return;

  g2d_node *node = &scenegraph[id];

  node->colour = colour;
  node->text_size = size;
  node->text_length = (uint8_t)length;
  node->text_offset = (uint16_t)text_pool_used;

  memcpy(&text_pool[text_pool_used], text, length + 1);
  text_pool_used += length + 1;
}

void g2d_render(bool g2d_to_display){
#ifdef ESP_PLATFORM
  g2d_buf_use_sram = g2d_to_display;
#else
  g2d_buf_use_sram = true;
#endif
  g2d_disp_render(g2d_to_display);
}

void g2d_display(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h){
  g2d_disp_display(buf, x,y, w,h);
}

void IRAM_ATTR g2d_render_rows(uint16_t first_y, uint16_t rows, uint8_t bpp) {

  if (rows == 0 || first_y >= G2D_HEIGHT) return;

  if (rows > (uint16_t)(G2D_HEIGHT - first_y))
      rows = (uint16_t)(G2D_HEIGHT - first_y);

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

    if ((uint32_t)clip_ybr > chunk_ybr)
      clip_ybr = (uint16_t)chunk_ybr;

    if (clip_xtl >= clip_xbr || clip_ytl >= clip_ybr)
      continue;

    switch ((g2d_node_type)node->type) {
    case G2D_NODE_RECTANGLE:
      /*
       * Draw only the part of this rectangle that intersects
       * the current chunk.
       */
      g2d_disp_rectangle(
        first_y, rows, bpp,
        clip_xtl,
        clip_ytl,
        clip_xbr,
        clip_ybr,
        node->colour
      );
      break;

    case G2D_NODE_TEXT:
      if (node->text_length != 0) {
        /*
         * Preserve the text's original screen position, but constrain
         * its drawing clip to this chunk.
         */
        g2d_disp_text(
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

bool g2d_scene_sample(uint16_t x, uint16_t y, uint8_t* r, uint8_t* g, uint8_t* b) {

  if(x >= G2D_WIDTH || y >= G2D_HEIGHT) return false;

  // do buf pointer selection once not every pixel: always the same one per platform
  static char* g2d_buf_p = 0;
  if(!g2d_buf_p) g2d_buf_p = g2d_buf;

  uint32_t p = (y * G2D_WIDTH + x) * G2D_BPP_SAMPLED;

  uint16_t l = g2d_buf_p[p + 0];
  uint16_t h = g2d_buf_p[p + 1];

  uint16_t colour = G2D_8_TO_16(h,l);

  *b = RGB565_TO_B(colour);
  *g = RGB565_TO_G(colour);
  *r = RGB565_TO_R(colour);

  return true;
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

uint16_t g2d_node_width(uint8_t node_id) {
  if(node_id == 0) return 0;
  return (uint16_t)(scenegraph[node_id].xbr - scenegraph[node_id].xtl);
}

uint16_t g2d_node_height(uint8_t node_id) {
  if (node_id == 0) return 0;
  return (uint16_t)(scenegraph[node_id].ybr - scenegraph[node_id].ytl);
}

/* ------------ Hit testing and events ------------ */

static bool is_inside(uint8_t n, int16_t x, int16_t y) {

  const g2d_node *node = &scenegraph[n];

  if (x < node->clip_xtl || x >= node->clip_xbr) return false;
  if (y < node->clip_ytl || y >= node->clip_ybr) return false;

  return true;
}


void g2d_touch_event(bool down, uint16_t tx, uint16_t ty)
{
  static uint16_t last_tx = 0;
  static uint16_t last_ty = 0;

  int16_t dx = 0;
  int16_t dy = 0;

  if (down) {
    if (last_tx + last_ty) {
      dx = (int16_t)((int32_t)tx - last_tx);
      dy = (int16_t)((int32_t)ty - last_ty);
    }

    last_tx = tx;
    last_ty = ty;
  } else {
    last_tx = 0;
    last_ty = 0;
  }

  static uint8_t cb_node = 0;
  static g2d_node_ev drag_cb = NULL;
  static uint16_t drag_cb_control = 0;
  static uint16_t drag_cb_data = 0;

  if (down && cb_node == 0) {
    const uint16_t last = last_node_id();

    for (uint16_t nn = last; nn > 0 && cb_node == 0; --nn) {
      const uint8_t n = (uint8_t)nn;

      if (!is_inside(n, (int16_t)tx, (int16_t)ty))
        continue;

      cb_node = n;

      while (cb_node && scenegraph[cb_node].cb == NULL)
        cb_node = scenegraph[cb_node].parent;
    }
  }

  if (cb_node) {
    if (drag_cb == NULL) {
      drag_cb = scenegraph[cb_node].cb;
      drag_cb_control = scenegraph[cb_node].cb_control;
      drag_cb_data = scenegraph[cb_node].cb_data;
    }

    drag_cb(
      down, dx, dy,
      drag_cb_control,
      drag_cb_data
    );

    event_pending = true;
  }

  if (!down) {
    cb_node = 0;
    drag_cb = NULL;
    drag_cb_control = 0;
    drag_cb_data = 0;
  }
}


bool g2d_pending(void) {
  if(!event_pending) return false;
  event_pending = false;
  return true;
}

uint16_t g2d_text_width(char* text, uint8_t size){
  return g2d_disp_text_width(text, size);
}









