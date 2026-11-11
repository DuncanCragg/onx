
#include <sdkconfig.h>

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/ledc.h>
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

#include <esp_io_expander.h>
#include <esp_io_expander_pi4ioe5v6408.h>

#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_interface.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_io_interface.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_st7123.h>
#include <esp_lcd_touch_st7123.h>

#include <onx/dsi.h>
#include <onx/log.h>
#include <onx/time.h>
#include <onx/user-in.h>

#define NO_LOG_STRIP_STATS // DO_LOG_STRIP_STATS

// This ST7123 driver is Tab5-specific!

#define TAB5_I2C_NUM        I2C_NUM_0
#define TAB5_I2C_SDA        GPIO_NUM_31
#define TAB5_I2C_SCL        GPIO_NUM_32
#define TAB5_LCD_BACKLIGHT  GPIO_NUM_22
#define TAB5_TOUCH_INT      GPIO_NUM_23
#define TAB5_TOUCH_INT_NUM  (1U << 23)
#define TAB5_LCD_EN         IO_EXPANDER_PIN_NUM_4   // expander 0
#define TAB5_TOUCH_EN       IO_EXPANDER_PIN_NUM_5   // expander 0

#define TAB5_LDO_CHAN       3
#define TAB5_LDO_MV         2500
#define TAB5_LANE_MBPS      1000
#define TAB5_LEDC_CH        LEDC_CHANNEL_0          // BSP uses CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH
#define TAB5_FB_COUNT       2

#define TAB5_HSYNC_BACK_PORCH   40
#define TAB5_HSYNC_PULSE_WIDTH   2
#define TAB5_HSYNC_FRONT_PORCH  40
#define TAB5_VSYNC_BACK_PORCH    8
#define TAB5_VSYNC_PULSE_WIDTH   2
#define TAB5_VSYNC_FRONT_PORCH 220


