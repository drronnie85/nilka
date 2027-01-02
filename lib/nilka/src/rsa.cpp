// RSA для SSH: спільне для обох реалізацій — ключ OpenSSH у DER (PKCS#1), як його хоче PSA
#include <string.h>

#include <algorithm>
#include <vector>

#include "pkcrypto.h"

namespace nilka {
namespace crypto {

namespace {

std::string stripped(const std::string& v) {
    size_t i = 0;
    while (i < v.size() && !v[i])
        i++;
    return v.substr(i);
}

// d mod (p - 1), старші байти першими
std::string reduced(const std::string& d, const std::string& prime) {
    const std::string p = stripped(prime);
    const size_t n = p.size() / 4 + 1;
    std::vector<uint32_t> m(n), r(n);
    for (size_t i = 0; i < p.size(); i++)
        m[i / 4] |= uint32_t(uint8_t(p[p.size() - 1 - i])) << (8 * (i % 4));
    m[0] &= ~1u; // p непарне
    for (char byte : d)
        for (int bit = 7; bit >= 0; bit--) {
            uint32_t carry = uint8_t(byte) >> bit & 1;
            for (uint32_t& w : r) {
                const uint32_t next = w >> 31;
                w = w << 1 | carry;
                carry = next;
            }
            size_t i = n;
            while (i-- > 1 && r[i] == m[i]) {
            }
            if (r[i] < m[i])
                continue;
            uint64_t borrow = 0;
            for (size_t k = 0; k < n; k++) {
                const uint64_t v = uint64_t(r[k]) - m[k] - borrow;
                r[k] = uint32_t(v);
                borrow = v >> 63;
            }
        }
    std::string out(p.size(), '\0');
    for (size_t i = 0; i < p.size(); i++)
        out[p.size() - 1 - i] = char(r[i / 4] >> (8 * (i % 4)));
    std::fill(r.begin(), r.end(), 0);
    return out;
}

std::string tagged(uint8_t tag, const std::string& v) {
    std::string s(1, char(tag));
    if (v.size() >= 256)
        s += std::string("\x82") + char(v.size() >> 8);
    else if (v.size() >= 128)
        s += "\x81";
    return s + char(v.size()) + v;
}

std::string integer(const std::string& v) {
    std::string s = stripped(v);
    if (s.empty() || (s[0] & 0x80))
        s.insert(s.begin(), '\0');
    return tagged(2, s);
}

} // namespace

std::string RsaKey::der() const {
    if (d.empty())
        return tagged(0x30, integer(n) + integer(e));
    return tagged(0x30, integer("") + integer(n) + integer(e) + integer(d) + integer(p) + integer(q) + integer(reduced(d, p)) +
                            integer(reduced(d, q)) + integer(iqmp));
}

size_t RsaKey::bits() const {
    const std::string s = stripped(n);
    size_t b = s.size() * 8;
    for (int m = 0x80; !s.empty() && m && !(s[0] & m); m >>= 1)
        b--;
    return b;
}

RsaKey::~RsaKey() {
    for (std::string* s : {&d, &p, &q, &iqmp})
        std::fill(s->begin(), s->end(), '\0');
}

} // namespace crypto
} // namespace nilka
