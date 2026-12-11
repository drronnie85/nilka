#include "wallpaperconfig.h"

#include <nilka.h>

#include <stdio.h>

#include "system/dialogs/colorpicker.h"
#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/ui.h"
#include "system/wallpaper.h"

namespace wp = ui::wallpaper;
namespace fs = nilka::fs;

void WallpaperConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Wallpaper"));
    menu->setBack([this] {
        close();
    });
    rebuild();
}

void WallpaperConfigApp::rebuild() {
    const int sel = menu->selected();
    menu->clear();
    const wp::Mode m = wp::mode();
    menu->add(LV_SYMBOL_IMAGE, ui::trPair("Type", ui::tr(wp::modeName(m))).c_str(), [this] {
        wp::setMode(wp::Mode((int(wp::mode()) + 1) % 4)); // нема -> колір -> картинка -> скрипт
        wp::apply();
        ui::post([this] {
            rebuild();
        });
    });
    // Колір: тло в режимі «колір», а для картинки — поля навколо (по центру / вписати)
    if (m == wp::Mode::Color || m == wp::Mode::Image) {
        char b[48];
        snprintf(b, sizeof(b), "%s\t#%06X", ui::tr(m == wp::Mode::Color ? "Color" : "Background"), unsigned(wp::color()));
        menu->add(LV_SYMBOL_TINT, b, [this] {
            ui::pickColor(ui::tr("Color"), wp::color(), [this](uint32_t c) {
                wp::setColor(c);
                wp::apply();
                rebuild();
            });
        });
    }
    if (m == wp::Mode::Image) {
        menu->add(LV_SYMBOL_SHUFFLE, ui::trPair("Placement", ui::tr(wp::fitName(wp::fit()))).c_str(), [this] {
            wp::setFit(wp::Fit((int(wp::fit()) + 1) % 5));
            wp::apply();
            menu->setText(menu->selected(), ui::trPair("Placement", ui::tr(wp::fitName(wp::fit()))).c_str());
        });
    }
    if (m == wp::Mode::Image || m == wp::Mode::Lua) {
        const bool img = m == wp::Mode::Image;
        const std::string cur = img ? wp::imagePath() : wp::scriptPath();
        const std::string text = std::string(ui::tr("File")) + "\t" + (cur.empty() ? ui::tr("choose") : fs::basename(cur));
        menu->add(LV_SYMBOL_FILE, text.c_str(), [this, img, cur] {
            std::vector<std::string> exts;
            if (img)
                for (const char* const* e = wp::IMAGE_EXTS; *e; e++)
                    exts.push_back(*e);
            else
                exts.push_back("lua");
            ui::pickFile(ui::tr(img ? "Image" : "Script"), cur, exts, [this, img](const std::string& p) {
                if (img)
                    wp::setImage(p);
                else
                    wp::setScript(p);
                wp::apply();
                rebuild();
            });
        });
    }
    if (sel >= 0 && sel < menu->count())
        menu->select(sel, false);
}
