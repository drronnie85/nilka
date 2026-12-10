// MP3 на ESP: Helix (fixed-point, бібліотека esp-libhelix-mp3 уже є в Arduino-ядрі). Потокове декодування з файлу.
#ifndef NILKA_SIM

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <mp3dec.h>

#include "audio.h"
#include "filesystem.h"
#include "os.h"

namespace nilka {
namespace audio {

namespace {

class Mp3Stream : public Stream {
public:
    ~Mp3Stream() override {
        if (dec)
            MP3FreeDecoder(dec);
        if (f)
            fclose(f);
    }

    bool open(const std::string& path, std::string* error) {
        f = fs::open(path, "rb");
        if (!f)
            return fail(error, "can't open");
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        // ID3v2 на початку — пропустити
        uint8_t h[10];
        if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3)) {
            dataStart = 10 + ((h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 | (h[8] & 0x7F) << 7 | (h[9] & 0x7F));
            if (h[5] & 0x10)
                dataStart += 10; // footer
        }
        fseek(f, dataStart, SEEK_SET);
        dec = MP3InitDecoder();
        if (!dec)
            return fail(error, "out of memory");
        // Перший кадр — щоб знати частоту до старту відтворення
        if (!decodeFrame())
            return fail(error, "not an MP3 file");
        if (bitrate > 0)
            dur = float(double(size - dataStart) * 8.0 / bitrate);
        return true;
    }

    uint32_t rate() const override {
        return sampleRate;
    }
    float duration() const override {
        return dur;
    }

    bool rewind() override {
        fseek(f, dataStart, SEEK_SET);
        inLen = 0;
        inPtr = in;
        pcmLen = pcmPos = 0;
        eof = false;
        return true;
    }

    size_t read(int16_t* lr, size_t frames) override {
        size_t done = 0;
        while (done < frames) {
            if (pcmPos >= pcmLen && !decodeFrame())
                break;
            size_t n = size_t(pcmLen - pcmPos);
            if (n > frames - done)
                n = frames - done;
            memcpy(lr + done * 2, pcm + pcmPos * 2, n * 4);
            pcmPos += int(n);
            done += n;
        }
        return done;
    }

private:
    static bool fail(std::string* error, const char* why) {
        if (error)
            *error = why;
        return false;
    }

    void refill() {
        if (inLen > 0 && inPtr != in)
            memmove(in, inPtr, size_t(inLen));
        inPtr = in;
        if (!eof) {
            const size_t got = fread(in + inLen, 1, sizeof(in) - size_t(inLen), f);
            if (got == 0)
                eof = true;
            inLen += int(got);
        }
    }

    // Декодує наступний кадр у pcm (стерео); false — кінець
    bool decodeFrame() {
        for (int guard = 0; guard < 64; guard++) {
            if (inLen < MAINBUF_SIZE)
                refill();
            if (inLen <= 0)
                return false;
            const int off = MP3FindSyncWord(inPtr, inLen);
            if (off < 0) {
                inLen = 0; // синхрослова нема — викинути все
                if (eof)
                    return false;
                continue;
            }
            inPtr += off;
            inLen -= off;
            if (inLen < MAINBUF_SIZE && !eof) {
                refill();
                continue;
            }
            const int err = MP3Decode(dec, &inPtr, &inLen, pcm, 0);
            if (err == ERR_MP3_INDATA_UNDERFLOW) {
                if (eof)
                    return false;
                refill();
                continue;
            }
            if (err == ERR_MP3_MAINDATA_UNDERFLOW)
                continue; // бітрезервуар ще не набрався — наступний кадр
            if (err) {
                // зіпсований кадр — зсунутись на байт і шукати далі
                if (inLen > 0) {
                    inPtr++;
                    inLen--;
                }
                continue;
            }
            MP3FrameInfo fi;
            MP3GetLastFrameInfo(dec, &fi);
            if (fi.samprate > 0)
                sampleRate = uint32_t(fi.samprate);
            if (fi.bitrate > 0 && !bitrate)
                bitrate = fi.bitrate;
            const int ch = fi.nChans > 0 ? fi.nChans : 2;
            const int frames = fi.outputSamps / ch;
            if (ch == 1)
                for (int i = frames - 1; i >= 0; i--)
                    pcm[i * 2] = pcm[i * 2 + 1] = pcm[i];
            pcmLen = frames;
            pcmPos = 0;
            if (frames > 0)
                return true;
        }
        return false;
    }

    FILE* f = nullptr;
    HMP3Decoder dec = nullptr;
    long dataStart = 0;
    uint8_t in[MAINBUF_SIZE * 2];
    uint8_t* inPtr = in;
    int inLen = 0;
    bool eof = false;
    int16_t pcm[MAX_NCHAN * MAX_NGRAN * MAX_NSAMP];
    int pcmLen = 0, pcmPos = 0;
    uint32_t sampleRate = 44100;
    int bitrate = 0;
    float dur = 0;
};

} // namespace

StreamPtr openMp3Stream(const std::string& path, std::string* error) {
    // Буфери ~8 КБ — у купі (PSRAM, якщо внутрішньої мало), не на стеку
    std::unique_ptr<Mp3Stream> s(new (std::nothrow) Mp3Stream());
    if (!s) {
        if (error)
            *error = "out of memory";
        return nullptr;
    }
    if (!s->open(path, error))
        return nullptr;
    return StreamPtr(s.release());
}

} // namespace audio
} // namespace nilka

#endif
