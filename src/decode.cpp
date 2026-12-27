// decode.cpp -- see decode.h
#include "decode.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

extern "C" {
// third_party\stb_vorbis.c (compiled separately as C)
typedef struct stb_vorbis stb_vorbis;
typedef struct { unsigned int sample_rate; int channels; unsigned int setup_memory_required;
                 unsigned int setup_temp_memory_required; unsigned int temp_memory_required; int max_frame_size; } stb_vorbis_info;
stb_vorbis* stb_vorbis_open_file(FILE* f, int close_handle_on_close, int* error, const void* alloc_buffer);
stb_vorbis_info stb_vorbis_get_info(stb_vorbis* f);
unsigned int stb_vorbis_stream_length_in_samples(stb_vorbis* f);
int stb_vorbis_seek(stb_vorbis* f, unsigned int sample_number);
int stb_vorbis_get_samples_short_interleaved(stb_vorbis* f, int channels, short* buffer, int num_shorts);
void stb_vorbis_close(stb_vorbis* f);
}

bool MediaStartup()
{
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] { ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE)); });
    return ok;
}

static int16_t Clip(float v)
{
    return v > 32767.f ? 32767 : v < -32768.f ? -32768 : (int16_t)lrintf(v);
}

// interleaved source channels -> stereo (mono doubled; >2: FL/FR + 0.7 of center and backs)
static void ToStereo(const int16_t* in, size_t frames, int ch, int16_t* out)
{
    if (ch == 2) { memcpy(out, in, frames * 4); return; }
    for (size_t i = 0; i < frames; i++, in += ch, out += 2)
    {
        if (ch == 1) { out[0] = out[1] = in[0]; continue; }
        float l = in[0], r = in[1];
        if (ch >= 3) { l += 0.7f * in[2]; r += 0.7f * in[2]; }
        if (ch >= 6) { l += 0.7f * in[4]; r += 0.7f * in[5]; }
        else if (ch >= 5) { l += 0.7f * in[3]; r += 0.7f * in[4]; }
        out[0] = Clip(l); out[1] = Clip(r);
    }
}

// ---- Media Foundation -------------------------------------------------------------------------
static HRESULT OpenReader(const std::wstring& path, IMFSourceReader** r)
{
    std::wstring full = LongPath(path);
    if (full == path) return MFCreateSourceReaderFromURL(path.c_str(), nullptr, r);
    // a URL takes no path this long: open the file ourselves
    IMFByteStream* b = nullptr;
    HRESULT hr = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, full.c_str(), &b);
    if (FAILED(hr))
    {
        IStream* s = nullptr;
        hr = SHCreateStreamOnFileEx(full.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s);
        if (FAILED(hr)) return hr;
        hr = MFCreateMFByteStreamOnStream(s, &b);
        s->Release();
        if (FAILED(hr)) return hr;
    }
    IMFAttributes* a = nullptr;   // the name's extension helps Windows to find the format
    if (SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&a))))
    {
        a->SetString(MF_BYTESTREAM_ORIGIN_NAME, path.substr(path.find_last_of(L"\\/") + 1).c_str());
        a->Release();
    }
    hr = MFCreateSourceReaderFromByteStream(b, nullptr, r);
    b->Release();
    return hr;
}

