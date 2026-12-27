// uttest.cpp -- offline checks for User Track Player (library.cpp, decode.cpp). Not shipped.
// Build: build.bat selftest. Usage:
//   uttest probe <file>...                     tags, format, length, what the Mixtape shows
//   uttest scan <state dir> <folder>...        BuildLibrary with index/slot files in <state dir>
//   uttest serve <file> [preview]              read the VirtualWem like Wwise does (block reads),
//                                              then random reads/seeks: compare with the sequential
//                                              bytes; writes <file>.served.wav (sequential copy)
//   uttest encode <in> <out.mp3|.m4a|.wma|.flac|.wav> [seconds]   Media Foundation transcode
//   uttest tag <file> <artist> <title>          write tags through the Windows property system

#include "library.h"
#include "decode.h"
#include "icons.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>

static void Print(const char* m) { printf("%s\n", m); }

static int Probe(int argc, wchar_t** argv)
{
    int bad = 0;
    for (int i = 2; i < argc; i++)
    {
        TrackInfo t;
        t.path = argv[i];
        DWORD t0 = GetTickCount();
        bool ok = ProbeTrack(t);
        Display d = MakeDisplay(t);
        printf("%s\n  %s  %u Hz %u ch  %llu frames (%.2f s)  probe %lu ms\n  tags: artist '%s' title '%s'\n  game: artist '%s' track '%s' label '%s'\n",
               Narrow(t.path).c_str(), ok ? "OK" : ("FAIL " + t.error).c_str(), t.rate, t.channels, t.frames,
               t.rate ? t.frames / (double)t.rate : 0.0, GetTickCount() - t0, t.artist.c_str(), t.title.c_str(),
               d.artist.c_str(), d.track.c_str(), d.label.c_str());
        bad += !ok;
    }
    return bad;
}

static std::map<std::wstring, int> g_Early;   // path -> slot in the first call that had it
static int g_Moved;

static int Scan(int argc, wchar_t** argv)
{
    LibraryConfig c;
    std::wstring dir = argv[2];
    c.indexPath = dir + L"\\UserTrackPlayer_index.txt";
    c.slotsPath = dir + L"\\UserTrackPlayer_slots.txt";
    c.slots = 10000;
    for (int i = 3; i < argc; i++) c.folders.push_back(argv[i]);
    c.stationsPath = dir + L"\\UserTrackPlayer_stations.txt";
    c.stationSlots = 24;
    std::vector<LibraryTrack> out;
    std::vector<LibraryStation> st;
    DWORD t0 = GetTickCount();
    BuildLibrary(c, out, st, Print, [&](std::vector<LibraryTrack>& t, std::vector<LibraryStation>& s)
    {
        printf("early: %zu tracks, %zu stations in %lu ms\n", t.size(), s.size(), GetTickCount() - t0);
        static int calls;
        for (auto& x : t) if (!calls) printf("  early slot %d %s\n", x.slot, Narrow(x.info.path).c_str());
        for (auto& x : t) { auto [it, isNew] = g_Early.emplace(x.info.path, x.slot); if (!isNew && it->second != x.slot) g_Moved++; }
        calls++;
        for (auto& x : s) if (calls == 1 || x.tracks) printf("  early station slot %d '%s' %d tracks\n", x.slot, x.name.c_str(), x.tracks);
    });
    printf("%zu tracks, %zu stations in %lu ms\n", out.size(), st.size(), GetTickCount() - t0);
    for (auto& x : out) { auto it = g_Early.find(x.info.path); if (it != g_Early.end() && it->second != x.slot) g_Moved++; }
    printf("early tracks: %zu, slot changed later: %d\n", g_Early.size(), g_Moved);
    for (auto& t : out)
        printf("  slot %3d %7.2f s  station %-14s [%s | %s] %s\n", t.slot, t.info.DurationMs() / 1000.0,
               t.station >= 0 ? st[t.station].name.c_str() : "(USER TRACKS)", t.shown.artist.c_str(),
               t.shown.track.c_str(), t.shown.label.c_str());
    for (auto& x : st)
        printf("  station slot %d '%s' genre '%s' %d tracks order %d icon %s\n", x.slot, x.name.c_str(), x.genre.c_str(), x.tracks,
               x.order, Narrow(x.icon).c_str());
    return 0;
}

