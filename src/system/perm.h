#pragma once
// Дозволи Lua-застосунків (як на Android): мережа, файли, мікрофон... — лише коли дозволив користувач.
//
// Застосунок — будь-який Lua-файл поза /rom. Таск, що його виконує, несе мітку (os::appTag), її успадковує все, що він
// запустив (os.execute, фонові команди, http). Мітка 0 — система або сам користувач: без обмежень; uid 0 (схвалений
// ui.require_admin, sudo lua) — теж. Ключ застосунку: "pkg:NAME" (пакет) або шлях + sha256 (власний скрипт: змінили — питати знову).
//
// Дозволи: net, files, location, mic, ble, pins, shell; ієрархія через крапку (net покриває net.http); "*" — повна
// довіра (і до особистих файлів) — лише командою perm. Відповіді — /etc/permissions/<користувач>.conf (пише лише ядро):
//   [pkg:tracker]
//   net=allow
// Питання (діалог / термінал) — lua/permlua.cpp; тут — стан, сховище й правила для файлів.
#include <string>
#include <vector>

namespace perm {

enum class Answer { Ask, Allow, Deny };
const char* answerName(Answer a); // "ask" | "allow" | "deny"

struct Kind {
    const char* name;
    const char* title; // англійською (ui::tr)
    const char* icon;
};
const std::vector<Kind>& kinds();
const Kind* kind(const std::string& name); // net.http -> net; nullptr — невідомий
bool valid(const std::string& name); // відомий або "*"

// Оголошений у маніфесті: -- @permission net "Завантажувати мапу"
struct Need {
    std::string name, reason;
};

// ---------------------------------------------------------------- застосунок, що працює

struct Start {
    std::string script;
    std::vector<std::string> userFiles; // шляхи, які набрав / вибрав сам користувач (nano FILE): доступні без files
    bool screen = false; // може питати на екрані
    int pid = 0;
};
int begin(const Start& s); // нова мітка для поточного таску (0 — без обмежень: /rom, root)
void end(int tag);
std::string title(int tag);
std::string id(int tag);
std::string script(int tag);
std::string reason(int tag, const std::string& name);
bool canAskOnScreen(int tag);

// Обмежений поточний таск? (мітка є й не root)
bool restricted();
// Стан дозволу застосунку: збережене -> відповідь до закриття -> Ask (пакет не оголосив — Deny)
Answer state(int tag, const std::string& name);
bool declared(int tag, const std::string& name); // свій скрипт — завжди так
void answer(int tag, const std::string& name, bool yes, bool remember);
bool firstNotice(int tag, const std::string& name); // true — ще не повідомляли (за цей запуск)

// Файли: правила для поточного таску (хук прав users)
bool mayAccess(const std::string& path, bool write);
bool wantsFiles(const std::string& path); // треба спитати files
void grant(int tag, const std::string& path, bool folder); // вибрано користувачем (ui.pick_file / pick_folder)
bool mkdirOwn(const std::string& path); // тека на шляху до своєї appdata: створити попри заборону; false — не така

// ---------------------------------------------------------------- перегляд і зміна (не для застосунків)

struct Item {
    std::string name, reason;
    Answer answer = Answer::Ask;
    bool declared = false;
};
struct App {
    std::string id, title, script;
    std::vector<Item> items;
    std::vector<int> pids; // працює зараз
};
std::string idOf(const std::string& script); // "" — без обмежень (/rom)
std::string displayId(const std::string& id); // "pkg:gps" -> "gps"
std::vector<App> list(const std::string& user); // пакети з дозволами й усе, що збережено
bool find(const std::string& user, const std::string& idOrScript, App& out);
// Змінити збережене; root — будь-чиє, решта — своє. Застосунку — ні
bool set(const std::string& user, const std::string& id, const std::string& name, Answer a, std::string* err = nullptr);
bool forget(const std::string& user, const std::string& id, std::string* err = nullptr); // усе про застосунок
void forgetPackage(const std::string& name); // пакет видалено — в усіх користувачів
void forgetUser(const std::string& user);

} // namespace perm
