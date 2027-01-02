#include "transport.h"

#include <string.h>

#include <nilka.h>

#include <crypto.h>
#include <net.h>

namespace ssh {

namespace {

namespace crypto = nilka::crypto;

constexpr size_t MAX_PACKET = 35000; // RFC 4253 6.1
constexpr uint32_t SEND_TIMEOUT_MS = 15000;
constexpr const char* VERSION = "SSH-2.0-nilka";

const std::string KEX = "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256";
const std::string STRICT_SERVER = "kex-strict-s-v00@openssh.com", STRICT_CLIENT = "kex-strict-c-v00@openssh.com";
const std::string HOSTKEY = "ssh-ed25519,ecdsa-sha2-nistp256";
const std::string RSA = "rsa-sha2-256,rsa-sha2-512"; // лише чужі ключі: своїх RSA немає
const std::string CIPHERS = "aes128-gcm@openssh.com,aes256-gcm@openssh.com,aes128-ctr,aes256-ctr";
const std::string MACS = "hmac-sha2-256-etm@openssh.com,hmac-sha2-256";

const uint8_t* u(const Bytes& b) {
    return reinterpret_cast<const uint8_t*>(b.data());
}

uint8_t* u(Bytes& b) {
    return reinterpret_cast<uint8_t*>(&b[0]);
}

std::vector<std::string> names(const std::string& s) {
    std::vector<std::string> v;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos)
            j = s.size();
        v.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    return v;
}

bool has(const std::string& list, const std::string& name) {
    for (const std::string& n : names(list))
        if (n == name)
            return true;
    return false;
}

// Перше зі списку клієнта, що вміє сервер (RFC 4253 7.1)
std::string choose(const std::string& client, const std::string& server) {
    for (const std::string& n : names(client))
        if (n.compare(0, 10, "kex-strict") != 0 && has(server, n))
            return n;
    return "";
}

void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}

uint32_t get32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

Bytes sha256(const Bytes& s) {
    uint8_t h[32];
    crypto::sha256(s.data(), s.size(), h);
    return Bytes(reinterpret_cast<char*>(h), 32);
}

bool isGcm(const std::string& cipher) {
    return cipher.find("gcm") != std::string::npos;
}

} // namespace

Writer& Writer::mpint(const uint8_t* be, size_t n) {
    while (n && !*be) {
        be++;
        n--;
    }
    const bool pad = n && (*be & 0x80);
    u32(uint32_t(n + (pad ? 1 : 0)));
    if (pad)
        u8(0);
    b.append(reinterpret_cast<const char*>(be), n);
    return *this;
}

uint8_t Reader::u8() {
    if (!ok || p >= b.size()) {
        ok = false;
        return 0;
    }
    return uint8_t(b[p++]);
}

uint32_t Reader::u32() {
    if (!ok || p > b.size() || b.size() - p < 4) {
        ok = false;
        return 0;
    }
    p += 4;
    return get32(u(b) + p - 4);
}

Bytes Reader::str() {
    const uint32_t n = u32();
    if (!ok || b.size() - p < n) {
        ok = false;
        return "";
    }
    p += n;
    return b.substr(p - n, n);
}

bool Reader::mpint32(uint8_t out[32]) {
    Bytes s = str();
    while (!s.empty() && s[0] == 0)
        s.erase(0, 1);
    if (!ok || s.size() > 32)
        return ok = false;
    memset(out, 0, 32);
    memcpy(out + 32 - s.size(), s.data(), s.size());
    return true;
}

Bytes HostKeys::edBlob() const {
    return Writer().str("ssh-ed25519").str(edPub, 32).b;
}

Bytes HostKeys::ecBlob() const {
    return Writer().str("ecdsa-sha2-nistp256").str("nistp256").str(ec.pub, 65).b;
}

std::string fingerprint(const Bytes& blob) {
    uint8_t h[32];
    crypto::sha256(blob.data(), blob.size(), h);
    std::string s = crypto::base64Encode(h, 32);
    while (!s.empty() && s.back() == '=')
        s.pop_back();
    return "SHA256:" + s;
}

