// screen — сеанс оболонки, що живе окремо від з'єднання: від'єднатися (Ctrl-A d, обрив ssh / telnet) і підключитися знову
// з будь-якого іншого сеансу. Екземпляр — свій таск "screen" з Terminal; його вивід — у кільце (RING), яке показує
// підключений клієнт — команда screen / screen -r у звичайному сеансі: клавіші — туди, нове з кільця — на екран.
// Вікон, поділу екрана й прокрутки, як у GNU screen, немає; клавіші — Ctrl-A: d — від'єднатись, k — завершити,
// a або Ctrl-A — надіслати сам Ctrl-A.
#include <algorithm>
#include <memory>
#include <mutex>

#include "cmdutil.h"
#include "system/perm.h"
#include "system/users.h"
#include "terminal.h"

namespace shell {

namespace {

constexpr size_t RING = 16 * 1024, MAX_SCREENS = 4, MAX_INPUT = 4096;

struct Screen {
    int id = 0;
    int uid = 0;
    std::string user, name;
    std::string first; // команда, з якої почати
    std::atomic<bool> dead{false}, kill{false};

    std::mutex m;
    std::string ring;   // останні RING байтів виводу
    uint64_t total = 0; // скільки написано всього
    std::string input;
    int cols = 0, rows = 0;
    bool repaint = false; // щойно підключились — повноекранній програмі перемалювати
    uint32_t client = 0;  // номер підключення; 0 — нікого. Нове (-d -r) витісняє старе

