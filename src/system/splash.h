#pragma once
// Заставка при завантаженні: /flash/boot.gif (немає — без заставки) на чорному екрані, поки стартує система
// (від ui::begin до лаунчера). Вписується в екран (не більше ніж удвічі). Виклики — під ui::Lock.
namespace ui {
namespace splash {

constexpr const char* PATH = "/flash/boot.gif";

void show();
void hide(); // після AppManager::start: екран заставки видаляється, коли лаунчер уже на екрані

} // namespace splash
} // namespace ui
