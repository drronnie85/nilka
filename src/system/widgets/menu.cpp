#include "menu.h"

#include <algorithm>
#include <atomic>
#include <math.h>
#include <string.h>

#include "system/screen.h"
#include "system/i18n.h"
#include "system/icons.h"
#include "title.h"
#include "system/theme.h"

namespace ui {

namespace {

constexpr uint32_t STEP_ANIM_MS = 180;
constexpr int DRAG_THRESHOLD = 8; // px: менше — це тап, а не прокрутка
constexpr int VISIBLE_RANGE = 2; // скільки сусідів з кожного боку видно в каруселі

constexpr lv_opa_t ITEM_BG_OPA = 190; // напівпрозорі вибраний рядок / кружечок «назад» — крізь них видно шпалери

int32_t textWidth(lv_obj_t* obj, const char* txt) {
    const lv_font_t* f = lv_obj_get_style_text_font(obj, LV_PART_MAIN);
    return lv_text_get_width(txt, uint32_t(strlen(txt)), f, lv_obj_get_style_text_letter_space(obj, LV_PART_MAIN));
}

// Однорядкова мітка: вміщається — ширина за текстом; ні — фіксована ширина і «...» в кінці,
// а на вибраному пункті (scroll) — плавна прокрутка туди-назад з паузою на краях, щоб було видно весь текст.
// (LV_LABEL_LONG_DOT без фіксованої ширини LVGL обрізає до самих крапок, а з висотою «за вмістом» — переносить.)
// Режим міняємо лише коли він інший: lv_label_set_long_mode перезапускає прокрутку.
// text — повний текст: у режимі LONG_DOT LVGL вписує «...» просто в текст мітки, тож lv_label_get_text тоді
// повертає вже обрізаний рядок, і довгий пункт хибно «влазив» (CLIP без прокрутки, обрізаний краями екрана).
// Шаблон анімації прокрутки (style anim: LVGL бере з нього паузи) — 2 с на кожному краю і перед стартом
const lv_anim_t* scrollTemplate() {
    static lv_anim_t a;
    static bool init = false;
    if (!init) {
        lv_anim_init(&a);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_reverse_delay(&a, 2000);
        lv_anim_set_repeat_delay(&a, 2000);
        a.act_time = -2000; // затримка першого руху
        init = true;
    }
    return &a;
}

void fitLabel(lv_obj_t* l, const char* text, int32_t avail, bool scroll) {
    const int32_t w = textWidth(l, text);
    const bool overflow = avail > 0 && w > avail;
    const lv_label_long_mode_t mode = !overflow ? LV_LABEL_LONG_CLIP : scroll ? LV_LABEL_LONG_SCROLL : LV_LABEL_LONG_DOT;
    if (lv_label_get_long_mode(l) != mode) {
        if (mode == LV_LABEL_LONG_SCROLL)
            lv_obj_set_style_anim(l, scrollTemplate(), 0);
        lv_label_set_long_mode(l, mode);
    }
    lv_obj_set_width(l, overflow ? avail : LV_SIZE_CONTENT);
    lv_obj_set_height(l, overflow ? lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)) : LV_SIZE_CONTENT);
}

// Не чіпати мітку з тим самим текстом: lv_label_set_text скидає прокрутку
void setLabelText(lv_obj_t* l, const char* t) {
    if (strcmp(lv_label_get_text(l), t) != 0)
        lv_label_set_text(l, t);
}

} // namespace

namespace {
std::vector<Menu*> allMenus; // для setAnimations
bool animations = true;
} // namespace

void Menu::setAnimations(bool on) {
    if (animations == on)
        return;
    animations = on;
    for (Menu* m : allMenus) {
        if (m->sel >= 0 && m->sel < int(m->items.size()))
            m->refreshItem(m->items[size_t(m->sel)]); // прокрутка тексту вибраного пункту
        if (m->round && !on) {
            lv_anim_delete(m, animExec);
            m->pos = m->sel * 1000;
            m->layoutRound();
        }
    }
}

