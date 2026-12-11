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

protected:
    void onCreate() override;
    void onShow() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void reload();
    void buildRoot();
    void buildDir();
    void openEntry(int i, bool details);
    void openMedia(int i, int kind); // 0 аудіо, 1 зображення, 2 відео
    void openVolumeInfo(int i);

    std::string path; // "" — корінь
    std::unique_ptr<ui::Menu> menu;
    std::vector<nilka::fs::Entry> entries;
    int shown = 0;
};
