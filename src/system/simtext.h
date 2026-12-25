#pragma once
// Лише симулятор: текст об'єкта, що малює себе сам (не lv_label), — для автотестів (ui.cpp screenText).
// text має жити, доки не викликано simText(o, nullptr) чи об'єкт не видалено.
#ifdef NILKA_SIM
#include <lvgl.h>

#include <string>

namespace ui {

constexpr lv_obj_flag_t SIM_COPY_FLAG = LV_OBJ_FLAG_USER_4;
constexpr lv_obj_flag_t SIM_SELECTED_FLAG = LV_OBJ_FLAG_USER_3; // вибраний пункт меню

inline void simText(lv_obj_t* o, std::string* text) {
    if (!o)
        return;
    lv_obj_set_user_data(o, text);
    lv_obj_set_flag(o, SIM_COPY_FLAG, text != nullptr);
}

} // namespace ui
#endif
