# Своє ядро (Cardputer): перезбираючи бібліотеки, pioarduino губить налаштування компонентів, яких немає в самій ESP-IDF, -
# і TinyUSB (USB-клавіатура, флешка) мовчки зникає з прошивки, хоча його готова бібліотека на місці. Повертаємо їх із sdkconfig.orig.
import os
import sys

Import("env")

# Звичайний pio run перезібрав би ядро у спільній теці пакетів - і зачепив би збірки решти плат
if not os.environ.get("NILKA_CORE"):
    sys.stderr.write("cardputer: build it with  powershell -ExecutionPolicy Bypass -File tools/core.ps1  (docs/dev/16-cardputer.md)\n")
    env.Exit(1)

orig = os.path.join(env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs"), env.BoardConfig().get("build.mcu"), "sdkconfig.orig")
if os.path.exists(orig):  # немає - зараз збирається саме ядро (tools/iram.py)
    text = "#pragma once\n"
    with open(orig, encoding="utf-8") as f:
        for line in f:
            if line.startswith("CONFIG_TINYUSB_"):
                name, value = line.strip().split("=", 1)
                text += "#define %s %s\n" % (name, "1" if value == "y" else value)
    out = os.path.join(env.subst("$BUILD_DIR"), "core_config.h")
    if not os.path.exists(out) or open(out, encoding="utf-8").read() != text:
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    env.Append(CCFLAGS=["-include", out])
