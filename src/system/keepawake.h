#pragma once
#include <atomic>
#include <string>

namespace ui {

// «Не гасити екран»: поки on і застосунок верхній — ні заставки, ні вимкнення екрана (screensaver). Один на скрипт:
// його тримають усі вікна, які той відкрив. who — хто просить (screensaver.get().inhibited); міняти під ui::Lock
struct KeepAwake {
    std::atomic<bool> on{false};
    std::string who;
};

} // namespace ui
