#pragma once
// Потоковий gzip для команд tar/gzip: розпакування — власний inflate з вікном 32 КБ (файл будь-якого розміру),
// стиснення — lodepng шматками по CHUNK, кожен — окремий член gzip (RFC 1952 дозволяє; gunzip, tar і 7-Zip їх зшивають).
#include <cstdint>
#include <functional>
#include <string>

namespace gz {

using Source = std::function<size_t(uint8_t*, size_t)>;     // 0 — кінець
using Sink = std::function<bool(const uint8_t*, size_t)>;   // false — припинити

// Розпакувати весь потік gzip; false — err ("" — припинив sink)
bool decompress(const Source& in, const Sink& out, std::string& err);

// Голий deflate (без заголовка й CRC — вміст zip); false — err ("" — припинив sink)
bool inflate(const Source& in, const Sink& out, std::string& err);

class Compressor {
public:
    explicit Compressor(Sink out);
    ~Compressor();
    Compressor(const Compressor&) = delete;
    Compressor& operator=(const Compressor&) = delete;
    bool write(const uint8_t* d, size_t n);
    bool finish(); // дописати решту (порожній вхід — порожній член)

private:
    static constexpr size_t CHUNK = 256 * 1024;
    bool flush();
    Sink out;
    uint8_t* buf = nullptr;
    size_t len = 0;
    bool any = false;
};

} // namespace gz
