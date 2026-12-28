#pragma once
// Заставка при завантаженні: /flash/boot.gif (немає — без заставки) на чорному екрані, поки стартує система
// (від ui::begin до робочого столу). Вписується в екран (не більшою за 1:1). Виклики — під ui::Lock.
// NILKA_LITE: та сама анімація 240x135 — у самій прошивці (src/system/boot_lite.bin), /flash/boot.gif не читається.
namespace ui {
namespace splash {

constexpr const char* PATH = "/flash/boot.gif";

void show();
void wait(); // дограти цикл GIF; коротший за секунду — ще цілі цикли. Чекає — викликати БЕЗ Lock, не з LVGL-таску
void hide(); // після AppManager::start: екран заставки видаляється, коли робочий стіл уже на екрані

} // namespace splash
} // namespace ui
