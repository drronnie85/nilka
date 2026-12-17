#pragma once
// Lua-віджети робочого столу: картки над ярликами (Menu::addCard). Віджет — як у статусбарі (system/lua/widget.h), лише
// полотно більше; шукаються в share/widgets (/rom, пакети — /usr, свої — ~/.local). Які й у якому порядку — особисте
// "desktop"/"widgets". Працюють, лише поки робочий стіл на екрані: один таск від імені користувача сеансу.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <lvgl.h>
#include <nilka.h>

#include "system/lua/widget.h"

namespace deskwidgets {

constexpr const char* KIND = "widgets";

std::vector<std::string> layout();
void setLayout(const std::vector<std::string>& ids);

class Host : public std::enable_shared_from_this<Host> {
public:
    // Колбеки — під ui::Lock; після detach() не кличуться
    using Frame = std::function<void(const std::string& id)>;
    using NoTap = std::function<void(const std::string& id)>;
    Host(int w, int h, Frame onFrame, NoTap onNoTap);
    ~Host();

    void start();
    void detach(); // застосунок закривається (під ui::Lock)
    // Далі — під ui::Lock
    void setActive(bool on); // робочий стіл видно
    void setWidgets(const std::vector<luart::WidgetInfo>& ws);
    void tap(const std::string& id); // nilka.tap(); немає такої — onNoTap
    const lv_draw_buf_t* picture(const std::string& id) const; // останній кадр; nullptr — ще не було

    const int w, h;

private:
    void run();
    void store(const std::string& id, const void* drawBuf);

    struct Picture {
        std::string id;
        lv_draw_buf_t* buf;
    };
    Frame onFrame;
    NoTap onNoTap;
    std::vector<Picture> pictures; // під ui::Lock
    std::vector<luart::WidgetInfo> want; // під ui::Lock
    std::vector<std::string> taps; // під ui::Lock
    std::atomic<bool> quit{false}, active{true};
    std::atomic<uint32_t> serial{0};
    nilka::os::Signal wake;
};

} // namespace deskwidgets
