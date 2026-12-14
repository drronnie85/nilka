#pragma once
// Перегляд текстового файлу (txt, lua, state, log, json...): до 64 КБ, перенесення рядків.
// Енкодер / ↑↓ — прокрутка, ←→ — сторінка; тач — тягнути. Двійкові файли не відкриває (isTextFile).
#include <string>

#include "system/app.h"

class TextViewerApp : public ui::App {
public:
    explicit TextViewerApp(std::string path);
    // Готовий текст (опис застосунку тощо): title — першим рядком; тап / A — закрити
    static TextViewerApp* fromText(std::string title, std::string text);

    // Схоже на текст: перші 4 КБ без NUL і з малою часткою керівних символів
    static bool isTextFile(const std::string& path);

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void scroll(int32_t dy);

    std::string path;
    bool inline_ = false; // path — заголовок, text — вміст
    std::string text;
    lv_obj_t* box = nullptr;
    int32_t line = 20; // висота рядка, px
};