class MfDecoder : public Decoder
{
public:
    ~MfDecoder() { if (r_) r_->Release(); }
    bool Open(const std::wstring& path, std::string& err)
    {
        if (!MediaStartup()) { err = "Media Foundation unavailable"; return false; }
        path_ = path;
        HRESULT hr = OpenReader(path, &r_);
        if (FAILED(hr)) { err = Hr("open", hr); return false; }
        r_->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
        hr = r_->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
        if (FAILED(hr)) { err = "no audio stream"; return false; }
        IMFMediaType* t = nullptr;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        hr = r_->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, t);
        t->Release();
        if (FAILED(hr)) { err = Hr("no PCM decoder", hr); return false; }
        IMFMediaType* cur = nullptr;
        if (FAILED(r_->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur))) { err = "no media type"; return false; }
        UINT32 sr = 0, ch = 0, bits = 0;
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        cur->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
        cur->Release();
        if (!sr || !ch || ch > 8 || bits != 16) { err = "unsupported PCM format"; return false; }
        rate = sr; channels = (uint16_t)ch;
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(r_->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v)) && v.vt == VT_UI8)
            frames = (uint64_t)((double)v.uhVal.QuadPart * rate / 1e7 + 0.5);
        PropVariantClear(&v);
        return true;
    }
    bool Seek(uint64_t frame) override
    {
        PROPVARIANT v; PropVariantInit(&v);
        v.vt = VT_I8; v.hVal.QuadPart = (LONGLONG)((double)frame * 1e7 / rate);
        HRESULT hr = r_->SetCurrentPosition(GUID_NULL, v);
        pending_.clear(); pendPos_ = 0; eof_ = false;
        if (SUCCEEDED(hr)) { target_ = frame; dropCheck_ = true; skip_ = 0; return true; }
        // not seekable: start over and decode up to the target
        r_->Release(); r_ = nullptr;
        std::string err;
        if (!Open(path_, err)) { eof_ = true; return false; }
        dropCheck_ = false; skip_ = (int64_t)frame;
        return true;
    }
    size_t Read(int16_t* out, size_t want) override
    {
        size_t got = 0;
        while (got < want)
        {
            size_t have = (pending_.size() - pendPos_) / channels;
            if (have)
            {
                size_t n = std::min(have, want - got);
                ToStereo(&pending_[pendPos_], n, channels, out + got * 2);
                pendPos_ += n * channels; got += n;
                continue;
            }
            if (eof_ || !Fill()) break;
        }
        return got;
    }

private:
    static std::string Hr(const char* what, HRESULT hr)
    {
        char b[64]; sprintf(b, "%s (0x%08lX)", what, (unsigned long)hr); return b;
    }
    bool Fill()
    {
        pending_.clear(); pendPos_ = 0;
        for (int empty = 0; empty < 256;)
        {
            DWORD idx = 0, flags = 0; LONGLONG ts = 0; IMFSample* s = nullptr;
            HRESULT hr = r_->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &idx, &flags, &ts, &s);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { if (s) s->Release(); eof_ = true; return false; }
            if (!s) { empty++; continue; }
            IMFMediaBuffer* b = nullptr;
            if (SUCCEEDED(s->ConvertToContiguousBuffer(&b)))
            {
                BYTE* p = nullptr; DWORD len = 0;
                if (SUCCEEDED(b->Lock(&p, nullptr, &len)))
                {
                    size_t n = len / 2;
                    n -= n % channels;
                    pending_.assign((int16_t*)p, (int16_t*)p + n);
                    b->Unlock();
                }
                b->Release();
            }
            s->Release();
            if (dropCheck_)
            {
                // after a seek the reader resumes at a packet boundary at or before the target:
                // drop what comes before it (by the first sample's time stamp)
                dropCheck_ = false;
                int64_t at = (int64_t)((double)ts * rate / 1e7 + 0.5);
                skip_ = std::max<int64_t>(0, (int64_t)target_ - at);
            }
            if (skip_ > 0)
            {
                size_t d = (size_t)std::min<int64_t>(skip_, pending_.size() / channels);
                pendPos_ = d * channels; skip_ -= d;
            }
            if (pendPos_ < pending_.size()) return true;
            pending_.clear(); pendPos_ = 0;
        }
        return false;
    }
    IMFSourceReader* r_ = nullptr;
    std::wstring path_;
    std::vector<int16_t> pending_;
    size_t pendPos_ = 0;
    bool eof_ = false, dropCheck_ = false;
    uint64_t target_ = 0;
    int64_t skip_ = 0;
};

// ---- Ogg Vorbis (stb_vorbis) ----------------------------------------------------------------
class VorbisDecoder : public Decoder
{
public:
    ~VorbisDecoder() { if (v_) stb_vorbis_close(v_); }
    bool Open(const std::wstring& path, std::string& err)
    {
        FILE* f = _wfopen(LongPath(path).c_str(), L"rb");
        if (!f) { err = "can't open"; return false; }
        int e = 0;
        v_ = stb_vorbis_open_file(f, 1, &e, nullptr);
        if (!v_) { fclose(f); err = "not Ogg Vorbis (Opus isn't supported)"; return false; }
        stb_vorbis_info i = stb_vorbis_get_info(v_);
        rate = i.sample_rate; channels = (uint16_t)i.channels;
        frames = stb_vorbis_stream_length_in_samples(v_);
        if (!rate || !channels) { err = "bad Vorbis stream"; return false; }
        return true;
    }
    bool Seek(uint64_t frame) override { return stb_vorbis_seek(v_, (unsigned)frame) != 0; }
    size_t Read(int16_t* out, size_t want) override
    {
        size_t got = 0;
        while (got < want)
        {
            int n = stb_vorbis_get_samples_short_interleaved(v_, 2, out + got * 2, (int)std::min<size_t>(want - got, 1 << 16) * 2);
            if (n <= 0) break;
            got += n;
        }
        return got;
    }

private:
    stb_vorbis* v_ = nullptr;
};

