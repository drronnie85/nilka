// ssh, scp, sftp, ssh-keygen, ssh-copy-id — команди SSH-клієнта (services/ssh/client.cpp)
#include "cmdutil.h"
#include "services/ssh/client.h"
#include "system/perm.h"

namespace shell {

namespace {

// Ключі й збережені хости належать користувачеві: застосункам з обмеженнями — ні
bool allowed(Shell& sh, const Args& a) {
    if (perm::restricted()) {
        sh.fail("%s: not allowed for apps\n", a[0].c_str());
        return false;
    }
    return true;
}

// Прапорці: plain — без значення, port — буква порту; i — перше слово після них. false — повідомлено
bool parseFlags(Shell& sh, const Args& a, const char* plain, char port, ssh::Target& t, std::string& flags, size_t& i) {
    i = 1;
    for (; i < a.size() && a[i].size() > 1 && a[i][0] == '-'; i++) {
        const char f = a[i][1];
        if (strchr(plain, f)) {
            flags += a[i].substr(1);
            continue;
        }
        std::string v = a[i].substr(2);
        if ((f != port && !strchr("ilo", f)) || (v.empty() && ++i >= a.size()))
            return usage(sh, a);
        if (v.empty())
            v = a[i];
        if (f == port) {
            t.port = atoi(v.c_str());
            if (t.port <= 0 || t.port > 65535) {
                sh.fail("%s: bad port: %s\n", a[0].c_str(), v.c_str());
                return false;
            }
        } else if (f == 'i') {
            t.identity = sh.resolve(v);
        } else if (f == 'l') {
            t.user = v;
        } else if (v == "StrictHostKeyChecking=accept-new") {
            t.check = ssh::Target::AcceptNew;
        } else if (v == "StrictHostKeyChecking=yes") {
            t.check = ssh::Target::Strict;
        } else if (v != "StrictHostKeyChecking=ask") {
            sh.fail("%s: unsupported option: %s\n", a[0].c_str(), v.c_str());
            return false;
        }
    }
    return i < a.size() || usage(sh, a);
}

// [user@]host
bool setHost(Shell& sh, const Args& a, const std::string& word, ssh::Target& t) {
    t.alias = word;
    const size_t at = t.alias.rfind('@');
    if (at != std::string::npos) {
        t.user = t.alias.substr(0, at);
        t.alias.erase(0, at + 1);
    }
    if (t.alias.empty())
        return usage(sh, a);
    ssh::configure(sh, t);
    return true;
}

// Прапорці й [user@]host; next — перше слово після хоста
bool parseTarget(Shell& sh, const Args& a, ssh::Target& t, std::string& flags, size_t& next) {
    size_t i = 0;
    if (!parseFlags(sh, a, "tTnq", 'p', t, flags, i) || !setHost(sh, a, a[i], t))
        return false;
    next = i + 1;
    return true;
}

// HOST:ШЛЯХ — двокрапка до першого /. npos — локальний шлях
size_t remoteColon(const std::string& s) {
    const size_t c = s.find(':');
    return c == 0 || c > s.find('/') ? std::string::npos : c;
}

void cmdSsh(Shell& sh, const Args& a) {
    if (!allowed(sh, a))
        return;
    ssh::Target t;
    std::string flags, cmd;
    size_t i = 0;
    if (!parseTarget(sh, a, t, flags, i))
        return;
    for (; i < a.size(); i++)
        cmd += (cmd.empty() ? "" : " ") + a[i];
    const bool force = flags.find('t') != std::string::npos;
    const bool tty = (cmd.empty() || force) && flags.find('T') == std::string::npos && sh.outTty() && !sh.in;
    sh.status = ssh::run(sh, t, cmd, tty);
}

void cmdScp(Shell& sh, const Args& a) {
    if (!allowed(sh, a))
        return;
    ssh::Target t;
    std::string flags, host;
    size_t i = 0;
    if (!parseFlags(sh, a, "rqp", 'P', t, flags, i))
        return;
    if (a.size() - i < 2) {
        usage(sh, a);
        return;
    }
    ssh::Copy c;
    c.recursive = flags.find('r') != std::string::npos;
    c.quiet = flags.find('q') != std::string::npos;
    c.upload = remoteColon(a.back()) != std::string::npos;
    for (; i < a.size(); i++) {
        const bool last = i + 1 == a.size();
        const size_t colon = remoteColon(a[i]);
        if ((colon != std::string::npos) != (c.upload == last))
            return sh.fail("scp: one side must be HOST:PATH, the other a local path\n");
        std::string path;
        if (colon != std::string::npos) {
            path = a[i].substr(colon + 1);
            if (!host.empty() && host != a[i].substr(0, colon))
                return sh.fail("scp: only one host at a time\n");
            host = a[i].substr(0, colon);
        } else {
            path = sh.resolve(a[i]);
            const std::string& w = a[i];
            if (last && w.back() == '/' && path.back() != '/')
                path += '/';
            else if (!last && (w == "." || w == ".." || (w.size() > 1 && w.compare(w.size() - 2, 2, "/.") == 0)))
                path += "/."; // вміст папки, а не вона сама
        }
        if (last)
            c.to = path;
        else
            c.from.push_back(path);
    }
    if (setHost(sh, a, host, t))
        sh.status = ssh::copy(sh, t, c);
}

void cmdSftp(Shell& sh, const Args& a) {
    if (!allowed(sh, a))
        return;
    ssh::Target t;
    std::string flags, dir;
    size_t i = 0;
    if (!parseFlags(sh, a, "q", 'P', t, flags, i))
        return;
    std::string host = a[i];
    const size_t colon = remoteColon(host);
    if (colon != std::string::npos) {
        dir = host.substr(colon + 1);
        host.erase(colon);
    }
    if (setHost(sh, a, host, t))
        sh.status = ssh::browse(sh, t, dir);
}

void cmdSshCopyId(Shell& sh, const Args& a) {
    if (!allowed(sh, a))
        return;
    ssh::Target t;
    std::string flags;
    size_t i = 0;
    if (!parseTarget(sh, a, t, flags, i))
        return;
    std::string line;
    const std::string dir = sh.getenv("HOME") + "/.ssh/";
    std::vector<std::string> files{dir + "id_ed25519", dir + "id_ecdsa", dir + "id_rsa"};
    if (!t.identity.empty()) {
        files = {t.identity};
        if (t.identity.size() > 4 && t.identity.compare(t.identity.size() - 4, 4, ".pub") == 0)
            files[0].resize(t.identity.size() - 4);
    }
    for (const std::string& f : files) {
        ssh::UserKey k;
        std::string err;
        if (ssh::load(f, k, err)) {
            line = k.line();
            break;
        }
        if (!err.empty())
            return sh.fail("ssh-copy-id: %s: %s\n", f.c_str(), err.c_str());
    }
    if (line.empty())
        return sh.fail("ssh-copy-id: no key yet, make one: ssh-keygen\n");
    t.identity.clear();
    std::string quoted;
    for (char c : line)
        quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
    const size_t s = line.find(' ') + 1;
    const std::string key = line.substr(s, line.find(' ', s) - s);
    const std::string file = "~/.ssh/authorized_keys";
    const std::string cmd = "umask 077; mkdir -p ~/.ssh; grep -qF '" + key + "' " + file + " 2>/dev/null || { [ -z \"$(tail -c 1 " + file +
                            " 2>/dev/null)\" ] || echo >> " + file + "; echo '" + quoted + "' >> " + file + "; }";
    sh.status = ssh::run(sh, t, cmd, false);
    if (!sh.status)
        sh.o().printf("Key added. Now: ssh %s\n", a.back().c_str());
}

// Новий пароль двічі; "" — без пароля. false — передумали
bool newPass(Shell& sh, std::string& pass) {
    for (;;) {
        std::string again;
        if (!sh.readPassword("New passphrase (empty - none): ", pass) || !sh.readPassword("Again: ", again))
            return false;
        const bool same = pass == again;
        std::fill(again.begin(), again.end(), '\0');
        if (same)
            return true;
        sh.term().print("They differ, try again.\n");
    }
}

// ssh-keygen: створити ключ; -y — відкритий ключ, -l — відбиток, -p — змінити пароль, -R HOST — забути ключ хоста
void cmdSshKeygen(Shell& sh, const Args& a) {
    if (!allowed(sh, a))
        return;
    const Opts o = parseOpts(a, "ftCRNP");
    if (!o.rest.empty() || o.flags.find_first_not_of("ftCRNPylpq") != std::string::npos) {
        usage(sh, a);
        return;
    }
    if (o.has('R')) {
        const int n = ssh::forget(sh, o.value('R'));
        if (n < 0)
            return sh.fail("ssh-keygen: cannot write ~/.ssh/known_hosts\n");
        if (!n)
            return sh.fail("ssh-keygen: %s: not found in ~/.ssh/known_hosts\n", o.value('R').c_str());
        sh.o().printf("%s forgotten\n", o.value('R').c_str());
        return;
    }
    const std::string path = o.has('f') ? sh.resolve(o.value('f')) : sh.getenv("HOME") + "/.ssh/id_ed25519";
    ssh::UserKey k;
    if (o.has('y') || o.has('l') || o.has('p')) {
        std::string err;
        if (!ssh::load(path, k, err))
            return sh.fail("ssh-keygen: %s: %s\n", path.c_str(), err.empty() ? "no such file" : err.c_str());
        if (o.has('y'))
            sh.o().print(k.line() + "\n");
        else if (o.has('l'))
            sh.o().printf("%d %s %s (%s)\n", k.bits(), ssh::fingerprint(k.blob).c_str(), k.comment.empty() ? "no comment" : k.comment.c_str(),
                          k.kind == ssh::UserKey::Ed ? "ED25519" : k.kind == ssh::UserKey::Rsa ? "RSA" : "ECDSA");
        if (!o.has('p'))
            return;
        std::string pass = o.value('P');
        if (k.locked) {
            if (!o.has('P') && !sh.readPassword("Old passphrase: ", pass))
                return sh.fail("ssh-keygen: not changed\n");
            if (!k.unlock(pass))
                return sh.fail("ssh-keygen: wrong passphrase\n");
        }
        pass = o.value('N');
        if (!o.has('N') && !newPass(sh, pass))
            return sh.fail("ssh-keygen: not changed\n");
        const bool none = pass.empty(), ok = ssh::save(path, k, pass);
        std::fill(pass.begin(), pass.end(), '\0');
        if (!ok)
            return sh.fail("ssh-keygen: cannot write %s\n", path.c_str());
        if (!o.has('q'))
            sh.o().print(none ? "Passphrase removed\n" : "Passphrase changed\n");
        return;
    }
    if (o.has('t') && o.value('t') != "ed25519")
        return sh.fail("ssh-keygen: only ed25519 keys can be created\n");
    nilka::fs::Entry e;
    if (nilka::fs::stat(path, e))
        return sh.fail("ssh-keygen: %s already exists\n", path.c_str());
    ssh::generate(k);
    k.comment = o.has('C') ? o.value('C') : sh.getenv("USER") + "@" + nilka::wifi::hostname();
    if (!ssh::save(path, k, o.value('N')))
        return sh.fail("ssh-keygen: cannot write %s\n", path.c_str());
    if (!o.has('q'))
        sh.o().printf("Private key: %s\nPublic key:  %s.pub\n%s\n", path.c_str(), path.c_str(), ssh::fingerprint(k.blob).c_str());
}

} // namespace

extern const Command SSH_COMMANDS[] = {
    {"ssh", "ssh [-p PORT] [-i KEY] [-l USER] [-tT] [-o StrictHostKeyChecking=accept-new] [USER@]HOST [CMD...]  (~. - disconnect)", cmdSsh},
    {"scp", "scp [-rq] [-P PORT] [-i KEY] [-o StrictHostKeyChecking=accept-new] [USER@]HOST:PATH... DIR | FILE... [USER@]HOST:[PATH]", cmdScp},
    {"sftp", "sftp [-P PORT] [-i KEY] [USER@]HOST[:DIR]", cmdSftp},
    {"ssh-copy-id", "ssh-copy-id [-p PORT] [-i KEY] [USER@]HOST", cmdSshCopyId},
    {"ssh-keygen", "ssh-keygen [-f FILE] [-C COMMENT] [-N PASSPHRASE] | -p [-f FILE] | -y [-f FILE] | -l [-f FILE] | -R HOST", cmdSshKeygen},
};
extern const size_t SSH_COMMANDS_COUNT = sizeof(SSH_COMMANDS) / sizeof(SSH_COMMANDS[0]);

} // namespace shell