static const st7123_lcd_init_cmd_t disp_init_data_st7123[] = {
    // {cmd, { data }, data_size, delay_ms}
    {0x60, (uint8_t[]){0x71, 0x23, 0xa2}, 3, 0},
    {0x60, (uint8_t[]){0x71, 0x23, 0xa3}, 3, 0},
    {0x60, (uint8_t[]){0x71, 0x23, 0xa4}, 3, 0},
    {0xA4, (uint8_t[]){0x31}, 1, 0},
    {0xD7, (uint8_t[]){0x10, 0x0A, 0x10, 0x2A, 0x80, 0x80}, 6, 0},
    {0x90, (uint8_t[]){0x71, 0x23, 0x5A, 0x20, 0x24, 0x09, 0x09}, 7, 0},
    {0xA3, (uint8_t[]){0x80, 0x01, 0x88, 0x30, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46, 0x00, 0x00, 0x1E, 0x5C, 0x1E, 0x80, 0x00, 0x4F, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46, 0x00, 0x00, 0x1E, 0x5C, 0x1E, 0x80, 0x00, 0x6F, 0x58, 0x00, 0x00, 0x00, 0xFF}, 40, 0},
    {0xA6, (uint8_t[]){0x03, 0x00, 0x24, 0x55, 0x36, 0x00, 0x39, 0x00, 0x6E, 0x6E, 0x91, 0xFF, 0x00, 0x24, 0x55, 0x38, 0x00, 0x37, 0x00, 0x6E, 0x6E, 0x91, 0xFF, 0x00, 0x24, 0x11, 0x00, 0x00, 0x00, 0x00, 0x6E, 0x6E, 0x91, 0xFF, 0x00, 0xEC, 0x11, 0x00, 0x03, 0x00, 0x03, 0x6E, 0x6E, 0xFF, 0xFF, 0x00, 0x08, 0x80, 0x08, 0x80, 0x06, 0x00, 0x00, 0x00, 0x00}, 55, 0},
    {0xA7, (uint8_t[]){0x19, 0x19, 0x80, 0x64, 0x40, 0x07, 0x16, 0x40, 0x00, 0x44, 0x03, 0x6E, 0x6E, 0x91, 0xFF, 0x08, 0x80, 0x64, 0x40, 0x25, 0x34, 0x40, 0x00, 0x02, 0x01, 0x6E, 0x6E, 0x91, 0xFF, 0x08, 0x80, 0x64, 0x40, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x6E, 0x6E, 0x91, 0xFF, 0x08, 0x80, 0x64, 0x40, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x6E, 0x6E, 0x84, 0xFF, 0x08, 0x80, 0x44}, 60, 0},
    {0xAC, (uint8_t[]){0x03, 0x19, 0x19, 0x18, 0x18, 0x06, 0x13, 0x13, 0x11, 0x11, 0x08, 0x08, 0x0A, 0x0A, 0x1C, 0x1C, 0x07, 0x07, 0x00, 0x00, 0x02, 0x02, 0x01, 0x19, 0x19, 0x18, 0x18, 0x06, 0x12, 0x12, 0x10, 0x10, 0x09, 0x09, 0x0B, 0x0B, 0x1C, 0x1C, 0x07, 0x07, 0x03, 0x03, 0x01, 0x01}, 44, 0},
    {0xAD, (uint8_t[]){0xF0, 0x00, 0x46, 0x00, 0x03, 0x50, 0x50, 0xFF, 0xFF, 0xF0, 0x40, 0x06, 0x01, 0x07, 0x42, 0x42, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF}, 25, 0},
    {0xAE, (uint8_t[]){0xFE, 0x3F, 0x3F, 0xFE, 0x3F, 0x3F, 0x00}, 7, 0},
    {0xB2, (uint8_t[]){0x15, 0x19, 0x05, 0x23, 0x49, 0xAF, 0x03, 0x2E, 0x5C, 0xD2, 0xFF, 0x10, 0x20, 0xFD, 0x20, 0xC0, 0x00}, 17, 0},
    {0xE8, (uint8_t[]){0x20, 0x6F, 0x04, 0x97, 0x97, 0x3E, 0x04, 0xDC, 0xDC, 0x3E, 0x06, 0xFA, 0x26, 0x3E}, 15, 0},
    {0x75, (uint8_t[]){0x03, 0x04}, 2, 0},
    {0xE7, (uint8_t[]){0x3B, 0x00, 0x00, 0x7C, 0xA1, 0x8C, 0x20, 0x1A, 0xF0, 0xB1, 0x50, 0x00, 0x50, 0xB1, 0x50, 0xB1, 0x50, 0xD8, 0x00, 0x55, 0x00, 0xB1, 0x00, 0x45, 0xC9, 0x6A, 0xFF, 0x5A, 0xD8, 0x18, 0x88, 0x15, 0xB1, 0x01, 0x01, 0x77}, 36, 0},
    {0xEA, (uint8_t[]){0x13, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x2C}, 8, 0},
    {0xB0, (uint8_t[]){0x22, 0x43, 0x11, 0x61, 0x25, 0x43, 0x43}, 7, 0},
    {0xB7, (uint8_t[]){0x00, 0x00, 0x73, 0x73}, 4, 0},
    {0xBF, (uint8_t[]){0xA6, 0xAA}, 2, 0},
    {0xA9, (uint8_t[]){0x00, 0x00, 0x73, 0xFF, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03}, 10, 0},
    {0xC8, (uint8_t[]){0x00, 0x00, 0x10, 0x1F, 0x36, 0x00, 0x5D, 0x04, 0x9D, 0x05, 0x10, 0xF2, 0x06, 0x60, 0x03, 0x11, 0xAD, 0x00, 0xEF, 0x01, 0x22, 0x2E, 0x0E, 0x74, 0x08, 0x32, 0xDC, 0x09, 0x33, 0x0F, 0xF3, 0x77, 0x0D, 0xB0, 0xDC, 0x03, 0xFF}, 37, 0},
    {0xC9, (uint8_t[]){0x00, 0x00, 0x10, 0x1F, 0x36, 0x00, 0x5D, 0x04, 0x9D, 0x05, 0x10, 0xF2, 0x06, 0x60, 0x03, 0x11, 0xAD, 0x00, 0xEF, 0x01, 0x22, 0x2E, 0x0E, 0x74, 0x08, 0x32, 0xDC, 0x09, 0x33, 0x0F, 0xF3, 0x77, 0x0D, 0xB0, 0xDC, 0x03, 0xFF}, 37, 0},
    {0x36, (uint8_t[]){0x03}, 1, 0},
    {0x11, (uint8_t[]){0x00}, 1, 120},
    {0x29, (uint8_t[]){0x00}, 1, 50},
    {0x35, (uint8_t[]){0x00}, 1, 0},
};

//---------------------------------------------------

static volatile bool dma_done = false;

IRAM_ATTR static bool dma_done_cb(esp_lcd_panel_handle_t panel,
                                  esp_lcd_dpi_panel_event_data_t *edata,
                                  void *user_ctx){
  dma_done = true;
  return false;
}

static volatile uint32_t refresh_count;    // bumped once per completed display refresh

IRAM_ATTR static bool dma_vsyn_cb(esp_lcd_panel_handle_t panel,
                                  esp_lcd_dpi_panel_event_data_t *edata,
                                  void *user_ctx){
  refresh_count++;
  return false;
}

//---------------------------------------------------

static volatile bool touch_pending = false;

