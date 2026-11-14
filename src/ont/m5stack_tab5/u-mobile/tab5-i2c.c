#include <esp_check.h>
#include <esp_io_expander_pi4ioe5v6408.h>

#include <tab5-i2c.h>

static const char* TAG = "tab5-i2c";

static i2c_master_bus_handle_t i2c_bus = 0;

static esp_io_expander_handle_t exp0 = 0; // 0x43
static esp_io_expander_handle_t exp1 = 0; // 0x44

/* Internal I2C bus, shared by the touch controller and both I/O expanders.
   There can only be ONE i2c_master_bus_handle_t for this port, so everything
   on it has to share the handle from tab5_i2c_bus(). */
#define TAB5_I2C_NUM        I2C_NUM_0
#define TAB5_I2C_SDA        GPIO_NUM_31
#define TAB5_I2C_SCL        GPIO_NUM_32

/* Expander 0 (PI4IOE5V6408 @ 0x43) */
#define TAB5_LCD_EN         IO_EXPANDER_PIN_NUM_4
#define TAB5_TOUCH_EN       IO_EXPANDER_PIN_NUM_5

/* Expander 1 (PI4IOE5V6408 @ 0x44) */
#define TAB5_WLAN_PWR_EN    IO_EXPANDER_PIN_NUM_0   // powers the ESP32-C6
#define TAB5_USB5V_EN       IO_EXPANDER_PIN_NUM_3   // VBUS on the USB-A socket

esp_err_t tab5_i2c_init(void){

  if(!i2c_bus){
    const i2c_master_bus_config_t cfg = {
        .i2c_port   = TAB5_I2C_NUM,
        .sda_io_num = TAB5_I2C_SDA,
        .scl_io_num = TAB5_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(
      i2c_new_master_bus(&cfg, &i2c_bus),
      TAG, "i2c_new_master_bus error"
    );
  }
  if(!exp0){
    ESP_RETURN_ON_ERROR(
      esp_io_expander_new_i2c_pi4ioe5v6408(i2c_bus, ESP_IO_EXPANDER_I2C_PI4IOE5V6408_ADDRESS_LOW, &exp0),
      TAG, "expander 0 (0x43) error"
    );
  }
  if(!exp1){
    ESP_RETURN_ON_ERROR(
      esp_io_expander_new_i2c_pi4ioe5v6408(i2c_bus, ESP_IO_EXPANDER_I2C_PI4IOE5V6408_ADDRESS_HIGH, &exp1),
      TAG, "expander 1 (0x44) error"
    );
  }
  return ESP_OK;
}

i2c_master_bus_handle_t  tab5_i2c_bus(void){  return tab5_i2c_init() == ESP_OK? i2c_bus: 0; }
esp_io_expander_handle_t tab5_i2c_exp0(void){ return tab5_i2c_init() == ESP_OK? exp0: 0; }
esp_io_expander_handle_t tab5_i2c_exp1(void){ return tab5_i2c_init() == ESP_OK? exp1: 0; }

esp_err_t tab5_i2c_lcd_enable(void){
  ESP_RETURN_ON_ERROR(tab5_i2c_init(), TAG, "init");
  // "enabled" = line released: input, pull-up, open-drain (copied from BSP)
  esp_err_t r = ESP_OK;
  r |= esp_io_expander_set_pullupdown( exp0, TAB5_LCD_EN, IO_EXPANDER_PULL_UP);
  r |= esp_io_expander_set_dir(        exp0, TAB5_LCD_EN, IO_EXPANDER_INPUT);
  r |= esp_io_expander_set_output_mode(exp0, TAB5_LCD_EN, IO_EXPANDER_OUTPUT_MODE_OPEN_DRAIN);
  return r;
}

esp_err_t tab5_i2c_touch_enable(void){
  ESP_RETURN_ON_ERROR(tab5_i2c_init(), TAG, "init");
  esp_err_t r = ESP_OK;
  r |= esp_io_expander_set_dir(        exp0, TAB5_TOUCH_EN, IO_EXPANDER_OUTPUT);
  r |= esp_io_expander_set_level(      exp0, TAB5_TOUCH_EN, 1);
  r |= esp_io_expander_set_output_mode(exp0, TAB5_TOUCH_EN, IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
  return r;
}

// USB5V_EN is P3 of expander 1; WLAN_PWR_EN (P0) and the charger bits live
// there too and are left alone: these calls only touch the one pin.
esp_err_t tab5_i2c_usb_vbus(bool enable){
  ESP_RETURN_ON_ERROR(tab5_i2c_init(), TAG, "init");
  esp_err_t r = ESP_OK;
  // level first, then make it an output, so the pin doesn't glitch
  r |= esp_io_expander_set_level(      exp1, TAB5_USB5V_EN, enable? 1: 0);
  r |= esp_io_expander_set_dir(        exp1, TAB5_USB5V_EN, IO_EXPANDER_OUTPUT);
  r |= esp_io_expander_set_output_mode(exp1, TAB5_USB5V_EN, IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
  return r;
}

