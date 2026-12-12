#pragma once
// Налаштування Lua-застосунку за його маніфестом (@config у коментарях на початку скрипта, див. system/lua/manifest.h):
// пункт на кожне поле «назва  значення»; bool — перемикач, select — список, number — ui::pickNumber,
// text/password — TextInput, color — pickColor. Зберігається одразу. Довгий тап / Start — підказка (help).
// Далі — «Скинути» і рядки інформації (опис, автор, версія).
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "system/app.h"
#include "system/lua/manifest.h"
#include "system/widgets/menu.h"

class LuaConfigApp : public ui::App {
public:
    explicit LuaConfigApp(std::string script);
    bool changed() const {
        return dirty;
    }
    // Іконка скрипта для меню: картинка з @icon (якщо файл є), символ з @icon або LV_SYMBOL_PLAY
    static std::string iconFor(const luart::Manifest& m);
    // Рядки «про застосунок» для меню деталей: {іконка, текст} — назва, автор, версія, опис (що є в маніфесті)
    static std::vector<std::pair<std::string, std::string>> aboutRows(const luart::Manifest& m);

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void edit(int i);
    void set(int i, const std::string& value);
    std::string itemText(int i) const;
    void askReset();

    luart::Manifest m;
    luart::ConfigValues values;
    std::unique_ptr<ui::Menu> menu;
    bool dirty = false;
};
