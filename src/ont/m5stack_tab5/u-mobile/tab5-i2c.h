#ifndef TAB5_I2C_H
#define TAB5_I2C_H

#include <stdbool.h>

#include <driver/i2c_master.h>
#include <esp_io_expander.h>

esp_err_t tab5_i2c_init(void);

esp_err_t tab5_i2c_lcd_enable(void);
esp_err_t tab5_i2c_touch_enable(void);
esp_err_t tab5_i2c_usb_vbus(bool enable);

i2c_master_bus_handle_t  tab5_i2c_bus(void);
esp_io_expander_handle_t tab5_i2c_exp0(void);
esp_io_expander_handle_t tab5_i2c_exp1(void);

#endif
