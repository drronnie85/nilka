#pragma once
// Запас пам'яті для LVGL (lvmem.cpp)
namespace ui {
bool lvMemoryLow(); // запас витрачено
void lvMemoryReserve(); // відкласти знову (під ui::Lock)
} // namespace ui
