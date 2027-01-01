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
    "../../../../onl/esp32/database-storage-flash.c"

    "../../../../onl/log.c"
    "../../../../onl/user-in.c"
    "../../../../onl/serial-stub.c"
    "../../../../onl/radio-stub.c"
    "../../../../onl/ipv6-stub.c"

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
    "../../../../ont/user/user-2d-change.c"
    "../../../../ont/user/user-2d-para-edit.c"
    "../../../../ont/user/responses.c"

    "../../../../tests/test-value.c"
    "../../../../tests/test-list.c"
    "../../../../tests/test-properties.c"
    "../../../../tests/test-database.c"
    "../../../../tests/database-storage-test.c"
    "../../../../tests/test-chunkbuf.c"
    "../../../../tests/test-onn.c"
    "../../../../tests/test-helpers.c"
    "../../../../tests/test-rules.c"
    "../../../../tests/test-para-editor.c"
    "../../../../tests/test-ui-state.c"
    "../../../../tests/test-colours.c"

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
)

target_link_libraries(${COMPONENT_LIB} INTERFACE "-u database_storage_flash")

idf_build_set_property(C_COMPILE_OPTIONS "-Wno-discarded-qualifiers"   APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-pointer-sign"           APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-misleading-indentation" APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Wno-unused-function"        APPEND)


