    struct Out : Output {
        Screen& s;
        explicit Out(Screen& s) : s(s) {
        }
        void write(const char* d, size_t n) override {
            std::lock_guard<std::mutex> l(s.m);
            s.ring.append(d, n);
            s.total += n;
            if (s.ring.size() > RING * 5 / 4) // зсув — не на кожен запис
                s.ring.erase(0, s.ring.size() - RING);
        }
    } out{*this};
};

std::mutex listMutex;
std::vector<std::shared_ptr<Screen>> screens;

void screenTask(void* p) {
    auto* holder = static_cast<std::shared_ptr<Screen>*>(p);
    const std::shared_ptr<Screen> s = *holder;
    delete holder;
    {
        Terminal term(s->out, s->user, "screen " + std::to_string(s->id));
        {
            std::lock_guard<std::mutex> l(s->m);
            term.resize(s->cols, s->rows);
        }
        term.start();
        term.shell().env["STY"] = std::to_string(s->id) + "." + s->name; // ознака: ми всередині screen
        std::string in = s->first.empty() ? "" : s->first + "; exit\r";
        while (term.alive() && !s->kill) {
            int c, r;
            bool repaint;
            {
                std::lock_guard<std::mutex> l(s->m);
                in += s->input;
                s->input.clear();
                c = s->cols;
                r = s->rows;
                repaint = s->repaint;
                s->repaint = false;
            }
            term.resize(c, r, repaint);
            for (char ch : in)
                term.key(uint8_t(ch));
            in.clear();
            term.poll();
            nilka::os::sleepMs(10);
        }
    }
    {
        std::lock_guard<std::mutex> l(listMutex);
        screens.erase(std::remove(screens.begin(), screens.end(), s), screens.end());
    }
    s->dead = true;
}

std::vector<std::shared_ptr<Screen>> visible(const Shell& sh) { // root — усі, інші — свої
    std::lock_guard<std::mutex> l(listMutex);
    std::vector<std::shared_ptr<Screen>> v;
    for (const auto& s : screens)
        if (!sh.uid || s->uid == sh.uid)
            v.push_back(s);
    return v;
}

bool attached(Screen& s) {
    std::lock_guard<std::mutex> l(s.m);
    return s.client != 0;
}

// ESC [ 8 ; рядки ; стовпці t — розмір вікна від Terminal::resize; -> довжина послідовності, 0 — не вона,
// -1 — ще не вся
int resizeSequence(const std::string& b, size_t at, int& rows, int& cols) {
    static constexpr char HEAD[] = "\x1b[8;";
    const size_t have = b.size() - at;
    if (b.compare(at, std::min<size_t>(have, 4), HEAD, std::min<size_t>(have, 4)) != 0)
        return 0;
    if (have < 4)
        return have == 1 ? 0 : -1; // самотній ESC — клавіша, не чекаємо
    size_t e = at + 4;
    while (e < b.size() && (isdigit(uint8_t(b[e])) || b[e] == ';'))
        e++;
    if (e == b.size())
        return e - at > 16 ? 0 : -1;
    return b[e] == 't' && sscanf(b.c_str() + at + 4, "%d;%d", &rows, &cols) == 2 ? int(e - at + 1) : 0;
}

void attach(Shell& sh, const std::shared_ptr<Screen>& s) {
    static std::atomic<uint32_t> counter{0};
    const uint32_t me = ++counter;
    uint64_t pos;
    std::string chunk;
    {
        std::lock_guard<std::mutex> l(s->m);
        s->client = me;
        const int c = atoi(sh.getenv("COLUMNS").c_str()), r = atoi(sh.getenv("LINES").c_str());
        if (c > 0 && r > 0) {
            s->cols = c;
            s->rows = r;
        }
        s->repaint = true;
        chunk = s->ring;
        if (s->total > chunk.size()) { // початок утрачено — з цілого рядка
            const size_t nl = chunk.find('\n');
            chunk.erase(0, nl == std::string::npos ? 0 : nl + 1);
        }
        pos = s->total;
    }
    sh.rawKeys = true; // ^C і ^Z — теж туди
    sh.term().print("\x1b[H\x1b[2J");
    const uint32_t start = nilka::os::millis();
    std::string keys;
    bool command = false; // натиснули Ctrl-A
    const char* bye = nullptr;
    while (!bye) {
        if (!chunk.empty())
            sh.term().print(chunk);
        chunk.clear();
        const bool dead = s->dead; // до читання кільця: останній вивід показати
        {
            std::lock_guard<std::mutex> l(s->m);
            const uint64_t lag = s->total - pos;
            if (lag) {
                const size_t n = size_t(std::min<uint64_t>(lag, s->ring.size()));
                chunk.assign(s->ring, s->ring.size() - n, n);
                pos = s->total;
            }
            if (s->client != me)
                bye = "attached elsewhere";
        }
        if (bye || !chunk.empty())
            continue;
        if (dead) {
            bye = "terminated";
            break;
        }
        uint8_t b[128];
        const int n = sh.readRaw(b, sizeof(b));
        if (n < 0) {
            bye = "detached"; // з'єднання розірвано або kill
            break;
        }
        for (int i = 0; i < n; i++)
            if (!((b[i] == '\n' || !b[i]) && nilka::os::millis() - start < 150)) // хвіст Enter, яким запустили команду
                keys += char(b[i]);
        std::string send;
        size_t i = 0;
        while (i < keys.size() && !bye) {
            int rows = 0, cols = 0;
            const int seq = keys[i] == '\x1b' ? resizeSequence(keys, i, rows, cols) : 0;
            if (seq < 0)
                break;
            if (seq > 0) {
                std::lock_guard<std::mutex> l(s->m);
                s->cols = cols;
                s->rows = rows;
                i += size_t(seq);
                continue;
            }
            const char c = keys[i++];
            if (!command) {
                if (c == '\x01')
                    command = true;
                else
                    send += c;
                continue;
            }
            command = false;
            if (c == 'd' || c == 'D' || c == '\x04')
                bye = "detached";
            else if (c == 'a' || c == '\x01')
                send += '\x01';
            else if (c == 'k' || c == 'K')
                s->kill = true;
        }
        keys.erase(0, i);
        if (!send.empty()) {
            std::lock_guard<std::mutex> l(s->m);
            if (s->input.size() < MAX_INPUT)
                s->input += send;
        }
        if (!n)
            nilka::os::sleepMs(10);
    }
    sh.rawKeys = false;
    {
        std::lock_guard<std::mutex> l(s->m);
        if (s->client == me)
            s->client = 0;
    }
    // Повноекранна програма могла лишити інший екран, кольори, схований курсор
    sh.term().print("\x1b[?1049l\x1b[0m\x1b[?25h\n");
    sh.term().printf("[screen %d.%s: %s]\n", s->id, s->name.c_str(), bye);
}

std::string quoted(const Args& a) {
    if (a.size() == 1) // "CMD ARG" одним словом — як є
        return a[0];
    std::string out;
    for (const std::string& w : a) {
        out += out.empty() ? "'" : " '";
        for (char c : w)
            out += c == '\'' ? std::string("'\\''") : std::string(1, c);
        out += "'";
    }
    return out;
}

void cmdScreen(Shell& sh, const Args& a) {
    if (perm::restricted()) // сеанси screen — оболонки користувача, без обмежень
        return sh.fail("screen: not allowed for apps\n");
    // Прапорці — лише до команди: screen -S x ping -c 5 host
    bool list = false, resume = false, detach = false, detached = false, quit = false;
    std::string name;
    size_t i = 1;
    for (; i < a.size() && a[i].size() > 1 && a[i][0] == '-'; i++) {
        const std::string& w = a[i];
        if (w == "-ls" || w == "-list")
            list = true;
        else if (w == "-r" || w == "-x")
            resume = true;
        else if (w == "-d" || w == "-D")
            detach = true;
        else if (w == "-dr" || w == "-dR" || w == "-rd")
            detach = resume = true;
        else if (w == "-dm" || w == "-dmS" || w == "-m")
            detached = true;
        else if (w == "-k")
            quit = true;
        else if (w != "-S") {
            usage(sh, a);
            return;
        }
        if (w == "-S" || w == "-dmS") {
            if (++i >= a.size()) {
                usage(sh, a);
                return;
            }
            name = a[i];
        }
    }
    const Args rest(a.begin() + long(i), a.end());
    if (list) {
        const auto v = visible(sh);
        for (const auto& s : v)
            sh.o().printf("%d.%-16s %-10s %s\n", s->id, s->name.c_str(), s->user.c_str(), attached(*s) ? "attached" : "detached");
        if (v.empty())
            sh.o().print("no screens\n");
        return;
    }
    if (detached)
        detach = false;
    if (resume || detach || quit) {
        const std::string want = rest.empty() ? name : rest[0];
        std::vector<std::shared_ptr<Screen>> match;
        for (const auto& s : visible(sh)) {
            const std::string id = std::to_string(s->id);
            if (want.empty() ? (!resume || detach || !attached(*s)) : (want == id || want == s->name || want == id + "." + s->name))
                match.push_back(s);
        }
        if (match.size() != 1) {
            sh.fail(match.empty() ? "screen: no such screen (screen -ls)\n" : "screen: several screens, give ID (screen -ls)\n");
            return;
        }
        const auto s = match[0];
        if (quit) {
            s->kill = true;
            return;
        }
        if (!resume) {
            std::lock_guard<std::mutex> l(s->m);
            s->client = 0;
            return;
        }
        if (attached(*s) && !detach) {
            sh.fail("screen: %d.%s is attached (screen -d -r %d takes it over)\n", s->id, s->name.c_str(), s->id);
            return;
        }
        if (!sh.outTty() || !sh.getenv("STY").empty()) {
            sh.fail(sh.outTty() ? "screen: already inside a screen\n" : "screen: needs a terminal\n");
            return;
        }
        attach(sh, s);
        return;
    }
    if (!detached && (!sh.outTty() || !sh.getenv("STY").empty())) {
        sh.fail(sh.outTty() ? "screen: already inside a screen (Ctrl-A d - detach)\n" : "screen: needs a terminal\n");
        return;
    }
    users::User u;
    if (!users::byUid(sh.uid, u)) {
        sh.fail("screen: unknown user\n");
        return;
    }
    auto s = std::make_shared<Screen>();
    s->uid = sh.uid;
    s->user = u.name;
    s->name = !name.empty() ? name : rest.empty() ? "sh" : nilka::fs::basename(split(rest[0]).empty() ? rest[0] : split(rest[0])[0]);
    s->first = rest.empty() ? "" : quoted(rest);
    s->cols = atoi(sh.getenv("COLUMNS").c_str());
    s->rows = atoi(sh.getenv("LINES").c_str());
    {
        std::lock_guard<std::mutex> l(listMutex);
        if (screens.size() >= MAX_SCREENS) {
            sh.fail("screen: too many screens\n");
            return;
        }
        for (s->id = 1; std::any_of(screens.begin(), screens.end(), [&](const auto& o) { return o->id == s->id; }); s->id++) {
        }
        screens.push_back(s);
    }
    nilka::os::startTask("screen", screenTask, new std::shared_ptr<Screen>(s), 24 * 1024, 1, -1, true);
    if (!detached)
        attach(sh, s);
}

} // namespace

extern const Command SCREEN_COMMANDS[] = {
    {"screen", "screen [-S NAME] [-d -m] [CMD...] | -ls | [-d] -r [ID|NAME] | -d ID | -k ID  (Ctrl-A d - detach)", cmdScreen},
};
extern const size_t SCREEN_COMMANDS_COUNT = sizeof(SCREEN_COMMANDS) / sizeof(SCREEN_COMMANDS[0]);

} // namespace shell