bool supportedKey(const Bytes& alg) {
    return has(HOSTKEY + "," + RSA, alg);
}

Bytes keyType(const Bytes& alg) {
    return has(RSA, alg) ? "ssh-rsa" : alg;
}

bool verifySignature(const Bytes& alg, const Bytes& keyBlob, const Bytes& sigBlob, const Bytes& data) {
    Reader k(keyBlob), s(sigBlob);
    if (!supportedKey(alg) || k.str() != keyType(alg) || s.str() != alg)
        return false;
    if (has(RSA, alg)) {
        crypto::RsaKey key;
        key.e = k.str();
        key.n = k.str();
        const Bytes sig = s.str();
        const size_t bits = key.bits();
        if (!k.ok || !s.ok || bits < 2048 || bits > 4096 || key.e.empty() || key.e.size() > 8)
            return false;
        const bool wide = alg == "rsa-sha2-512";
        uint8_t h[64];
        (wide ? crypto::sha512 : crypto::sha256)(data.data(), data.size(), h);
        return crypto::rsaVerify(key, wide, h, sig);
    }
    if (alg == "ssh-ed25519") {
        const Bytes pub = k.str(), sig = s.str();
        return k.ok && s.ok && pub.size() == 32 && sig.size() == 64 && crypto::ed25519Verify(u(pub), data.data(), data.size(), u(sig));
    }
    const Bytes curve = k.str(), pub = k.str(), rs = s.str();
    if (!k.ok || !s.ok || curve != "nistp256" || pub.size() != 65)
        return false;
    Reader r(rs);
    uint8_t sig[64];
    if (!r.mpint32(sig) || !r.mpint32(sig + 32))
        return false;
    const Bytes h = sha256(data);
    return crypto::p256Verify(u(pub), u(h), sig);
}

// Один напрямок: шифр і MAC
struct Transport::Cipher {
    std::unique_ptr<crypto::AesGcm> gcm;
    std::unique_ptr<crypto::AesCtr> ctr;
    uint8_t nonce[12] = {0};
    Bytes macKey;
    bool etm = false;

    void step() { // лічильник nonce GCM — останні 8 байт
        for (int i = 11; i >= 4; i--)
            if (++nonce[i])
                break;
    }
    // MAC(seq || data)
    void mac(uint32_t seq, const uint8_t* p, size_t n, uint8_t out[32]) const {
        Bytes s(4 + n, '\0');
        put32(u(s), seq);
        memcpy(&s[4], p, n);
        crypto::hmacSha256(u(macKey), macKey.size(), s.data(), s.size(), out);
    }
};

struct Transport::Ephemeral {
    uint8_t priv[32], pub[32]; // x25519
    crypto::P256Key ec;
    ~Ephemeral() {
        memset(priv, 0, sizeof(priv));
        memset(ec.priv, 0, sizeof(ec.priv));
    }
};

Transport::Transport(int sock, const HostKeys& keys) : sock(sock), keys(&keys), hostAlgs(HOSTKEY) {
    start();
}

Transport::Transport(int sock, const std::string& hostAlgs)
    : sock(sock), keys(nullptr), hostAlgs(hostAlgs.empty() ? HOSTKEY + "," + RSA : hostAlgs) {
    start();
}

void Transport::start() {
    const std::string v = std::string(VERSION) + "\r\n";
    if (!nilka::net::send(sock, v.data(), v.size()))
        dead_ = true;
    sendKexInit();
}

Transport::~Transport() = default;

void Transport::fail(uint32_t code, const char* text) {
    if (dead_)
        return;
    err = text;
    disconnect(code, text);
}

void Transport::disconnect(uint32_t code, const char* text) {
    if (!dead_)
        raw(Writer(MSG_DISCONNECT).u32(code).str(text).str("").b);
    dead_ = true;
}

