# nilka — ПК-симулятор (Windows, MSVC). Той самий код ui/input/застосунків, що й на залізі;
# апаратний шар — lib/nilka/src/sim/sim_win32.cpp (Win32 GDI, без залежностей).
#
#   powershell -File sim/run.ps1 knob     # або lilka
#
# LVGL береться з .pio/libdeps (спершу хоча б раз `pio run -e knob`), або -DLVGL_DIR=...
cmake_minimum_required(VERSION 3.20)
project(nilka_sim C CXX)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(LVGL_DIR "${ROOT}/.pio/libdeps/knob/lvgl" CACHE PATH "LVGL 9.2 sources")
if(NOT EXISTS "${LVGL_DIR}/lvgl.h")
    message(FATAL_ERROR "LVGL не знайдено в ${LVGL_DIR}. Зберіть спершу `pio run -e knob` або задайте -DLVGL_DIR=...")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # /utf-8 — у коді українські рядки; /MP — паралельна компіляція
    add_compile_options(/utf-8 /MP /W3 /wd4244 /wd4267 /wd4305 /wd4996)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# --- LVGL (спільна для обох профілів: lv_conf.h один)
file(GLOB_RECURSE LVGL_SOURCES CONFIGURE_DEPENDS "${LVGL_DIR}/src/*.c")
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl PUBLIC "${LVGL_DIR}" "${ROOT}/include")
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

# --- nilka + застосунки
file(GLOB NILKA_SOURCES CONFIGURE_DEPENDS "${ROOT}/lib/nilka/src/*.cpp" "${ROOT}/lib/nilka/src/sim/*.cpp")
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS "${ROOT}/src/*.cpp")

function(nilka_sim target board)
    add_executable(${target} ${NILKA_SOURCES} ${APP_SOURCES})
    target_include_directories(${target} PRIVATE "${ROOT}/lib/nilka/src" "${ROOT}/src")
    target_compile_definitions(${target} PRIVATE NILKA_SIM ${board})
    target_link_libraries(${target} PRIVATE lvgl user32 gdi32 ws2_32)
endfunction()

nilka_sim(nilka_sim_knob NILKA_BOARD_KNOB)
nilka_sim(nilka_sim_lilka NILKA_BOARD_LILKA_V2)
