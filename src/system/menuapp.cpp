#include "menuapp.h"

#include "appmanager.h"

namespace ui {

MenuApp::MenuApp(std::string title, bool back) : App("menu"), title(std::move(title)), back(back) {
}

MenuApp& MenuApp::add(const char* icon, std::string text, Menu::Callback onActivate) {
    entries.push_back({icon ? icon : "", std::move(text), std::move(onActivate)});
    return *this;
}

MenuApp& MenuApp::separator() {
    Entry e;
    e.sep = true;
    entries.push_back(std::move(e));
    return *this;
}

void MenuApp::setText(int i, std::string text) {
    if (i < 0 || i >= int(entries.size()))
        return;
    entries[size_t(i)].text = std::move(text);
    if (menu)
        menu->setText(i, entries[size_t(i)].text.c_str());
}

void MenuApp::setIcon(int i, std::string icon) {
    if (i < 0 || i >= int(entries.size()))
        return;
    entries[size_t(i)].icon = std::move(icon);
    if (menu)
        menu->setIcon(i, entries[size_t(i)].icon.c_str());
}

void MenuApp::onCreate() {
    menu = std::make_unique<Menu>(screen());
    menu->setTitle(title.c_str());
    if (back) {
        menu->setBack([this] {
            close();
        });
    }
    for (Entry& e : entries)
        if (e.sep)
            menu->addSeparator();
        else
            menu->add(e.icon.c_str(), e.text.c_str(), e.cb);
}

bool MenuApp::onEvent(const nilka::Event& e) {
    return menu->handle(e);
}

void MenuApp::openApp(App* app) {
    AppManager::open(app);
}

} // namespace ui