bool Transport::pump(bool& active) {
    if (inPos > 16384 || inPos == inBuf.size()) {
        inBuf.erase(0, inPos);
        inPos = 0;
    }
    char tmp[1024];
    while (!dead_ && inBuf.size() - inPos < MAX_PACKET + 64) {
        const int n = nilka::net::recv(sock, tmp, sizeof(tmp));
        if (n < 0) {
            if (closing || inBuf.size() == inPos)
                return false;
            closing = active = true; // прийняте раніше — ще розібрати (останні дані scp)
            return true;
        }
        if (n == 0)
            break;
        active = true;
        inBuf.append(tmp, size_t(n));
    }
    return !dead_;
}

void Transport::raw(const Bytes& payload) {
    if (dead_)
        return;
    const bool aead = tx && tx->gcm, etm = tx && tx->etm;
    const size_t block = tx ? 16 : 8;
    const size_t counted = (aead || etm ? 0 : 4) + 1 + payload.size(); // що вирівнюється (довжина — лише коли шифрується)
    size_t pad = block - counted % block;
    if (pad < 4)
        pad += block;
    Bytes p(5 + payload.size() + pad, '\0');
    put32(u(p), uint32_t(1 + payload.size() + pad));
    p[4] = char(pad);
    memcpy(&p[5], payload.data(), payload.size());
    crypto::random(&p[5 + payload.size()], pad);
    Bytes o;
    if (aead) {
        o.resize(p.size() + 16);
        memcpy(&o[0], p.data(), 4);
        if (!tx->gcm->seal(tx->nonce, u(p), 4, u(p) + 4, p.size() - 4, u(o) + 4)) {
            err = "encryption failed";
            dead_ = true;
            return;
        }
        tx->step();
    } else if (tx) {
        o.resize(p.size() + 32);
        if (etm) {
            memcpy(&o[0], p.data(), 4);
            tx->ctr->crypt(u(p) + 4, u(o) + 4, p.size() - 4);
            tx->mac(seqOut, u(o), p.size(), u(o) + p.size());
        } else {
            tx->mac(seqOut, u(p), p.size(), u(o) + p.size());
            tx->ctr->crypt(u(p), u(o), p.size());
        }
    } else {
        o = p;
    }
    seqOut++;
    if (!nilka::net::send(sock, o.data(), o.size(), SEND_TIMEOUT_MS))
        dead_ = true;
}

bool Transport::decode(Bytes& payload) {
    const size_t have = inBuf.size() - inPos;
    const uint8_t* p = u(inBuf) + inPos;
    Bytes plain; // pad_len || payload || padding
    size_t used = 0;
    // len — поле довжини, counted — що має бути кратним блоку
    auto bad = [&](size_t len, size_t counted, size_t block) {
        if (len >= 6 && len <= MAX_PACKET && counted % block == 0)
            return false;
        fail(2, "bad packet length");
        return true;
    };
    if (!rx) {
        if (have < 4)
            return false;
        const size_t len = get32(p);
        if (bad(len, len + 4, 8))
            return false;
        used = 4 + len;
        if (have < used)
            return false;
        plain.assign(reinterpret_cast<const char*>(p) + 4, len);
    } else if (rx->gcm || rx->etm) {
        if (have < 4)
            return false;
        const size_t len = get32(p);
        if (bad(len, len, 16))
            return false;
        used = 4 + len + (rx->gcm ? 16 : 32);
        if (have < used)
            return false;
        plain.resize(len);
        if (rx->gcm) {
            if (!rx->gcm->open(rx->nonce, p, 4, p + 4, len, u(plain))) {
                fail(5, "MAC error");
                return false;
            }
            rx->step();
        } else {
            uint8_t m[32];
            rx->mac(seqIn, p, 4 + len, m);
            if (!crypto::equal(m, p + 4 + len, 32)) {
                fail(5, "MAC error");
                return false;
            }
            rx->ctr->crypt(p + 4, u(plain), len);
        }
    } else { // MAC від відкритого тексту: довжина — у першому блоці
        if (!pendingLen) {
            if (have < 16)
                return false;
            head.resize(16);
            rx->ctr->crypt(p, u(head), 16);
            const size_t len = get32(u(head));
            if (bad(len, len + 4, 16))
                return false;
            pendingLen = len;
        }
        used = 4 + pendingLen + 32;
        if (have < used)
            return false;
        Bytes all = head;
        all.resize(4 + pendingLen);
        if (all.size() > 16)
            rx->ctr->crypt(p + 16, u(all) + 16, all.size() - 16);
        pendingLen = 0;
        uint8_t m[32];
        rx->mac(seqIn, u(all), all.size(), m);
        if (!crypto::equal(m, p + all.size(), 32)) {
            fail(5, "MAC error");
            return false;
        }
        plain = all.substr(4);
    }
    const size_t pad = uint8_t(plain[0]);
    if (pad < 4 || pad + 2 > plain.size()) { // + хоч один байт — номер повідомлення
        fail(2, "bad padding");
        return false;
    }
    payload.assign(plain, 1, plain.size() - 1 - pad);
    inPos += used;
    seqIn++;
    return true;
}

