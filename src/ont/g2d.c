
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>

#include <font57.h>

#include <onx/log.h>

#include <mathlib.h>
#include <g2d.h>
#include <g2d-internal.h>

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

  uint8_t parent;
  uint8_t type;

  uint16_t colour;
  uint8_t text_size;
  uint8_t text_length;
  uint16_t text_offset;

} g2d_node;


/* Node IDs remain 1..255; zero means failure/no node. */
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


static int32_t g2d_min_i32(int32_t a, int32_t b)
{
  return a < b ? a : b;
}

static int32_t g2d_max_i32(int32_t a, int32_t b)
{
  return a > b ? a : b;
}


static uint16_t g2d_last_node_id(void)
{
  return next_node ? (uint16_t)(next_node - 1u) : 255u;
}


/*
 * Internal allocator shared by containers and drawable nodes.
 * Coordinates are relative to the parent's top-left.
 * Stored coordinates and clipping rectangles are absolute.
 */
static uint8_t g2d_node_allocate(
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
    g2d_max_i32(parent_clip_xtl, g2d_max_i32(xtl, 0));

  const int32_t clip_ytl =
    g2d_max_i32(parent_clip_ytl, g2d_max_i32(ytl, 0));

  const int32_t clip_xbr =
    g2d_min_i32(parent_clip_xbr, g2d_max_i32(xbr, 0));

  const int32_t clip_ybr =
    g2d_min_i32(parent_clip_ybr, g2d_max_i32(ybr, 0));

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


/* ------------ Layout containers ------------ */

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
  return g2d_node_allocate(
    parent_id, x, y, w, h,
    cb, cb_control, cb_data,
    G2D_NODE_CONTAINER
  );
}


/* ------------ Deferred rectangle nodes ------------ */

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

  const uint8_t id = g2d_node_allocate(
    node_id, x, y, w, h,
    NULL, 0, 0,
    G2D_NODE_RECTANGLE
  );

  if (id == 0)
    return;

  scenegraph[id].colour = colour;
}