static void WriteWav(const std::wstring& path, const std::vector<uint8_t>& pcm, uint32_t rate)
{
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    uint32_t n = (uint32_t)pcm.size();
    uint8_t h[44] = {'R', 'I', 'F', 'F'};
    auto u32 = [&](int o, uint32_t v) { memcpy(h + o, &v, 4); };
    auto u16 = [&](int o, uint16_t v) { memcpy(h + o, &v, 2); };
    u32(4, 36 + n); memcpy(h + 8, "WAVEfmt ", 8); u32(16, 16); u16(20, 1); u16(22, 2); u32(24, rate); u32(28, rate * 4);
    u16(32, 4); u16(34, 16); memcpy(h + 36, "data", 4); u32(40, n);
    fwrite(h, 1, 44, f); fwrite(pcm.data(), 1, n, f); fclose(f);
}

static int Serve(int argc, wchar_t** argv)
{
    TrackInfo t;
    t.path = argv[2];
    if (!ProbeTrack(t)) { printf("probe failed: %s\n", t.error.c_str()); return 1; }
    bool preview = argc > 3 && !wcscmp(argv[3], L"preview");
    ServeParams p;
    DWORD t0 = GetTickCount();
    std::vector<uint8_t> seq;
    {
        VirtualWem w(&t, preview, p);
        printf("%s, size %llu\n", w.Describe().c_str(), w.Size());
        seq.resize((size_t)w.Size());
        for (uint64_t pos = 0; pos < w.Size(); pos += 0x8000)   // Wwise reads whole blocks, past the end too
        {
            std::vector<uint8_t> b(0x8000);
            w.ReadAt(pos, b.data(), 0x8000);
            memcpy(&seq[(size_t)pos], b.data(), (size_t)std::min<uint64_t>(0x8000, w.Size() - pos));
        }
    }
    DWORD t1 = GetTickCount();
    double secs = (seq.size() - 52) / 4.0 / t.rate;
    printf("sequential: %.1f s of audio in %lu ms (%.0fx realtime)\n", secs, t1 - t0, secs * 1000 / std::max<DWORD>(1, t1 - t0));
    if (memcmp(seq.data(), "RIFF", 4) || memcmp(seq.data() + 44, "data", 4)) { printf("bad header\n"); return 1; }
    WriteWav(std::wstring(argv[2]) + (preview ? L".preview.wav" : L".served.wav"), std::vector<uint8_t>(seq.begin() + 52, seq.end()), t.rate);
    // random access, like seeks / re-reads
    std::mt19937 rng(1234);
    VirtualWem w(&t, preview, p);
    int exact = 0, close = 0, off = 0;
    int maxDiff = 0;
    for (int k = 0; k < 60; k++)
    {
        uint64_t pos = (rng() % (seq.size() / 0x800 + 1)) * 0x800;
        uint32_t n = 0x800 * (1 + rng() % 16);
        int reads = 1 + rng() % 4;                // a few consecutive blocks from there
        for (int r = 0; r < reads; r++, pos += n)
        {
            std::vector<uint8_t> b(n);
            w.ReadAt(pos, b.data(), n);
            int md = 0;
            for (uint32_t i = 0; i + 1 < n && pos + i + 1 < seq.size(); i += 2)
            {
                if (pos + i < 52) continue;
                if (((pos + i - 52) & 1)) continue;
                int16_t a, c;
                memcpy(&a, &b[i], 2); memcpy(&c, &seq[(size_t)(pos + i)], 2);
                md = std::max(md, abs(a - c));
            }
            maxDiff = std::max(maxDiff, md);
            if (md == 0) exact++; else if (md < 64) close++; else off++;
        }
    }
    printf("random reads: %d exact, %d close (<64), %d different; max sample difference %d\n", exact, close, off, maxDiff);
    // seek accuracy: a fresh file read only at a few positions; best alignment against sequential
    for (double at : {0.1, 0.37, 0.5, 0.83})
    {
        VirtualWem v(&t, preview, p);
        uint64_t pos = ((uint64_t)((seq.size() - 52) * at) & ~(uint64_t)0x7ff);
        std::vector<uint8_t> b(0x4000);
        v.ReadAt(pos, b.data(), 0x4000);
        int best = 0; long long bestErr = -1;
        for (int sh = -4096; sh <= 4096; sh++)
        {
            long long e = 0;
            for (int i = 0; i < 2048; i += 2)
            {
                long long q = (long long)pos + i + sh * 4;
                if (q < 52 || q + 2 > (long long)seq.size()) { e += 1 << 20; continue; }
                int16_t a, c; memcpy(&a, &b[i], 2); memcpy(&c, &seq[(size_t)q], 2);
                e += std::abs(a - c);
            }
            if (bestErr < 0 || e < bestErr) { bestErr = e; best = sh; }
        }
        printf("  seek to %.0f%%: best match at %+d frames (mean abs error %.2f)\n", at * 100, best, bestErr / 1024.0);
    }
    return 0;
}

