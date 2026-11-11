
#include <sdkconfig.h>

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/ppa.h>

#include <soc/gpio_struct.h>
#include <soc/soc_caps.h>

#include <esp_ldo_regulator.h>
#include <hal/gpio_ll.h>

#include <esp_log.h>
#include <esp_memory_utils.h>
#include <esp_pm.h>
#include <esp_private/esp_clk_tree_common.h>
#include <esp_private/periph_ctrl.h>
#include <esp_private/startup_internal.h>
#include <esp_psram.h>

#include <esp_attr.h>
#include <esp_bit_defs.h>
#include <esp_check.h>
#include <esp_clk_tree.h>
#include <esp_heap_caps.h>
#include <esp_heap_caps_init.h>
#include <esp_intr_alloc.h>

#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_interface.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_io_interface.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_touch.h>

#include <onx/dsi.h>
#include <onx/log.h>
#include <onx/time.h>
#include <onx/user-in.h>

//---------------------------------------------------

#define NO_LOG_STRIP_STATS // DO_LOG_STRIP_STATS

//---------------------------------------------------

// Call down to dsi-xxx/dsi.c init function
esp_err_t display_init(esp_lcd_panel_handle_t *out_panel, esp_lcd_touch_handle_t *out_touch);

//---------------------------------------------------

static volatile bool dma_done = false;

IRAM_ATTR bool dma_done_cb(esp_lcd_panel_handle_t panel,
                           esp_lcd_dpi_panel_event_data_t *edata,
                           void *user_ctx){
  dma_done = true;
  return false;
}

static volatile uint32_t refresh_count;    // bumped once per completed display refresh

IRAM_ATTR bool dma_vsyn_cb(esp_lcd_panel_handle_t panel,
                           esp_lcd_dpi_panel_event_data_t *edata,
                           void *user_ctx){
  refresh_count++;
  return false;
}

//---------------------------------------------------

static esp_lcd_panel_handle_t panel;
static esp_lcd_touch_handle_t touch;

static ppa_client_handle_t    ppa_client;

static uint8_t*  fbs[2];
static int       front = 0;
static uint32_t  flip_refresh_mark;
static bool      flip_pending = false; // flipped, but the old front may still be scanned

static ppa_srm_rotation_angle_t rot = PPA_SRM_ROTATION_ANGLE_270;

static volatile bool ppa_done = true;
static bool IRAM_ATTR ppa_done_cb(ppa_client_handle_t c, ppa_event_data_t *e, void *u){
  ppa_done = true;
  return false;
}

#define BPP                 3
#define DSI_PPA_TIMEOUT_US  5000

static bool ppa_ready = false;

static void ppa_init(){

  void *p0 = 0, *p1 = 0;
  esp_lcd_dpi_panel_get_frame_buffer(panel, 2, &p0, &p1);
  fbs[0] = p0;
  fbs[1] = p1;

  ppa_client_config_t cc = {
    .oper_type = PPA_OPERATION_SRM,
    .max_pending_trans_num = 1,
  };
  ppa_register_client(&cc, &ppa_client);
  ppa_event_callbacks_t cbs = { .on_trans_done = ppa_done_cb };

  esp_err_t err = ppa_client_register_event_callbacks(ppa_client, &cbs);

  ppa_ready = !!fbs[0] && (err == ESP_OK);
}

void dsi_init(){
  display_init(&panel, &touch);
  ppa_init();
}

void dsi_set_rotation(uint16_t r){
  if(r== 90) rot = PPA_SRM_ROTATION_ANGLE_90;
  if(r==270) rot = PPA_SRM_ROTATION_ANGLE_270;
}

static void rotate_touch_point(uint16_t* x, uint16_t* y){

  int tx = *x, ty = *y;

  if(tx > SCREEN_HEIGHT - 1) tx = SCREEN_HEIGHT - 1;   // 719
  if(ty > SCREEN_WIDTH  - 1) ty = SCREEN_WIDTH  - 1;   // 1279

  int sx, sy;
  if(rot == PPA_SRM_ROTATION_ANGLE_90) {
    sx = (SCREEN_WIDTH  - 1 - ty) / 2;
    sy = tx / 2;
  } else { // PPA_SRM_ROTATION_ANGLE_270
    sx = ty / 2;
    sy = (SCREEN_HEIGHT - 1 - tx) / 2;
  }

  *x = sx;   // 0..639
  *y = sy;   // 0..359
}

