#pragma once
// Headless — плата без екрана (NILKA_HAS_DISPLAY не задано): UI не збирається, лишаються оболонка (USB-COM,
// telnet), мережа, Lua, сервіси, пакети. Інше залізо — як у будь-якої плати, через свої NILKA_HAS_*.
// Ця — голий ESP32-S3 devkit (N16R8: 16 МБ flash, 8 МБ OPI PSRAM), на ньому більше нічого немає: ні SD, ні роз'єму
// розширення (ext — модуль по ESP-NOW, Lua serial — зі своїми пінами: serial.open(baud, rx, tx)).

#define NILKA_BOARD_NAME "headless"
#define NILKA_BOARD_TITLE "ESP32-S3 (headless)"