void Transport::send(const Bytes& msg) {
    if (kexing)
        held.push_back(msg);
    else
        raw(msg);
}

void Transport::sendKexInit() {
    uint8_t cookie[16];
    crypto::random(cookie, 16);
    Writer w(MSG_KEXINIT);
    w.b.append(reinterpret_cast<char*>(cookie), 16);
    w.str(KEX + "," + (keys ? STRICT_SERVER : STRICT_CLIENT)).str(hostAlgs).str(CIPHERS).str(CIPHERS).str(MACS).str(MACS).str("none").str("none").str("").str("").u8(0).u32(0);
    myInit = w.b;
    raw(myInit);
    kexing = true;
}

void Transport::onKexInit(const Bytes& m) {
    if (needInit || needNewKeys)
        return fail(2, "unexpected KEXINIT");
    peerInit = m;
    Reader r(m, 17);
    const std::string kex = r.str(), host = r.str(), eIn = r.str(), eOut = r.str(), mIn = r.str(), mOut = r.str();
    const std::string cIn = r.str(), cOut = r.str();
    r.str(); // мови
    r.str();
    const bool follows = r.u8() != 0;
    if (!r.ok)
        return fail(2, "bad KEXINIT");
    if (!established && has(kex, keys ? STRICT_CLIENT : STRICT_SERVER)) {
        strict = true;
        if (seqIn != 1)
            return fail(2, "strict kex: KEXINIT must be first");
    }
    // Перевага — за списком клієнта; eIn, mIn — напрямок до сервера
    auto pick = [this](const std::string& peer, const std::string& ours) { return keys ? choose(peer, ours) : choose(ours, peer); };
    const std::string k = pick(kex, KEX), h = pick(host, hostAlgs);
    encIn = pick(keys ? eIn : eOut, CIPHERS);
    encOut = pick(keys ? eOut : eIn, CIPHERS);
    macIn = pick(keys ? mIn : mOut, MACS);
    macOut = pick(keys ? mOut : mIn, MACS);
    if (!keys && h.empty())
        return fail(3, "no common host key type");
    if (k.empty() || h.empty() || encIn.empty() || encOut.empty() || (!isGcm(encIn) && macIn.empty()) ||
        (!isGcm(encOut) && macOut.empty()) || choose(cIn, "none").empty() || choose(cOut, "none").empty())
        return fail(3, "no common algorithms");
    curve = k != "ecdh-sha2-nistp256";
    hostAlg = h;
    // Клієнт міг уже надіслати свій перший пакет обміну навмання: не вгадав — пропустити
    skipGuess = keys && follows && (names(kex)[0] != names(KEX)[0] || names(host)[0] != names(HOSTKEY)[0]);
    needInit = true;
    if (!kexing)
        sendKexInit();
    if (!keys)
        sendEcdhInit();
}

void Transport::sendEcdhInit() {
    eph.reset(new Ephemeral);
    Writer w(MSG_ECDH_INIT);
    if (curve) {
        crypto::random(eph->priv, 32);
        crypto::x25519Public(eph->priv, eph->pub);
        w.str(eph->pub, 32);
    } else {
        if (!crypto::p256Generate(eph->ec))
            return fail(3, "key exchange failed");
        w.str(eph->ec.pub, 65);
    }
    raw(w.b);
}

