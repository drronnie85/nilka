#pragma once
// Файловий менеджер. Кожна папка — окремий застосунок у стеку, тож ".." / жест «назад» = на рівень вище.
//   корінь     — «Домашня», «Недавні» (що відкривали: ~/.config/nilka/recent), далі Flash / SD card (SD без картки — спроба змонтувати ще раз); Menu — властивості (обсяг/вільно)
//   папка      — папки, потім файли; Activate: папка — відкрити, файл — деталі; Menu (довгий тап / Start) — деталі
//   деталі     — розмір, перейменувати, видалити
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

class FileManagerApp : public ui::App {
public:
    // readOnly — лише перегляд (з «Деталей» застосунку): без «Нової папки», перейменування, видалення, налаштувань
    explicit FileManagerApp(std::string path = "", bool readOnly = false)
        : App("files"), path(std::move(path)), ro(readOnly) {
    }

    // Відкрити шлях тим, чим відкриває менеджер: папка — список, .lua — запуск, медіа — плеєр/переглядач
    // (гортання — сусідні файли тієї ж папки), текст — переглядач, ярлик .link — його ціль, інше — деталі.
    // Для робочого столу й ярликів. false — шляху немає.
    static bool openPath(const std::string& path);
    static void openDetails(const std::string& path);
    static void openReadOnly(const std::string& dir); // папка лише для перегляду (підпапки — теж)
    static void openVolume(const std::string& path); // властивості тому чи кореня (/sd, /flash, /home): місце, USB, Format
    // Значок за типом (LV_SYMBOL_*); .lua — з маніфесту (@icon) — для робочого столу (у Files — ім'я файлу і значок типу)
    static std::string iconOf(const std::string& path, bool dir);
    // Лише за типом (розширенням), без маніфесту — для списків файлів (Files, файлпікер)
    static const char* typeIcon(const std::string& name, bool dir);
    // Перечитати показаний список: колбек TextInput працює вже після onShow (папку створено, ім'я змінено)
    static void refresh();

protected:
    void onCreate() override;
    void onShow() override;
    void onHide() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void reload();
    void buildRoot();
    void buildDir();
    void openEntry(int i, bool details);
    void openVolumeInfo(int i);

    std::string path; // "" — корінь
    bool ro = false;
    std::unique_ptr<ui::Menu> menu;
    std::vector<nilka::fs::Entry> entries;
    int shown = 0;
    int places = 0; // корінь: скільки пунктів («Домашня», «Недавні») перед fs::roots()
};
