
#include "user-2d-internal.h"

typedef void (*draw_fn)(char* path, uint8_t g2d_node);

typedef struct {
  char*   is;
  draw_fn draw;
} draw_entry;

// Order matters: first matching "is" wins, as in the old if/else chain.
// Anything unmatched falls through to draw_raw.

static const draw_entry draw_table[] = {
  { "list",   draw_list   },
  { "watch",  draw_watch  },
  { "text",   draw_notes  },
  { "about",  draw_about  },
  { "button", draw_button },
  { "light",  draw_light  },
  { "bcs",    draw_bcs    },
  { "device", draw_device },
};

#define NUM_DRAW_ENTRIES (sizeof(draw_table) / sizeof(draw_table[0]))

void draw_by_type(char* path, uint8_t g2d_node) {

  for(size_t i=0; i<NUM_DRAW_ENTRIES; i++){
    if(object_pathpair_contains(user, path, "is", draw_table[i].is)){
      draw_table[i].draw(path, g2d_node);
      return;
    }
  }
  draw_raw(path, g2d_node);
}
