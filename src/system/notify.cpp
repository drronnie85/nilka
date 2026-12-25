#include "notify.h"

#include <deque>
#include <utility>

#include "screen.h"
#include "sounds.h"
#include "ui.h"
#include "system/theme.h"

namespace ui {

namespace {

constexpr uint32_t SLIDE_MS = 220;
constexpr uint32_t PROGRESS_MS = 30000; // довші — «Створюється копія...»: триває, доки не прийде наступне (підсумок)

struct Item {
    std::string text;
    uint32_t ms;
};

// Усе нижче — під Lock
std::deque<Item> queue;
lv_obj_t* pill = nullptr;
uint32_t serial = 0;
bool leaving = false; // pill уже їде вниз (замінюється наступним)

void showNext();

// Позиція «показано» (від низу екрана): на круглому вище, щоб пігулка була всередині кола
int32_t restY() {
    return screen().round ? -28 : -8;
}

// Рух — синхронно (lv_obj_update_layout), щоб інвалідація лягла в QuietOverlayChange
void slideExec(void* obj, int32_t v) {
    QuietOverlayChange q;
    lv_obj_set_y(static_cast<lv_obj_t*>(obj), v);
    lv_obj_update_layout(static_cast<lv_obj_t*>(obj));
}

void slide(lv_obj_t* o, int32_t from, int32_t to, uint32_t delay, lv_anim_completed_cb_t done) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, slideExec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, to > from ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    if (done)
        lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

void hidden(lv_anim_t* a) {
    {
        QuietOverlayChange q;
        lv_obj_delete(static_cast<lv_obj_t*>(a->var));
    }
    pill = nullptr;
    leaving = false;
    showNext();
}

void shown(lv_anim_t* a) {
    // Тримаємо ms (затримка анімації) і ховаємо вниз
    auto* o = static_cast<lv_obj_t*>(a->var);
    const uint32_t ms = uint32_t(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(o)));
    slide(o, restY(), lv_obj_get_height(o) + 4, ms, hidden);
}

void showNext() {
    if (pill || queue.empty())
        return;
    Item it = std::move(queue.front());
    queue.pop_front();
    while (it.ms >= PROGRESS_MS && !queue.empty()) { // уже скінчилось, показувати нічого
        it = std::move(queue.front());
        queue.pop_front();
    }
    QuietOverlayChange q;
    serial++;

    const Screen& s = screen();
    pill = lv_label_create(lv_layer_top());
    lv_label_set_text(pill, it.text.c_str());
    lv_label_set_long_mode(pill, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(pill, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(pill, ui::theme::font(14), 0);
    lv_obj_set_style_text_color(pill, lv_color_white(), 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(0x2A3440), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(pill, 14, 0);
    lv_obj_set_style_pad_ver(pill, 7, 0);
    // Ширина — за текстом, але не ширше за безпечну зону (на круглому — щоб влізти в низ кола)
    const int32_t maxW = s.round ? s.safeW() * 85 / 100 : s.w - 20;
    lv_point_t sz;
    lv_text_get_size(&sz, it.text.c_str(), ui::theme::font(14), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_width(pill, LV_MIN(sz.x + 28 + 1, maxW));
    lv_obj_set_user_data(pill, reinterpret_cast<void*>(uintptr_t(it.ms)));
    lv_obj_align(pill, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_update_layout(pill);
    slide(pill, lv_obj_get_height(pill) + 4, restY(), 0, shown);
}

} // namespace

void notify(const std::string& text, uint32_t ms, NotifyKind kind) {
    {
        Lock l;
        queue.push_back({text, ms});
        if (pill && !leaving && lv_obj_get_user_data(pill) >= reinterpret_cast<void*>(uintptr_t(PROGRESS_MS))) {
            lv_anim_delete(pill, slideExec);
            slide(pill, lv_obj_get_style_y(pill, LV_PART_MAIN), lv_obj_get_height(pill) + 4, 0, hidden);
            leaving = true;
        }
        showNext();
    }
    if (kind != NotifyKind::Silent)
        sounds::play(kind == NotifyKind::Error ? sounds::Event::Error : sounds::Event::Notify);
}

bool notifyActive() {
    Lock l;
    return pill != nullptr;
}

lv_obj_t* notifyPill(uint32_t* s) {
    if (s)
        *s = serial;
    return pill;
}

} // namespace ui