// ---- encode (to make test files) ------------------------------------------------------------------
static int Encode(int argc, wchar_t** argv)
{
    std::string err;
    Decoder* d = OpenDecoder(argv[2], err);
    if (!d) { printf("decode: %s\n", err.c_str()); return 1; }
    double maxSec = argc > 4 ? _wtof(argv[4]) : 1e9;
    std::wstring out = argv[3];
    std::wstring ext = out.substr(out.find_last_of(L'.') + 1);
    GUID sub; UINT32 bps = 0;
    if (ext == L"mp3") { sub = MFAudioFormat_MP3; bps = 192000 / 8; }
    else if (ext == L"m4a") { sub = MFAudioFormat_AAC; bps = 24000; }
    else if (ext == L"wma") { sub = MFAudioFormat_WMAudioV8; bps = 0; }
    else if (ext == L"flac") { sub = MFAudioFormat_FLAC; }
    else if (ext == L"wav") { sub = MFAudioFormat_PCM; }
    else { printf("unknown output type\n"); return 1; }
    uint32_t rate = d->rate;
    IMFSinkWriter* w = nullptr;
    DeleteFileW(out.c_str());
    HRESULT hr = MFCreateSinkWriterFromURL(out.c_str(), nullptr, nullptr, &w);
    if (FAILED(hr)) { printf("sink writer 0x%08lX\n", hr); return 1; }
    IMFMediaType* ot = nullptr; DWORD stream = 0;
    if (sub == MFAudioFormat_WMAudioV8 || sub == MFAudioFormat_MP3)
    {
        // pick an available WMA type for this rate
        IMFCollection* types = nullptr;
        if (FAILED(MFTranscodeGetAudioOutputAvailableTypes(sub, MFT_ENUM_FLAG_ALL, nullptr, &types))) { printf("no WMA types\n"); return 1; }
        DWORD n = 0; types->GetElementCount(&n);
        for (DWORD i = 0; i < n && !ot; i++)
        {
            IUnknown* u = nullptr; types->GetElement(i, &u);
            IMFMediaType* t = nullptr; u->QueryInterface(IID_PPV_ARGS(&t)); u->Release();
            UINT32 sr = 0, ch = 0, br = 0;
            t->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr); t->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
            t->GetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &br);
            if (sr == rate && ch == 2 && br >= 16000 && br <= 40000) ot = t; else t->Release();
        }
        types->Release();
        if (!ot) { printf("no WMA type for %u Hz\n", rate); return 1; }
    }
    else
    {
        MFCreateMediaType(&ot);
        ot->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ot->SetGUID(MF_MT_SUBTYPE, sub);
        ot->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        ot->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        ot->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        if (sub == MFAudioFormat_PCM) { ot->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4); ot->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 4); }
        if (bps) ot->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bps);
    }
    hr = w->AddStream(ot, &stream);
    if (FAILED(hr)) { printf("AddStream 0x%08lX\n", hr); return 1; }
    IMFMediaType* it = nullptr;
    MFCreateMediaType(&it);
    it->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); it->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    it->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate); it->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    it->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); it->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    it->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 4);
    hr = w->SetInputMediaType(stream, it, nullptr);
    if (FAILED(hr)) { printf("SetInputMediaType 0x%08lX\n", hr); return 1; }
    w->BeginWriting();
    std::vector<int16_t> buf(4096 * 2);
    LONGLONG t = 0;
    uint64_t total = 0;
    for (;;)
    {
        size_t n = d->Read(buf.data(), 4096);
        if (!n || total >= maxSec * rate) break;
        total += n;
        IMFMediaBuffer* mb = nullptr; MFCreateMemoryBuffer((DWORD)n * 4, &mb);
        BYTE* p; mb->Lock(&p, nullptr, nullptr); memcpy(p, buf.data(), n * 4); mb->Unlock(); mb->SetCurrentLength((DWORD)n * 4);
        IMFSample* s = nullptr; MFCreateSample(&s); s->AddBuffer(mb);
        LONGLONG dur = (LONGLONG)n * 10000000 / rate;
        s->SetSampleTime(t); s->SetSampleDuration(dur); t += dur;
        w->WriteSample(stream, s);
        s->Release(); mb->Release();
    }
    hr = w->Finalize();
    w->Release();
    printf("%s: %llu frames, finalize 0x%08lX\n", Narrow(out).c_str(), total, hr);
    delete d;
    return FAILED(hr);
}