/* ------------ Deferred text nodes ------------ */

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

  const uint8_t id = g2d_node_allocate(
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


/* ------------ Deferred scene rasterisation ------------ */

/* ------------ Scanline-chunk scene rasterisation ------------ */

/*
 * Render a vertical slice of the deferred scene into dst.
 *
 * first_y:     Y coordinate of the first screen row in dst.
 * rows:        Number of screen rows available in dst.
 * dst:         Caller-owned RGB888 output buffer.
 * stride_bytes: Bytes between the starts of successive rows.
 *
 * The display backend must configure its pixel writer to use dst as
 * the current target before the rectangle and text functions are called.
 */
void g2d_render_rows(
  uint16_t first_y,
  uint16_t rows,
  uint8_t *dst,
  uint32_t stride_bytes
) {
  if (dst == NULL || rows == 0 || first_y >= g2d_height)
    return;

  /* Clamp the final chunk to the screen height. */
  if (rows > (uint16_t)(g2d_height - first_y))
    rows = (uint16_t)(g2d_height - first_y);

  /* This backend uses three bytes per pixel (RGB888). */
  if (stride_bytes < (uint32_t)g2d_width * 3u)
    return;

  const uint32_t chunk_ybr = (uint32_t)first_y + rows;

  /*
   * Start with a black background. Each scene node will then paint
   * over the appropriate pixels in creation order.
   */
  memset(dst, 0, (size_t)stride_bytes * rows);

  /*
   * New backend hook: configure set_pixel() and the internal drawing
   * functions to write into this slice rather than a full framebuffer.
   */
  g2d_internal_set_target(dst, first_y, rows, stride_bytes);

  const uint16_t last = g2d_last_node_id();

  for (uint16_t id = 1; id <= last; ++id) {
    const g2d_node *node = &scenegraph[id];

    /*
     * Intersect the node's existing screen clipping rectangle with
     * this chunk and the physical screen bounds.
     */
    const uint16_t clip_xtl = node->clip_xtl;
    const uint16_t clip_xbr =
      (node->clip_xbr < g2d_width) ? node->clip_xbr : g2d_width;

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
      g2d_internal_rectangle(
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
        g2d_internal_text(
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

/* ------------ UI scene sampling for 3D surfaces ------------ */

/*
 * Sample the topmost visible UI primitive at a panel-local pixel.
 *
 * x, y:
 *   Coordinates in the UI's own 2D coordinate system.
 *
 * colour:
 *   Receives the RGB565 colour if an opaque UI pixel is present.
 *
 * Returns:
 *   true  - a UI primitive covers this pixel
 *   false - the UI is transparent at this pixel
 *
 * Rectangles are opaque. Text is opaque only where a font glyph
 * has a set pixel; the spaces between glyph pixels remain transparent.
 *
 * Nodes are checked in reverse creation order so the topmost primitive
 * wins, matching the normal deferred renderer's draw ordering.
 */
bool g2d_scene_sample(
  uint16_t x,
  uint16_t y,
  uint16_t *colour
) {
  if (colour == NULL || x >= g2d_width || y >= g2d_height)
    return false;

  const uint16_t last = g2d_last_node_id();

  for (int32_t id = last; id >= 1; --id) {
    const g2d_node *node = &scenegraph[id];

    /* Ignore nodes whose clipped area does not contain this pixel. */
    if (x < node->clip_xtl || x >= node->clip_xbr ||
        y < node->clip_ytl || y >= node->clip_ybr)
      continue;

    switch ((g2d_node_type)node->type) {
      case G2D_NODE_RECTANGLE:
        *colour = node->colour;
        return true;

      case G2D_NODE_TEXT: {
        if (node->text_length == 0 || node->text_size == 0)
          break;

        const int32_t dx = (int32_t)x - node->xtl;
        const int32_t dy = (int32_t)y - node->ytl;

        if (dx < 0 || dy < 0)
          break;

        const uint32_t size = node->text_size;
        const uint32_t char_width = 6u * size;

        const uint32_t char_index =
          (uint32_t)dx / char_width;

        const uint32_t glyph_column =
          ((uint32_t)dx % char_width) / size;

        const uint32_t glyph_row =
          (uint32_t)dy / size;

        if (char_index >= node->text_length ||
            glyph_column >= 5u ||
            glyph_row >= 8u)
          break;

        unsigned char c =
          (unsigned char)text_pool[
            node->text_offset + char_index
          ];

        if (c < 32 || c >= 127)
          c = ' ';

        const uint8_t glyph_column_bits =
          font57[(uint32_t)c * 5u + glyph_column];

        if (glyph_column_bits & (1u << glyph_row)) {
          *colour = node->colour;
          return true;
        }

        /*
         * This point is within the text node, but is not a lit
         * glyph pixel. Continue searching for content behind it.
         */
        break;
      }

      case G2D_NODE_CONTAINER:
      default:
        break;
    }
  }

  return false;
}

/* ------------ Node dimensions ------------ */

uint16_t g2d_node_width(uint8_t node_id)
{
  if (node_id == 0)
    return 0;

  return (uint16_t)(
    scenegraph[node_id].xbr - scenegraph[node_id].xtl
  );
}

uint16_t g2d_node_height(uint8_t node_id)
{
  if (node_id == 0)
    return 0;

  return (uint16_t)(
    scenegraph[node_id].ybr - scenegraph[node_id].ytl
  );
}


/* ------------ Hit testing and events ------------ */

static bool is_inside(uint8_t n, int16_t x, int16_t y)
{
  const g2d_node *node = &scenegraph[n];

  /* Match the same half-open bounds used for drawing. */
  if (x < node->clip_xtl || x >= node->clip_xbr)
    return false;

  if (y < node->clip_ytl || y >= node->clip_ybr)
    return false;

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
    const uint16_t last = g2d_last_node_id();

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


bool g2d_pending(void)
{
  if (!event_pending)
    return false;

  event_pending = false;
  return true;
}

// ------------










