#pragma once
// Зменшена й приблякла копія об'єкта з мітками й картинками (пункти каруселі Menu). LVGL з transform_scale щокадру малює
// об'єкт в ARGB-шар і перетворює його попіксельно — на Knob це була більша частина кадру прокрутки. Тут мітки рендеряться
// один раз у маски A8, під новий масштаб маску стискає update() (білінійно), а LVGL лише накладає її кольором мітки.
// Сам об'єкт (source) при цьому схований; його розкладка й стилі лишаються джерелом правди.
#include <string>
#include <vector>

#include <lvgl.h>

namespace ui {

class ScaledView {
public:
    ScaledView() = default;
    ~ScaledView();
    ScaledView(const ScaledView&) = delete;
    ScaledView& operator=(const ScaledView&) = delete;

    // Показати копію source з центром на y px нижче центру батька. scale: 256 = 1
    void show(lv_obj_t* source, int32_t y, int32_t scale, lv_opa_t opa);
    void hide();
    void remove(); // видалити LVGL-об'єкт копії (пункт прибирають; з екраном він зникає сам)
    void changed() { // вміст source змінився — маски зняти заново
        dirty = true;
    }
    void recolored(); // змінився лише колір міток
    void freeMasks(); // далеко за екраном: віддати пам'ять

private:
    struct Part {
        lv_obj_t* obj;
        int32_t x, y;           // у source, px
        lv_draw_buf_t* full;    // маска A8 або картинка ARGB8888, з рамкою 1 px прозорого навколо
        lv_draw_buf_t* scaled = nullptr;
        bool image;
        lv_area_t area{};       // де scaled лежить, відносно view
    };
    std::vector<Part> parts;
    lv_obj_t* view = nullptr;
    bool dirty = true;
    int32_t curScale = -1, curY = INT32_MIN;
    lv_opa_t curOpa = 0;

#ifdef NILKA_SIM
    std::string text; // написи source (simtext.h)
#endif

    void capture(lv_obj_t* source);
    void addPart(lv_obj_t* source, lv_obj_t* o);
    void rescale(lv_obj_t* source, int32_t scale);
    static void onDraw(lv_event_t* e);
};

} // namespace ui
