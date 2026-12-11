#pragma once
// Мови інтерфейсу: англійська (у коді) і українська (таблиця в i18n.cpp), як gettext:
//   menu->add(icon, ui::tr("Settings"));
// Немає перекладу — повертається сам рядок. Формати теж перекладаються: snprintf(buf, n, ui::tr("Channel %u"), ch).
// Мова — prefs "ui"/"lang"; зміна — setLanguage + перебудова екранів (AppManager::rebuild).
#include <string>

namespace ui {

enum class Lang { En, Uk };

void loadLanguage(); // при старті
Lang language();
void setLanguage(Lang l); // зберігає; вже відкриті екрани не перекладаються самі
const char* languageShort(Lang l); // для значення пункту меню: "eng", "ua"
const char* languageName(Lang l); // назва мовою самої мови: "English", "Українська"

const char* tr(const char* en);
inline std::string tr(const std::string& en) {
    return tr(en.c_str());
}
// "Назва\tзначення" — обидві частини окремо (для пунктів меню)
std::string trPair(const char* name, const char* value);

} // namespace ui
