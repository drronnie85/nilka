#pragma once
// Settings -> Autorun: вміст /home/autorun (скрипти й посилання) зі станом; «Додати» — ui::pickFile (.lua) ->
// посилання; довгий тап / Start на пункті — прибрати (з підтвердженням).
#include <memory>
#include <vector>

#include "services/autorun/autorun.h"
#include "system/app.h"
#include "system/widgets/menu.h"

class AutorunConfigApp : public ui::App {
public:
    AutorunConfigApp() : App("autorun") {
    }

protected:
    void onCreate() override;
    void onShow() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void rebuild();
    void askRemove(int i);
    std::unique_ptr<ui::Menu> menu;
    std::vector<autorun::Entry> entries;
    int shown = 0;
};