// Rates above 48 kHz: SR3's PCM source passes the rate on as 16 bits (FUN_00f8d7f0, rate &
// 0xFFFF), so 88.2/96/176.4/192 kHz files are served at a half / quarter (averaged frames).
class Downsample : public Decoder
{
public:
    Downsample(Decoder* in, uint32_t f) : in_(in), f_(f)
    {
        rate = in->rate / f; channels = in->channels; frames = in->frames / f;
    }
    ~Downsample() { delete in_; }
    bool Seek(uint64_t frame) override { return in_->Seek(frame * f_); }
    size_t Read(int16_t* out, size_t want) override
    {
        buf_.resize(want * f_ * 2);
        size_t got = in_->Read(buf_.data(), want * f_) / f_;
        for (size_t i = 0; i < got; i++)
            for (int c = 0; c < 2; c++)
            {
                int s = 0;
                for (uint32_t k = 0; k < f_; k++) s += buf_[(i * f_ + k) * 2 + c];
                out[i * 2 + c] = (int16_t)(s / (int)f_);
            }
        return got;
    }

private:
    Decoder* in_;
    uint32_t f_;
    std::vector<int16_t> buf_;
};

static Decoder* Fit(Decoder* d)
{
    uint32_t f = 1;
    while (d->rate / f > 48000) f *= 2;
    return f == 1 ? d : new Downsample(d, f);
}

static bool IsOgg(const std::wstring& path)
{
    FILE* f = _wfopen(LongPath(path).c_str(), L"rb");
    if (!f) return false;
    char m[4] = {};
    bool ogg = fread(m, 1, 4, f) == 4 && !memcmp(m, "OggS", 4);
    fclose(f);
    return ogg;
}

Decoder* OpenDecoder(const std::wstring& path, std::string& err)
{
    if (IsOgg(path))
    {
        auto* d = new VorbisDecoder;
        if (d->Open(path, err)) return Fit(d);
        delete d;
        std::string err2;   // Windows may still have an Ogg/Opus codec installed
        auto* m = new MfDecoder;
        if (m->Open(path, err2)) return Fit(m);
        delete m;
        return nullptr;
    }
    auto* m = new MfDecoder;
    if (m->Open(path, err)) return Fit(m);
    delete m;
    return nullptr;
}

// ---- MP3 frame walk -----------------------------------------------------------------------------
// a file read through a window: long recordings are hundreds of MB, too much for the game's address space
struct Window
{
    HANDLE h;
    size_t size, from = 0;
    std::vector<uint8_t> b;
    Window(HANDLE file, size_t n) : h(file), size(n) {}
    ~Window() { CloseHandle(h); }
    const uint8_t* At(size_t p, size_t n)   // nullptr past the end
    {
        if (p > size || n > size - p) return nullptr;
        if (p < from || p + n > from + b.size())
        {
            from = p > 0x4000 ? p - 0x4000 : 0;   // the search for the first frame steps back a few frames
            b.resize(std::min<size_t>(0x40000, size - from));
            LARGE_INTEGER at; at.QuadPart = (LONGLONG)from;
            DWORD got = 0;
            if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN) || !ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr) || got != b.size())
            {
                b.clear();
                return nullptr;
            }
        }
        return &b[p - from];
    }
};

