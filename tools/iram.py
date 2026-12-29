# Менше коду в IRAM. У ESP32-S3 IRAM і купа — одна SRAM: кожен кілобайт коду там — кілобайт пам'яті менше, назавжди.
# Готове ядро Arduino тримає в IRAM і те, що там не обов'язкове: у його sdkconfig ці драйвери не *_ISR_IRAM_SAFE / *_CACHE_SAFE, тож
# на час запису flash їхні переривання й так чекають. Перезбирати ядро не треба: беремо його ж sections.ld і переносимо бібліотеки в
# .flash.text; наш файл лінкер знаходить першим (LIBPATH). I2S (CONFIG_I2S_ISR_IRAM_SAFE=y), GDMA, SPI, flash, FreeRTOS — не чіпати.
import os
import re

Import("env")

LIBS = [
    "libesp_new_jpeg.a",  # 6,3 КБ: звичайний код, просто швидший з IRAM
    # 4,2 КБ: CONFIG_ESP_PHY_IRAM_OPT — лише швидкодія. Крім phy_i2c.o: нею (через таблицю в ROM) esp_restart_noos сповільнює процесор, коли
    # кеш уже вимкнено; у flash кожен перезапуск зависав на 1 с, і чип піднімав сторожовий таймер («previous run crashed»)
    "libphy.a:phy_[!i]*",
    "libphy.a:phy_init.*",
    "libesp_driver_rmt.a",  # 3,1 КБ
    "libesp_ringbuf.a",   # 2,4 КБ: *FromISR кличуть лише драйвери, чиї переривання не IRAM-safe
    "libesp_driver_i2c.a",  # 0,7 КБ
    "libesp_hal_ledc.a",  # 0,4 КБ
    "libesp_hal_mspi.a:spi_flash_hal_gpspi.*",  # ~2 КБ: зовнішня мікросхема flash на SPI2/3 — у нас такої немає
    "libheap.a",          # 6,5 КБ: як CONFIG_HEAP_PLACE_FUNCTION_INTO_FLASH; переривання, що працюють без кешу (I2S, GDMA), купи не чіпають
    "libesp_driver_dma.a:gdma_link.*",  # ~1 КБ: списки DMA складають таски, не переривання
    "libspi_flash.a:spi_flash_chip_mxic_opi.*",  # ~1,7 КБ разом: восьмилінійна flash — у наших плат лише чотирилінійна
    "libspi_flash.a:spi_flash_oct_flash_init.*",
]


def make():
    board = env.BoardConfig()
    kind = board.get("build.arduino.memory_type", board.get("build.flash_mode", "dio") + "_qspi")
    libs = env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs")
    with open(os.path.join(libs, board.get("build.mcu"), kind, "sections.ld"), encoding="utf-8") as f:
        text = f.read()
    start, end = text.index("  .iram0.text :"), text.index("  .dram0.dummy")
    flash = text.index("  .flash.text :")
    if not start < end < flash or text.count(" *(.iram1 .iram1.*)") != 1:
        print("iram.py: sections.ld ядра змінився — перевірити tools/iram.py")
        env.Exit(1)
    iram, rest = text[start:end], text[end:]
    skip = " ".join("*" + lib for lib in LIBS)
    iram = iram.replace(" *(.iram1 .iram1.*)", f" *(EXCLUDE_FILE({skip}) .iram1 EXCLUDE_FILE({skip}) .iram1.*)")
    for lib in LIBS:
        iram = re.sub(r"\n \*" + re.escape(lib) + (r"\(" if ":" in lib else ":") + r"[^\n]*", "", iram)
    mine = "".join(f"\n *{lib}{'' if ':' in lib else ':'}(.iram1 .iram1.* .literal .literal.* .text .text.*)" for lib in LIBS)
    rest = rest.replace("    _text_start = ABSOLUTE(.);\n", "    _text_start = ABSOLUTE(.);\n" + mine + "\n", 1)
    if mine not in rest:
        print("iram.py: у sections.ld немає початку .flash.text")
        env.Exit(1)
    text = text[:start] + iram + rest
    out = os.path.join(env.subst("$BUILD_DIR"), "ld", "sections.ld")
    if not os.path.exists(out) or open(out, encoding="utf-8").read() != text:
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    env.Prepend(LIBPATH=[os.path.dirname(out)])
    env.Depends("$BUILD_DIR/${PROGNAME}.elf", out)


# Своє ядро (custom_sdkconfig, tools/core.ps1): спершу pioarduino збирає бібліотеки IDF зі своїм sections.ld - наш, зі старого шаблону,
# йому завадив би. sdkconfig.orig з'являється, коли зібране вже лягло в пакет: далі - звичайна збірка поверх нього
def building_core():
    if not env.GetProjectOption("custom_sdkconfig", ""):
        return False
    libs = env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs")
    return not os.path.exists(os.path.join(libs, env.BoardConfig().get("build.mcu"), "sdkconfig.orig"))


if not building_core():
    make()
