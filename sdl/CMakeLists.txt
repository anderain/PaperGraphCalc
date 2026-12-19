cmake_minimum_required(VERSION 3.16)
project(paper-sdl C)

# Host build (Linux / MinGW).
find_package(SDL2 REQUIRED)
add_definitions(-DSDL_MAIN_HANDLED)

set(APP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../app)

add_executable(paper-sdl
    hal_sdl.c
    ${APP_DIR}/gfx.c
    ${APP_DIR}/sprites.c
    ${APP_DIR}/kb.c
    ${APP_DIR}/ui.c
    ${APP_DIR}/calc.c
    ${APP_DIR}/errfmt.c
    ${APP_DIR}/g2d.c
    ${APP_DIR}/history.c
    ${APP_DIR}/implicit.c
    ${APP_DIR}/iz_host.c
    ${APP_DIR}/program.c
    ${APP_DIR}/app_main.c
    # Vendored Plotter-Z core (MIT), see app/plotter/
    ${APP_DIR}/plotter/common/utils.c
    ${APP_DIR}/plotter/common/vlist.c
    ${APP_DIR}/plotter/common/constants.c
    ${APP_DIR}/plotter/formula-z/lexer.c
    ${APP_DIR}/plotter/formula-z/parser.c
    ${APP_DIR}/plotter/evaluator-z/emitter.c
    ${APP_DIR}/plotter/evaluator-z/eval.c
    ${APP_DIR}/plotter/evaluator-z/interval.c
    ${APP_DIR}/plotter/interpreter-z/iz-parser.c
    ${APP_DIR}/plotter/interpreter-z/iz-compiler.c
    ${APP_DIR}/plotter/interpreter-z/iz-binary.c
    ${APP_DIR}/plotter/interpreter-z/iz-vm.c
    ${APP_DIR}/plotter/interpreter-z/iz-canvas.c
    ${APP_DIR}/plotter/renderer-z/render.c
    ${APP_DIR}/plotter/renderer-z/transform.c)

target_include_directories(paper-sdl PRIVATE
    ${APP_DIR}
    ${SDL2_INCLUDE_DIRS})
target_link_libraries(paper-sdl ${SDL2_LIBRARIES} m)
