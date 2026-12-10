#pragma once
// Статусбар поверх усіх застосунків (lv_layer_top): пам'ять, годинник, WiFi, батарея.
// Круглий екран — віджети по дузі вгорі кола (поза безпечною зоною); прямокутний — смужка HEIGHT зверху
// (AppManager зсуває під неї вміст застосунків). Повноекранні застосунки (App::setFullscreen) його ховають.
#include <stdint.h>

namespace ui {
namespace statusbar {

constexpr int32_t HEIGHT = 20; // лише прямокутний екран

void begin(); // під Lock, після lv_init
void setVisible(bool on); // під Lock
bool visible(); // під Lock

} // namespace statusbar
} // namespace ui
