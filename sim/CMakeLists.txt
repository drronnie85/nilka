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
    add_compile_options(/utf-8 /MP /W3 /wd4244 /wd4267 /wd4305 /wd4996 /Zi)
    add_link_options(/DEBUG /OPT:REF /OPT:ICF) # PDB для стека падіння (sim_win32.cpp crashFilter)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# --- LVGL (спільна для обох профілів: lv_conf.h один)
file(GLOB_RECURSE LVGL_SOURCES CONFIGURE_DEPENDS "${LVGL_DIR}/src/*.c")
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl PUBLIC "${LVGL_DIR}" "${ROOT}/include")
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

# --- Lua 5.4 (mischief/lua з .pio/libdeps). Файловий ввід/вивід у ній увімкнено лише під ARDUINO_ARCH_ESP32 —
#     визначаємо його тільки для цієї бібліотеки (код там — стандартний C).
set(LUA_DIR "${ROOT}/.pio/libdeps/knob/lua" CACHE PATH "mischief/lua sources")
if(NOT EXISTS "${LUA_DIR}/src/lua.h")
    message(FATAL_ERROR "Lua не знайдено в ${LUA_DIR}. Зберіть спершу `pio run -e knob`.")
endif()
set(LUA_FILES lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate lstring
    ltable ltm lundump lvm lzio lauxlib lbaselib ldblib liolib lmathlib loslib ltablib lstrlib lutf8lib loadlib
    lcorolib linit)
list(TRANSFORM LUA_FILES PREPEND "${LUA_DIR}/src/")
list(TRANSFORM LUA_FILES APPEND ".c")
add_library(lua STATIC ${LUA_FILES})
target_include_directories(lua PUBLIC "${LUA_DIR}/src" "${LUA_DIR}/include")
target_compile_definitions(lua PRIVATE ARDUINO_ARCH_ESP32)
if(MSVC)
    target_compile_options(lua PRIVATE /wd4244 /wd4267 /wd4334 /wd4996)
endif()

# Компілятор скриптів /rom для плат без PSRAM (tools/romfs.py)
add_executable(nilka_luac "${ROOT}/tools/luac/nilka_luac.c")
target_link_libraries(nilka_luac PRIVATE lua)

# --- nilka + застосунки
file(GLOB NILKA_SOURCES CONFIGURE_DEPENDS "${ROOT}/lib/nilka/src/*.cpp" "${ROOT}/lib/nilka/src/sim/*.cpp")
# протокол модуля розширення (extexec — лише Arduino, extcrypto — лише ESP)
list(APPEND NILKA_SOURCES "${ROOT}/lib/nilkaext/src/extlink.cpp")
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS "${ROOT}/src/*.cpp" "${ROOT}/src/*.c")

function(nilka_sim target board)
    add_executable(${target} ${NILKA_SOURCES} ${APP_SOURCES})
    target_include_directories(${target} PRIVATE "${ROOT}/lib/nilka/src" "${ROOT}/lib/nilkaext/src" "${ROOT}/src")
    target_compile_definitions(${target} PRIVATE NILKA_SIM ${board})
    target_link_libraries(${target} PRIVATE lvgl lua user32 gdi32 ws2_32 iphlpapi winmm winhttp bcrypt mfplat mfreadwrite mfuuid ole32 dbghelp)
endfunction()

nilka_sim(nilka_sim_knob NILKA_BOARD_KNOB)
nilka_sim(nilka_sim_lilka NILKA_BOARD_LILKA_V2)
nilka_sim(nilka_sim_lilka_enc NILKA_BOARD_LILKA_ENC)
nilka_sim(nilka_sim_tdeck NILKA_BOARD_TDECK)
nilka_sim(nilka_sim_cardputer NILKA_BOARD_CARDPUTER_ADV)
target_compile_definitions(nilka_sim_cardputer PRIVATE NILKA_LITE=1)
