# Platform shell: ESP32-S3 HAL + the portable app layer.
set(APP_DIR "${CMAKE_CURRENT_LIST_DIR}/../../app")

# Vendored Plotter-Z core (MIT), see app/plotter/
set(PLOTTER_SRCS
    "${APP_DIR}/plotter/common/utils.c"
    "${APP_DIR}/plotter/common/vlist.c"
    "${APP_DIR}/plotter/common/constants.c"
    "${APP_DIR}/plotter/formula-z/lexer.c"
    "${APP_DIR}/plotter/formula-z/parser.c"
    "${APP_DIR}/plotter/evaluator-z/emitter.c"
    "${APP_DIR}/plotter/evaluator-z/eval.c"
    "${APP_DIR}/plotter/evaluator-z/interval.c"
    "${APP_DIR}/plotter/interpreter-z/iz-parser.c"
    "${APP_DIR}/plotter/interpreter-z/iz-compiler.c"
    "${APP_DIR}/plotter/interpreter-z/iz-binary.c"
    "${APP_DIR}/plotter/interpreter-z/iz-vm.c"
    "${APP_DIR}/plotter/interpreter-z/iz-canvas.c"
    "${APP_DIR}/plotter/renderer-z/render.c"
    "${APP_DIR}/plotter/renderer-z/transform.c")

idf_component_register(
    SRCS "main.c" "hal_esp.c" "hal_storage.c" "touch.c" "msg/msg.c"
         "${APP_DIR}/gfx.c"
         "${APP_DIR}/sprites.c"
         "${APP_DIR}/kb.c"
         "${APP_DIR}/ui.c"
         "${APP_DIR}/calc.c"
         "${APP_DIR}/errfmt.c"
         "${APP_DIR}/g2d.c"
         "${APP_DIR}/history.c"
         "${APP_DIR}/implicit.c"
         "${APP_DIR}/iz_host.c"
         "${APP_DIR}/program.c"
         "${APP_DIR}/app_main.c"
         ${PLOTTER_SRCS}
    INCLUDE_DIRS "." "msg" "${APP_DIR}"
    REQUIRES driver esp_timer esp_lcd esp_driver_i2c esp_adc esp_driver_ledc
             esp_driver_gpio esp_driver_sdspi esp_driver_sdmmc fatfs
             spi_flash esp_app_format
)

# Upstream sources are kept byte-identical (see app/plotter/).
# They rely on C idioms that IDF's -Wextra -Werror rejects: implicit
# zero-init of trailing struct members, switches that ignore ST_NONE,
# intentional fall-through.  Downgrade just those warnings; everything
# else stays -Werror.
set_source_files_properties(${PLOTTER_SRCS} PROPERTIES COMPILE_FLAGS
    "-Wno-error=missing-field-initializers \
     -Wno-error=switch \
     -Wno-error=unused-parameter \
     -Wno-error=implicit-fallthrough")
