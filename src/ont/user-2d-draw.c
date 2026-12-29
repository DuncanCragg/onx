
#include "user-2d-internal.h"

typedef struct {
  char*   type;     // space-separated words that must all be in "type"; !word must not be
  draw_fn draw;
} draw_entry;

// Order matters: first matching entry wins, so more specific ones go first.
// Anything unmatched falls through to draw_raw.
static const draw_entry draw_table[] = {
  { "chat group",   draw_chat_group },
  { "message list", draw_chat_group },
  { "document",     draw_document   },
  { "para list",    draw_document   },
  { "chat message", draw_message    },
  { "message",      draw_message    },
  { "list",         draw_list       },
  { "para",         draw_para       },
  { "watch",     draw_watch    },
  { "about",     draw_about    },
  { "button",    draw_button   },
  { "light",     draw_light    },
  { "bcs",       draw_bcs      },
  { "device",    draw_device   },
};

bool is_a(char* path, char* spec){

  while(*spec){

    while(*spec==' ') spec++;
    if(!*spec){
      break;
    }

    bool negate = (*spec=='!');
    if(negate){
      spec++;
    }

    char*  end = strchr(spec, ' ');
    size_t len = end? (size_t)(end-spec): strlen(spec);

    char word[32];
    if(!len || len >= sizeof word){
      return false;
    }
    memcpy(word, spec, len);
    word[len]=0;

    if(object_pathpair_contains(user(), path, "type", word) == negate){
      return false;
    }

    spec+=len;
  }
  return true;
}

#define NUM_DRAW_ENTRIES (sizeof(draw_table) / sizeof(draw_table[0]))

void draw_by_type(char* path, uint16_t g2d_node) {
  for(size_t i=0; i<NUM_DRAW_ENTRIES; i++){
    if(is_a(path, draw_table[i].type)){
      draw_table[i].draw(path, g2d_node);
      return;
    }
  }
  draw_raw(path, g2d_node);
}
