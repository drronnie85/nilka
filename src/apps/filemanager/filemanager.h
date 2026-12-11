#pragma once
// Файловий менеджер. Кожна папка — окремий застосунок у стеку, тож ".." / жест «назад» = на рівень вище.
//   корінь     — Flash / SD card (SD без картки — спроба змонтувати ще раз); Menu — властивості (обсяг/вільно)
//   папка      — папки, потім файли; Activate: папка — відкрити, файл — деталі; Menu (довгий тап / Start) — деталі
//   деталі     — розмір, перейменувати, видалити
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

class FileManagerApp : public ui::App {
public:
    explicit FileManagerApp(std::string path = "") : App("files"), path(std::move(path)) {
    }

    // Відкрити шлях тим, чим відкриває менеджер: папка — список, .lua — запуск, медіа — плеєр/переглядач
    // (гортання — сусідні файли тієї ж папки), текст — переглядач, ярлик .link — його ціль, інше — деталі.
    // Для робочого столу й ярликів. false — шляху немає.
    static bool openPath(const std::string& path);
    static void openDetails(const std::string& path);
    static const char* iconOf(const std::string& name, bool dir); // значок LV_SYMBOL_* за типом

protected:
    void onCreate() override;
    void onShow() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void reload();
    void buildRoot();
    void buildDir();
    void openEntry(int i, bool details);
    void openVolumeInfo(int i);

    std::string path; // "" — корінь
    std::unique_ptr<ui::Menu> menu;
    std::vector<nilka::fs::Entry> entries;
    int shown = 0;
};