static void IRAM_ATTR touch_gpio_isr(void *arg){
  uint32_t status;
  gpio_ll_get_intr_status(&GPIO, 0, &status);
  if(status & TAB5_TOUCH_INT_NUM){
    gpio_ll_clear_intr_status(&GPIO, TAB5_TOUCH_INT_NUM);
    touch_pending = true;
  }
}

static intr_handle_t touch_intr_handle;

static esp_err_t touch_irq_init(){
  return esp_intr_alloc(
    GPIO_LL_INTR_SOURCE0,
    ESP_INTR_FLAG_IRAM,
    touch_gpio_isr,
    NULL,
    &touch_intr_handle
  );
}

//---------------------------------------------------

static i2c_master_bus_handle_t i2c_bus;
static esp_io_expander_handle_t exp0;

static esp_err_t i2c_and_expander(void){

  const i2c_master_bus_config_t cfg = {
      .i2c_port = TAB5_I2C_NUM,
      .sda_io_num = TAB5_I2C_SDA,
      .scl_io_num = TAB5_I2C_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .flags.enable_internal_pullup = true,
  };
  ESP_RETURN_ON_ERROR(
    i2c_new_master_bus(&cfg, &i2c_bus),
    "ST7123", "i2c_new_master_bus error"
  );
  return esp_io_expander_new_i2c_pi4ioe5v6408(i2c_bus, ESP_IO_EXPANDER_I2C_PI4IOE5V6408_ADDRESS_LOW, &exp0);
}

static esp_err_t lcd_enable(void){
  // "enabled" = line released: input, pull-up, open-drain (copied from BSP)
  esp_err_t r = ESP_OK;
  r |= esp_io_expander_set_pullupdown( exp0, TAB5_LCD_EN, IO_EXPANDER_PULL_UP);
  r |= esp_io_expander_set_dir(        exp0, TAB5_LCD_EN, IO_EXPANDER_INPUT);
  r |= esp_io_expander_set_output_mode(exp0, TAB5_LCD_EN, IO_EXPANDER_OUTPUT_MODE_OPEN_DRAIN);
  return r;
}

