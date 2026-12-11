#include "wallpaperconfig.h"

#include <nilka.h>

#include <stdio.h>

#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/ui.h"
#include "system/wallpaper.h"

namespace wp = ui::wallpaper;
namespace fs = nilka::fs;

namespace {

const uint32_t COLORS[] = {0x203040, 0x000000, 0x1E3A5F, 0x2E5E3A, 0x5C2A2A, 0x4A2F6B, 0x6B5A1E, 0x808080, 0x008080};
constexpr int N_COLORS = sizeof(COLORS) / sizeof(COLORS[0]);


} // namespace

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
    if (m == wp::Mode::Color) {
        char b[48];
        snprintf(b, sizeof(b), "%s\t#%06X", ui::tr("Color"), unsigned(wp::color()));
        menu->add(LV_SYMBOL_TINT, b, [this] {
            int i = 0;
            while (i < N_COLORS && COLORS[i] != wp::color())
                i++;
            wp::setColor(COLORS[(i + 1) % N_COLORS]);
            wp::apply();
            char t[48];
            snprintf(t, sizeof(t), "%s\t#%06X", ui::tr("Color"), unsigned(wp::color()));
            menu->setText(1, t);
        });
    }
    if (m == wp::Mode::Image) {
        menu->add(LV_SYMBOL_SHUFFLE, ui::trPair("Placement", ui::tr(wp::fitName(wp::fit()))).c_str(), [this] {
            wp::setFit(wp::Fit((int(wp::fit()) + 1) % 5));
            wp::apply();
            menu->setText(1, ui::trPair("Placement", ui::tr(wp::fitName(wp::fit()))).c_str());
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
