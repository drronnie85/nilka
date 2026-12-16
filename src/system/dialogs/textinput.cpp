#include "textinput.h"

#include "system/theme.h"

#include <math.h>
#include <string.h>

#include "system/appmanager.h"
#include "system/ui.h"

namespace ui {

namespace {

const lv_color_t COLOR_DIM = lv_color_hex(0x8A929C);

// ---- круглий: сторінки кільця (символи по одному байту, ASCII)
const char* const RING_PAGES[] = {
    "abcdefghijklmnopqrstuvwxyz",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "0123456789 .-_@!?#$%&*",
    "+=/:;,'\"()[]{}<>~^|\\`",
};
const char* const RING_PAGE_NAMES[] = {"abc", "ABC", "123", "#+="};
constexpr int RING_PAGE_COUNT = 4;

// ---- прямокутний: мапи lv_buttonmatrix (мають жити весь час)
#define KB_BOTTOM(a, b) LV_SYMBOL_CLOSE, a, b, " ", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK, ""
const char* const MAP_LOWER[] = {
    "1", "2", "3",  "4", "5", "6", "7",  "8", "9", "0", "\n", "q", "w", "e",  "r",
    "t", "y", "u",  "i", "o", "p", "\n", "a", "s", "d", "f",  "g", "h", "j",  "k",
    "l", "-", "\n", "z", "x", "c", "v",  "b", "n", "m", ".",  "@", "_", "\n", KB_BOTTOM("ABC", "#+="),
};
const char* const MAP_UPPER[] = {
    "1", "2", "3",  "4", "5", "6", "7",  "8", "9", "0", "\n", "Q", "W", "E",  "R",
    "T", "Y", "U",  "I", "O", "P", "\n", "A", "S", "D", "F",  "G", "H", "J",  "K",
    "L", "-", "\n", "Z", "X", "C", "V",  "B", "N", "M", ".",  "@", "_", "\n", KB_BOTTOM("abc", "#+="),
};
const char* const MAP_SYMBOLS[] = {
    "!", "?", "#",  "$", "%", "&", "*",  "+", "=", "/", "\n", "(",  ")", "[",  "]",
    "{", "}", "<",  ">", "^", "~", "\n", ":", ";", ",", "'",  "\"", "`", "|",  "\\",
    "-", "_", "\n", "1", "2", "3", "4",  "5", "6", "7", "8",  "9",  "0", "\n", KB_BOTTOM("abc", "ABC"),
};
#undef KB_BOTTOM
const char* const* const RECT_MAPS[] = {MAP_LOWER, MAP_UPPER, MAP_SYMBOLS};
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
    if (display().round)
        createRound();
    else
        createRect();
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
        lv_label_set_text(pageBtnLbl, RING_PAGE_NAMES[(page + 1) % RING_PAGE_COUNT]);
        buildRing();
    } else {
        page = (p + RECT_PAGE_COUNT) % RECT_PAGE_COUNT;
        lv_buttonmatrix_set_map(matrix, RECT_MAPS[page]);
        buildRows();
        moveRect(0, 0);
    }
}

void TextInput::finish() {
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

    lv_obj_t* title = lv_label_create(scr);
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

    // Кнопки: скасувати (без жесту), стерти, сторінка, OK
    lv_obj_t* bs = makeButton(scr, LV_SYMBOL_BACKSPACE, onButtonClicked, this);
    lv_obj_t* pg = makeButton(scr, "", onButtonClicked, this);
    lv_obj_t* ok = makeButton(scr, LV_SYMBOL_OK, onButtonClicked, this);
    lv_obj_t* cancel = makeButton(scr, LV_SYMBOL_CLOSE, onButtonClicked, this);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(0x505860), 0);
    pageBtnLbl = lv_obj_get_child(pg, 0);
    lv_obj_set_style_text_font(pageBtnLbl, ui::theme::font(14), 0);
    const int32_t bx[] = {-30, 26, 82, -86};
    lv_obj_t* btns[] = {bs, pg, ok, cancel};
    for (int i = 0; i < 4; i++) {
        lv_obj_set_size(btns[i], 48, 40);
        lv_obj_align(btns[i], LV_ALIGN_CENTER, bx[i], 70);
        lv_obj_set_user_data(btns[i], reinterpret_cast<void*>(intptr_t(i)));
    }

    setPage(0);
}

void TextInput::buildRing() {
    for (lv_obj_t* o : ring)
        lv_obj_delete(o);
    ring.clear();

    const char* chars = RING_PAGES[page];
    const int n = int(strlen(chars));
    const float r = float(LV_MIN(display().w, display().h)) / 2 - 20;
    for (int i = 0; i < n; i++) {
        lv_obj_t* l = lv_label_create(screen());
        const char ch[2] = {chars[i], 0};
        if (ch[0] == ' ') {
            lv_label_set_text(l, "spc");
            lv_obj_set_style_text_font(l, ui::theme::font(14), 0);
        } else {
            lv_label_set_text(l, ch);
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
        if (RING_PAGES[page][i] != ' ')
            lv_obj_set_style_text_font(ring[i], on ? ui::theme::font(28) : ui::theme::font(20), 0);
    }
    const char c = RING_PAGES[page][ringSel];
    const char ch[2] = {c, 0};
    lv_label_set_text(bigChar, c == ' ' ? "spc" : ch);
}

void TextInput::onRingClicked(lv_event_t* e) {
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    const int i = int(intptr_t(lv_obj_get_user_data(lv_event_get_current_target_obj(e))));
    self->highlightRing(i);
    self->type(std::string(1, RING_PAGES[self->page][i]));
}

void TextInput::onCenterClicked(lv_event_t* e) {
    auto* self = static_cast<TextInput*>(lv_event_get_user_data(e));
    self->typeSelected();
}

void TextInput::typeSelected() {
    type(std::string(1, RING_PAGES[page][ringSel]));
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

void TextInput::buildRows() {
    rows.clear();
    rows.emplace_back();
    uint32_t idx = 0;
    for (const char* const* m = RECT_MAPS[page]; **m; m++) {
        if (strcmp(*m, "\n") == 0) {
            rows.emplace_back();
            continue;
        }
        rows.back().push_back(idx++);
    }
    // Нижній ряд ширший: скасувати, сторінки, пробіл, стерти, OK
    const uint32_t last = idx - 6;
    const uint32_t widths[] = {2, 3, 3, 4, 3, 3};
    for (uint32_t i = 0; i < 6; i++)
        lv_buttonmatrix_set_button_width(matrix, last + i, widths[i]);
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
    const char* t = lv_buttonmatrix_get_button_text(matrix, index);
    if (!t)
        return;
    if (strcmp(t, LV_SYMBOL_BACKSPACE) == 0)
        backspace();
    else if (strcmp(t, LV_SYMBOL_CLOSE) == 0)
        close(); // скасувати — без колбека
    else if (strcmp(t, LV_SYMBOL_OK) == 0)
        finish();
    else if (strcmp(t, "abc") == 0)
        setPage(0);
    else if (strcmp(t, "ABC") == 0)
        setPage(1);
    else if (strcmp(t, "#+=") == 0)
        setPage(2);
    else
        type(t);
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
