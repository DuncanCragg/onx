idf_component_register(
  SRCS
    "../../../../onl/esp32/startup.c"
    "../../../../onl/esp32/sync-and-mem.c"
    "../../../../onl/esp32/boot.c"
    "../../../../onl/esp32/time.c"
    "../../../../onl/esp32/log-arch.c"
    "../../../../onl/esp32/gpio.c"
    "../../../../onl/esp32/user-io.c"
    "../../../../onl/esp32/random.c"
    "../../../../onl/esp32/mem.c"
    "../../../../onl/esp32/serial.c"
    "../../../../onl/esp32/database-storage-flash.c"

    "../../../../onl/log.c"
    "../../../../onl/user-in.c"
    "../../../../onl/radio-stub.c"
    "../../../../onl/ipv6-stub.c"

    "../../../../onl/esp32/dsi.c"
    "../../../../onl/esp32/dsi-st7123/dsi.c"

    "../../../../lib/lib.c"
    "../../../../lib/chunkbuf.c"
    "../../../../lib/colours.c"
    "../../../../lib/show-bytes-n-chars.c"

    "../../../../lib/database.c"

    "../../../../lib/value.c"
    "../../../../lib/list.c"
    "../../../../lib/properties.c"

    "../../../../lib/tests.c"

    "../../../../onn/onn.c"
    "../../../../onn/onn-obs.c"
    "../../../../onn/onn-txn.c"
    "../../../../onp/onp.c"
    "../../../../onp/logic-evaluators.c"
    "../../../../onr/rules.c"
    "../../../../ont/para-evaluators.c"
    "../../../../ont/para-merge.c"

    "../../../../ont/g3d.c"
    "../../../../ont/g2d.c"
    "../../../../ont/g2d-gesture.c"
    "../../../../ont/g2d-disp-dsi/g2d-disp.c"

    "../../../../ont/user/user-2d.c"
    "../../../../ont/user/user-2d-draw-bcs.c"
    "../../../../ont/user/user-2d-draw-list.c"
    "../../../../ont/user/user-2d-editor.c"
    "../../../../ont/user/user-2d-draw-text.c"
    "../../../../ont/user/user-2d-draw-para.c"
    "../../../../ont/user/user-2d-draw-message.c"
    "../../../../ont/user/user-2d-draw-document.c"
    "../../../../ont/user/user-2d-draw-chat-group.c"
    "../../../../ont/user/user-2d-draw-raw.c"
    "../../../../ont/user/user-2d-draw-small.c"
    "../../../../ont/user/user-2d-draw-watch.c"
    "../../../../ont/user/user-2d-draw.c"
    "../../../../ont/user/user-2d-change.c"
    "../../../../ont/user/user-2d-para-edit.c"
    "../../../../ont/user/user-2d-widgets.c"

    "../../../../ont/user/responses.c"
    "../../../../ont/user/keyboard.c"
    "../../../../ont/logic-evaluators.c"

    "../../../../ont/onx-u.c"
    "../../../../ont/esp32/onx-u.c"
    "../tab5-i2c.c"
    "io-evaluators.c"
    "onx.c"

  INCLUDE_DIRS
    "../../../../../include"
    "../../../../onl/esp32"
    "../../../../onl/esp32/dsi-st7123"
    "../../../../onn"
    "../../../../onp"
    "../../../../ont"
    "../../../g2d-disp-dsi"
    "../"
    "./"

  REQUIRES
        bootloader_support
        usb
        esp_hw_support
        esp_system
        esp_mm
        esp_pm
        esp_timer
        esp_psram
        esp_partition
        esp_lcd
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_ledc
        esp_driver_usb_serial_jtag
        esp_driver_ppa
)

idf_build_set_property(C_COMPILE_OPTIONS "-Wno-discarded-qualifiers"   APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-pointer-sign"           APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-misleading-indentation" APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-unused-function"        APPEND)

idf_build_set_property(C_COMPILE_OPTIONS "-DDO_G3D" APPEND)

set_source_files_properties(

  ../../../../ont/g2d.c
  ../../../../ont/g3d.c

  PROPERTIES COMPILE_OPTIONS "-fno-math-errno"
)













