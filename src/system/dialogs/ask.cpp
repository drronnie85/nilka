#include "ask.h"

#include "system/theme.h"

#include <lvgl.h>

#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/ui.h"

namespace ui {

namespace {

// Заголовок і текст на підкладці (усе місце, що лишилось), знизу в ряд — «Так» (зелена) і «Ні» (червона).
// Фокус — кнопки групи застосунку: енкодер / стрілки перемикають, тап / A натискають; Back — скасувати.
class AskApp : public App {
public:
    AskApp(std::string title, std::string text, AskCallback cb, bool defaultYes)
        : App("ask"), title(std::move(title)), text(std::move(text)), cb(std::move(cb)), defaultYes(defaultYes) {
    }
    // Питання системи (makeSystemAsk)
    AskApp(std::string title, std::string text, std::string check, std::function<void(bool, bool)> cb)
        : App("ask"), title(std::move(title)), text(std::move(text)), check(std::move(check)), defaultYes(false), system(true) {
        this->cb = [this, cb](bool y) { cb(y, checked); };
    }

protected:
    void onCreate() override {
        lv_obj_t* root = content();
        lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(root, NILKA_DISPLAY_SMALL ? 2 : 10, 0);

        // Питання: підкладка як у пунктів меню (читається поверх шпалер), прокручується, якщо довге
        lv_obj_t* panel = lv_obj_create(root);
        lv_obj_remove_style_all(panel);
        lv_obj_set_width(panel, lv_pct(100));
        lv_obj_set_flex_grow(panel, 1);
        lv_obj_set_style_bg_color(panel, theme::surface(), 0);
        lv_obj_set_style_bg_opa(panel, 190, 0);
        lv_obj_set_style_radius(panel, 16, 0);
        lv_obj_set_style_pad_all(panel, NILKA_DISPLAY_SMALL ? 4 : 10, 0);
        lv_obj_set_style_pad_row(panel, NILKA_DISPLAY_SMALL ? 2 : 6, 0);
        lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_OFF);
        if (system) { // довге — з початку (хто питає), решта прокручується
            lv_obj_set_style_pad_all(panel, 6, 0);
            lv_obj_set_style_pad_row(panel, 0, 0);
        }
        lv_obj_remove_flag(panel, LV_OBJ_FLAG_CLICK_FOCUSABLE);

        lv_obj_t* t = lv_label_create(panel);
        lv_label_set_text(t, (system ? LV_SYMBOL_WARNING " " + title : title).c_str());
        lv_obj_set_width(t, lv_pct(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(t, ui::theme::font(28), 0);
        lv_obj_set_style_text_color(t, theme::text(), 0);
        if (!text.empty()) {
            lv_obj_t* l = lv_label_create(panel);
            lv_label_set_text(l, text.c_str());
            lv_obj_set_width(l, lv_pct(100));
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(l, ui::theme::font(20), 0);
            lv_obj_set_style_text_color(l, theme::textDim(), 0);
        }

        if (!check.empty()) {
            box = lv_checkbox_create(root);
            lv_checkbox_set_text(box, check.c_str());
            lv_obj_set_style_text_font(box, ui::theme::font(20), 0);
            lv_obj_set_style_text_color(box, theme::text(), 0);
            lv_obj_set_style_outline_width(box, 3, LV_STATE_FOCUS_KEY);
            lv_obj_set_style_outline_color(box, theme::text(), LV_STATE_FOCUS_KEY);
            lv_obj_set_style_outline_pad(box, 4, LV_STATE_FOCUS_KEY);
            lv_obj_set_style_radius(box, 8, 0);
        }

        lv_obj_t* row = lv_obj_create(root);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(row, 6, 0); // місце для рамки вибраної кнопки
        yes = button(row, tr("Yes"), lv_color_hex(0x2E9E4F));
        no = button(row, tr("No"), lv_color_hex(0xC8373A));
        lv_obj_update_layout(panel);
        if (lv_obj_get_scroll_bottom(panel) > 0 || lv_obj_get_scroll_top(panel) > 0)
            lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_group_focus_obj(defaultYes ? yes : no);
    }

    void onShow() override {
        shownAt = lv_tick_get();
        lv_group_focus_obj(defaultYes ? yes : no);
    }

private:
    lv_obj_t* button(lv_obj_t* parent, const char* label, lv_color_t color) {
        lv_obj_t* b = lv_button_create(parent);
        lv_obj_set_size(b, lv_pct(44), NILKA_DISPLAY_SMALL ? 24 : 44);
        lv_obj_set_style_radius(b, 22, 0);
        lv_obj_set_style_bg_color(b, color, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        // Вибрана кнопка — біла рамка (і на тачі, і з енкодера / кнопок)
        lv_obj_set_style_outline_width(b, 0, 0);
        lv_obj_set_style_outline_width(b, 3, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_width(b, 3, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_color(b, theme::text(), LV_STATE_FOCUSED);
        lv_obj_set_style_outline_color(b, theme::text(), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_pad(b, 2, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_pad(b, 2, LV_STATE_FOCUS_KEY);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, label);
        lv_obj_set_style_text_font(l, ui::theme::font(20), 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* self = static_cast<AskApp*>(lv_event_get_user_data(e));
            self->answer(lv_event_get_target_obj(e) == self->yes);
        }, LV_EVENT_CLICKED, this);
        return b;
    }

    void answer(bool v) {
        if (answered || (system && lv_tick_elaps(shownAt) < GUARD_MS))
            return;
        answered = true;
        checked = box && lv_obj_has_state(box, LV_STATE_CHECKED);
        // Колбек — після закриття (він може відкривати / закривати застосунки, зокрема той, що під нами)
        if (system) {
            if (cb)
                cb(v); // лише записує відповідь; застосунок ще живий (checked)
        } else {
            AskCallback f = cb;
            post([f, v] {
                if (f)
                    f(v);
            });
        }
        close();
    }

    static constexpr uint32_t GUARD_MS = 500;
    std::string title, text, check;
    AskCallback cb;
    bool defaultYes;
    bool answered = false;
    bool system = false, checked = false;
    uint32_t shownAt = 0;
    lv_obj_t* box = nullptr;
    lv_obj_t* yes = nullptr;
    lv_obj_t* no = nullptr;
};

} // namespace

App* makeAsk(std::string title, std::string text, AskCallback onAnswer, bool defaultYes) {
    return new AskApp(std::move(title), std::move(text), std::move(onAnswer), defaultYes);
}

App* makeSystemAsk(std::string title, std::string text, std::string check, std::function<void(bool, bool)> onAnswer) {
    return new AskApp(std::move(title), std::move(text), std::move(check), std::move(onAnswer));
}

void ask(std::string title, std::string text, AskCallback onAnswer, bool defaultYes) {
    AppManager::open(makeAsk(std::move(title), std::move(text), std::move(onAnswer), defaultYes));
}

} // namespace ui
