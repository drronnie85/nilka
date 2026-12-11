#include "ask.h"

#include <lvgl.h>

#include <memory>
#include <vector>

#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/ui.h"
#include "system/widgets/menu.h"

namespace ui {

namespace {

class AskApp : public App {
public:
    AskApp(std::string title, std::string text, AskCallback cb, bool defaultYes)
        : App("ask"), title(std::move(title)), text(std::move(text)), cb(std::move(cb)), defaultYes(defaultYes) {
    }

protected:
    void onCreate() override {
        menu = std::make_unique<Menu>(screen());
        menu->setTitle(title.c_str());
        menu->setBack([this] {
            close();
        });
        int lines = 0;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos)
                end = text.size();
            if (end > start) {
                menu->add(nullptr, text.substr(start, end - start).c_str());
                lines++;
            }
            start = end + 1;
        }
        menu->add(LV_SYMBOL_OK, tr("Yes"), [this] {
            answer(true);
        });
        menu->add(LV_SYMBOL_CLOSE, tr("No"), [this] {
            answer(false);
        });
        menu->select(defaultYes ? lines : lines + 1, false);
    }

    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void answer(bool yes) {
        if (answered)
            return;
        answered = true;
        // Колбек — після закриття (він може відкривати / закривати застосунки, зокрема той, що під нами)
        AskCallback f = cb;
        post([f, yes] {
            if (f)
                f(yes);
        });
        close();
    }

    std::string title, text;
    AskCallback cb;
    bool defaultYes;
    bool answered = false;
    std::unique_ptr<Menu> menu;
};

} // namespace

App* makeAsk(std::string title, std::string text, AskCallback onAnswer, bool defaultYes) {
    return new AskApp(std::move(title), std::move(text), std::move(onAnswer), defaultYes);
}

void ask(std::string title, std::string text, AskCallback onAnswer, bool defaultYes) {
    AppManager::open(makeAsk(std::move(title), std::move(text), std::move(onAnswer), defaultYes));
}

} // namespace ui
