# Своє ядро (tools/core.ps1): перезбираючи бібліотеки, pioarduino губить налаштування компонентів, яких немає в самій ESP-IDF, -
# і TinyUSB (USB-клавіатура, флешка) мовчки зникає з прошивки, хоча його готова бібліотека на місці. Повертаємо їх із sdkconfig.orig.
import os
import shutil
import sys

Import("env")

# Звичайний pio run перезібрав би ядро у спільній теці пакетів - і зачепив би збірки решти плат
if not os.environ.get("NILKA_CORE"):
    sys.stderr.write("%s: build it with  powershell -ExecutionPolicy Bypass -File tools/core.ps1 %s  (docs/dev/16-cardputer.md)\n" % ((env["PIOENV"],) * 2))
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

    # Контролер BLE у flash (CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY) - це ще й інша закрита бібліотека, без функцій із ROM. pioarduino готових
    # бібліотек не копіює: bt.c зібрано по-новому, контролер лишається старий, і BLE не стартує (esp_bt_controller_init -11).
    # Кладемо під тим самим ім'ям (його знає sections.ld) у теку, яку лінкер бачить першою
    with open(os.path.join(env.subst("$PROJECT_DIR"), env.GetProjectOption("custom_sdkconfig").strip().replace("file://", "")), encoding="utf-8") as f:
        ble_in_flash = "CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY=y" in f.read().split()
    if ble_in_flash:
        mcu, folder = env.BoardConfig().get("build.mcu"), os.path.join(env.subst("$BUILD_DIR"), "ble")
        idf = os.path.join(env.PioPlatform().get_package_dir("framework-espidf"), "components", "bt", "controller", "lib_esp32c3_family")
        os.makedirs(folder, exist_ok=True)
        lib = os.path.join(folder, "libbtdm_app.a")
        if not os.path.exists(lib):
            shutil.copyfile(os.path.join(idf, mcu, "libbtdm_app_flash.a"), lib)
        rom = os.path.join(folder, mcu + ".rom.bt_funcs.ld")
        if not os.path.exists(rom):
            with open(rom, "w", encoding="ascii") as f:
                f.write("/* CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY: no controller functions from ROM */\n")
        env.Prepend(LIBPATH=[folder])
