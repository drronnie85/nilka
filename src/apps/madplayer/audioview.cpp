// MadPlayer: музика. Осцилограф із веселкою, назва, час і прогрес (на круглому — дуга по краю).
#include "mediaview.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include <nilka.h>

#include "system/feedback.h"
#include "system/screen.h"
#include "system/ui.h"
#include "system/i18n.h"
#include "system/theme.h"

namespace audio = nilka::audio;
namespace fs = nilka::fs;

// Відкриття треку у фоні: MOD/MIDI читаються цілком і проганяються для тривалості — це не для LVGL-таску
struct TrackJob {
    std::string path;
    std::atomic<bool> done{false};
    audio::StreamPtr stream;
    std::string error;
};

namespace {

const lv_color_t DIM = lv_color_hex(0x8A929C);

void openTask(void* arg) {
    auto* holder = static_cast<std::shared_ptr<TrackJob>*>(arg);
    std::shared_ptr<TrackJob> j = *holder;
    delete holder;
    j->stream = audio::openStream(j->path, &j->error);
    j->done = true;
}

std::string mmss(float s) {
    const int t = s > 0 ? int(s) : 0;
    char b[16];
    snprintf(b, sizeof(b), "%d:%02d", t / 60, t % 60);
    return b;
}

class AudioView : public MediaView {
public:
    explicit AudioView(lv_obj_t* screen);
    ~AudioView() override {
        if (voice)
            audio::stop(voice);
    }
    void open(const std::string& path, const std::string& pos) override;
    bool busy() const override {
        return job != nullptr;
    }
    void activate() override;
    void tick() override;
    bool hasVolume() const override {
        return true;
    }
    void volume(int d) override;
    bool ended() override {
        const bool e = justEnded;
        justEnded = false;
        return e;
    }

private:
    void refresh();
    static void onScopeDraw(lv_event_t* e);