uint64_t Mp3Frames(const std::wstring& path, uint32_t* rateOut)
{
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    if (sz.QuadPart > 1024LL * 1024 * 1024) { CloseHandle(h); return 0; }
    Window d(h, (size_t)sz.QuadPart);
    size_t p = 0;
    while (const uint8_t* t = d.At(p, 10))                      // ID3v2 tags (possibly several)
    {
        if (memcmp(t, "ID3", 3)) break;
        p += 10 + ((t[6] & 0x7f) << 21 | (t[7] & 0x7f) << 14 | (t[8] & 0x7f) << 7 | (t[9] & 0x7f)) + ((t[5] & 0x10) ? 10 : 0);
    }
    size_t end = d.size;
    if (end >= 128)
        if (const uint8_t* t = d.At(end - 128, 3)) if (!memcmp(t, "TAG", 3)) end -= 128;
    static const int br[2][3][16] = {
        {{0,32,64,96,128,160,192,224,256,288,320,352,384,416,448,0},{0,32,48,56,64,80,96,112,128,160,192,224,256,320,384,0},{0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0}},
        {{0,32,48,56,64,80,96,112,128,144,160,176,192,224,256,0},{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0},{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0}}};
    static const int sr[3][3] = {{44100, 48000, 32000}, {22050, 24000, 16000}, {11025, 12000, 8000}};
    auto frameAt = [&](size_t q, int& len, int& samples, int& rate) -> bool {
        const uint8_t* b = q + 4 <= end ? d.At(q, 4) : nullptr;
        if (!b || b[0] != 0xFF || (b[1] & 0xE0) != 0xE0) return false;
        int ver = (b[1] >> 3) & 3, layer = (b[1] >> 1) & 3, bri = b[2] >> 4, sri = (b[2] >> 2) & 3, pad = (b[2] >> 1) & 1;
        if (ver == 1 || layer == 0 || bri == 0 || bri == 15 || sri == 3) return false;
        int v = ver == 3 ? 0 : ver == 2 ? 1 : 2, l = 3 - layer;   // l: 0 = layer I
        int kbps = br[v == 0 ? 0 : 1][l][bri];
        rate = sr[v][sri];
        if (l == 0) { len = (12 * kbps * 1000 / rate + pad) * 4; samples = 384; }
        else { samples = (l == 2 && v != 0) ? 576 : 1152; len = samples / 8 * kbps * 1000 / rate + pad; }
        return len > 4;
    };
    // first frame: one followed by 3 more valid frames
    int len, samples, rate = 0;
    for (; p + 4 <= end; p++)
    {
        size_t q = p; int k = 0, r0 = 0;
        for (; k < 4; k++)
        {
            int r;
            if (!frameAt(q, len, samples, r) || (k && r != r0)) break;
            r0 = r; q += len;
        }
        if (k == 4 || (k > 0 && q == end)) break;
    }
    uint64_t total = 0;
    bool first = true;
    while (frameAt(p, len, samples, rate))
    {
        // a Xing/Info/VBRI first frame carries no audio
        bool info = false;
        if (first)
        {
            for (size_t o = p + 4; o + 4 <= std::min(end, p + (size_t)len); o++)
            {
                const uint8_t* b = d.At(o, 4);
                if (!b) break;
                if (!memcmp(b, "Xing", 4) || !memcmp(b, "Info", 4) || !memcmp(b, "VBRI", 4)) { info = true; break; }
            }
            first = false;
        }
        if (!info) total += samples;
        if (rateOut) *rateOut = rate;
        p += len;
    }
    return total;
}

// ---- VirtualWem ---------------------------------------------------------------------------------
VirtualWem::VirtualWem(const TrackInfo* track, bool preview, const ServeParams& p)
    : hasTrack_(track && track->frames && track->rate), preview_(preview)
{
    if (hasTrack_) track_ = *track;
    rate_ = hasTrack_ ? track_.rate : 44100;
    uint64_t total = hasTrack_ ? track_.frames : rate_;
    dataFrames_ = total;
    if (hasTrack_ && preview)
    {
        uint64_t len = std::min<uint64_t>(total, (uint64_t)(p.previewSeconds * rate_));
        uint64_t s = (uint64_t)(total * p.previewStartPercent / 100.0);
        if (s + len > total) s = total - len;
        start_ = s; dataFrames_ = len;
        fadeIn_ = start_ ? rate_ / 2 : 0;
        fadeOut_ = (uint32_t)std::min<uint64_t>(len / 4, rate_ * 3 / 2);
    }
    gain_ = (float)pow(10.0, p.gainDb / 20.0);
    uint32_t data = (uint32_t)(dataFrames_ * 4);
    uint8_t* h = header_;
    auto u32 = [&](size_t o, uint32_t v) { memcpy(h + o, &v, 4); };
    auto u16 = [&](size_t o, uint16_t v) { memcpy(h + o, &v, 2); };
    memcpy(h, "RIFF", 4); u32(4, 44 + data); memcpy(h + 8, "WAVEfmt ", 8); u32(16, 24);
    u16(20, 0xFFFE); u16(22, 2); u32(24, rate_); u32(28, rate_ * 4); u16(32, 4); u16(34, 16);
    u16(36, 6); u16(38, 16); u32(40, 3);
    memcpy(h + 44, "data", 4); u32(48, data);
}