void Transport::onEcdhReply(const Bytes& m) {
    Reader r(m, 1);
    const Bytes ks = r.str(), qs = r.str(), signature = r.str();
    uint8_t secret[32];
    const bool ok = r.ok && eph && (curve ? qs.size() == 32 && crypto::x25519(eph->priv, u(qs), secret)
                                          : qs.size() == 65 && crypto::p256Ecdh(eph->ec, u(qs), secret));
    if (!ok)
        return fail(3, "key exchange failed");
    const Bytes qc(reinterpret_cast<const char*>(curve ? eph->pub : eph->ec.pub), curve ? 32 : 65);
    eph.reset();
    kexK = Writer().mpint(secret, 32).b;
    memset(secret, 0, sizeof(secret));
    kexH = sha256(Writer().str(VERSION).str(peerVersion).str(myInit).str(peerInit).str(ks).str(qc).str(qs).b + kexK);
    if (!verifySignature(hostAlg, ks, signature, kexH))
        return fail(3, "bad host key signature");
    if (!hostBlob.empty() && hostBlob != ks)
        return fail(9, "the host key changed during the session");
    hostBlob = ks;
    if (sid.empty())
        sid = kexH;
    newKeys();
}

Bytes Transport::derive(char id, size_t n) const {
    Bytes k = sha256(kexK + kexH + id + sid);
    while (k.size() < n)
        k += sha256(kexK + kexH + k);
    k.resize(n);
    return k;
}

void Transport::onEcdhInit(const Bytes& m) {
    Reader r(m, 1);
    const Bytes qc = r.str();
    uint8_t secret[32];
    Bytes qs;
    bool ok = r.ok;
    if (curve) {
        uint8_t priv[32], pub[32];
        crypto::random(priv, 32);
        crypto::x25519Public(priv, pub);
        ok = ok && qc.size() == 32 && crypto::x25519(priv, u(qc), secret);
        memset(priv, 0, sizeof(priv));
        qs.assign(reinterpret_cast<char*>(pub), 32);
    } else {
        crypto::P256Key k;
        ok = ok && qc.size() == 65 && crypto::p256Generate(k) && crypto::p256Ecdh(k, u(qc), secret);
        qs.assign(reinterpret_cast<char*>(k.pub), 65);
        memset(k.priv, 0, sizeof(k.priv));
    }
    if (!ok)
        return fail(3, "key exchange failed");
    const bool hostEd = hostAlg == "ssh-ed25519";
    const Bytes ks = hostEd ? keys->edBlob() : keys->ecBlob();
    kexK = Writer().mpint(secret, 32).b;
    memset(secret, 0, sizeof(secret));
    const Bytes ex = Writer().str(peerVersion).str(VERSION).str(peerInit).str(myInit).str(ks).str(qc).str(qs).b;
    kexH = sha256(ex + kexK);
    if (sid.empty())
        sid = kexH;
    uint8_t sig[64];
    Bytes signature;
    if (hostEd) {
        crypto::ed25519Sign(keys->edSeed, keys->edPub, kexH.data(), kexH.size(), sig);
        signature = Writer().str("ssh-ed25519").str(sig, 64).b;
    } else {
        const Bytes hh = sha256(kexH);
        if (!crypto::p256Sign(keys->ec, u(hh), sig))
            return fail(3, "signing failed");
        signature = Writer().str("ecdsa-sha2-nistp256").str(Writer().mpint(sig, 32).mpint(sig + 32, 32).b).b;
    }
    raw(Writer(MSG_ECDH_REPLY).str(ks).str(qs).str(signature).b);
    newKeys();
}