    std::string path, pos;
    std::shared_ptr<TrackJob> job;
    audio::Voice voice = 0;
    bool finished = false, justEnded = false;
    std::string title, error;
    float dur = 0;
    int16_t samples[256] = {};
    uint32_t hue = 0;
    uint32_t volumeShownAt = 0;

    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* scopeObj = nullptr;
    lv_obj_t* timeLbl = nullptr;
    lv_obj_t* stateLbl = nullptr;
    lv_obj_t* progress = nullptr; // lv_arc (круглий) або lv_bar
};

AudioView::AudioView(lv_obj_t* screen) : MediaView(screen) {
    const ui::Screen& sc = ui::screen();
    lv_obj_t* c = safe;

    if (sc.round) {
        progress = lv_arc_create(root);
        const int32_t d = sc.w - 12;
        lv_obj_set_size(progress, d, d);
        lv_obj_center(progress);
        lv_arc_set_rotation(progress, 270);
        lv_arc_set_bg_angles(progress, 0, 360);
        lv_arc_set_range(progress, 0, 1000);
        lv_arc_set_value(progress, 0);
        lv_obj_remove_flag(progress, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(progress, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_width(progress, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(progress, lv_color_hex(0x262B33), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(progress, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(progress, 0, LV_PART_KNOB);
    }

    const int32_t cw = sc.safeW();
    titleLbl = lv_label_create(c);
    lv_label_set_text(titleLbl, "");
    lv_label_set_long_mode(titleLbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(titleLbl, sc.round ? cw : cw - 16);
    lv_obj_set_style_text_align(titleLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(titleLbl, LV_ALIGN_TOP_MID, 0, sc.round ? 8 : 2);

    scopeObj = lv_obj_create(c);
    lv_obj_remove_style_all(scopeObj);
    lv_obj_set_size(scopeObj, cw, sc.round ? 110 : 100);
    lv_obj_align(scopeObj, LV_ALIGN_CENTER, 0, sc.round ? -6 : -6);
    lv_obj_remove_flag(scopeObj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scopeObj, onScopeDraw, LV_EVENT_DRAW_MAIN, this);

    timeLbl = lv_label_create(c);
    lv_obj_set_style_text_color(timeLbl, DIM, 0);
    lv_label_set_text(timeLbl, "");
    stateLbl = lv_label_create(c);
    lv_obj_set_style_text_font(stateLbl, ui::theme::font(28), 0);
    lv_label_set_text(stateLbl, LV_SYMBOL_PLAY);
    if (sc.round) {
        lv_obj_align(timeLbl, LV_ALIGN_BOTTOM_MID, 0, -44);
        lv_obj_align(stateLbl, LV_ALIGN_BOTTOM_MID, 0, -4);
    } else {
        progress = lv_bar_create(c);
        lv_obj_set_size(progress, cw - 16, 6);
        lv_bar_set_range(progress, 0, 1000);
        lv_obj_align(progress, LV_ALIGN_BOTTOM_MID, 0, -40);
        lv_obj_align(timeLbl, LV_ALIGN_BOTTOM_LEFT, 8, -6);
        lv_obj_align(stateLbl, LV_ALIGN_BOTTOM_RIGHT, -8, -2);
    }
}

void AudioView::open(const std::string& p, const std::string& where) {
    if (job)
        return; // попередній ще відкривається
    if (voice) {
        audio::stop(voice);
        voice = 0;
    }
    path = p;
    pos = where;
    finished = justEnded = false;
    error.clear();
    dur = 0;
    title = fs::basename(path);
    job = std::make_shared<TrackJob>();
    job->path = path;
    nilka::os::startTask("track open", openTask, new std::shared_ptr<TrackJob>(job), 8192, 2, 0);
    refresh();
}

void AudioView::activate() {
    if (finished || (!voice && !job)) {
        open(path, pos);
        return;
    }
    if (voice)
        audio::setPaused(voice, !audio::paused(voice));
    refresh();
}

void AudioView::volume(int d) {
    int v = ui::feedback::volume() + d;
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    ui::feedback::setVolume(v);
    volumeShownAt = nilka::os::millis();
    refresh();
}

void AudioView::refresh() {
    // стан
    const char* st = job ? LV_SYMBOL_REFRESH : finished || !voice ? LV_SYMBOL_STOP : audio::paused(voice) ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
    lv_label_set_text(stateLbl, st);
    // назва
    std::string t = title;
    if (!pos.empty())
        t = pos + "  " + t;
    if (t != lv_label_get_text(titleLbl))
        lv_label_set_text(titleLbl, t.c_str());
    // час або гучність
    std::string line;
    if (nilka::os::millis() - volumeShownAt < 1500 && volumeShownAt) {
        line = LV_SYMBOL_VOLUME_MAX " " + std::to_string(ui::feedback::volume()) + "%";
    } else if (!error.empty()) {
        line = error;
    } else if (job) {
        line = ui::tr("Loading...");
    } else if (finished) {
        line = ui::tr("Finished");
    } else {
        const float at = voice ? audio::position(voice) : 0;
        line = mmss(at);
        if (dur > 0)
            line += " / " + mmss(dur);
        const int32_t v = dur > 0 ? int32_t(at / dur * 1000) : 0;
        if (ui::screen().round)
            lv_arc_set_value(progress, v > 1000 ? 1000 : v);
        else
            lv_bar_set_value(progress, v > 1000 ? 1000 : v, LV_ANIM_OFF);
    }
    if (line != lv_label_get_text(timeLbl))
        lv_label_set_text(timeLbl, line.c_str());
}

void AudioView::tick() {
    if (job && job->done) {
        std::shared_ptr<TrackJob> j = std::move(job);
        if (j->stream) {
            dur = j->stream->duration();
            voice = audio::playStream(std::move(j->stream));
            if (!voice)
                error = ui::tr(audio::available() ? "Can't play" : "No audio output");
        } else {
            error = j->error.empty() ? std::string(ui::tr("Can't open")) : j->error;
        }
    }
    if (voice && !job && !audio::playing(voice)) {
        voice = 0;
        finished = justEnded = true; // далі — MadPlayerApp::nextTrack
    }
    const bool live = voice && !audio::paused(voice);
    if (live)
        audio::scope(samples, 256);
    else
        memset(samples, 0, sizeof(samples));
    hue = (hue + 3) % 360;
    lv_obj_set_style_text_color(titleLbl, lv_color_hsv_to_rgb(uint16_t(hue), 60, 100), 0);
    lv_obj_invalidate(scopeObj);
    refresh();
}

void AudioView::onScopeDraw(lv_event_t* e) {
    auto* self = static_cast<AudioView*>(lv_event_get_user_data(e));
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(self->scopeObj, &a);
    const int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    const int32_t mid = a.y1 + h / 2;
    const int vol = ui::feedback::volume();
    const float boost = vol > 5 ? 100.0f / vol : 20.0f; // не залежить від гучності
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = 2;
    d.round_end = 1;
    d.round_start = 1;
    constexpr int STEP = 4;
    int32_t px = 0, py = 0;
    for (int i = 0; i < 256; i += STEP) {
        float v = self->samples[i] / 32768.0f * boost;
        v = v > 1 ? 1 : v < -1 ? -1 : v;
        const int32_t x = a.x1 + int32_t(int64_t(i) * (w - 1) / (256 - STEP));
        const int32_t y = mid - int32_t(v * (h / 2 - 2));
        if (i) {
            d.color = lv_color_hsv_to_rgb(uint16_t((self->hue + i) % 360), 100, 100);
            d.p1.x = px;
            d.p1.y = py;
            d.p2.x = x;
            d.p2.y = y;
            lv_draw_line(layer, &d);
        }
        px = x;
        py = y;
    }
}

} // namespace

std::unique_ptr<MediaView> makeAudioView(lv_obj_t* screen) {
    return std::make_unique<AudioView>(screen);
}
