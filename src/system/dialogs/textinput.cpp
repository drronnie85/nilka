#include "textinput.h"

#include "system/theme.h"

#include <math.h>
#include <string.h>

#include "system/appmanager.h"
#include "system/ui.h"

namespace ui {

namespace {

const lv_color_t COLOR_DIM = lv_color_hex(0x8A929C);

// Сторінки: 0 малі, 1 великі (з розкладки), далі спільні для всіх мов
const char* const RING_COMMON[] = {"0123456789 .-_@!?#$%&*", "+=/:;,'\"()[]{}<>~^|\\`"};
const char* const RING_COMMON_NAMES[] = {"123", "#+="};
constexpr int RING_PAGE_COUNT = 4;

const char* const DIGITS = "1234567890";
const char* const RECT_SYMBOLS[] = {"!?#$%&*+=/", "()[]{}<>^~", ":;,'\"`|\\-_", "1234567890"};
constexpr int RECT_PAGE_COUNT = 3;

int32_t textWidth(lv_obj_t* obj, const char* txt) {
    const lv_font_t* f = lv_obj_get_style_text_font(obj, LV_PART_MAIN);
    return lv_text_get_width(txt, uint32_t(strlen(txt)), f, lv_obj_get_style_text_letter_space(obj, LV_PART_MAIN));
}

void eraseFirstUtf8(std::string& s) {
    size_t n = 1;
    while (n < s.size() && (uint8_t(s[n]) & 0xC0) == 0x80)
        n++;
    s.erase(0, n);
}

void eraseLastUtf8(std::string& s) {
    while (!s.empty()) {
        const uint8_t c = uint8_t(s.back());
        s.pop_back();
        if ((c & 0xC0) != 0x80)
            break;
    }
}

lv_obj_t* makeButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* user) {
    lv_obj_t* b = lv_button_create(parent);
    lv_group_remove_obj(b); // енкодер обробляємо самі
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

} // namespace

TextInput::TextInput(std::string title, std::string initial, bool masked, Done onDone) :
    App("textinput"), titleText(std::move(title)), text(std::move(initial)), masked(masked), onDone(std::move(onDone)) {
    setFullscreen(true); // статусбар закривав би символи клавіатури
}

void TextInput::onCreate() {
    layouts = keyboard::active();
    const std::string want = masked ? "en" : keyboard::last();
    for (size_t i = 0; i < layouts.size(); i++)
        if (layouts[i].id == want)
            layoutIdx = i;
    if (display().round)
        createRound();
    else
        createRect();
    updateText();
    if (masked) {
        prevLayout = keyboard::current();
        keyboard::setCurrent("en");
    }
    showKeys(!nilka::kbd::connected());
}

void TextInput::onDestroy() {
    if (masked)
        keyboard::setCurrent(prevLayout);
}

bool TextInput::onKeyboard(const nilka::Event& e) {
    namespace kbd = nilka::kbd;
    if (e.type == nilka::EventType::KbdUp)
        return false;
    const bool first = e.type == nilka::EventType::KbdDown;
    const uint8_t c = e.kbd.code;
    if (c == kbd::Enter || c == kbd::PadEnter) {
        if (first)
            finish();
        return true;
    }
    if (c == kbd::Esc) {
        if (first)
            close(); // скасувати — без колбека
        return true;
    }
    if (c == kbd::Backspace) {
        if (e.kbd.mods & kbd::Ctrl)
            text.clear();
        backspace();
    } else {
        const std::string s = keyboard::text(e);
        if (s.empty())
            return false; // стрілки — по екранній клавіатурі
        for (size_t i = 0; i < layouts.size(); i++) // розкладку міг змінити Win+Space
            if (layouts[i].id == keyboard::current())
                layoutIdx = i;
        type(s);
    }
    showKeys(false);
    return true;
}

void TextInput::showKeys(bool on) {
    if (on == keysShown)
        return;
    keysShown = on;
    if (on)
        setPage(page < 2 ? page : 0);
    if (display().round) {
        const uint32_t n = lv_obj_get_child_count(screen());
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t* o = lv_obj_get_child(screen(), int32_t(i));
            if (o != field && o != titleLbl && o != content())
                lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
        }
        lv_obj_align(titleLbl, LV_ALIGN_CENTER, 0, on ? -98 : -50);
        lv_obj_align(field, LV_ALIGN_CENTER, 0, on ? -64 : 0);
        lv_obj_set_width(field, on ? 190 : 300);
    } else {
        lv_obj_set_flag(matrix, LV_OBJ_FLAG_HIDDEN, !on);
    }
    updateText();
}