static esp_err_t touch_enable(void){
  esp_err_t r = ESP_OK;
  r |= esp_io_expander_set_dir(        exp0, TAB5_TOUCH_EN, IO_EXPANDER_OUTPUT);
  r |= esp_io_expander_set_level(      exp0, TAB5_TOUCH_EN, 1);
  r |= esp_io_expander_set_output_mode(exp0, TAB5_TOUCH_EN, IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
  return r;
}

static esp_err_t backlight_init(void){
  const ledc_timer_config_t t = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .duty_resolution = LEDC_TIMER_10_BIT,
      .timer_num = LEDC_TIMER_0,
      .freq_hz = 5000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  const ledc_channel_config_t c = {
      .gpio_num = TAB5_LCD_BACKLIGHT,
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel = TAB5_LEDC_CH,
      .intr_type = LEDC_INTR_DISABLE,
      .timer_sel = LEDC_TIMER_0,
      .duty = 0,
      .hpoint = 0,
  };
  ESP_RETURN_ON_ERROR(
    ledc_timer_config(&t),
    "ST7123", "ledc timer"
  );
  return ledc_channel_config(&c);
}

esp_err_t backlight_set(int pct){
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  ESP_RETURN_ON_ERROR(
    ledc_set_duty(LEDC_LOW_SPEED_MODE, TAB5_LEDC_CH, 1023 * pct / 100),
    "ST7123", "duty"
  );
  return ledc_update_duty(LEDC_LOW_SPEED_MODE, TAB5_LEDC_CH);
}

esp_err_t display_init(esp_lcd_panel_handle_t *out_panel,
                       esp_lcd_touch_handle_t *out_touch){

  i2c_and_expander();
  lcd_enable();
  backlight_init();

  esp_ldo_channel_handle_t ldo = NULL;
  const esp_ldo_channel_config_t ldo_cfg = {
    .chan_id = TAB5_LDO_CHAN,
    .voltage_mv = TAB5_LDO_MV
  };
  esp_ldo_acquire_channel(&ldo_cfg, &ldo);

  // touch power before the panel, with the BSP's settle time
  touch_enable();
  time_delay_ms(500);

  esp_lcd_dsi_bus_handle_t dsi = NULL;
  const esp_lcd_dsi_bus_config_t bus_cfg = {
    .bus_id = 0,
    .num_data_lanes = 2,
    .phy_clk_src = 0,
    .lane_bit_rate_mbps = TAB5_LANE_MBPS,
  };
  esp_lcd_new_dsi_bus(&bus_cfg, &dsi);

  esp_lcd_panel_io_handle_t io = NULL;
  const esp_lcd_dbi_io_config_t dbi = {
    .virtual_channel = 0,
    .lcd_cmd_bits = 8,
    .lcd_param_bits = 8
  };
  esp_lcd_new_panel_io_dbi(dsi, &dbi, &io);

  const esp_lcd_dpi_panel_config_t dpi = {
    .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
    .dpi_clock_freq_mhz = 70,
    .virtual_channel = 0,
    .in_color_format = LCD_COLOR_FMT_RGB888,
    .num_fbs = TAB5_FB_COUNT,
    .video_timing = {
      .h_size = SCREEN_HEIGHT,
      .v_size = SCREEN_WIDTH,
      .hsync_back_porch  = TAB5_HSYNC_BACK_PORCH,
      .hsync_pulse_width = TAB5_HSYNC_PULSE_WIDTH,
      .hsync_front_porch = TAB5_HSYNC_FRONT_PORCH,
      .vsync_back_porch  = TAB5_VSYNC_BACK_PORCH,
      .vsync_pulse_width = TAB5_VSYNC_PULSE_WIDTH,
      .vsync_front_porch = TAB5_VSYNC_FRONT_PORCH,
    },
  };
  const st7123_vendor_config_t vendor = {
    .init_cmds = disp_init_data_st7123,
    .init_cmds_size = sizeof(disp_init_data_st7123) / sizeof(disp_init_data_st7123[0]),
    .mipi_config = {
      .dsi_bus = dsi,
      .dpi_config = &dpi
    },
  };
  const esp_lcd_panel_dev_config_t pcfg = {
    .reset_gpio_num = GPIO_NUM_NC,              // BSP_LCD_RST is NC on Tab5
    .flags.reset_active_high = 0,
    .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
    .bits_per_pixel = 24,
    .vendor_config = (void *)&vendor,
  };
  esp_lcd_panel_handle_t panel = NULL;
  esp_lcd_new_panel_st7123(io, &pcfg, &panel);

  esp_lcd_dpi_panel_event_callbacks_t cbs = {
    .on_color_trans_done = dma_done_cb,
    .on_refresh_done     = dma_vsyn_cb,
  };
  esp_lcd_dpi_panel_register_event_callbacks(panel, &cbs, 0);

  esp_lcd_panel_reset(panel);
  esp_lcd_panel_init(panel);
  esp_lcd_dpi_panel_enable_dma2d(panel);
  esp_lcd_panel_invert_color(panel, false);
  esp_lcd_panel_mirror(panel, false, false);
  esp_lcd_panel_disp_on_off(panel, true);

  *out_panel = panel;

  backlight_set(100);

  esp_lcd_panel_io_handle_t tio = NULL;
  esp_lcd_panel_io_i2c_config_t tio_cfg = ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
  tio_cfg.scl_speed_hz = 400*1000;
//tio_cfg.transaction_timeout_ms = 100;
  esp_lcd_new_panel_io_i2c(i2c_bus, &tio_cfg, &tio);
  const esp_lcd_touch_config_t tcfg = {
    .x_max = SCREEN_HEIGHT,
    .y_max = SCREEN_WIDTH,
    .rst_gpio_num = GPIO_NUM_NC,
    .int_gpio_num = TAB5_TOUCH_INT,
    .levels = {
      .reset     = 0,
      .interrupt = 0
    },
    .flags = {
      .swap_xy  = false,
      .mirror_x = false,
      .mirror_y = false
    },
  };
  esp_lcd_touch_new_i2c_st7123(tio, &tcfg, out_touch);
  gpio_pullup_en(TAB5_TOUCH_INT);

  return ESP_OK;
}

static esp_lcd_panel_handle_t panel;
static esp_lcd_touch_handle_t touch;

static ppa_client_handle_t    ppa_client;

static uint8_t*  fb;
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

static void ppa_init(){

  void *p0 = 0, *p1 = 0;
  esp_lcd_dpi_panel_get_frame_buffer(panel, 2, &p0, &p1);
  fbs[0] = p0; fbs[1] = p1;
  fb = fbs[0];   // only used as an "initialised" check now

  ppa_client_config_t cc = {
    .oper_type = PPA_OPERATION_SRM,
    .max_pending_trans_num = 1,
  };
  ppa_register_client(&cc, &ppa_client);
  ppa_event_callbacks_t cbs = { .on_trans_done = ppa_done_cb };
  ppa_client_register_event_callbacks(ppa_client, &cbs);
}

void dsi_init(){
  display_init(&panel, &touch);
  touch_irq_init();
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

void dsi_loop(){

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

  if(!panel || !fb) return;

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
  printf("ppa_done=%d SRM+wait=%lld\n----------\n", ppa_done, (e-s));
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


