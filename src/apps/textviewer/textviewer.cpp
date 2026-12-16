#include "textviewer.h"

#include <stdio.h>

#include <nilka.h>

#include "system/i18n.h"
#include "system/screen.h"
#include "system/theme.h"

namespace fs = nilka::fs;

namespace {

constexpr size_t MAX_BYTES = 64 * 1024;

} // namespace

bool TextViewerApp::isTextFile(const std::string& path) {
    FILE* f = fs::open(path, "rb");
    if (!f)
        return false;
    unsigned char buf[4096];
    const size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    size_t ctrl = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = buf[i];
        if (c == 0)
            return false;
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != 0x1b && c != '\f')
            ctrl++;
    }
    return ctrl * 50 <= n; // до 2% керівних — ще текст
}

TextViewerApp::TextViewerApp(std::string path) : App("text"), path(std::move(path)) {
}

TextViewerApp* TextViewerApp::fromText(std::string title, std::string text) {
    auto* a = new TextViewerApp(std::move(title));
    a->inline_ = true;
    a->text = std::move(text);
    return a;
}

void TextViewerApp::onCreate() {
    const ui::Screen& s = ui::screen();
    lv_obj_t* scr = screen();

    std::string text = this->text;
    if (inline_) {
    } else if (FILE* f = fs::open(path, "rb")) {
        text.resize(MAX_BYTES);
        text.resize(fread(&text[0], 1, MAX_BYTES, f));
        const bool more = fgetc(f) != EOF;
        fclose(f);
        // \r\n -> \n, табуляція -> 4 пробіли
        std::string out;
        out.reserve(text.size());
        for (char c : text) {
            if (c == '\r')
                continue;
            if (c == '\t')
                out += "    ";
            else
                out += c;
        }
        text.swap(out);
        if (more)
            text += "\n\n...";
    } else {
        text = ui::tr("Can't read file");
    }
    if (text.empty())
        text = " ";

    // Контейнер прокрутки на весь екран; на круглому текст вужчий і з полями зверху/знизу,
    // щоб перший і останній рядки можна було докрутити до центру кола
    box = lv_obj_create(scr);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, lv_pct(100), lv_pct(100));
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
    const lv_font_t* font = s.round ? ui::theme::font(20) : ui::theme::font(14);
    line = lv_font_get_line_height(font);
    if (s.round) {
        lv_obj_set_style_pad_hor(box, s.w * 12 / 100, 0);
        lv_obj_set_style_pad_ver(box, s.h * 30 / 100, 0);
    } else {
        lv_obj_set_style_pad_hor(box, 6, 0);
        lv_obj_set_style_pad_ver(box, 4, 0);
    }

    // Назва файлу — першим рядком, приглушено
    lv_obj_t* title = lv_label_create(box);
    lv_label_set_text(title, inline_ ? path.c_str() : fs::basename(path).c_str());
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(title, font, 0);
    lv_obj_set_style_text_opa(title, LV_OPA_60, 0);

    lv_obj_t* body = lv_label_create(box);
    lv_label_set_text(body, text.c_str());
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_style_text_font(body, font, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, line / 2, 0);
}

void TextViewerApp::scroll(int32_t dy) {
    lv_obj_scroll_by_bounded(box, 0, -dy, LV_ANIM_ON);
}

bool TextViewerApp::onEvent(const nilka::Event& e) {
    using nilka::Action;
    const int32_t page = lv_obj_get_height(box) * 3 / 4;
    if (inline_ && e.action == Action::Activate) { // опис тощо: тап / A — закрити
        close();
        return true;
    }
    if (e.type == nilka::EventType::Rotate) {
        scroll(e.delta * line * 2);
        return true;
    }
    if (e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) {
        switch (e.key) {
        case nilka::Key::Down:
            scroll(line * 2);
            return true;
        case nilka::Key::Up:
            scroll(-line * 2);
            return true;
        case nilka::Key::Right:
            scroll(page);
            return true;
        case nilka::Key::Left:
            scroll(-page);
            return true;
        default:
            break;
        }
    }
    return false; // Back — закрити (AppManager)
}
