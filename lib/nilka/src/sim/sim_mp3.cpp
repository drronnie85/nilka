#ifdef NILKA_SIM
// MP3 у симуляторі: Windows Media Foundation (Source Reader -> PCM 16 біт). Лінкується mfplat, mfreadwrite, mfuuid, ole32.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <cstring>
#include <vector>

#include "../audio.h"
#include "../filesystem.h"

namespace nilka {
namespace audio {

namespace {

// COM/MF — у кожному потоці, що їх використовує (MTA)
void comInit() {
    thread_local bool done = false;
    if (done)
        return;
    done = true;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    (void)mf;
}

class MfStream : public Stream {
public:
    ~MfStream() override {
        if (reader)
            reader->Release();
    }

    bool open(const std::string& path, std::string* error) {
        comInit();
        const std::string native = fs::native(path);
        const int wn = MultiByteToWideChar(CP_UTF8, 0, native.c_str(), -1, nullptr, 0);
        std::wstring w(size_t(wn), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, native.c_str(), -1, &w[0], wn);
        if (FAILED(MFCreateSourceReaderFromURL(w.c_str(), nullptr, &reader)) || !reader)
            return fail(error, "can't open MP3");
        IMFMediaType* t = nullptr;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        const HRESULT hr = reader->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, t);
        t->Release();
        if (FAILED(hr))
            return fail(error, "MP3 decoder unavailable");
        IMFMediaType* cur = nullptr;
        if (FAILED(reader->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &cur)))
            return fail(error, "bad MP3");
        UINT32 r = 44100, ch = 2;
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &r);
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        cur->Release();
        sampleRate = r;
        channels = ch;
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &v)))
            dur = float(double(v.uhVal.QuadPart) / 1e7);
        PropVariantClear(&v);
        return true;
    }

    uint32_t rate() const override {
        return sampleRate;
    }
    float duration() const override {
        return dur;
    }

    bool rewind() override {
        comInit();
        PROPVARIANT v;
        PropVariantInit(&v);
        v.vt = VT_I8;
        v.hVal.QuadPart = 0;
        const bool ok = SUCCEEDED(reader->SetCurrentPosition(GUID_NULL, v));
        PropVariantClear(&v);
        pcm.clear();
        pos = 0;
        eof = false;
        return ok;
    }

    size_t read(int16_t* lr, size_t frames) override {
        comInit();
        size_t done = 0;
        while (done < frames) {
            if (pos >= pcm.size() / 2 && !next())
                break;
            size_t n = pcm.size() / 2 - pos;
            if (n > frames - done)
                n = frames - done;
            memcpy(lr + done * 2, pcm.data() + pos * 2, n * 4);
            pos += n;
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

    bool next() {
        while (!eof) {
            DWORD flags = 0;
            IMFSample* sample = nullptr;
            if (FAILED(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags, nullptr, &sample)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                eof = true;
                if (sample)
                    sample->Release();
                break;
            }
            if (!sample)
                continue;
            IMFMediaBuffer* buf = nullptr;
            sample->ConvertToContiguousBuffer(&buf);
            BYTE* data = nullptr;
            DWORD len = 0;
            pcm.clear();
            pos = 0;
            if (buf && SUCCEEDED(buf->Lock(&data, nullptr, &len))) {
                const int16_t* s = reinterpret_cast<const int16_t*>(data);
                const size_t frames = len / 2 / (channels ? channels : 1);
                pcm.resize(frames * 2);
                for (size_t i = 0; i < frames; i++) {
                    pcm[i * 2] = s[i * channels];
                    pcm[i * 2 + 1] = channels > 1 ? s[i * channels + 1] : s[i * channels];
                }
                buf->Unlock();
            }
            if (buf)
                buf->Release();
            sample->Release();
            if (!pcm.empty())
                return true;
        }
        return false;
    }

    IMFSourceReader* reader = nullptr;
    uint32_t sampleRate = 44100, channels = 2;
    float dur = 0;
    std::vector<int16_t> pcm;
    size_t pos = 0;
    bool eof = false;
};

} // namespace

StreamPtr openMp3Stream(const std::string& path, std::string* error) {
    std::unique_ptr<MfStream> s(new MfStream());
    if (!s->open(path, error))
        return nullptr;
    return StreamPtr(s.release());
}

} // namespace audio
} // namespace nilka

#endif
