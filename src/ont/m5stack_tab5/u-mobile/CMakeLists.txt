
cmake_minimum_required(VERSION 3.5)

set(COMPONENTS
  vfs
  espressif__cmake_utilities
  espressif__esp_lcd_st7123
  espressif__esp_lcd_touch_st7123
  main
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(onx-u-mobile)