// ---------------------------------------------------------------- спільне

void TextInput::type(const std::string& s) {
    text += s;
    updateText();
}

void TextInput::backspace() {
    eraseLastUtf8(text);
    updateText();
}

void TextInput::setPage(int p) {
    if (display().round) {
        page = (p + RING_PAGE_COUNT) % RING_PAGE_COUNT;
        lv_label_set_text(pageBtnLbl, pageName((page + 1) % RING_PAGE_COUNT).c_str());
        if (layoutBtnLbl)
            lv_label_set_text(layoutBtnLbl, layout().shortName.c_str());
        buildRing();
    } else {
        page = (p + RECT_PAGE_COUNT) % RECT_PAGE_COUNT;
        buildMatrix();
        moveRect(0, 0);
    }
}

std::string TextInput::pageName(int p) const {
    if (p > 1)
        return RING_COMMON_NAMES[p - 2];
    std::string s;
    for (size_t i = 0; i < 3 && i < layout().ring[p].size(); i++)
        s += layout().ring[p][i];
    return s;
}

// Регістр лишається; зі сторінки символів — на малі
void TextInput::nextLayout() {
    layoutIdx = (layoutIdx + 1) % layouts.size();
    keyboard::setCurrent(layout().id);
    setPage(page < 2 ? page : 0);
}

void TextInput::finish() {
    if (!masked)
        keyboard::setLast(layout().id);
    // onDone — наступним циклом: колбек може відкрити інший застосунок, а це видаляє наш екран
    if (onDone) {
        Done cb = onDone;
        std::string t = text;
        post([cb, t] {
            cb(t);
        });
    }
    close();
}

void TextInput::updateText() {
    std::string s;
    if (masked && !reveal) {
        for (size_t i = 0; i < text.size(); i++)
            if ((uint8_t(text[i]) & 0xC0) != 0x80)
                s += LV_SYMBOL_BULLET;
    } else {
        s = text;
    }
    // Не влазить — показуємо кінець: «...хвіст»
    lv_obj_update_layout(field);
    const int32_t avail = lv_obj_get_content_width(field);
    if (textWidth(field, s.c_str()) > avail) {
        const int32_t dots = textWidth(field, "...");
        while (!s.empty() && textWidth(field, s.c_str()) + dots > avail)
            eraseFirstUtf8(s);
        s = "..." + s;
    }
    lv_label_set_text(field, s.c_str());
}

