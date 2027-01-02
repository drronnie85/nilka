#include "menu.h"
#include "system/simtext.h"

#include <algorithm>
#include <atomic>
#include <math.h>
#include <string.h>

#include "system/screen.h"
#include "system/i18n.h"
#include "system/icons.h"
#include "title.h"
#include "system/theme.h"
#include "system/ui.h"

namespace ui {

namespace {

constexpr uint32_t STEP_ANIM_MS = 180;
constexpr int DRAG_THRESHOLD = 8; // px: менше — це тап, а не прокрутка
constexpr int VISIBLE_RANGE = 2; // скільки сусідів з кожного боку видно в каруселі

constexpr int HL_PAD = 22; // круглий: відступ підкладки вибраного від тексту

// Прямокутний: список
constexpr int32_t ROW_PAD = NILKA_DISPLAY_SMALL ? 3 : 10; // над і під текстом рядка
constexpr int32_t ROW_GAP = NILKA_DISPLAY_SMALL ? 1 : 4;
constexpr int32_t SLIDER_GAP = NILKA_DISPLAY_SMALL ? 5 : 10, SLIDER_H = 6; // смужка повзунка під назвою
constexpr int32_t SEP_MARGIN = 4;
// За скільки рядків від видимого (пунктів від центру) об'єкти прибираємо: з PSRAM — далі, щоб назад їхало без перебудови
constexpr int KEEP_ROWS = NILKA_LITE ? 3 : 8;
constexpr int KEEP_ROUND = NILKA_LITE ? 1 : 6;

constexpr lv_opa_t ITEM_BG_OPA = 190; // напівпрозора підкладка вибраного — крізь неї видно шпалери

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

void setHidden(lv_obj_t* o, bool hidden) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden)
        return;
    if (hidden)
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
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
        if (theme::highlight()) { // підкладка вибраного — під усіма пунктами
            hl = lv_obj_create(root);
            lv_obj_remove_style_all(hl);
            lv_obj_remove_flag(hl, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(hl, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_bg_color(hl, lv_theme_get_color_primary(root), 0);
            lv_obj_set_style_bg_opa(hl, ITEM_BG_OPA, 0);
            lv_obj_set_style_radius(hl, LV_RADIUS_CIRCLE, 0);
            lv_obj_align(hl, LV_ALIGN_CENTER, 0, 0);
            lv_obj_add_flag(hl, LV_OBJ_FLAG_HIDDEN);
        }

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
        lv_obj_set_style_pad_all(root, NILKA_DISPLAY_SMALL ? 3 : 8, 0);
        lv_obj_set_style_pad_row(root, NILKA_DISPLAY_SMALL ? 2 : 6, 0);

        title = std::make_unique<Title>(root); // смужка згори колонки

        list = lv_obj_create(root);
        lv_obj_remove_style_all(list);
        lv_obj_set_width(list, lv_pct(100));
        lv_obj_set_flex_grow(list, 1);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_add_event_cb(list, [](lv_event_t* e) { static_cast<Menu*>(lv_event_get_user_data(e))->realize(); }, LV_EVENT_SCROLL, this);
        // Дотики ловить сам список: рядок під пальцем може зникнути, поки список їде
        lv_obj_add_event_cb(list, onListClicked, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(list, [](lv_event_t* e) {
            auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
            if (lv_indev_t* indev = lv_indev_active())
                lv_indev_get_point(indev, &m->pressPt);
        }, LV_EVENT_PRESSED, this);
        plainH = lv_font_get_line_height(lv_obj_get_style_text_font(list, 0)) + 2 * ROW_PAD;
        tail = lv_obj_create(list);
        lv_obj_remove_style_all(tail);
        lv_obj_remove_flag(tail, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(tail, 1, 1);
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
    std::string v = std::to_string(it.s->spec.value);
    if (!it.s->spec.unit.empty())
        v += (it.s->spec.unit == "%" ? "" : " ") + it.s->spec.unit;
    return it.s->name + "\t" + v;
}

int Menu::addSlider(const char* icon, const char* text, const SliderSpec& spec, ChangeCallback onChange) {
    Item it;
    it.icon = RcStr(icon);
    it.s = std::make_shared<Item::Slide>();
    it.s->name = text ? text : "";
    it.s->spec = spec;
    if (it.s->spec.step <= 0)
        it.s->spec.step = 1;
    if (it.s->spec.max < it.s->spec.min)
        it.s->spec.max = it.s->spec.min;
    it.s->spec.value = LV_CLAMP(it.s->spec.min, it.s->spec.value, it.s->spec.max);
    it.s->onChange = std::move(onChange);
    it.text = RcStr(sliderText(it));
    return append(std::move(it), count() == 0);
}

void Menu::setSliderValue(int index, int value) {
    setValueAt(index + off(), value, false);
}

int Menu::sliderValue(int index) const {
    index += off();
    if (index < off() || index >= int(items.size()) || !items[index].s)
        return 0;
    return items[index].s->spec.value;
}

void Menu::setValueAt(int index, int value, bool notify) {
    if (index < 0 || index >= int(items.size()) || !items[index].s)
        return;
    Item& it = items[index];
    // На сітку кроку від min і в межі
    const int st = it.s->spec.step;
    value = it.s->spec.min + int(lroundf(float(value - it.s->spec.min) / float(st))) * st;
    value = LV_CLAMP(it.s->spec.min, value, it.s->spec.max);
    if (value == it.s->spec.value)
        return;
    it.s->spec.value = value;
    it.text = RcStr(sliderText(it));
    refreshItem(it);
    if (it.row && it.row->bar && lv_slider_get_value(it.row->bar) != value)
        lv_slider_set_value(it.row->bar, value, LV_ANIM_OFF);
    if (index == editIdx)
        updateGauge();
    if (round)
        layoutRound(); // ширина пункту змінилась — підкладка й центр
    if (notify && it.s->onChange) {
        ChangeCallback cb = it.s->onChange; // копія: колбек може змінити меню
        cb(value);
    }
}

void Menu::updateGauge() {
    if (!gauge || editIdx < 0)
        return;
    const SliderSpec& sp = items[editIdx].s->spec;
    lv_arc_set_range(gauge, sp.min, sp.max);
    lv_arc_set_value(gauge, sp.value);
}

void Menu::startEdit() {
    if (sel < 0 || sel >= int(items.size()) || !items[sel].s)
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
        lv_obj_move_foreground(gauge); // пункти могли з'явитись після неї
        lv_obj_add_flag(indicator, LV_OBJ_FLAG_HIDDEN);
        updateGauge();
        layoutRound();
    } else if (lv_obj_t* bar = items[sel].row ? items[sel].row->bar : nullptr) {
        lv_obj_set_style_bg_color(bar, theme::text(), LV_PART_KNOB);
        lv_obj_set_style_outline_width(bar, 2, LV_PART_KNOB);
        lv_obj_set_style_outline_color(bar, theme::text(), LV_PART_KNOB);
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
    } else if (lv_obj_t* bar = i < int(items.size()) && items[i].row ? items[i].row->bar : nullptr) {
        lv_obj_remove_local_style_prop(bar, LV_STYLE_BG_COLOR, LV_PART_KNOB);
        lv_obj_set_style_outline_width(bar, 0, LV_PART_KNOB);
    }
}

void Menu::createRow(Item& it) {
    it.row = std::make_unique<Row>();
    if (it.sep)
        createSeparator(it);
    else if (round)
        createRowRound(it);
    else
        createRowRect(it);
}

void Menu::dropRow(Item& it) {
    if (!it.row)
        return;
    if (it.row->view)
        it.row->view->remove();
    lv_obj_delete(it.row->obj);
    it.row.reset();
}

bool Menu::firstOwn() const {
    return std::all_of(items.begin() + off(), items.end(), [](const Item& i) { return i.sep; });
}

int Menu::append(Item it, bool first) {
    growBy4(items);
    items.push_back(std::move(it));
    if (round && items.size() > 1)
        lv_obj_remove_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    selectAt(first ? int(items.size()) - 1 : sel, false);
    return count() - 1;
}

void Menu::setBack(Callback onBack) {
    auto cb = std::make_shared<Callback>(std::move(onBack));
    if (hasBack) {
        items[0].cb = std::move(cb);
        return;
    }
    // «<  Back» на обох
    Item it;
    it.text = RcStr(tr("Back"));
    it.icon = RcStr(LV_SYMBOL_LEFT);
    it.cb = std::move(cb);
    items.insert(items.begin(), std::move(it));
    hasBack = true;
    if (marquee >= 0)
        marquee++; // індекси зсунулись
    selectAt(items.size() > 1 ? sel + 1 : 1, false); // вибір лишається на тому ж власному пункті
}

void Menu::retranslate() {
    if (!hasBack)
        return;
    items[0].text = RcStr(tr("Back"));
    refreshItem(items[0]);
    if (round)
        layoutRound();
}

int Menu::addSeparator(const char* text) {
    Item it;
    it.text = RcStr(text);
    it.sep = true;
    return append(std::move(it), false);
}

void Menu::createSeparator(Item& it) {
    lv_obj_t* o = it.row->obj = lv_obj_create(round ? root : list);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    if (it.text.empty()) {
        lv_obj_set_style_bg_color(o, lv_color_hex(0x808080), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_60, 0);
        if (round)
            lv_obj_set_size(o, lv_obj_get_width(root) * 30 / 100, 2);
        else
            lv_obj_set_size(o, lv_pct(90), 1);
        return;
    }
    // Підпис групи: --- Текст ---
    lv_obj_set_size(o, round ? LV_SIZE_CONTENT : lv_pct(90), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 10, 0);
    lv_obj_set_style_text_color(o, theme::textDim(), 0);
    lv_obj_set_style_text_font(o, round ? ui::theme::font(20) : ui::theme::font(14), 0);
    const auto line = [&] {
        lv_obj_t* l = lv_obj_create(o);
        lv_obj_remove_style_all(l);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(l, 36, round ? 2 : 1);
        lv_obj_set_style_bg_color(l, theme::textDim(), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_60, 0);
        if (!round)
            lv_obj_set_flex_grow(l, 1); // до країв рядка, як риска
    };
    line();
    lv_label_set_text(lv_label_create(o), it.text.c_str());
    line();
}

// Картка створюється одразу й не зникає: картинку їй малює хтось інший, і карток — кілька
int Menu::addCard(const char* name, int32_t w, int32_t h, Callback onActivate) {
    Item it;
    it.text = RcStr(name);
    it.cb = std::make_shared<Callback>(std::move(onActivate));
    it.cardH = int16_t(h);
    it.row = std::make_unique<Row>();
    Row& r = *it.row;
    r.obj = lv_obj_create(round ? root : list);
    lv_obj_remove_style_all(r.obj);
    lv_obj_remove_flag(r.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(r.obj, LV_OBJ_FLAG_CLICKABLE);
    if (round) {
        lv_obj_set_size(r.obj, w, h);
    } else {
        lv_obj_set_size(r.obj, lv_pct(100), rowHeight(it));
        lv_obj_set_style_radius(r.obj, 8, 0);
    }
    r.textLbl = lv_label_create(r.obj);
    lv_label_set_text(r.textLbl, it.text.c_str());
    lv_obj_set_style_text_color(r.textLbl, theme::textDim(), 0);
    lv_obj_set_style_text_font(r.textLbl, ui::theme::font(20), 0);
    lv_obj_center(r.textLbl);
    r.iconImg = lv_image_create(r.obj);
    lv_obj_center(r.iconImg);
    lv_obj_add_flag(r.iconImg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(r.obj);
    return append(std::move(it), firstOwn());
}

void Menu::setCardImage(int index, const lv_draw_buf_t* buf) {
    index += off();
    if (index < off() || index >= int(items.size()) || !items[size_t(index)].cardH || !buf)
        return;
    Row& it = *items[size_t(index)].row;
    if (lv_image_get_src(it.iconImg) != buf) {
        lv_image_set_src(it.iconImg, buf);
        lv_obj_remove_flag(it.iconImg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(it.textLbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_invalidate(it.iconImg);
    }
    if (it.view)
        it.view->changed();
    if (round)
        layoutRound(); // сусід — зменшена копія: зняти заново
}

int Menu::add(const char* icon, const char* text, Callback onActivate) {
    return add(RcStr(icon), RcStr(text), onActivate ? std::make_shared<Callback>(std::move(onActivate)) : nullptr);
}

int Menu::add(RcStr icon, RcStr text, std::shared_ptr<Callback> onActivate) {
    Item it;
    it.icon = std::move(icon);
    it.text = std::move(text);
    it.cb = std::move(onActivate);
    return append(std::move(it), firstOwn()); // перший власний (і після підпису групи) — вибраний, а не «назад»
}

// ---------------------------------------------------------------- круглий: карусель

void Menu::createRowRound(Item& item) {
    Row& it = *item.row;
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
    lv_obj_set_style_text_font(it.obj, ui::theme::font(28), 0);

    it.iconLbl = lv_label_create(it.obj);
    it.textLbl = lv_label_create(it.obj);
    // Значення ("назва\tзначення") — праворуч, як у списку; сіре кольором, а не opa (text_opa успадковується
    // від пункту — сусіди блякнуть разом зі значенням)
    it.valueLbl = lv_label_create(it.obj);
    lv_obj_set_style_text_color(it.valueLbl, theme::textDim(), 0);
    refreshItem(item);
}

// Половина висоти, яку пункт займає в каруселі
int32_t Menu::halfHeight(const Item& it) const {
    if (it.cardH)
        return it.cardH / 2 + 4;
    if (!it.sep)
        return spacing / 2;
    return it.text.empty() ? 5 : spacing * 3 / 10;
}

void Menu::calcCenters() {
    centers.resize(items.size());
    int32_t y = 0;
    for (size_t i = 0; i < items.size(); i++) {
        if (i)
            y += halfHeight(items[i - 1]) + halfHeight(items[i]);
        centers[i] = y;
    }
}

int32_t Menu::yOf(int32_t p) const {
    const int n = int(centers.size());
    if (n == 0 || p <= 0)
        return p * spacing / 1000;
    const int i = p / 1000;
    if (i >= n - 1)
        return centers[size_t(n - 1)] + (p - (n - 1) * 1000) * spacing / 1000;
    return centers[size_t(i)] + (centers[size_t(i) + 1] - centers[size_t(i)]) * (p % 1000) / 1000;
}

int32_t Menu::posOf(int32_t y) const {
    const int n = int(centers.size());
    if (n == 0 || y <= 0)
        return y * 1000 / spacing;
    for (int i = 0; i + 1 < n; i++)
        if (y < centers[size_t(i) + 1])
            return i * 1000 + (y - centers[size_t(i)]) * 1000 / (centers[size_t(i) + 1] - centers[size_t(i)]);
    return (n - 1) * 1000 + (y - centers[size_t(n - 1)]) * 1000 / spacing;
}

int Menu::itemAt(int32_t y) const {
    const int n = int(centers.size());
    for (int i = 0; i < n; i++)
        if (y < centers[size_t(i)] + halfHeight(items[size_t(i)]))
            return i;
    return n - 1;
}

void Menu::toneColors(Tone t, lv_color_t& text, lv_color_t& value) const {
    const lv_color_t accent = t == Moved ? theme::move() : lv_theme_get_color_primary(root);
    text = theme::text();
    value = theme::textDim();
    if (t != Normal && theme::highlight()) {
        // На тлі акценту: білий, а на світлому (жовтий) — чорний
        text = t == Moved ? theme::moveText() : lv_color_luminance(accent) > 160 ? lv_color_black() : lv_color_white();
        value = lv_color_mix(text, accent, 200);
    } else if (t != Normal) {
        text = accent;
    }
}

void Menu::setTone(int index, Tone t) {
    const Item& item = items[size_t(index)];
    if (!item.row)
        return;
    Row& it = *item.row;
    lv_obj_set_flag(it.obj, SIM_SELECTED_FLAG, t != Normal);
    if (item.sep || it.tone == t)
        return; // без змін — не інвалідуємо
    it.tone = t;
    if (item.cardH) { // кольори картки — свої; на прямокутному вибір показує рамка, на круглому — центр
        if (!round || t == Moved) {
            lv_obj_set_style_radius(it.obj, 8, 0);
            lv_obj_set_style_border_color(it.obj, t == Moved ? theme::move() : lv_theme_get_color_primary(root), 0);
        }
        lv_obj_set_style_border_width(it.obj, t == Moved || (t == Selected && !round) ? 2 : 0, 0);
        return;
    }
    const lv_color_t accent = t == Moved ? theme::move() : lv_theme_get_color_primary(root);
    lv_color_t text, value;
    toneColors(t, text, value);
    lv_obj_set_style_text_color(it.obj, text, 0);
    if (it.valueLbl)
        lv_obj_set_style_text_color(it.valueLbl, value, 0);
    if (it.view)
        it.view->recolored();
    if (!round) {
        lv_obj_set_style_bg_color(it.obj, accent, 0);
        lv_obj_set_style_bg_opa(it.obj, t != Normal && theme::highlight() ? ITEM_BG_OPA : LV_OPA_TRANSP, 0);
    }
}

// Підкладка стоїть у центрі, пункти їдуть крізь неї; ширина плавно переходить від пункту до сусіднього
void Menu::layoutHighlight(int32_t y) {
    if (!hl)
        return;
    int a = -1, b = -1; // найближчі пункти (не роздільники) над центром і під ним
    for (int i = 0; i < int(items.size()); i++) {
        if (items[size_t(i)].sep)
            continue;
        if (centers[size_t(i)] <= y || a < 0)
            a = i;
        if (centers[size_t(i)] >= y) {
            b = i;
            break;
        }
    }
    if (a < 0) {
        lv_obj_add_flag(hl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const auto width = [&](int i) { // поруч із високою карткою сусід може бути далі за видиме
        Item& it = items[size_t(i)];
        if (!it.row)
            createRow(it);
        return lv_obj_get_width(it.row->obj);
    };
    int32_t w = width(a);
    int32_t opa = items[size_t(a)].cardH ? 0 : ITEM_BG_OPA; // під карткою підкладки немає — гасне на шляху до неї
    if (b > a) {
        const int32_t wb = width(b);
        const int32_t d = y - centers[size_t(a)], all = centers[size_t(b)] - centers[size_t(a)];
        const bool ca = items[size_t(a)].cardH, cb = items[size_t(b)].cardH;
        if (ca && !cb)
            w = wb;
        else if (ca == cb)
            w += (wb - w) * d / all;
        opa += ((cb ? 0 : ITEM_BG_OPA) - opa) * d / all;
    }
    setHidden(hl, opa == 0);
    if (opa == 0)
        return;
    lv_obj_set_style_bg_opa(hl, lv_opa_t(opa), 0);
    lv_obj_set_size(hl, w + 2 * HL_PAD, spacing * 2 / 3);
    lv_obj_set_style_bg_color(hl, moveIdx >= 0 ? theme::move() : lv_theme_get_color_primary(root), 0);
}

void Menu::layoutRound() {
    calcCenters();
    const float p = pos / 1000.0f;
    const int32_t cy = yOf(pos);
    const int lit = itemAt(cy);
    for (int i = 0; i < int(items.size()); i++) {
        Item& it = items[size_t(i)];
        const float ad = fabsf(float(centers[size_t(i)] - cy)) / float(spacing);
        if (!it.row && ad <= VISIBLE_RANGE + 0.5f)
            createRow(it);
        else if (it.row && !it.cardH && ad > VISIBLE_RANGE + KEEP_ROUND)
            dropRow(it);
    }
    layoutHighlight(cy);
    for (int i = 0; i < int(items.size()); i++) {
        if (!items[i].row)
            continue;
        Row& r = *items[i].row;
        lv_obj_t* o = r.obj;
        const int32_t y = centers[size_t(i)] - cy;
        const float ad = fabsf(float(y)) / float(spacing);
        setTone(i, i == moveIdx ? Moved : i == lit && moveIdx < 0 ? Selected : Normal);
        const bool line = items[i].sep && items[i].text.empty();
        if (!line && !r.view)
            r.view = std::make_unique<ScaledView>();
        ScaledView* view = r.view.get();
        if (ad > VISIBLE_RANGE + 0.5f) {
            setHidden(o, true);
            if (view) {
                view->hide();
                if (ad > VISIBLE_RANGE + 6)
                    view->freeMasks();
            }
            continue;
        }
        const float k = ad < 1.5f ? ad : 1.5f;
        const float scale = 1.0f - 0.32f * k;
        const float opa = 255 * (1.0f - 0.6f * (ad < 1.6f ? ad : 1.6f));
        lv_opa_t a = lv_opa_t(opa < 0 ? 0 : opa);
        if (dimmed(i))
            a = lv_opa_t(a / 4); // правка повзунка / перенесення: решта блякне
        if (line) {
            setHidden(o, false);
            lv_obj_align(o, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_width(o, int32_t(float(lv_obj_get_width(root) * 30 / 100) * scale));
            lv_obj_set_style_bg_opa(o, lv_opa_t(a * LV_OPA_60 / 255), 0);
        } else if (y == 0) { // у центрі — сам пункт (довгий текст прокручується), решта — зменшені копії
            setHidden(o, false);
            lv_obj_align(o, LV_ALIGN_CENTER, 0, 0);
            view->hide();
            if (NILKA_LITE)
                lv_obj_set_style_text_opa(o, LV_OPA_COVER, 0);
        } else if (NILKA_LITE) { // маски двох розмірів на кожен видимий пункт — десятки КБ: без PSRAM лише блякнуть
            setHidden(o, false);
            lv_obj_align(o, LV_ALIGN_CENTER, 0, y);
            lv_obj_set_style_text_opa(o, a, 0);
        } else {
            view->show(o, y, int32_t(256 * scale), a);
            setHidden(o, true);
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
        m->dragStartY = m->yOf(m->pos);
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
            const int32_t p = m->posOf(m->dragStartY - m->dragAccum);
            m->pos = LV_CLAMP(-300, p, (n - 1) * 1000 + 300);
            m->layoutRound();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (m->dragging) {
            // Доводимо до найближчого пункту
            const int idx = m->itemAt(m->yOf(m->pos));
            if (m->items[idx].sep) { // роздільник — до сусіда з того боку, куди тягнули далі
                m->selectAt(idx, true, m->pos > idx * 1000 ? 1 : -1);
                return;
            }
            m->sel = idx;
            m->updateMarquee();
            m->animateTo(idx);
        } else if (m->pos != m->sel * 1000) {
            m->animateTo(m->sel); // дотик спинив доводку між пунктами — закінчити її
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
        const int i = m->itemAt(m->yOf(m->sel * 1000) + dy);
        if (i == m->sel)
            m->activate(i);
        else
            m->selectAt(i);
    }
}

// ---------------------------------------------------------------- прямокутний: список

// Стиль рядка — один на всі
static const lv_style_t* rowStyle() {
    static lv_style_t st;
    static bool init = false;
    if (!init) {
        lv_style_init(&st);
        lv_style_set_width(&st, lv_pct(100));
        lv_style_set_pad_ver(&st, ROW_PAD);
        lv_style_set_pad_hor(&st, NILKA_DISPLAY_SMALL ? 8 : 12);
        lv_style_set_radius(&st, 8);
        lv_style_set_layout(&st, LV_LAYOUT_FLEX);
        lv_style_set_flex_flow(&st, LV_FLEX_FLOW_ROW);
        lv_style_set_flex_main_place(&st, LV_FLEX_ALIGN_START);
        lv_style_set_flex_cross_place(&st, LV_FLEX_ALIGN_CENTER);
        lv_style_set_flex_track_place(&st, LV_FLEX_ALIGN_CENTER);
        lv_style_set_pad_column(&st, 10);
        init = true;
    }
    return &st;
}

void Menu::createValue(Item& item) {
    Row& it = *item.row;
    it.valueLbl = lv_label_create(it.obj);
    lv_obj_set_flex_grow(it.valueLbl, 1); // решта рядка, текст — праворуч
    lv_obj_set_style_text_align(it.valueLbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_color_t text, value;
    toneColors(Tone(it.tone), text, value);
    lv_obj_set_style_text_color(it.valueLbl, value, 0);
}

int32_t Menu::rowHeight(const Item& it) const {
    if (it.cardH)
        return it.cardH + 8;
    if (it.sep)
        return 2 * SEP_MARGIN + (it.text.empty() ? 1 : lv_font_get_line_height(ui::theme::font(14)));
    return plainH + (it.s ? SLIDER_GAP + SLIDER_H : 0);
}

int Menu::rowAt(int32_t y) const {
    for (int i = 0; i < int(items.size()); i++) {
        y -= rowHeight(items[size_t(i)]) + ROW_GAP;
        if (y < 0)
            return i;
    }
    return -1;
}

void Menu::placeRows() {
    int32_t y = 0;
    for (Item& it : items) {
        if (it.row)
            lv_obj_align(it.row->obj, LV_ALIGN_TOP_MID, 0, it.sep ? y + SEP_MARGIN : y);
        y += rowHeight(it) + ROW_GAP;
    }
    y = LV_MAX(0, y - ROW_GAP); // висота всього
    lv_obj_set_y(tail, LV_MAX(0, y - 1));
    lv_obj_update_layout(list);
    const int32_t most = LV_MAX(0, y - lv_obj_get_content_height(list));
    if (lv_obj_get_scroll_y(list) > most) // пунктів поменшало
        lv_obj_scroll_to_y(list, most, LV_ANIM_OFF);
}

// Як lv_obj_scroll_to_view, але вибраний рядок може ще не мати об'єктів
void Menu::scrollToSelected() {
    int32_t y = 0;
    for (int i = 0; i < sel; i++)
        y += rowHeight(items[size_t(i)]) + ROW_GAP;
    const int32_t h = rowHeight(items[size_t(sel)]), view = lv_obj_get_content_height(list);
    lv_point_t p; // де список зупиниться: попередній крок ще може їхати
    lv_obj_get_scroll_end(list, &p);
    int32_t to = p.y;
    if (y + h > to + view)
        to = y + h - view;
    if (y < to)
        to = y;
    if (to != p.y || to != lv_obj_get_scroll_y(list))
        lv_obj_scroll_to_y(list, to, animations ? LV_ANIM_ON : LV_ANIM_OFF);
}

void Menu::realize() {
    if (round || realizing)
        return;
    realizing = true;
    const int32_t top = lv_obj_get_scroll_y(list), bottom = top + lv_obj_get_content_height(list);
    int32_t y = 0;
    bool created = false;
    for (int i = 0; i < int(items.size()); i++) {
        Item& it = items[size_t(i)];
        const int32_t h = rowHeight(it);
        const int32_t away = y + h < top ? top - y - h : y > bottom ? y - bottom : 0; // px поза видимим
        if (!it.row && away <= plainH) {
            createRow(it);
            lv_obj_align(it.row->obj, LV_ALIGN_TOP_MID, 0, it.sep ? y + SEP_MARGIN : y);
            styleRow(i);
            created = true;
        } else if (it.row && !it.cardH && !it.s && away > KEEP_ROWS * plainH) { // повзунок — ні: його міг узяти палець
            dropRow(it);
        }
        y += h + ROW_GAP;
    }
    if (created)
        lv_obj_update_layout(list);
    realizing = false;
}

void Menu::createRowRect(Item& item) {
    Row& it = *item.row;
    it.obj = lv_obj_create(list);
    lv_obj_remove_style_all(it.obj);
    lv_obj_add_style(it.obj, rowStyle(), 0);
    lv_obj_set_height(it.obj, rowHeight(item));
    lv_obj_remove_flag(it.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(it.obj, LV_OBJ_FLAG_CLICKABLE); // дотики — onListClicked
    it.iconLbl = lv_label_create(it.obj);
    it.textLbl = lv_label_create(it.obj);
    if (item.s) {
        createValue(item); // решті — коли є що показати (refreshItem)
        // Повзунок — окремим рядком під назвою і значенням (в одному рядку на 280 px назва не влазила);
        // тач — тягнути (клік по ньому до списку не доходить)
        lv_obj_set_flex_flow(it.obj, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(it.obj, SLIDER_GAP, 0);
        it.bar = lv_slider_create(it.obj);
        lv_group_remove_obj(it.bar);
        lv_obj_set_size(it.bar, lv_pct(100), SLIDER_H);
        lv_obj_set_style_pad_all(it.bar, 4, LV_PART_KNOB);
        lv_obj_set_style_bg_color(it.bar, theme::surface2(), LV_PART_MAIN);
        lv_slider_set_range(it.bar, item.s->spec.min, item.s->spec.max);
        lv_slider_set_value(it.bar, item.s->spec.value, LV_ANIM_OFF);
        lv_obj_add_event_cb(it.bar, [](lv_event_t* e) {
            auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
            lv_obj_t* b = lv_event_get_current_target_obj(e);
            for (int i = 0; i < int(m->items.size()); i++)
                if (m->items[i].row && m->items[i].row->bar == b) {
                    if (m->sel != i)
                        m->selectAt(i, false);
                    m->setValueAt(i, lv_slider_get_value(b), true);
                    return;
                }
        }, LV_EVENT_VALUE_CHANGED, this);
    }
    refreshItem(item);
}

void Menu::styleRow(int i) {
    const Item& it = items[size_t(i)];
    if (it.sep || !it.row)
        return;
    setTone(i, i == moveIdx ? Moved : i == sel ? Selected : Normal);
    if (dimmed(i))
        lv_obj_set_style_text_opa(it.row->obj, LV_OPA_40, 0);
    else
        lv_obj_remove_local_style_prop(it.row->obj, LV_STYLE_TEXT_OPA, 0);
}

void Menu::highlightRect() {
    placeRows();
    for (int i = 0; i < int(items.size()); i++)
        styleRow(i);
    if (!items.empty())
        scrollToSelected();
    realize();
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

void Menu::onListClicked(lv_event_t* e) {
    auto* m = static_cast<Menu*>(lv_event_get_user_data(e));
    lv_indev_t* indev = lv_indev_active();
    if (!indev || movedTooFar(m))
        return;
    if (m->moveIdx >= 0) { // перенесення: тап — готово
        m->stopMove();
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(m->list, &a);
    const int i = m->rowAt(p.y - a.y1 + lv_obj_get_scroll_y(m->list));
    if (i < 0 || m->items[size_t(i)].sep)
        return;
    m->selectAt(i, false);
    m->activate(i);
}

// ---------------------------------------------------------------- спільне

void Menu::refreshItem(Item& item) {
    if (item.sep || item.cardH || !item.row)
        return;
    Row& it = *item.row;
    int32_t avail;
    if (round) {
        avail = lv_obj_get_width(root) * 78 / 100;
    } else {
        avail = lv_obj_get_content_width(list) - 24; // мінус pad_hor пункту
    }
    // "назва\tзначення": значення окремою міткою праворуч; круглий — рядок на всю ширину, шрифт менший
    std::string name = item.text.c_str();
    const size_t tab = name.find('\t');
    std::string value;
    if (tab != std::string::npos) {
        value = name.substr(tab + 1);
        name.resize(tab);
    }
    if (round) {
        const bool row = !value.empty();
        lv_obj_set_style_text_font(it.obj, row ? ui::theme::font(20) : ui::theme::font(28), 0);
        lv_obj_set_width(it.obj, row ? avail : LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(it.textLbl, row ? 1 : 0); // назва займає решту — значення притиснуте праворуч
    }
    const int32_t gap = lv_obj_get_style_pad_column(it.obj, 0);
    // Картинка (шлях) — під висоту рядка шрифту пункту
    const lv_draw_buf_t* img = nullptr;
    const char* icon = item.icon.c_str();
    if (*icon == '/') {
        const int32_t size = lv_font_get_line_height(lv_obj_get_style_text_font(it.iconLbl, 0));
        img = iconImage(icon, size);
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
        if (*icon && *icon != '/') {
            setLabelText(it.iconLbl, icon);
            lv_obj_remove_flag(it.iconLbl, LV_OBJ_FLAG_HIDDEN);
            avail -= textWidth(it.iconLbl, icon) + gap;
        } else {
            lv_obj_add_flag(it.iconLbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (!it.valueLbl && !value.empty())
        createValue(item);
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
        }
    }
    setLabelText(it.textLbl, name.c_str());
    fitLabel(it.textLbl, name.c_str(), avail, animations && !items.empty() && &item == &items[sel]);
    // Без тексту — ховаємо мітку, щоб відступ між іконкою і текстом не зсував іконку з центру
    if (item.text.empty())
        lv_obj_add_flag(it.textLbl, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(it.textLbl, LV_OBJ_FLAG_HIDDEN);

    if (round) {
        lv_obj_update_layout(it.obj); // ширина — для підкладки
        // Лише справжня зміна: вибір щокроку перебудовує мітки двох пунктів, а знімати маски заново — кілька мс
        std::string key = std::string(icon) + "\n" + item.text.c_str() + "\n" + std::to_string(int(lv_label_get_long_mode(it.textLbl))) + "\n" +
                          std::to_string(lv_obj_get_width(it.textLbl));
        if (it.view && key != it.viewKey)
            it.view->changed();
        it.viewKey = std::move(key);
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

void Menu::setText(int index, RcStr text) {
    index += off();
    if (index < off() || index >= int(items.size()) || items[size_t(index)].sep)
        return;
    Item& it = items[size_t(index)];
    if (it.s) { // повзунок: лише назва, значення — своє
        std::string nm = text.c_str();
        nm = nm.substr(0, nm.find('\t'));
        if (nm == it.s->name)
            return;
        it.s->name = nm;
        it.text = RcStr(sliderText(it));
    } else {
        const bool same = it.text == text;
        it.text = std::move(text); // і той самий текст: далі тримаємо його спільно з тим, хто поставив
        if (same)
            return; // не перебудовуємо (і не скидаємо прокрутку)
    }
    refreshItem(it);
    if (round)
        layoutRound();
}

void Menu::setIcon(int index, RcStr icon) {
    index += off();
    if (index < off() || index >= int(items.size()) || items[size_t(index)].sep)
        return;
    Item& it = items[size_t(index)];
    const bool same = it.icon == icon;
    it.icon = std::move(icon);
    if (same)
        return;
    refreshItem(it);
    if (round)
        layoutRound();
}

void Menu::setCallback(int index, Callback onActivate) {
    index += off();
    if (index >= off() && index < int(items.size()))
        items[index].cb = std::make_shared<Callback>(std::move(onActivate));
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
        layoutRound();
    else
        highlightRect();
}

void Menu::stopMove() {
    if (moveIdx < 0)
        return;
    moveIdx = -1;
    moveCb = nullptr;
    Callback end = std::move(moveEndCb); // копія: колбек може змінити меню
    moveEndCb = nullptr;
    if (round)
        layoutRound();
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
    moveIdx = sel = to;
    marquee = -1;
    updateMarquee();
    if (round) {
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
    dropRow(items[index]);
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
        dropRow(items[i]);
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
    if (items[index].s) {
        if (editIdx == index)
            stopEdit();
        else {
            stopEdit();
            selectAt(index, false);
            startEdit();
        }
        return;
    }
    // Копії: колбек може відкрити/закрити застосунок
    if (const std::shared_ptr<Callback> cb = items[index].cb) {
        if (*cb)
            (*cb)();
    } else if (ChangeCallback cb = index >= off() ? activateCb : nullptr) {
        cb(index - off());
    }
}

constexpr uint32_t SPIN_GAP_MS = 300; // довша перерва між кроками — новий рух
constexpr int BACK_TURNS = 5;
constexpr uint32_t SPIN_FLICK_MS = 800; // ривок (nilka::input): сам рух і тиша після нього

bool Menu::handle(const nilka::Event& e) {
    if (e.type >= nilka::EventType::KbdDown && e.type <= nilka::EventType::KbdRepeat)
        return false; // клавіша повернеться сюди кнопкою (ui.cpp fromKeyboard)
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
        const int st = items[editIdx].s->spec.step;
        int d = 0;
        if (e.type == nilka::EventType::Rotate)
            d = e.delta;
        else if (key && (e.key == nilka::Key::Right || e.key == nilka::Key::Up))
            d = 1;
        else if (key && (e.key == nilka::Key::Left || e.key == nilka::Key::Down))
            d = -1;
        if (d != 0) {
            setValueAt(editIdx, items[editIdx].s->spec.value + d * st, true);
            return true;
        }
        if (e.action == nilka::Action::Activate || e.action == nilka::Action::Back) {
            stopEdit();
            return true;
        }
        return e.action == nilka::Action::Next || e.action == nilka::Action::Prev;
    }
    // Ривок з повільним першим кроком: той крок уже прокрутив меню — натискаємо пункт, з якого почали
    if (e.spin && e.type == nilka::EventType::Rotate) {
        if (int32_t(e.time - spunAt) >= int32_t(SPIN_GAP_MS))
            spunFrom = sel;
        spunAt = e.time;
    } else if (e.spin && e.action == nilka::Action::Activate && spunFrom >= 0 && spunFrom < int(items.size()) &&
               int32_t(e.time - spunAt) < int32_t(SPIN_FLICK_MS))
        selectAt(spunFrom);
    // Швидкий рух енкодера далі за «назад», початий на ньому, — як тап. Час — з події: вона могла чекати кадру
    if (spinGestures() && e.type == nilka::EventType::Rotate) {
        const bool onBack = hasBack && sel == 0;
        if (int32_t(e.time - turnedAt) >= int32_t(SPIN_GAP_MS))
            backTurns = onBack ? 0 : -1;
        turnedAt = e.time;
        if (e.delta > 0)
            backTurns = -1;
        if (onBack && e.delta < 0) {
            if (backTurns >= 0 && (backTurns += e.count()) >= BACK_TURNS) {
                backTurns = -1;
                ignoreSpin(e.time);
                activate(0);
            }
            return true;
        }
    }
    // Прямокутний: ←→ на вибраному повзунку — значення (а не сторінка)
    if (key && (e.key == nilka::Key::Left || e.key == nilka::Key::Right) && sel < int(items.size()) && items[sel].s) {
        setValueAt(sel, items[sel].s->spec.value + (e.key == nilka::Key::Right ? 1 : -1) * items[sel].s->spec.step, true);
        return true;
    }
    // ↑↓ — на рядок, ←→ — на сторінку (прямокутний — скільки пунктів видно, круглий — 5)
    if ((e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) &&
        (e.key == nilka::Key::Left || e.key == nilka::Key::Right) && !items.empty()) {
        int page = 5;
        if (!round && list) {
            lv_obj_update_layout(list);
            page = LV_MAX(1, int(lv_obj_get_content_height(list) / (plainH + ROW_GAP)));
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