VirtualWem::~VirtualWem() { delete dec_; }

std::string VirtualWem::Describe() const
{
    char b[96];
    sprintf(b, "%s%s, %u Hz, %.1f s from %.1f s", hasTrack_ ? "" : "silence", preview_ ? "preview" : "track",
            rate_, dataFrames_ / (double)rate_, start_ / (double)rate_);
    return (hasTrack_ ? Narrow(track_.path) + ": " : std::string()) + b;
}

bool VirtualWem::EnsureDecoder()
{
    if (dec_) return true;
    if (decFailed_ || !hasTrack_) return false;
    std::string err;
    dec_ = OpenDecoder(track_.path, err);
    if (!dec_) { decFailed_ = true; return false; }
    if (dec_->rate != rate_) { delete dec_; dec_ = nullptr; decFailed_ = true; return false; }
    decPos_ = 0;
    if (start_) { dec_->Seek(start_); }
    return true;
}

void VirtualWem::Frames(uint64_t first, uint32_t count, int16_t* out)
{
    memset(out, 0, (size_t)count * 4);
    if (first >= dataFrames_) return;
    count = (uint32_t)std::min<uint64_t>(count, dataFrames_ - first);
    if (!EnsureDecoder()) return;
    // the window always ends where the decoder stands: winStart_ + win_.size() / 2 == decPos_
    if (first < winStart_ || first > decPos_ + (uint64_t)rate_ * 20)
    {
        // backwards or far ahead: seek (gaps of up to 20 s ahead are decoded through)
        dec_->Seek(start_ + first);
        decPos_ = winStart_ = first;
        win_.clear();
    }
    std::vector<int16_t> tmp;
    while (decPos_ < first + count)
    {
        uint32_t n = (uint32_t)std::min<uint64_t>(std::max<uint64_t>(first + count - decPos_, rate_ / 4), dataFrames_ - decPos_);
        tmp.resize((size_t)n * 2);
        size_t got = dec_->Read(tmp.data(), n);
        if (got < n) memset(&tmp[got * 2], 0, (size_t)(n - got) * 4);   // decoder ended early: silence
        win_.insert(win_.end(), tmp.begin(), tmp.end());
        decPos_ += n;
        // keep ~3 s before the request (Wwise re-reads a little around seeks)
        uint64_t keepFrom = first > rate_ * 3 ? first - rate_ * 3 : 0;
        if (keepFrom > winStart_)
        {
            size_t drop = (size_t)std::min<uint64_t>(keepFrom - winStart_, win_.size() / 2);
            win_.erase(win_.begin(), win_.begin() + drop * 2);
            winStart_ += drop;
        }
    }
    const int16_t* src = &win_[(size_t)(first - winStart_) * 2];
    for (uint32_t i = 0; i < count; i++)
    {
        uint64_t f = first + i;
        float g = gain_;
        if (fadeIn_ && f < fadeIn_) g *= (float)f / fadeIn_;
        if (fadeOut_ && f + fadeOut_ > dataFrames_) g *= (float)(dataFrames_ - f) / fadeOut_;
        out[i * 2] = g == 1.f ? src[i * 2] : Clip(src[i * 2] * g);
        out[i * 2 + 1] = g == 1.f ? src[i * 2 + 1] : Clip(src[i * 2 + 1] * g);
    }
}

void VirtualWem::ReadAt(uint64_t pos, uint8_t* out, uint32_t n)
{
    while (n && pos < 52)
    {
        *out++ = header_[pos++]; n--;
    }
    if (!n) return;
    uint64_t byteOff = pos - 52;
    uint64_t frame = byteOff / 4;
    uint32_t skip = (uint32_t)(byteOff % 4);
    uint32_t frames = (uint32_t)((skip + (uint64_t)n + 3) / 4);
    std::vector<int16_t> pcm((size_t)frames * 2);
    Frames(frame, frames, pcm.data());
    memcpy(out, (uint8_t*)pcm.data() + skip, n);
}
