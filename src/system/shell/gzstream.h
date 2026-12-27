#pragma once
// Потоковий gzip для команд tar/gzip: розпакування — власний inflate з вікном до 32 КБ (файл будь-якого розміру),
// стиснення — lodepng шматками по CHUNK, кожен — окремий член gzip (RFC 1952 дозволяє; gunzip, tar і 7-Zip їх зшивають).
#include <cstdint>
#include <functional>
#include <string>

namespace gz {

using Source = std::function<size_t(uint8_t*, size_t)>;     // 0 — кінець
// Прочитати n байтів уже відданого sink-у, від pos: сторінки вікна, на які забракло пам'яті, беруться з записаного файлу
using History = std::function<bool(size_t pos, uint8_t*, size_t n)>;
using Sink = std::function<bool(const uint8_t*, size_t)>;   // false — припинити

// Розпакувати весь потік gzip; false — err ("" — припинив sink). size — розмір розпакованого, якщо відомий (sink має
// відкидати зайве): вікно тоді не більше за нього
bool decompress(const Source& in, const Sink& out, std::string& err, size_t size = 0);

// Голий deflate (без заголовка й CRC — вміст zip); false — err ("" — припинив sink)
bool inflate(const Source& in, const Sink& out, std::string& err, size_t size = 0, const History& past = nullptr);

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