static int Tag(int argc, wchar_t** argv)
{
    IPropertyStore* ps = nullptr;
    HRESULT hr = SHGetPropertyStoreFromParsingName(argv[2], nullptr, GPS_READWRITE, IID_PPV_ARGS(&ps));
    if (FAILED(hr)) { printf("property store 0x%08lX\n", hr); return 1; }
    PROPVARIANT v;
    const wchar_t* arr[1] = {argv[3]};
    InitPropVariantFromStringVector(arr, 1, &v);
    hr = ps->SetValue(PKEY_Music_Artist, v);
    PropVariantClear(&v);
    InitPropVariantFromString(argv[4], &v);
    HRESULT hr2 = ps->SetValue(PKEY_Title, v);
    PropVariantClear(&v);
    HRESULT hr3 = ps->Commit();
    ps->Release();
    printf("tag: artist 0x%08lX title 0x%08lX commit 0x%08lX\n", hr, hr2, hr3);
    return FAILED(hr3);
}

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MediaStartup();
    std::wstring cmd = argc > 1 ? argv[1] : L"";
    if (cmd == L"probe" && argc > 2) return Probe(argc, argv);
    if (cmd == L"scan" && argc > 3) return Scan(argc, argv);
    if (cmd == L"serve" && argc > 2) return Serve(argc, argv);
    if (cmd == L"encode" && argc > 3) return Encode(argc, argv);
    if (cmd == L"tag" && argc == 5) return Tag(argc, argv);
    if (cmd == L"icon" && argc == 6)   // icon <image file | text:NAME> <w> <h> <out.bmp>
    {
        int w = _wtoi(argv[3]), h = _wtoi(argv[4]);
        std::vector<uint32_t> px;
        std::wstring src = argv[2];
        bool ok = true;
        if (src.rfind(L"text:", 0) == 0) IconFromText(Narrow(src.substr(5)), w, h, px);
        else ok = IconFromFile(src, w, h, px);
        // composited on a grey checker so the alpha shows; 24-bit BMP
        FILE* f = _wfopen(argv[5], L"wb");
        int row = (w * 3 + 3) & ~3;
        BITMAPFILEHEADER fh = {0x4D42, (DWORD)(54 + row * h), 0, 0, 54};
        BITMAPINFOHEADER ih = {40, w, h, 1, 24};
        fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
        std::vector<uint8_t> line(row);
        for (int y = h - 1; y >= 0; y--)
        {
            for (int x = 0; x < w; x++)
            {
                uint32_t v = px[(size_t)y * w + x];
                int a = v >> 24, bg = ((x / 8 + y / 8) & 1) ? 90 : 60;
                for (int c = 0; c < 3; c++) line[x * 3 + c] = (uint8_t)((((v >> (8 * c)) & 0xff) * a + bg * (255 - a)) / 255);
            }
            fwrite(line.data(), 1, row, f);
        }
        fclose(f);
        printf("icon %s\n", ok ? "ok" : "FAILED");
        return !ok;
    }
    if (cmd == L"seekdump" && argc == 5)   // seekdump <file> <percent> <out.wav>: 10 s read right after a seek
    {
        TrackInfo t; t.path = argv[2];
        if (!ProbeTrack(t)) return 1;
        VirtualWem v(&t, false, ServeParams());
        uint64_t pos = ((uint64_t)((v.Size() - 52) * _wtof(argv[3]) / 100) & ~(uint64_t)0x7ff);
        std::vector<uint8_t> b(t.rate * 4 * 10);
        v.ReadAt(pos, b.data(), (uint32_t)b.size());
        WriteWav(argv[4], b, t.rate);
        printf("pos %llu = frame %llu\n", pos, (pos - 52) / 4);
        return 0;
    }
    printf("see the header comment of tests\\uttest.cpp\n");
    return 2;
}