__attribute__((weak))
bool dsi_touch_ready(void){
  static uint64_t next_us = 0;
  uint64_t now = time_us();
; if(now < next_us) return false;
  next_us = now + 10000;
  return true;
}

void dsi_loop(){

  if(!dsi_touch_ready()) return;

  uint16_t x[5];
  uint16_t y[5];
  uint16_t s[5];
  uint8_t  n = 0;

  touch->read_data(touch);

  bool touched = touch->get_xy(touch, x,y,s, &n, 5);

  for(uint8_t i=0; i<5; i++) rotate_touch_point(&x[i], &y[i]);

  if(touched) user_in_touch_event_n(x,y,n);
  else        user_in_touch_event_n(0,0,0);
}

static bool ppa_wait_idle(void){
  for(uint32_t t = 0; t < DSI_PPA_TIMEOUT_US && !ppa_done; t++) time_delay_us(1);
  return ppa_done;
}

void dsi_wait_idle(){
  if(!ppa_wait_idle()) log_write("PPA wait timeout");
}

static void wait_scanout_switch(void){
  if(!flip_pending) return;
  uint32_t t = 0;
  while(refresh_count == flip_refresh_mark && t < 40000){ time_delay_us(1); t++; }
  if(refresh_count == flip_refresh_mark) log_write("no refresh_done after flip");
  flip_pending = false;
}

void dsi_draw_strip(void* buf, uint16_t y, uint16_t h){

  if(!panel || !ppa_ready) return;

  if(!ppa_wait_idle()){ log_write("PPA wait timeout, dropping strip"); return; }
  wait_scanout_switch();

  uint8_t* back = fbs[1 - front];

  int out_x = (rot == PPA_SRM_ROTATION_ANGLE_90)?
                             (y * 2):
                             (((SCREEN_HEIGHT/2) - y - h) * 2);

  ppa_srm_oper_config_t op = {
    .in  = {
      .buffer = buf,
      .pic_w = (SCREEN_WIDTH/2),
      .pic_h = h,
      .block_w = (SCREEN_WIDTH/2),
      .block_h = h,
      .block_offset_x = 0,
      .block_offset_y = 0,
      .srm_cm = PPA_SRM_COLOR_MODE_RGB888
    },
    .out = {
      .buffer = back,
      .buffer_size = SCREEN_HEIGHT * SCREEN_WIDTH * BPP,
      .pic_w = SCREEN_HEIGHT,
      .pic_h = SCREEN_WIDTH,
      .block_offset_x = out_x,
      .block_offset_y = 0,
      .srm_cm = PPA_SRM_COLOR_MODE_RGB888
    },
    .rotation_angle = rot,
    .scale_x = 2,
    .scale_y = 2,
    .mode = PPA_TRANS_MODE_NON_BLOCKING,
    .user_data = NULL,
  };

#ifdef DO_LOG_STRIP_STATS
  uint64_t s=time_us();
#endif

  ppa_done = false;
  esp_err_t err = ppa_do_scale_rotate_mirror(ppa_client, &op);
  if(err != ESP_OK){
    ppa_done = true;    // otherwise the next call would wait for a completion that never comes
    log_write("PPA SRM failed: %s", esp_err_to_name(err));
    return;
  }

  // last strip of the frame: let it finish, then show the finished buffer
  if(y + h >= (SCREEN_HEIGHT/2)){
    if(!ppa_wait_idle()) log_write("PPA wait timeout at frame end");
    flip_refresh_mark = refresh_count;             // set before the flip so we can't miss a refresh
    esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_HEIGHT, SCREEN_WIDTH, back);   // fb address => switch
    front = 1 - front;
    flip_pending = true;
  }

#ifdef DO_LOG_STRIP_STATS
  uint64_t e=time_us();
  printf("SRM+wait=%lld\n----------\n", (e-s));
#endif
}

void dsi_draw_bitmap(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint32_t wait_for_us){
  if(!panel) return;
  dma_done=false;
  esp_lcd_panel_draw_bitmap(panel, x, y, x+w, y+h, buf);
  if(wait_for_us) for(uint32_t t=0; t< wait_for_us && !dma_done; t++) time_delay_us(1);
  dma_done=false;
}

uint8_t* dsi_get_fb(uint8_t i){
  uint8_t* fbs[2];
  esp_lcd_dpi_panel_get_frame_buffer(panel, 2, (void**)&fbs[0], (void**)&fbs[1]);
  return fbs[i];
}

