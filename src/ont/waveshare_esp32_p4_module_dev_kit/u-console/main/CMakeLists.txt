idf_component_register(
  SRCS
    "../../../../onl/esp32/startup.c"
    "../../../../onl/esp32/boot.c"
    "../../../../onl/esp32/time.c"
    "../../../../onl/esp32/log-arch.c"
    "../../../../onl/esp32/gpio.c"
    "../../../../onl/esp32/user-io.c"
    "../../../../onl/esp32/random.c"
    "../../../../onl/esp32/mem.c"

    "../../../../onl/log.c"
    "../../../../onl/persistence.c"
    "../../../../onl/user-in.c"
    "../../../../onl/serial-stub.c"
    "../../../../onl/radio-stub.c"
    "../../../../onl/ipv6-stub.c"

    "../../../../onl/esp32/dsi.c"
    "../../../../onl/esp32/dsi-jd9365/dsi.c"

    "../../../../lib/lib.c"
    "../../../../lib/chunkbuf.c"
    "../../../../lib/colours.c"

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
    "../../../../ont/g2d-disp-dsi/g2d-disp.c"
    "../../../../ont/user/user-2d.c"
    "../../../../ont/user/keyboard.c"
    "../../../../ont/logic-evaluators.c"

    "../../../../ont/onx-u.c"
    "../../../../ont/esp32/onx-u.c"
    "io-evaluators.c"
    "onx.c"

  INCLUDE_DIRS
    "../../../../../include"
    "../../../../../src/onl/esp32"
    "../../../../../src/onl/esp32/dsi-jd9365"
    "../../../../../src/onn"
    "../../../../../src/onp"
    "../../../../../src/ont"
    "../../../../../src/ont/g2d-disp-dsi"

  REQUIRES
        bootloader_support
        esp_hw_support
        esp_system
        esp_mm
        esp_pm
        esp_timer
        esp_psram
        esp_lcd
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_usb_serial_jtag
        esp_driver_ppa
)

idf_build_set_property(C_COMPILE_OPTIONS "-Wno-discarded-qualifiers"   APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-pointer-sign"           APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-misleading-indentation" APPEND)

idf_build_set_property(C_COMPILE_OPTIONS "-DDO_G3D" APPEND)

set_source_files_properties(

  ../../../../ont/g2d.c
  ../../../../ont/g3d.c

  PROPERTIES COMPILE_OPTIONS "-fno-math-errno"
)













