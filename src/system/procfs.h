#pragma once
// Віртуальні файли (як у Linux):
//   /proc: version uptime meminfo cpuinfo mounts tasks processes wifi battery, sys/kernel/hostname (rw)
//   /sys/class: backlight/lcd/{brightness (rw), max_brightness}, power_supply/battery/{present capacity voltage_now status},
//     power_supply/usb/online, net/wlan0/{address operstate}, sound/volume (rw), vibro/{enable (rw), pulse (w: "мс [сила]")},
//     tty/ttyS2/baud (rw)
//   /dev: zero, random, urandom, ttyS2 (UART плати: запис — у порт, читання — що прийшло, кінець після 2 с тиші)
namespace procfs {
void begin();
}
