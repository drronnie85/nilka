// Ed25519 і X25519: арифметика поля 2^255-19 у 16 лімбах по 16 біт — за схемою TweetNaCl (public domain;
// D. J. Bernstein, B. van Gastel, W. Janssen, T. Lange, P. Schwabe, S. Smetsers). Без розгалужень за секретними даними.
#include <string.h>

#include <string>

#include "pkcrypto.h"

namespace nilka {
namespace crypto {

namespace {

typedef int64_t gf[16];

const gf GF0 = {0};
const gf GF1 = {1};
const gf A24 = {0xdb41, 1};
const gf D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
const gf D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
const gf BX = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
const gf BY = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
const gf SQRTM1 = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};
const uint8_t ORDER[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10};

void set(gf r, const gf a) {
    for (int i = 0; i < 16; i++)
        r[i] = a[i];
}

void carry(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += int64_t(1) << 16;
        const int64_t c = o[i] >> 16;
        if (i < 15)
            o[i + 1] += c - 1;
        else
            o[0] += 38 * (c - 1);
        o[i] -= c * 65536;
    }
}

void cswap(gf p, gf q, int b) {
    const int64_t c = ~(int64_t(b) - 1);
    for (int i = 0; i < 16; i++) {
        const int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack(uint8_t* o, const gf n) {
    gf m, t;
    set(t, n);
    carry(t);
    carry(t);
    carry(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = int((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        cswap(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) {
        o[2 * i] = uint8_t(t[i] & 0xff);
        o[2 * i + 1] = uint8_t(t[i] >> 8);
    }
}

void unpack(gf o, const uint8_t* n) {
    for (int i = 0; i < 16; i++)
        o[i] = n[2 * i] + (int64_t(n[2 * i + 1]) << 8);
    o[15] &= 0x7fff;
}

bool same(const gf a, const gf b) {
    uint8_t c[32], d[32];
    pack(c, a);
    pack(d, b);
    return equal(c, d, 32);
}

int parity(const gf a) {
    uint8_t d[32];
    pack(d, a);
    return d[0] & 1;
}

void add(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++)
        o[i] = a[i] + b[i];
}

void sub(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++)
        o[i] = a[i] - b[i];
}

void mul(gf o, const gf a, const gf b) {
    int64_t t[31] = {0};
    for (int i = 0; i < 16; i++) {
        const int32_t x = int32_t(a[i]); // лімби після add/sub — до ~2^18: добуток 32x32 -> 64 (швидше на Xtensa)
        for (int j = 0; j < 16; j++)
            t[i + j] += int64_t(x) * int32_t(b[j]);
    }
    for (int i = 0; i < 15; i++)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++)
        o[i] = t[i];
    carry(o);
    carry(o);
}

void sqr(gf o, const gf a) {
    mul(o, a, a);
}

void invert(gf o, const gf in) {
    gf c;
    set(c, in);
    for (int a = 253; a >= 0; a--) {
        sqr(c, c);
        if (a != 2 && a != 4)
            mul(c, c, in);
    }
    set(o, c);
}

void pow2523(gf o, const gf in) {
    gf c;
    set(c, in);
    for (int a = 250; a >= 0; a--) {
        sqr(c, c);
        if (a != 1)
            mul(c, c, in);
    }
    set(o, c);
}

void ladder(uint8_t* q, const uint8_t* n, const uint8_t* p) {
    uint8_t z[32];
    gf x, a, b, c, d, e, f;
    memcpy(z, n, 32);
    z[31] = uint8_t((n[31] & 127) | 64);
    z[0] &= 248;
    unpack(x, p);
    set(b, x);
    set(a, GF1);
    set(d, GF1);
    set(c, GF0);
    for (int i = 254; i >= 0; i--) {
        const int r = (z[i >> 3] >> (i & 7)) & 1;
        cswap(a, b, r);
        cswap(c, d, r);
        add(e, a, c);
        sub(a, a, c);
        add(c, b, d);
        sub(b, b, d);
        sqr(d, e);
        sqr(f, a);
        mul(a, c, a);
        mul(c, b, e);
        add(e, a, c);
        sub(a, a, c);
        sqr(b, a);
        sub(c, d, f);
        mul(a, c, A24);
        add(a, a, d);
        mul(c, c, a);
        mul(a, d, f);
        mul(d, b, x);
        sqr(b, e);
        cswap(a, b, r);
        cswap(c, d, r);
    }
    invert(c, c);
    mul(a, a, c);
    pack(q, a);
}

void padd(gf p[4], gf q[4]) {
    gf a, b, c, d, t, e, f, g, h;
    sub(a, p[1], p[0]);
    sub(t, q[1], q[0]);
    mul(a, a, t);
    add(b, p[0], p[1]);
    add(t, q[0], q[1]);
    mul(b, b, t);
    mul(c, p[3], q[3]);
    mul(c, c, D2);
    mul(d, p[2], q[2]);
    add(d, d, d);
    sub(e, b, a);
    sub(f, d, c);
    add(g, d, c);
    add(h, b, a);
    mul(p[0], e, f);
    mul(p[1], h, g);
    mul(p[2], g, f);
    mul(p[3], e, h);
}

void ppack(uint8_t* r, gf p[4]) {
    gf tx, ty, zi;
    invert(zi, p[2]);
    mul(tx, p[0], zi);
    mul(ty, p[1], zi);
    pack(r, ty);
    r[31] ^= uint8_t(parity(tx) << 7);
}

void scalarmult(gf p[4], gf q[4], const uint8_t* s) {
    set(p[0], GF0);
    set(p[1], GF1);
    set(p[2], GF1);
    set(p[3], GF0);
    for (int i = 255; i >= 0; --i) {
        const int b = (s[i / 8] >> (i & 7)) & 1;
        for (int k = 0; k < 4; k++)
            cswap(p[k], q[k], b);
        padd(q, p);
        padd(p, p);
        for (int k = 0; k < 4; k++)
            cswap(p[k], q[k], b);
    }
}

void scalarbase(gf p[4], const uint8_t* s) {
    gf q[4];
    set(q[0], BX);
    set(q[1], BY);
    set(q[2], GF1);
    mul(q[3], BX, BY);
    scalarmult(p, q, s);
}

void modL(uint8_t* r, int64_t x[64]) {
    int64_t c;
    for (int i = 63; i >= 32; --i) {
        c = 0;
        int j;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += c - 16 * x[i] * ORDER[j - (i - 32)];
            c = (x[j] + 128) >> 8;
            x[j] -= c * 256;
        }
        x[j] += c;
        x[i] = 0;
    }
    c = 0;
    for (int j = 0; j < 32; j++) {
        x[j] += c - (x[31] >> 4) * ORDER[j];
        c = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; j++)
        x[j] -= c * ORDER[j];
    for (int i = 0; i < 32; i++) {
        x[i + 1] += x[i] >> 8;
        r[i] = uint8_t(x[i] & 255);
    }
}

void reduce(uint8_t r[64]) {
    int64_t x[64];
    for (int i = 0; i < 64; i++)
        x[i] = r[i];
    memset(r, 0, 64);
    modL(r, x);
}

// Точка з мінусом (для перевірки підпису); false — не на кривій
bool unpackNeg(gf r[4], const uint8_t p[32]) {
    gf t, chk, num, den, den2, den4, den6;
    set(r[2], GF1);
    unpack(r[1], p);
    sqr(num, r[1]);
    mul(den, num, D);
    sub(num, num, r[2]);
    add(den, r[2], den);
    sqr(den2, den);
    sqr(den4, den2);
    mul(den6, den4, den2);
    mul(t, den6, num);
    mul(t, t, den);
    pow2523(t, t);
    mul(t, t, num);
    mul(t, t, den);
    mul(t, t, den);
    mul(r[0], t, den);
    sqr(chk, r[0]);
    mul(chk, chk, den);
    if (!same(chk, num))
        mul(r[0], r[0], SQRTM1);
    sqr(chk, r[0]);
    mul(chk, chk, den);
    if (!same(chk, num))
        return false;
    if (parity(r[0]) == (p[31] >> 7))
        sub(r[0], GF0, r[0]);
    mul(r[3], r[0], r[1]);
    return true;
}

void hash3(const uint8_t* a, size_t an, const uint8_t* b, size_t bn, const void* c, size_t cn, uint8_t out[64]) {
    std::string s;
    s.reserve(an + bn + cn);
    s.append(reinterpret_cast<const char*>(a), an);
    s.append(reinterpret_cast<const char*>(b), bn);
    s.append(static_cast<const char*>(c), cn);
    sha512(s.data(), s.size(), out);
    s.assign(s.size(), 0); // тут буває секрет
}

void expand(const uint8_t seed[32], uint8_t d[64]) {
    sha512(seed, 32, d);
    d[0] &= 248;
    d[31] &= 127;
    d[31] |= 64;
}

} // namespace

bool equal(const void* a, const void* b, size_t n) {
    const auto* x = static_cast<const uint8_t*>(a);
    const auto* y = static_cast<const uint8_t*>(b);
    volatile uint8_t d = 0;
    for (size_t i = 0; i < n; i++)
        d = uint8_t(d | (x[i] ^ y[i]));
    return d == 0;
}

void x25519Public(const uint8_t priv[32], uint8_t pub[32]) {
    const uint8_t base[32] = {9};
    ladder(pub, priv, base);
}

bool x25519(const uint8_t priv[32], const uint8_t peer[32], uint8_t secret[32]) {
    const uint8_t zero[32] = {0};
    ladder(secret, priv, peer);
    return !equal(secret, zero, 32);
}

void ed25519Public(const uint8_t seed[32], uint8_t pub[32]) {
    uint8_t d[64];
    gf p[4];
    expand(seed, d);
    scalarbase(p, d);
    ppack(pub, p);
    memset(d, 0, sizeof(d));
}

void ed25519Sign(const uint8_t seed[32], const uint8_t pub[32], const void* msg, size_t n, uint8_t sig[64]) {
    uint8_t d[64], r[64], h[64];
    gf p[4];
    expand(seed, d);
    hash3(d + 32, 32, d, 0, msg, n, r);
    reduce(r);
    scalarbase(p, r);
    ppack(sig, p);
    hash3(sig, 32, pub, 32, msg, n, h);
    reduce(h);
    int64_t x[64] = {0};
    for (int i = 0; i < 32; i++)
        x[i] = r[i];
    for (int i = 0; i < 32; i++)
        for (int j = 0; j < 32; j++)
            x[i + j] += int64_t(h[i]) * d[j];
    modL(sig + 32, x);
    memset(d, 0, sizeof(d));
    memset(r, 0, sizeof(r));
}

bool ed25519Verify(const uint8_t pub[32], const void* msg, size_t n, const uint8_t sig[64]) {
    // S < L (RFC 8032): інакше той самий підпис можна подати в іншому вигляді
    for (int i = 31;; i--) {
        if (sig[32 + i] < ORDER[i])
            break;
        if (sig[32 + i] > ORDER[i] || i == 0)
            return false;
    }
    gf p[4], q[4];
    if (!unpackNeg(q, pub))
        return false;
    uint8_t h[64], t[32];
    hash3(sig, 32, pub, 32, msg, n, h);
    reduce(h);
    scalarmult(p, q, h);
    scalarbase(q, sig + 32);
    padd(p, q);
    ppack(t, p);
    return equal(sig, t, 32);
}

} // namespace crypto
} // namespace nilka
