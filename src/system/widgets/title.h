#pragma once
// Заголовок екрана, адаптивний:
//   круглий      — текст дугою вгорі кола (під статусбаром), літери по дотичній; задовгий — з "..."
//   прямокутний  — смужка згори (підкладка, риска кольору теми знизу); у flex-колонці — першим дочірнім
//
//   title = std::make_unique<ui::Title>(screen());
//   title->set("Wi-Fi");          // "" — сховати
// LVGL-об'єкт належить parent (видаляється з екраном); Title лише тримає на нього вказівник.
#include <lvgl.h>

#include <string>
#include <vector>

namespace ui {

class Title {
public:
    explicit Title(lv_obj_t* parent);
    void set(const char* text);
    const std::string& text() const {
        return txt;
    }
    lv_obj_t* obj() const {
        return box;
    }

private:
    struct Letter {
        uint32_t ch;
        float x, y; // від центру кола
        int32_t rot; // десяті градуса
    };
    void layoutArc();
    static void onDraw(lv_event_t* e);

    const bool round;
    lv_obj_t* box = nullptr;
    lv_obj_t* label = nullptr; // прямокутний
    std::string txt;
    std::vector<Letter> letters; // круглий: готові позиції
};

} // namespace ui