bool TextInput::onEvent(const nilka::Event& e) {
    using nilka::EventType;
    using nilka::Key;

    if (e.type == EventType::KbdDown || e.type == EventType::KbdRepeat || e.type == EventType::KbdUp)
        return onKeyboard(e);
    if (!keysShown && (e.type == EventType::Rotate || e.type == EventType::KeyDown || e.type == EventType::TouchDown)) {
        showKeys(true); // перший дотик / кнопка — лише показати екранну
        return e.type != EventType::TouchDown;
    }
    if (display().round) {
        if (e.type == EventType::Rotate) {
            highlightRing(ringSel + e.delta);
            return true;
        }
        if (e.type == EventType::KeyDown && e.key == Key::A) {
            typeSelected();
            return true;
        }
        return false; // жести: Back (від верхнього краю) — скасувати
    }

    if (e.type == EventType::Rotate) {
        // Сам лише енкодер: по всій клавіатурі підряд — з кінця ряду на початок наступного
        for (int i = abs(e.delta); i > 0; i--) {
            const int d = e.delta > 0 ? 1 : -1;
            const int c = col + d;
            if (c >= 0 && c < int(rows[row].size())) {
                moveRect(0, d);
            } else {
                row = (row + d + int(rows.size())) % int(rows.size());
                col = d > 0 ? 0 : int(rows[row].size()) - 1;
                moveRect(0, 0);
            }
        }
        return true;
    }
    if (e.type != EventType::KeyDown && e.type != EventType::KeyRepeat)
        return false;
    switch (e.key) {
        case Key::Up:
            moveRect(-1, 0);
            return true;
        case Key::Down:
            moveRect(1, 0);
            return true;
        case Key::Left:
            moveRect(0, -1);
            return true;
        case Key::Right:
            moveRect(0, 1);
            return true;
        case Key::A:
            if (e.type == EventType::KeyDown)
                pressKey(rows[row][col]);
            return true;
        case Key::B:
            if (text.empty())
                return e.type == EventType::KeyRepeat; // порожньо — Back закриє діалог
            backspace();
            return true;
        case Key::Select:
            if (e.type == EventType::KeyDown)
                setPage(page + 1);
            return true;
        case Key::Start:
            if (e.type == EventType::KeyDown)
                finish();
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------------- круглий

void TextInput::createRound() {
    lv_obj_t* scr = screen();

    lv_obj_t* title = titleLbl = lv_label_create(scr);
    lv_label_set_text(title, titleText.c_str());
    lv_obj_set_style_text_font(title, ui::theme::font(14), 0);
    lv_obj_set_style_text_color(title, COLOR_DIM, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -98);

    field = lv_label_create(scr);
    lv_obj_set_width(field, 190);
    lv_obj_set_style_text_align(field, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(field, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_pad_bottom(field, 4, 0);
    lv_obj_set_style_border_side(field, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(field, 2, 0);
    lv_obj_set_style_border_color(field, COLOR_DIM, 0);
    lv_obj_align(field, LV_ALIGN_CENTER, 0, -64);
    if (masked) {
        lv_obj_add_flag(field, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(
            field,
            [](lv_event_t* e) {
                auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
                self->reveal = !self->reveal;
                self->updateText();
            },
            LV_EVENT_CLICKED,
            this
        );
    }

    bigChar = lv_label_create(scr);
    lv_obj_set_style_text_font(bigChar, ui::theme::font(48), 0);
    lv_obj_set_style_text_color(bigChar, lv_theme_get_color_primary(scr), 0);
    lv_obj_add_flag(bigChar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(bigChar, 24);
    lv_obj_add_event_cb(bigChar, onCenterClicked, LV_EVENT_CLICKED, this);
    lv_obj_align(bigChar, LV_ALIGN_CENTER, 0, 2);

    // Кнопки зліва направо: скасувати (без жесту), стерти, розкладка (якщо їх кілька), сторінка, OK; число — onButtonClicked
    const bool multi = layouts.size() > 1;
    const int order[] = {3, 0, multi ? 4 : 1, multi ? 1 : 2, 2};
    const int count = multi ? 5 : 4;
    const int32_t width = multi ? 40 : 48, step = multi ? 42 : 56;
    for (int i = 0; i < count; i++) {
        const int id = order[i];
        lv_obj_t* b = makeButton(
            scr, id == 0 ? LV_SYMBOL_BACKSPACE : id == 2 ? LV_SYMBOL_OK : id == 3 ? LV_SYMBOL_CLOSE : "", onButtonClicked, this
        );
        lv_obj_set_size(b, width, 40);
        lv_obj_set_style_pad_hor(b, 0, 0);
        lv_obj_align(b, LV_ALIGN_CENTER, (2 * i - count + 1) * step / 2, 70);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(intptr_t(id)));
        if (id == 3)
            lv_obj_set_style_bg_color(b, lv_color_hex(0x505860), 0);
        if (id == 1 || id == 4) {
            lv_obj_t* l = lv_obj_get_child(b, 0);
            lv_obj_set_style_text_font(l, ui::theme::font(14), 0);
            (id == 1 ? pageBtnLbl : layoutBtnLbl) = l;
        }
    }

    setPage(0);
}

void TextInput::buildRing() {
    for (lv_obj_t* o : ring)
        lv_obj_delete(o);
    ring.clear();

    ringChars = page < 2 ? layout().ring[page] : keyboard::split(RING_COMMON[page - 2]);
    const int n = int(ringChars.size());
    const float r = float(LV_MIN(display().w, display().h)) / 2 - 20;
    for (int i = 0; i < n; i++) {
        lv_obj_t* l = lv_label_create(screen());
        if (ringChars[i] == " ") {
            lv_label_set_text(l, "spc");
            lv_obj_set_style_text_font(l, ui::theme::font(14), 0);
        } else {
            lv_label_set_text(l, ringChars[i].c_str());
        }
        const float a = (-90.0f + 360.0f * i / n) * 3.14159265f / 180.0f;
        lv_obj_align(l, LV_ALIGN_CENTER, int32_t(lroundf(r * cosf(a))), int32_t(lroundf(r * sinf(a))));
        lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(l, 8);
        lv_obj_set_user_data(l, reinterpret_cast<void*>(intptr_t(i)));
        lv_obj_add_event_cb(l, onRingClicked, LV_EVENT_CLICKED, this);
        ring.push_back(l);
    }
    highlightRing(0);
}

void TextInput::highlightRing(int index) {
    const int n = int(ring.size());
    if (n == 0)
        return;
    ringSel = ((index % n) + n) % n;
    const lv_color_t accent = lv_theme_get_color_primary(screen());
    for (int i = 0; i < n; i++) {
        const bool on = i == ringSel;
        lv_obj_set_style_text_color(ring[i], on ? accent : theme::text(), 0);
        lv_obj_set_style_text_opa(ring[i], on ? LV_OPA_COVER : LV_OPA_70, 0);
        if (ringChars[i] != " ")
            lv_obj_set_style_text_font(ring[i], on ? ui::theme::font(28) : ui::theme::font(20), 0);
    }
    lv_label_set_text(bigChar, ringChars[ringSel] == " " ? "spc" : ringChars[ringSel].c_str());
}

void TextInput::onRingClicked(lv_event_t* e) {
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    const int i = int(intptr_t(lv_obj_get_user_data(lv_event_get_current_target_obj(e))));
    self->highlightRing(i);
    self->typeSelected();
}

void TextInput::onCenterClicked(lv_event_t* e) {
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    self->typeSelected();
}

void TextInput::typeSelected() {
    type(ringChars[ringSel]);
}

void TextInput::onButtonClicked(lv_event_t* e) {
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    switch (intptr_t(lv_obj_get_user_data(lv_event_get_current_target_obj(e)))) {
        case 0:
            self->backspace();
            break;
        case 1:
            self->setPage(self->page + 1);
            break;
        case 2:
            self->finish();
            break;
        case 3:
            self->close(); // скасувати — без колбека
            break;
        case 4:
            self->nextLayout();
            break;
    }
}

// ---------------------------------------------------------------- прямокутний

void TextInput::createRect() {
    lv_obj_t* root = screen();
    // content() — теж дитина екрана і на весь екран: у flex-колонці він виштовхнув би все за край
    lv_obj_add_flag(content(), lv_obj_flag_t(LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN));
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 6, 0);
    lv_obj_set_style_pad_row(root, 4, 0);

    if (!titleText.empty()) {
        lv_obj_t* title = lv_label_create(root);
        lv_label_set_text(title, titleText.c_str());
        lv_obj_set_style_text_font(title, ui::theme::font(14), 0);
        lv_obj_set_style_text_color(title, COLOR_DIM, 0);
    }

    field = lv_label_create(root);
    lv_obj_set_width(field, lv_pct(100));
    lv_label_set_long_mode(field, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(field, theme::surface(), 0);
    lv_obj_set_style_radius(field, 6, 0);
    lv_obj_set_style_pad_hor(field, 8, 0);
    lv_obj_set_style_pad_ver(field, 4, 0);

    matrix = lv_buttonmatrix_create(root);
    lv_group_remove_obj(matrix); // кнопки обробляємо самі (2D-навігація)
    lv_obj_set_width(matrix, lv_pct(100));
    lv_obj_set_flex_grow(matrix, 1);
    lv_obj_set_style_pad_all(matrix, 0, 0);
    lv_obj_set_style_pad_gap(matrix, 3, 0);
    lv_obj_set_style_border_width(matrix, 0, 0);
    lv_obj_set_style_bg_opa(matrix, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_font(matrix, ui::theme::font(14), LV_PART_ITEMS);
    lv_obj_set_style_radius(matrix, 4, LV_PART_ITEMS);
    // Вибрану кнопку LVGL малює зі станом самої матриці — тримаємо її «у фокусі»
    lv_obj_add_state(matrix, LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(matrix, lv_theme_get_color_primary(matrix), LV_PART_ITEMS | LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(matrix, 0, LV_PART_ITEMS | LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(matrix, 0, LV_PART_MAIN | LV_STATE_FOCUSED);
    lv_obj_add_event_cb(matrix, onMatrixEvent, LV_EVENT_VALUE_CHANGED, this);

    setPage(0);
}

// Сторінка сітки: цифри й ряди розкладки (або символи), знизу — службові кнопки
void TextInput::buildMatrix() {
    std::vector<std::string> ls; // LVGL дивиться на стару мапу, доки не отримає нову
    acts.clear();
    rows.clear();
    auto add = [&](const std::string& text, Act act, int pg = 0) {
        rows.back().push_back(uint32_t(acts.size()));
        acts.push_back({act, pg});
        ls.push_back(text);
    };
    auto addRow = [&](const keyboard::Chars& chars) {
        rows.emplace_back();
        for (const std::string& ch : chars)
            add(ch, Act::Type);
        ls.push_back("\n");
    };
    if (page < 2) {
        addRow(keyboard::split(DIGITS));
        for (const keyboard::Chars& r : layout().rows[page])
            addRow(r);
    } else {
        for (const char* r : RECT_SYMBOLS)
            addRow(keyboard::split(r));
    }
    const bool multi = layouts.size() > 1;
    rows.emplace_back();
    add(LV_SYMBOL_CLOSE, Act::Cancel);
    add(pageName(page == 0 ? 1 : 0), Act::Page, page == 0 ? 1 : 0);
    add(page == 2 ? pageName(1) : "#+=", Act::Page, page == 2 ? 1 : 2);
    if (multi)
        add(layout().shortName, Act::Layout);
    add(" ", Act::Type);
    add(LV_SYMBOL_BACKSPACE, Act::Erase);
    add(LV_SYMBOL_OK, Act::Ok);

    std::vector<const char*> m;
    for (const std::string& l : ls)
        m.push_back(l.c_str());
    m.push_back("");
    lv_buttonmatrix_set_map(matrix, m.data());
    labels = std::move(ls); // переміщення вектора адрес рядків не міняє
    map = std::move(m);
    // Нижній ряд ширший
    const std::vector<uint32_t>& bottom = rows.back();
    for (size_t i = 0; i < bottom.size(); i++)
        lv_buttonmatrix_set_button_width(matrix, bottom[i], i == 0 ? 2 : labels[labels.size() - bottom.size() + i] == " " ? 4 : 3);
}

void TextInput::moveRect(int dRow, int dCol) {
    const int nRows = int(rows.size());
    row = LV_CLAMP(0, row, nRows - 1);
    if (dRow) {
        // Зберігаємо горизонтальну позицію пропорційно (нижній ряд має менше кнопок)
        const float rel = (col + 0.5f) / float(rows[row].size());
        row = (row + dRow + nRows) % nRows;
        col = int(rel * rows[row].size());
    }
    const int n = int(rows[row].size());
    col = ((col + dCol) % n + n) % n;
    lv_buttonmatrix_set_selected_button(matrix, rows[row][col]);
}

void TextInput::pressKey(uint32_t index) {
    if (index >= acts.size())
        return;
    const KeyAct a = acts[index];
    switch (a.act) {
        case Act::Type:
            type(lv_buttonmatrix_get_button_text(matrix, index));
            break;
        case Act::Cancel:
            close(); // скасувати — без колбека
            break;
        case Act::Page:
            setPage(a.page);
            break;
        case Act::Layout:
            nextLayout();
            break;
        case Act::Erase:
            backspace();
            break;
        case Act::Ok:
            finish();
            break;
    }
}

void TextInput::onMatrixEvent(lv_event_t* e) {
    // Тач: синхронізуємо курсор з натиснутою кнопкою і натискаємо її
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    const uint32_t id = lv_buttonmatrix_get_selected_button(self->matrix);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE)
        return;
    for (int r = 0; r < int(self->rows.size()); r++)
        for (int c = 0; c < int(self->rows[r].size()); c++)
            if (self->rows[r][c] == id) {
                self->row = r;
                self->col = c;
            }
    self->pressKey(id);
    self->moveRect(0, 0);
}

} // namespace ui