void Menu::setPill(Item& it, bool on, int16_t padH, int16_t padV) {
    if (!on) {
        if (it.pill)
            lv_obj_delete(it.pill);
        it.pill = nullptr;
        it.pillH = it.pillV = 0;
        return;
    }
    if (!it.pill) {
        it.pill = lv_obj_create(root);
        lv_obj_remove_style_all(it.pill);
        lv_obj_remove_flag(it.pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(it.pill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(it.pill, theme::surface(), 0);
        lv_obj_set_style_bg_opa(it.pill, ITEM_BG_OPA, 0);
        lv_obj_set_style_radius(it.pill, LV_RADIUS_CIRCLE, 0);
        lv_obj_move_to_index(it.pill, lv_obj_get_index(it.obj)); // під своїм пунктом
    }
    it.pillH = padH;
    it.pillV = padV;
}

void Menu::deleteItemObjs(Item& it) {
    if (it.pill)
        lv_obj_delete(it.pill);
    lv_obj_delete(it.obj);
}

Menu::Menu(lv_obj_t* parent) : round(screen().round) {
    allMenus.push_back(this);
    root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    if (round) {
        // Пункти не клікабельні — усі дотики йдуть у root (тягнути / тап)
        lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(root, onRootEvent, LV_EVENT_ALL, this);
        lv_obj_update_layout(root);
        spacing = lv_obj_get_height(root) * 22 / 100;

        // Індикатор позиції — коротка дуга по правому краю (330°..30°, 0° = «3 години»)
        indicator = lv_arc_create(root);
        lv_obj_set_size(indicator, lv_pct(100), lv_pct(100));
        lv_obj_center(indicator);
        lv_obj_remove_style(indicator, nullptr, LV_PART_KNOB);
        lv_obj_remove_flag(indicator, LV_OBJ_FLAG_CLICKABLE);
        lv_group_remove_obj(indicator);
        lv_arc_set_bg_angles(indicator, 330, 30);
        lv_obj_set_style_arc_width(indicator, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(indicator, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(indicator, theme::surface2(), LV_PART_MAIN);
        lv_obj_set_style_pad_all(indicator, 6, LV_PART_MAIN);
        lv_obj_add_flag(indicator, LV_OBJ_FLAG_HIDDEN);

        title = std::make_unique<Title>(root); // дугою вгорі
    } else {
        lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(root, 8, 0);
        lv_obj_set_style_pad_row(root, 6, 0);

        title = std::make_unique<Title>(root); // смужка згори колонки

        list = lv_obj_create(root);
        lv_obj_remove_style_all(list);
        lv_obj_set_width(list, lv_pct(100));
        lv_obj_set_flex_grow(list, 1);
        lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(list, 4, 0);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
    }
}

Menu::~Menu() {
    // LVGL-об'єкти належать екрану застосунку і видаляються разом з ним; прибираємо лише анімацію
    lv_anim_delete(this, nullptr);
    for (size_t i = 0; i < allMenus.size(); i++)
        if (allMenus[i] == this) {
            allMenus.erase(allMenus.begin() + long(i));
            break;
        }
}

void Menu::setTitle(const char* text) {
    title->set(text);
}

// ---------------------------------------------------------------- повзунки

std::string Menu::sliderText(const Item& it) const {
    std::string v = std::to_string(it.spec.value);
    if (!it.spec.unit.empty())
        v += (it.spec.unit == "%" ? "" : " ") + it.spec.unit;
    return it.name + "\t" + v;
}

int Menu::addSlider(const char* icon, const char* text, const SliderSpec& spec, ChangeCallback onChange) {
    Item it{"", icon ? icon : "", nullptr, nullptr, nullptr, nullptr};
    it.slider = true;
    it.name = text ? text : "";
    it.spec = spec;
    if (it.spec.step <= 0)
        it.spec.step = 1;
    if (it.spec.max < it.spec.min)
        it.spec.max = it.spec.min;
    it.spec.value = LV_CLAMP(it.spec.min, it.spec.value, it.spec.max);
    it.onChange = std::move(onChange);
    it.text = sliderText(it);
    items.push_back(std::move(it));
    createItem(items.back());
    if (round && items.size() > 1)
        lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    selectAt(count() == 1 ? off() : sel, false);
    return count() - 1;
}

void Menu::setSliderValue(int index, int value) {
    setValueAt(index + off(), value, false);
}

int Menu::sliderValue(int index) const {
    index += off();
    if (index < off() || index >= int(items.size()) || !items[index].slider)
        return 0;
    return items[index].spec.value;
}

void Menu::setValueAt(int index, int value, bool notify) {
    if (index < 0 || index >= int(items.size()) || !items[index].slider)
        return;
    Item& it = items[index];
    // На сітку кроку від min і в межі
    const int st = it.spec.step;
    value = it.spec.min + int(lroundf(float(value - it.spec.min) / float(st))) * st;
    value = LV_CLAMP(it.spec.min, value, it.spec.max);
    if (value == it.spec.value)
        return;
    it.spec.value = value;
    it.text = sliderText(it);
    refreshItem(it);
    if (it.bar && lv_slider_get_value(it.bar) != value)
        lv_slider_set_value(it.bar, value, LV_ANIM_OFF);
    if (index == editIdx)
        updateGauge();
    if (round)
        layoutRound(); // ширина пункту змінилась — підкладка й центр
    if (notify && it.onChange) {
        ChangeCallback cb = it.onChange; // копія: колбек може змінити меню
        cb(value);
    }
}

void Menu::updateGauge() {
    if (!gauge || editIdx < 0)
        return;
    const SliderSpec& sp = items[editIdx].spec;
    lv_arc_set_range(gauge, sp.min, sp.max);
    lv_arc_set_value(gauge, sp.value);
}

void Menu::startEdit() {
    if (sel < 0 || sel >= int(items.size()) || !items[sel].slider)
        return;
    editIdx = sel;
    if (round) {
        if (!gauge) {
            // Шкала по краю: 135° (ліворуч унизу) через верх до 45° (праворуч унизу), повзунок — тягнути пальцем
            gauge = lv_arc_create(root);
            lv_obj_set_size(gauge, lv_pct(100), lv_pct(100));
            lv_obj_center(gauge);
            lv_group_remove_obj(gauge);
            lv_obj_add_flag(gauge, LV_OBJ_FLAG_ADV_HITTEST); // лише кільце: тап усередині — до меню (готово)
            lv_arc_set_bg_angles(gauge, 135, 45);
            lv_obj_set_style_pad_all(gauge, 4, LV_PART_MAIN);
            lv_obj_set_style_arc_width(gauge, 8, LV_PART_MAIN);
            lv_obj_set_style_arc_width(gauge, 8, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(gauge, theme::surface2(), LV_PART_MAIN);
            lv_obj_set_style_pad_all(gauge, 2, LV_PART_KNOB);
            lv_obj_add_event_cb(gauge, [](lv_event_t* e) {
                auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
                m->setValueAt(m->editIdx, lv_arc_get_value(m->gauge), true);
            }, LV_EVENT_VALUE_CHANGED, this);
        }
        lv_obj_remove_flag(gauge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(indicator, LV_OBJ_FLAG_HIDDEN);
        updateGauge();
        layoutRound();
    } else if (items[sel].bar) {
        lv_obj_set_style_bg_color(items[sel].bar, theme::text(), LV_PART_KNOB);
        lv_obj_set_style_outline_width(items[sel].bar, 2, LV_PART_KNOB);
        lv_obj_set_style_outline_color(items[sel].bar, theme::text(), LV_PART_KNOB);
    }
}

void Menu::stopEdit() {
    if (editIdx < 0)
        return;
    const int i = editIdx;
    editIdx = -1;
    if (round) {
        if (gauge)
            lv_obj_add_flag(gauge, LV_OBJ_FLAG_HIDDEN);
        if (items.size() > 1)
            lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
        layoutRound();
    } else if (i < int(items.size()) && items[i].bar) {
        lv_obj_remove_local_style_prop(items[i].bar, LV_STYLE_BG_COLOR, LV_PART_KNOB);
        lv_obj_set_style_outline_width(items[i].bar, 0, LV_PART_KNOB);
    }
}

lv_obj_t* Menu::createItem(Item& it) {
    if (round)
        createItemRound(it);
    else
        createItemRect(it);
    return it.obj;
}

void Menu::setBack(Callback onBack) {
    if (hasBack) {
        items[0].cb = std::move(onBack);
        return;
    }
    // «<  Back» на обох; круглий — ще й пігулка-підкладка
    items.insert(items.begin(), Item{tr("Back"), LV_SYMBOL_LEFT, std::move(onBack), nullptr, nullptr, nullptr});
    hasBack = true;
    if (marquee >= 0)
        marquee++; // індекси зсунулись
    lv_obj_t* o = createItem(items[0]);
    if (round) {
        setPill(items[0], true, 22, 8);
        refreshItem(items[0]);
    } else {
        lv_obj_move_to_index(o, 0);
    }
    selectAt(items.size() > 1 ? sel + 1 : 1, false); // вибір лишається на тому ж власному пункті
}

int Menu::addSeparator(const char* text) {
    Item it{text ? text : "", "", nullptr, nullptr, nullptr, nullptr};
    it.sep = true;
    items.push_back(it);
    Item& s = items.back();
    if (text && *text) { // підпис групи
        s.obj = lv_label_create(round ? root : list);
        lv_label_set_text(s.obj, text);
        lv_obj_remove_flag(s.obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_text_color(s.obj, theme::textDim(), 0);
        lv_obj_set_style_text_font(s.obj, round ? &lv_font_montserrat_20 : &lv_font_montserrat_14, 0);
        if (!round) {
            lv_obj_set_width(s.obj, lv_pct(100));
            lv_obj_set_style_pad_left(s.obj, 12, 0);
            lv_obj_set_style_pad_top(s.obj, 6, 0);
        }
        if (round && items.size() > 1)
            lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
        selectAt(sel, false);
        return count() - 1;
    }
    s.obj = lv_obj_create(round ? root : list);
    lv_obj_remove_style_all(s.obj);
    lv_obj_remove_flag(s.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s.obj, lv_color_hex(0x808080), 0);
    lv_obj_set_style_bg_opa(s.obj, LV_OPA_60, 0);
    if (round) {
        lv_obj_set_size(s.obj, lv_obj_get_width(root) * 30 / 100, 2);
    } else {
        lv_obj_set_size(s.obj, lv_pct(90), 1);
        lv_obj_set_style_align(s.obj, LV_ALIGN_CENTER, 0);
        lv_obj_set_style_margin_ver(s.obj, 4, 0);
    }
    if (round && items.size() > 1)
        lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    selectAt(sel, false);
    return count() - 1;
}

int Menu::add(const char* icon, const char* text, Callback onActivate) {
    items.push_back({text ? text : "", icon ? icon : "", std::move(onActivate), nullptr, nullptr, nullptr});
    createItem(items.back());
    if (round && items.size() > 1)
        lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    // Перший власний пункт — вибраний (а не «назад»)
    selectAt(count() == 1 ? off() : sel, false);
    return count() - 1;
}

// ---------------------------------------------------------------- круглий: карусель

void Menu::createItemRound(Item& it) {
    const int32_t maxW = lv_obj_get_width(root) * 78 / 100;

    it.obj = lv_obj_create(root);
    lv_obj_remove_style_all(it.obj);
    lv_obj_set_size(it.obj, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(it.obj, maxW, 0);
    lv_obj_set_flex_flow(it.obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(it.obj, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(it.obj, 12, 0);
    lv_obj_remove_flag(it.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(it.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_text_font(it.obj, &lv_font_montserrat_28, 0);

    it.iconLbl = lv_label_create(it.obj);
    it.textLbl = lv_label_create(it.obj);
    // Значення ("назва\tзначення") — праворуч, як у списку; сіре кольором, а не opa (text_opa успадковується
    // від пункту — сусіди блякнуть разом зі значенням)
    it.valueLbl = lv_label_create(it.obj);
    lv_obj_set_style_text_color(it.valueLbl, theme::textDim(), 0);
    refreshItem(it);
}

void Menu::layoutRound() {
    const float p = pos / 1000.0f;
    for (int i = 0; i < int(items.size()); i++) {
        lv_obj_t* o = items[i].obj;
        const float d = float(i) - p;
        const float ad = fabsf(d);
        lv_obj_t* pill = items[i].pill;
        if (ad > VISIBLE_RANGE + 0.5f) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
            if (pill)
                lv_obj_add_flag(pill, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        const float k = ad < 1.5f ? ad : 1.5f;
        const float scale = 1.0f - 0.32f * k;
        const int32_t y = int32_t(d * spacing);
        lv_obj_align(o, LV_ALIGN_CENTER, 0, y);
        lv_obj_set_style_transform_scale(o, int32_t(256 * scale), 0);
        const float opa = 255 * (1.0f - 0.6f * (ad < 1.6f ? ad : 1.6f));
        // text_opa (успадковують мітки), а не opa: LVGL 9.3 не малює opa < 255 разом із transform_scale
        lv_opa_t a = lv_opa_t(opa < 0 ? 0 : opa);
        if (dimmed(i))
            a = lv_opa_t(a / 4); // правка повзунка / перенесення: решта блякне
        lv_obj_set_style_text_opa(o, a, 0);
        if (items[i].iconImg)
            lv_obj_set_style_image_opa(items[i].iconImg, a, 0); // картинка text_opa не успадковує
        if (items[i].sep && items[i].text.empty())
            lv_obj_set_style_bg_opa(o, lv_opa_t(a * LV_OPA_60 / 255), 0);
        if (pill) { // кружечок «назад»
            lv_obj_remove_flag(pill, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(pill, lroundf((lv_obj_get_width(o) + 2 * items[i].pillH) * scale),
                            lroundf((lv_obj_get_height(o) + 2 * items[i].pillV) * scale));
            lv_obj_align(pill, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_style_bg_opa(pill, lv_opa_t(a * ITEM_BG_OPA / 255), 0);
        }
    }

    if (items.size() > 1) {
        // 330° (верх правого краю) .. 30° (низ): сегмент ±5° навколо поточної позиції
        float t = p / float(items.size() - 1);
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        const int32_t a = 330 + int32_t(60 * t);
        lv_arc_set_angles(indicator, (a - 5) % 360, (a + 5) % 360);
    }
}

void Menu::animExec(void* var, int32_t v) {
    auto* m = static_cast<Menu*>(var);
    m->pos = v;
    m->layoutRound();
}

namespace {
std::atomic<int> runningAnims{0};
void animDeleted(lv_anim_t*) {
    runningAnims--;
}
} // namespace

bool Menu::animating() {
    return runningAnims > 0;
}

void Menu::animateTo(int index) {
    lv_anim_delete(this, animExec);
    if (!animations) {
        pos = index * 1000;
        layoutRound();
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, this);
    lv_anim_set_exec_cb(&a, animExec);
    lv_anim_set_values(&a, pos, index * 1000);
    lv_anim_set_duration(&a, STEP_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_deleted_cb(&a, animDeleted); // і після завершення, і після lv_anim_delete
    runningAnims++;
    lv_anim_start(&a);
}

void Menu::onRootEvent(lv_event_t* e) {
    auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
    const lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t* indev = lv_indev_active();
    const int n = int(m->items.size());
    if (!indev || n == 0)
        return;

    if (m->editIdx >= 0 || m->moveIdx >= 0) { // правка / перенесення: без прокрутки, тап (не по шкалі) — готово
        if (code == LV_EVENT_PRESSED)
            lv_indev_get_point(indev, &m->pressPt);
        else if (code == LV_EVENT_SHORT_CLICKED && !movedTooFar(m)) {
            if (m->editIdx >= 0)
                m->stopEdit();
            else
                m->stopMove();
        }
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &m->pressPt);
        lv_anim_delete(m, animExec);
        m->dragStartPos = m->pos;
        m->dragAccum = 0;
        m->dragging = false;
    } else if (code == LV_EVENT_PRESSING) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        m->dragAccum += v.y;
        if (!m->dragging && LV_ABS(m->dragAccum) > DRAG_THRESHOLD)
            m->dragging = true;
        if (m->dragging) {
            // Палець вгору — до наступних пунктів; трохи пружинимо за межами
            const int32_t p = m->dragStartPos - m->dragAccum * 1000 / m->spacing;
            m->pos = LV_CLAMP(-300, p, (n - 1) * 1000 + 300);
            m->layoutRound();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (m->dragging) {
            // Доводимо до найближчого пункту
            const int idx = LV_CLAMP(0, int(lroundf(m->pos / 1000.0f)), n - 1);
            if (m->items[idx].sep) { // роздільник — до сусіда з того боку, куди тягнули далі
                m->selectAt(idx, true, m->pos > idx * 1000 ? 1 : -1);
                return;
            }
            m->sel = idx;
            m->updateMarquee();
            m->animateTo(idx);
        }
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        // Тап (не після перетягування і не довге натискання): центр — відкрити, сусід — вибрати
        if (m->dragging || movedTooFar(m))
            return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        lv_area_t c;
        lv_obj_get_coords(m->root, &c);
        const int32_t dy = p.y - (c.y1 + lv_area_get_height(&c) / 2);
        const int d = int(lroundf(float(dy) / float(m->spacing)));
        if (d == 0)
            m->activate(m->sel);
        else
            m->selectAt(m->sel + d);
    }
}

// ---------------------------------------------------------------- прямокутний: список

void Menu::createItemRect(Item& it) {
    it.obj = lv_obj_create(list);
    lv_obj_remove_style_all(it.obj);
    lv_obj_set_size(it.obj, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(it.obj, 10, 0);
    lv_obj_set_style_pad_hor(it.obj, 12, 0);
    lv_obj_set_style_radius(it.obj, 8, 0);
    lv_obj_set_flex_flow(it.obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(it.obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(it.obj, 10, 0);
    lv_obj_add_flag(it.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(it.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(it.obj, onItemClicked, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(it.obj, [](lv_event_t* e) {
        auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
        if (lv_indev_t* indev = lv_indev_active())
            lv_indev_get_point(indev, &m->pressPt);
    }, LV_EVENT_PRESSED, this);

    it.iconLbl = lv_label_create(it.obj);
    it.textLbl = lv_label_create(it.obj);
    it.valueLbl = lv_label_create(it.obj);
    lv_obj_set_flex_grow(it.valueLbl, 1); // решта рядка, текст — праворуч
    lv_obj_set_style_text_align(it.valueLbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_opa(it.valueLbl, LV_OPA_70, 0);
    if (it.slider) {
        // Повзунок у рядку між назвою і значенням; тач — тягнути (клік по ньому до рядка не доходить)
        it.bar = lv_slider_create(it.obj);
        lv_group_remove_obj(it.bar);
        lv_obj_move_to_index(it.bar, lv_obj_get_index(it.valueLbl));
        lv_obj_set_height(it.bar, 6);
        lv_obj_set_flex_grow(it.bar, 1);
        lv_obj_set_style_min_width(it.bar, 50, 0);
        lv_obj_set_style_pad_all(it.bar, 4, LV_PART_KNOB);
        lv_obj_set_style_bg_color(it.bar, theme::surface2(), LV_PART_MAIN);
        lv_slider_set_range(it.bar, it.spec.min, it.spec.max);
        lv_slider_set_value(it.bar, it.spec.value, LV_ANIM_OFF);
        lv_obj_add_event_cb(it.bar, [](lv_event_t* e) {
            auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
            lv_obj_t* b = lv_event_get_current_target_obj(e);
            for (int i = 0; i < int(m->items.size()); i++)
                if (m->items[i].bar == b) {
                    if (m->sel != i)
                        m->selectAt(i, false);
                    m->setValueAt(i, lv_slider_get_value(b), true);
                    return;
                }
        }, LV_EVENT_VALUE_CHANGED, this);
    }
    refreshItem(it);
}

void Menu::highlightRect() {
    const lv_color_t accent = lv_theme_get_color_primary(root);
    for (int i = 0; i < int(items.size()); i++)
        if (!items[i].sep) {
            // переноситься — інший колір (secondary теми): видно, що пункт «в руці»
            // Решта рядків — без тла (як на круглому): читабельність на шпалерах дає тема
            lv_obj_set_style_bg_color(items[i].obj, i == moveIdx ? lv_theme_get_color_secondary(root) : accent, 0);
            lv_obj_set_style_bg_opa(items[i].obj, i == sel || i == moveIdx ? ITEM_BG_OPA : LV_OPA_TRANSP, 0);
            // На тлі акценту: білий, а на світлому (жовтий Star Wars) — чорний
            const lv_color_t on = lv_color_luminance(i == moveIdx ? lv_theme_get_color_secondary(root) : accent) > 160
                                      ? lv_color_black() : lv_color_white();
            lv_obj_set_style_text_color(items[i].obj, i == sel ? on : theme::text(), 0);
            lv_obj_set_style_text_opa(items[i].obj, dimmed(i) ? LV_OPA_40 : LV_OPA_COVER, 0);
        }
    if (!items.empty())
        lv_obj_scroll_to_view(items[sel].obj, animations ? LV_ANIM_ON : LV_ANIM_OFF);
}

// Палець від натискання відʼїхав далеко — це був свайп (Back / Home / Settings), а не тап
bool Menu::movedTooFar(const Menu* m) {
    lv_indev_t* indev = lv_indev_active();
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER)
        return false;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    return LV_ABS(p.x - m->pressPt.x) > 30 || LV_ABS(p.y - m->pressPt.y) > 30;
}

void Menu::onItemClicked(lv_event_t* e) {
    auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
    if (movedTooFar(m))
        return;
    if (m->moveIdx >= 0) { // перенесення: тап — готово
        m->stopMove();
        return;
    }
    lv_obj_t* target = lv_event_get_current_target_obj(e);
    for (int i = 0; i < int(m->items.size()); i++) {
        if (m->items[i].obj == target) {
            m->selectAt(i, false);
            m->activate(i);
            return;
        }
    }
}

// ---------------------------------------------------------------- спільне

void Menu::refreshItem(Item& it) {
    if (it.sep)
        return;
    int32_t avail;
    if (round) {
        avail = lv_obj_get_width(root) * 78 / 100 - 2 * it.pillH; // з підкладкою — разом з нею
    } else {
        lv_obj_update_layout(list);
        avail = lv_obj_get_content_width(list) - 24; // мінус pad_hor пункту
    }
    // "назва\tзначення": значення окремою міткою праворуч; круглий — рядок на всю ширину, шрифт менший
    std::string name = it.text;
    const size_t tab = name.find('\t');
    std::string value;
    if (tab != std::string::npos) {
        value = name.substr(tab + 1);
        name.resize(tab);
    }
    if (round) {
        const bool row = !value.empty();
        lv_obj_set_style_text_font(it.obj, row ? &lv_font_montserrat_20 : &lv_font_montserrat_28, 0);
        lv_obj_set_width(it.obj, row ? avail : LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(it.textLbl, row ? 1 : 0); // назва займає решту — значення притиснуте праворуч
    }
    const int32_t gap = lv_obj_get_style_pad_column(it.obj, 0);
    // Картинка (шлях) — під висоту рядка шрифту пункту
    const lv_draw_buf_t* img = nullptr;
    if (!it.icon.empty() && it.icon[0] == '/') {
        const int32_t size = lv_font_get_line_height(lv_obj_get_style_text_font(it.iconLbl, 0));
        img = iconImage(it.icon, size);
    }
    if (img) {
        if (!it.iconImg) {
            it.iconImg = lv_image_create(it.obj);
            lv_obj_move_to_index(it.iconImg, lv_obj_get_index(it.iconLbl) + 1);
        }
        lv_image_set_src(it.iconImg, img);
        lv_obj_remove_flag(it.iconImg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(it.iconLbl, LV_OBJ_FLAG_HIDDEN);
        avail -= int32_t(img->header.w) + gap;
    } else {
        if (it.iconImg)
            lv_obj_add_flag(it.iconImg, LV_OBJ_FLAG_HIDDEN);
        if (!it.icon.empty() && it.icon[0] != '/') {
            setLabelText(it.iconLbl, it.icon.c_str());
            lv_obj_remove_flag(it.iconLbl, LV_OBJ_FLAG_HIDDEN);
            avail -= textWidth(it.iconLbl, it.icon.c_str()) + gap;
        } else {
            lv_obj_add_flag(it.iconLbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (it.valueLbl) {
        if (value.empty()) {
            lv_obj_add_flag(it.valueLbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            setLabelText(it.valueLbl, value.c_str());
            lv_obj_remove_flag(it.valueLbl, LV_OBJ_FLAG_HIDDEN);
            // Назва важливіша: значення бере, що лишилось після неї (не менше третини), довше — з трикрапкою
            int32_t vw = textWidth(it.valueLbl, value.c_str());
            const int32_t nw = name.empty() ? 0 : textWidth(it.textLbl, name.c_str());
            const int32_t vmax = std::max(avail - gap - nw, avail / 3);
            if (vw > vmax) {
                vw = vmax;
                lv_obj_set_flex_grow(it.valueLbl, 0);
                lv_obj_set_size(it.valueLbl, vmax, lv_font_get_line_height(lv_obj_get_style_text_font(it.valueLbl, 0)));
                lv_label_set_long_mode(it.valueLbl, LV_LABEL_LONG_DOT); // після тексту (баг LVGL 9.3)
            } else {
                lv_label_set_long_mode(it.valueLbl, LV_LABEL_LONG_WRAP);
                lv_obj_set_size(it.valueLbl, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
                lv_obj_set_flex_grow(it.valueLbl, round ? 0 : 1); // прямокутний — решта рядка, текст праворуч
            }
            avail -= vw + gap;
            if (it.bar) { // повзунок: місце під нього, значення — впритул праворуч
                lv_obj_set_flex_grow(it.valueLbl, 0);
                avail -= 50 + gap;
            }
        }
    }
    setLabelText(it.textLbl, name.c_str());
    fitLabel(it.textLbl, name.c_str(), avail, animations && !items.empty() && &it == &items[sel]);
    // Без тексту — ховаємо мітку, щоб відступ між іконкою і текстом не зсував іконку з центру
    if (it.text.empty())
        lv_obj_add_flag(it.textLbl, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(it.textLbl, LV_OBJ_FLAG_HIDDEN);

    if (round) {
        // Масштаб відносно центру пункту
        lv_obj_update_layout(it.obj);
        lv_obj_set_style_transform_pivot_x(it.obj, lv_obj_get_width(it.obj) / 2, 0);
        lv_obj_set_style_transform_pivot_y(it.obj, lv_obj_get_height(it.obj) / 2, 0);
    }
}

void Menu::updateMarquee() {
    // Прокрутка довгого тексту — лише на вибраному пункті
    if (marquee == sel)
        return;
    const int old = marquee;
    marquee = sel;
    if (old >= 0 && old < int(items.size()))
        refreshItem(items[old]);
    if (sel < int(items.size()))
        refreshItem(items[sel]);
}

void Menu::setText(int index, const char* text) {
    index += off();
    if (index < off() || index >= int(items.size()))
        return;
    const char* t = text ? text : "";
    if (items[index].slider) { // повзунок: лише назва, значення — своє
        std::string nm = t;
        nm = nm.substr(0, nm.find('\t'));
        if (nm == items[index].name)
            return;
        items[index].name = nm;
        t = nullptr;
    }
    if (items[index].sep || (t && items[index].text == t))
        return; // без змін — не перебудовуємо (і не скидаємо прокрутку)
    items[index].text = t ? std::string(t) : sliderText(items[index]);
    refreshItem(items[index]);
    if (round)
        layoutRound();
}

void Menu::setIcon(int index, const char* icon) {
    index += off();
    if (index < off() || index >= int(items.size()))
        return;
    if (items[index].sep || items[index].icon == (icon ? icon : ""))
        return;
    items[index].icon = icon ? icon : "";
    refreshItem(items[index]);
    if (round)
        layoutRound();
}

void Menu::setCallback(int index, Callback onActivate) {
    index += off();
    if (index >= off() && index < int(items.size()))
        items[index].cb = std::move(onActivate);
}

void Menu::startMove(int index, MoveCallback onMove, Callback onEnd) {
    index += off();
    if (index < off() || index >= int(items.size()) || items[index].sep)
        return;
    stopEdit();
    stopMove();
    selectAt(index, false);
    moveIdx = index;
    moveCb = std::move(onMove);
    moveEndCb = std::move(onEnd);
    if (round)
        markMove();
    else
        highlightRect();
}

void Menu::markMove() {
    if (!round)
        return;
    const lv_color_t sec = lv_theme_get_color_secondary(root);
    for (int i = 0; i < int(items.size()); i++)
        if (!items[i].sep)
            lv_obj_set_style_text_color(items[i].obj, i == moveIdx ? sec : theme::text(), 0);
}

void Menu::stopMove() {
    if (moveIdx < 0)
        return;
    moveIdx = -1;
    moveCb = nullptr;
    Callback end = std::move(moveEndCb); // копія: колбек може змінити меню
    moveEndCb = nullptr;
    if (round)
        markMove();
    else
        highlightRect();
    if (end)
        end();
}

// Поміняти пункт, що переноситься, з сусідом у напрямку d (роздільник — теж сусід)
void Menu::stepMove(int d) {
    const int from = moveIdx, to = moveIdx + d;
    if (to < off() || to >= int(items.size()))
        return;
    std::swap(items[from], items[to]);
    if (!round)
        lv_obj_swap(items[from].obj, items[to].obj); // порядок у списку (flex)
    moveIdx = sel = to;
    marquee = -1;
    updateMarquee();
    if (round) {
        markMove();
        animateTo(sel);
        layoutRound();
    } else {
        highlightRect();
    }
    if (moveCb) {
        MoveCallback cb = moveCb;
        cb(from - off(), to - off());
    }
}

void Menu::remove(int index) {
    index += off();
    if (index < off() || index >= int(items.size()))
        return;
    lv_anim_delete(this, animExec);
    stopEdit();
    stopMove();
    deleteItemObjs(items[index]);
    items.erase(items.begin() + index);
    marquee = -1;
    if (round && items.size() <= 1)
        lv_obj_add_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    selectAt(sel > index ? sel - 1 : sel, false);
}

void Menu::clear() {
    // «назад» лишається
    lv_anim_delete(this, animExec);
    stopEdit();
    stopMove();
    for (size_t i = off(); i < items.size(); i++)
        deleteItemObjs(items[i]);
    items.resize(off());
    marquee = -1;
    sel = 0;
    pos = 0;
    if (round) {
        lv_obj_add_flag(indicator, LV_OBJ_FLAG_HIDDEN);
        layoutRound();
    } else {
        highlightRect();
    }
}

void Menu::select(int index, bool animate) {
    selectAt(index + off(), animate);
}

void Menu::selectAt(int index, bool animate, int dir) {
    if (items.empty())
        return;
    const int n = int(items.size());
    if (dir == 0)
        dir = index < sel ? -1 : 1;
    index = LV_CLAMP(0, index, n - 1);
    // Роздільник не вибирається: далі в тому ж напрямку, а на краю — у протилежному
    int i = index;
    while (i >= 0 && i < n && items[i].sep)
        i += dir;
    if (i < 0 || i >= n)
        for (i = index; i >= 0 && i < n && items[i].sep; i -= dir) {
        }
    if (i < 0 || i >= n)
        return; // самі роздільники
    if (editIdx >= 0 && i != editIdx)
        stopEdit();
    sel = i;
    updateMarquee();
    if (round) {
        if (animate) {
            animateTo(sel);
        } else {
            lv_anim_delete(this, animExec);
            pos = sel * 1000;
            layoutRound();
        }
    } else {
        highlightRect();
    }
}

void Menu::activate(int index) {
    if (index < 0 || index >= int(items.size()))
        return;
    if (items[index].slider) {
        if (editIdx == index)
            stopEdit();
        else {
            stopEdit();
            selectAt(index, false);
            startEdit();
        }
        return;
    }
    Callback cb = items[index].cb; // копія: колбек може відкрити/закрити застосунок
    if (cb)
        cb();
}

bool Menu::handle(const nilka::Event& e) {
    if (moveIdx >= 0) {
        // Перенесення: обертання / ↑↓ — на місце сусіда; A / Back (і жест «назад») — готово; решта — не відпускає
        if (e.action == nilka::Action::Next || e.action == nilka::Action::Prev) {
            const int n = e.count();
            for (int k = 0; k < n && moveIdx >= 0; k++)
                stepMove(e.action == nilka::Action::Next ? 1 : -1);
            return true;
        }
        // Тап — завершує LVGL-подія самого меню (тут — лише проковтнути, інакше той самий тап ще й відкрив би пункт)
        if (e.type == nilka::EventType::Gesture && e.action == nilka::Action::Activate)
            return true;
        if (e.action == nilka::Action::Activate || e.action == nilka::Action::Back) {
            stopMove();
            return true;
        }
        if (e.action == nilka::Action::Home || e.action == nilka::Action::Settings) {
            stopMove(); // дії ОС — пропускаємо
            return false;
        }
        return true;
    }
    if (e.type == nilka::EventType::Gesture)
        return false; // тач — через LVGL-події самого меню
    const bool key = e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat;
    if (editIdx >= 0) {
        // Правка повзунка: обертання / стрілки — значення; A / тап / Back — готово
        const int st = items[editIdx].spec.step;
        int d = 0;
        if (e.type == nilka::EventType::Rotate)
            d = e.delta;
        else if (key && (e.key == nilka::Key::Right || e.key == nilka::Key::Up))
            d = 1;
        else if (key && (e.key == nilka::Key::Left || e.key == nilka::Key::Down))
            d = -1;
        if (d != 0) {
            setValueAt(editIdx, items[editIdx].spec.value + d * st, true);
            return true;
        }
        if (e.action == nilka::Action::Activate || e.action == nilka::Action::Back) {
            stopEdit();
            return true;
        }
        return e.action == nilka::Action::Next || e.action == nilka::Action::Prev;
    }
    // Прямокутний: ←→ на вибраному повзунку — значення (а не сторінка)
    if (key && (e.key == nilka::Key::Left || e.key == nilka::Key::Right) && sel < int(items.size()) && items[sel].slider) {
        setValueAt(sel, items[sel].spec.value + (e.key == nilka::Key::Right ? 1 : -1) * items[sel].spec.step, true);
        return true;
    }
    // ↑↓ — на рядок, ←→ — на сторінку (прямокутний — скільки пунктів видно, круглий — 5)
    if ((e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) &&
        (e.key == nilka::Key::Left || e.key == nilka::Key::Right) && !items.empty()) {
        int page = 5;
        if (!round && list) {
            lv_obj_update_layout(list);
            const int32_t ih = lv_obj_get_height(items[0].obj) + lv_obj_get_style_pad_row(list, 0);
            if (ih > 0)
                page = LV_MAX(1, int(lv_obj_get_content_height(list) / ih));
        }
        const int last = int(items.size()) - 1;
        if (e.key == nilka::Key::Right)
            selectAt(sel == last ? last : LV_MIN(last, sel + page));
        else
            selectAt(LV_MAX(0, sel - page));
        return true;
    }
    switch (e.action) {
        case nilka::Action::Next:
            selectAt(sel + e.count());
            return true;
        case nilka::Action::Prev:
            selectAt(sel - e.count());
            return true;
        case nilka::Action::Activate:
            activate(sel);
            return true;
        default:
            return false;
    }
}

} // namespace ui