void Transport::newKeys() {
    raw(Writer(MSG_NEWKEYS).b);

    auto make = [&](const std::string& enc, const std::string& mac, char ivId, char keyId, char macId) {
        std::unique_ptr<Cipher> c(new Cipher);
        const Bytes key = derive(keyId, enc.compare(0, 6, "aes256") == 0 ? 32 : 16), iv = derive(ivId, 16);
        if (isGcm(enc)) {
            c->gcm.reset(new crypto::AesGcm(u(key), key.size()));
            memcpy(c->nonce, iv.data(), 12);
        } else {
            c->ctr.reset(new crypto::AesCtr(u(key), key.size(), u(iv)));
            c->macKey = derive(macId, 32);
            c->etm = mac.find("-etm") != std::string::npos;
        }
        return c;
    };
    // A, C, E — до сервера; B, D, F — до клієнта (RFC 4253 7.2)
    tx = keys ? make(encOut, macOut, 'B', 'D', 'F') : make(encOut, macOut, 'A', 'C', 'E');
    nextRx = keys ? make(encIn, macIn, 'A', 'C', 'E') : make(encIn, macIn, 'B', 'D', 'F');
    kexK.assign(kexK.size(), '\0');
    if (strict)
        seqOut = 0;
    needInit = false;
    needNewKeys = true;
    kexing = false; // наші нові ключі вже діють
    std::vector<Bytes> q;
    q.swap(held);
    for (const Bytes& b : q)
        raw(b);
}

bool Transport::next(Bytes& msg) {
    while (!gotVersion) {
        const size_t e = inBuf.find('\n', inPos);
        if (e == std::string::npos) {
            if (inBuf.size() - inPos > (keys ? 255u : 4096u))
                fail(8, "bad version");
            return false;
        }
        peerVersion = inBuf.substr(inPos, e - inPos);
        inPos = e + 1;
        if (!peerVersion.empty() && peerVersion.back() == '\r')
            peerVersion.pop_back();
        if (!keys && peerVersion.compare(0, 4, "SSH-") != 0) { // сервер може спершу слати свої рядки (RFC 4253 4.2)
            err = peerVersion; // закриє з'єднання — це причина ("too many sessions")
            continue;
        }
        err.clear();
        if (peerVersion.compare(0, 8, "SSH-2.0-") != 0 && peerVersion.compare(0, 9, "SSH-1.99-") != 0) {
            fail(8, "unsupported protocol version");
            return false;
        }
        gotVersion = true;
    }
    while (!dead_ && decode(msg)) {
        const uint8_t t = uint8_t(msg[0]);
        if (t == MSG_DISCONNECT) {
            if (!keys) {
                Reader r(msg, 5);
                err = r.str();
            }
            dead_ = true;
            return false;
        }
        if (strict && !established && t != MSG_KEXINIT && t != (keys ? MSG_ECDH_INIT : MSG_ECDH_REPLY) && t != MSG_NEWKEYS) {
            fail(2, "strict kex: unexpected packet");
            return false;
        }
        if (t == MSG_IGNORE || t == MSG_DEBUG || t == MSG_UNIMPLEMENTED)
            continue;
        if (t == MSG_KEXINIT) {
            onKexInit(msg);
        } else if (t == MSG_NEWKEYS) {
            if (!needNewKeys) {
                fail(2, "unexpected NEWKEYS");
                return false;
            }
            rx = std::move(nextRx);
            needNewKeys = false;
            established = true;
            if (strict)
                seqIn = 0;
        } else if (needInit && t >= 30 && t < 50) {
            if (skipGuess)
                skipGuess = false;
            else if (keys && t == MSG_ECDH_INIT)
                onEcdhInit(msg);
            else if (!keys && t == MSG_ECDH_REPLY)
                onEcdhReply(msg);
            else
                fail(2, "unexpected kex packet");
        } else if (!established) {
            fail(2, "unexpected packet");
        } else if (t == (keys ? MSG_SERVICE_REQUEST : MSG_SERVICE_ACCEPT) || t >= 50) {
            return true;
        } else {
            send(Writer(MSG_UNIMPLEMENTED).u32(seqIn - 1).b);
        }
    }
    return false;
}

} // namespace ssh
