#pragma once
// Передачі на дисплей (esp_lcd / spi_master) — лише з ядра, де ініціалізовано шину й живе її переривання.
// З іншого ядра нова передача могла стартувати, поки ISR попередньої (вона ж будить того, хто чекає) ще не вийшов
// зі spi_bus_lock_bg_exit -> panic LoadProhibited у перериванні (IDLE1). Так падало з кадрами шпалер (таск "wallpaper"
// на ядрі 0) і з lv_refr_now з тасків оболонки (знімок екрана). lcdcore::run виконує fn на ядрі дисплея: там —
// одразу, з іншого — помічником "lcd" і чекає. Лише ESP; у sim — просто fn(arg).
namespace nilka {
namespace lcdcore {

void begin(); // з таску, що ініціалізує дисплей (його ядро — ядро дисплея); до першої передачі
void run(void (*fn)(void*), void* arg);

} // namespace lcdcore
} // namespace nilka
