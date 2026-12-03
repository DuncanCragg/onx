
#include "user-2d-internal.h"

#define BATTERY_LOW      G2D_RED
#define BATTERY_MED      G2D_YELLOW
#define BATTERY_HIGH     G2D_GREEN
#define BATTERY_CHARGING G2D_BLUE

void draw_watch(char* path, uint8_t g2d_node) {

  char* pc=object_pathpair(   user, path, "battery:percent:1");
  bool  ch=object_pathpair_is(user, path, "battery:status", "charging");
  char* ts=object_pathpair(   user, path, "watchface:clock:ts");
  char* tz=object_pathpair(   user, path, "watchface:clock:tz:2");
  bool h24=object_pathpair_is(user, path, "watchface:ampm-24hr", "24hr");

  if(!ts) return;

  char* e;

  uint64_t tsnum=strtoull(ts,&e,10);
  if(*e) return;

  uint32_t tznum=strtoul(tz?tz:"0",&e,10);
  if(*e) tznum=0;

  time_t est=(time_t)(tsnum+tznum);
  struct tm tms={0};
  localtime_r(&est, &tms);

  char g2dbuf[64];

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){
    g2d_node_rectangle(g2d_node,
                       0,0,
                       g2d_node_width(g2d_node),g2d_node_height(g2d_node),
                       G2D_YELLOW);
    strftime(g2dbuf, 64, h24? "%H:%M": "%l:%M", &tms);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "%s", g2dbuf);
    return;
  }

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

  strftime(g2dbuf, 64, h24? "%H:%M": "%l:%M", &tms);
  g2d_node_text(container_g2d_node, 10, 100, G2D_BLACK, 7, "%s", g2dbuf);

  strftime(g2dbuf, 64, "%S", &tms);
  g2d_node_text(container_g2d_node, 105, 140, G2D_GREY_1A, 1, "%s", g2dbuf);

  if(!h24){
    strftime(g2dbuf, 64, "%p", &tms);
    g2d_node_text(container_g2d_node, 180, 160, G2D_BLUE, 3, "%s", g2dbuf);
  }

  strftime(g2dbuf, 64, "%a %d %h", &tms);
  g2d_node_text(container_g2d_node, 30, 220, G2D_BLUE, 3, "%s", g2dbuf);

  int8_t pcnum=pc? (int8_t)strtol(pc,&e,10): 0;
  if(pcnum<  0) pcnum=  0;
  if(pcnum>100) pcnum=100;

  uint16_t batt_col;
  if(ch)       batt_col=BATTERY_CHARGING; else
  if(pcnum>30) batt_col=BATTERY_HIGH;     else
  if(pcnum>17) batt_col=BATTERY_MED;
  else         batt_col=BATTERY_LOW;

  g2d_node_text(container_g2d_node, 180, 15, batt_col, 2, "%d%%", pcnum);

  if(offy < 0) draw_links(path, container_g2d_node);

  } // if(container_g2d_node)

  if(offx < 0) draw_raw_offset(path, g2d_node, offx);
}
