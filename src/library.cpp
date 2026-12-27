// library.cpp -- see library.h
//
// Slot map (UserTrackPlayer\slots.txt): one line per slot ever used,
//     <slot> TAB <A = active | R = removed> TAB <file size> TAB <removed at, unix s> TAB <path>
// A file keeps its slot for as long as it exists (the game stores Mixtape playlists as radio
// cue indexes, and every slot is one fixed cue). When a file disappears its slot is marked R
// and only reused once every slot has been used, oldest removal first -- so a saved playlist
// entry of a removed file doesn't suddenly play another song. A file that moved (same name and
// size, different folder) gets its old slot back.
//
// Probe cache (UserTrackPlayer\index.txt): size, mtime, rate, channels, frames, artist, title,
// path (tab separated, UTF-8); files whose size and time match aren't opened again.

#include "library.h"
#include "decode.h"
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <set>

std::string Narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring Widen(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring Lower(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

// ---- text helpers for tags ------------------------------------------------------------------
static std::string Latin1(const uint8_t* p, size_t n)
{
    std::wstring w;
    for (size_t i = 0; i < n; i++) w += (wchar_t)p[i];
    return Narrow(w);
}

static std::string Utf16(const uint8_t* p, size_t n, bool bigEndian)
{
    std::wstring w;
    for (size_t i = 0; i + 1 < n; i += 2)
        w += (wchar_t)(bigEndian ? (p[i] << 8 | p[i + 1]) : (p[i] | p[i + 1] << 8));
    return Narrow(w);
}

static std::string Clean(std::string s)
{
    for (char& c : s)
        if ((unsigned char)c < 0x20) c = ' ';
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// "a\0b" multi-value text -> "a, b"
static std::string JoinNul(const std::string& s)
{
    std::string out, cur;
    for (char c : s)
    {
        if (c == '\0') { if (!Clean(cur).empty()) out += (out.empty() ? "" : ", ") + Clean(cur); cur.clear(); }
        else cur += c;
    }
    if (!Clean(cur).empty()) out += (out.empty() ? "" : ", ") + Clean(cur);
    return out;
}

std::wstring LongPath(const std::wstring& path)
{
    if (path.size() < 240 || path.compare(0, 4, L"\\\\?\\") == 0) return path;
    std::wstring p = path;
    for (wchar_t& c : p) if (c == L'/') c = L'\\';   // the prefix switches off this conversion
    if (p.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + p.substr(2);
    return p[1] == L':' ? L"\\\\?\\" + p : path;
}

struct File
{
    HANDLE h = INVALID_HANDLE_VALUE;
    uint64_t size = 0;
    explicit File(const std::wstring& p)
    {
        h = CreateFileW(LongPath(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) { LARGE_INTEGER s; GetFileSizeEx(h, &s); size = s.QuadPart; }
    }
    ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
    std::string Read(uint64_t at, size_t n)
    {
        if (at >= size) return {};
        n = (size_t)std::min<uint64_t>(n, size - at);
        std::string b(n, '\0');
        LARGE_INTEGER li; li.QuadPart = (LONGLONG)at;
        SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
        DWORD got = 0;
        ReadFile(h, &b[0], (DWORD)n, &got, nullptr);
        b.resize(got);
        return b;
    }
};

static uint32_t BE32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t LE32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

struct Tags
{
    std::string artist, title, albumArtist;
    void Set(std::string& f, const std::string& v) { if (f.empty()) f = Clean(v); }
};

// ---- ID3 ------------------------------------------------------------------------------------
static std::string Id3Text(const uint8_t* p, size_t n)
{
    if (!n) return {};
    uint8_t enc = p[0]; p++; n--;
    std::string s;
    if (enc == 0) s = Latin1(p, n);
    else if (enc == 3) s.assign((const char*)p, n);
    else if (enc == 1 || enc == 2)
    {
        bool be = enc == 2;
        std::string out;
        // UTF-16 with BOM (each value of a v2.4 list may carry its own)
        size_t i = 0;
        while (i + 1 < n)
        {
            if (p[i] == 0xFF && p[i + 1] == 0xFE) { be = false; i += 2; continue; }
            if (p[i] == 0xFE && p[i + 1] == 0xFF) { be = true; i += 2; continue; }
            size_t j = i;
            while (j + 1 < n && (p[j] || p[j + 1])) j += 2;
            out += Utf16(p + i, j - i, be);
            if (j + 1 < n) out += '\0';
            i = j + 2;
        }
        s = out;
    }
    return JoinNul(s);
}

static void ParseId3v2(const std::string& b, Tags& t)
{
    if (b.size() < 10 || memcmp(b.data(), "ID3", 3)) return;
    const uint8_t* d = (const uint8_t*)b.data();
    int ver = d[3];
    uint8_t flags = d[5];
    size_t size = (d[6] & 0x7f) << 21 | (d[7] & 0x7f) << 14 | (d[8] & 0x7f) << 7 | (d[9] & 0x7f);
    std::string tag = b.substr(10, std::min(size, b.size() - 10));
    if ((flags & 0x80) && ver < 4)   // whole-tag unsynchronisation (v2.2/2.3)
    {
        std::string u;
        for (size_t i = 0; i < tag.size(); i++)
        {
            u += tag[i];
            if ((uint8_t)tag[i] == 0xFF && i + 1 < tag.size() && tag[i + 1] == 0) i++;
        }
        tag = u;
    }
    const uint8_t* p = (const uint8_t*)tag.data();
    size_t n = tag.size(), o = 0;
    if ((flags & 0x40) && ver >= 3 && n >= 4)      // extended header
        o = ver == 4 ? ((p[0] & 0x7f) << 21 | (p[1] & 0x7f) << 14 | (p[2] & 0x7f) << 7 | (p[3] & 0x7f)) : BE32(p) + 4;
    size_t hl = ver == 2 ? 6 : 10;
    while (o + hl <= n && p[o])
    {
        std::string id((const char*)p + o, ver == 2 ? 3 : 4);
        size_t fs = ver == 2 ? (p[o + 3] << 16 | p[o + 4] << 8 | p[o + 5])
                  : ver == 4 ? ((p[o + 4] & 0x7f) << 21 | (p[o + 5] & 0x7f) << 14 | (p[o + 6] & 0x7f) << 7 | (p[o + 7] & 0x7f))
                  : BE32(p + o + 4);
        uint16_t ff = ver == 2 ? 0 : (uint16_t)(p[o + 8] << 8 | p[o + 9]);
        o += hl;
        if (fs > n - o) break;
        std::string body((const char*)p + o, fs);
        o += fs;
        if (ver == 4 && (ff & 0x0001)) { if (body.size() < 4) continue; body = body.substr(4); }   // data length indicator
        if (ver == 4 && (ff & 0x0002))                                                           // frame unsynchronisation
        {
            std::string u;
            for (size_t i = 0; i < body.size(); i++)
            {
                u += body[i];
                if ((uint8_t)body[i] == 0xFF && i + 1 < body.size() && body[i + 1] == 0) i++;
            }
            body = u;
        }
        if (ver >= 3 && (ff & (ver == 4 ? 0x000C : 0x00C0))) continue;   // compressed / encrypted
        const uint8_t* bp = (const uint8_t*)body.data();
        if (id == "TPE1" || id == "TP1") t.Set(t.artist, Id3Text(bp, body.size()));
        else if (id == "TIT2" || id == "TT2") t.Set(t.title, Id3Text(bp, body.size()));
        else if (id == "TPE2" || id == "TP2") t.Set(t.albumArtist, Id3Text(bp, body.size()));
    }
}

static void ParseId3v1(const std::string& b, Tags& t)
{
    if (b.size() != 128 || memcmp(b.data(), "TAG", 3)) return;
    auto field = [&](size_t o) {
        const uint8_t* p = (const uint8_t*)b.data() + o;
        size_t n = 0;
        while (n < 30 && p[n]) n++;
        return Latin1(p, n);
    };
    t.Set(t.title, field(3));
    t.Set(t.artist, field(33));
}

// ---- Vorbis comments (FLAC, Ogg Vorbis, Opus) -----------------------------------------------
static void ParseVorbisComments(const uint8_t* p, size_t n, Tags& t)
{
    if (n < 8) return;
    size_t o = 4 + LE32(p);
    if (o + 4 > n) return;
    uint32_t count = LE32(p + o); o += 4;
    for (uint32_t i = 0; i < count && o + 4 <= n; i++)
    {
        uint32_t len = LE32(p + o); o += 4;
        if (len > n - o) break;
        std::string c((const char*)p + o, len);
        o += len;
        size_t eq = c.find('=');
        if (eq == std::string::npos) continue;
        std::string k = c.substr(0, eq), v = c.substr(eq + 1);
        for (char& ch : k) ch = (char)toupper((unsigned char)ch);
        if (k == "ARTIST") t.Set(t.artist, v);
        else if (k == "TITLE") t.Set(t.title, v);
        else if (k == "ALBUMARTIST" || k == "ALBUM ARTIST") t.Set(t.albumArtist, v);
    }
}

static void ParseFlac(File& f, uint64_t at, Tags& t)
{
    std::string m = f.Read(at, 4);
    if (m != "fLaC") return;
    uint64_t o = at + 4;
    for (int k = 0; k < 64; k++)
    {
        std::string h = f.Read(o, 4);
        if (h.size() < 4) return;
        const uint8_t* p = (const uint8_t*)h.data();
        uint32_t len = p[1] << 16 | p[2] << 8 | p[3];
        if ((p[0] & 0x7f) == 4)
        {
            std::string b = f.Read(o + 4, std::min<uint32_t>(len, 1 << 20));
            ParseVorbisComments((const uint8_t*)b.data(), b.size(), t);
            return;
        }
        if (p[0] & 0x80) return;
        o += 4 + len;
    }
}

static void ParseOgg(File& f, Tags& t)
{
    // reassemble the second packet of the first logical stream (comment header)
    std::string b = f.Read(0, 512 * 1024);
    const uint8_t* d = (const uint8_t*)b.data();
    size_t o = 0;
    int packet = 0;
    uint32_t serial = 0;
    std::string cur;
    while (o + 27 <= b.size() && !memcmp(d + o, "OggS", 4))
    {
        uint32_t ser = LE32(d + o + 14);
        int segs = d[o + 26];
        if (o + 27 + segs > b.size()) break;
        if (packet == 0 && cur.empty()) serial = ser;
        size_t data = o + 27 + segs;
        for (int s = 0; s < segs; s++)
        {
            int l = d[o + 27 + s];
            if (data + l > b.size()) return;
            if (ser == serial) cur.append((const char*)d + data, l);
            data += l;
            if (l < 255 && ser == serial)
            {
                if (packet == 1)
                {
                    const uint8_t* p = (const uint8_t*)cur.data();
                    if (cur.size() > 7 && p[0] == 3 && !memcmp(p + 1, "vorbis", 6)) ParseVorbisComments(p + 7, cur.size() - 7, t);
                    else if (cur.size() > 8 && !memcmp(p, "OpusTags", 8)) ParseVorbisComments(p + 8, cur.size() - 8, t);
                    return;
                }
                packet++; cur.clear();
            }
        }
        o = data;
    }
}

// ---- MP4 ------------------------------------------------------------------------------------
static void Mp4Walk(File& f, uint64_t at, uint64_t end, int depth, const std::string& parent, Tags& t)
{
    while (at + 8 <= end && depth < 8)
    {
        std::string h = f.Read(at, 16);
        if (h.size() < 8) return;
        const uint8_t* p = (const uint8_t*)h.data();
        uint64_t size = BE32(p), hl = 8;
        std::string type(h.data() + 4, 4);
        if (size == 1 && h.size() >= 16) { size = (uint64_t)BE32(p + 8) << 32 | BE32(p + 12); hl = 16; }
        else if (size == 0) size = end - at;
        if (size < hl || at + size > end) return;
        if (type == "moov" || type == "udta" || type == "ilst") Mp4Walk(f, at + hl, at + size, depth + 1, type, t);
        else if (type == "meta") Mp4Walk(f, at + hl + 4, at + size, depth + 1, type, t);   // full box
        else if (parent == "ilst" && size < (1 << 20))
        {
            std::string body = f.Read(at + hl, (size_t)(size - hl));
            // child 'data' box: size, 'data', type(4), locale(4), value
            if (body.size() >= 16 && !memcmp(body.data() + 4, "data", 4))
            {
                uint32_t ds = BE32((const uint8_t*)body.data());
                std::string v = body.substr(16, std::min<size_t>(ds, body.size()) - 16);
                if (type == "\xA9" "ART") t.Set(t.artist, v);
                else if (type == "\xA9" "nam") t.Set(t.title, v);
                else if (type == "aART") t.Set(t.albumArtist, v);
            }
        }
        at += size;
    }
}

// ---- ASF (WMA) ------------------------------------------------------------------------------
static const uint8_t ASF_HEADER[16] = {0x30,0x26,0xB2,0x75,0x8E,0x66,0xCF,0x11,0xA6,0xD9,0x00,0xAA,0x00,0x62,0xCE,0x6C};
static const uint8_t ASF_CONTENT[16] = {0x33,0x26,0xB2,0x75,0x8E,0x66,0xCF,0x11,0xA6,0xD9,0x00,0xAA,0x00,0x62,0xCE,0x6C};
static const uint8_t ASF_EXT_CONTENT[16] = {0x40,0xA4,0xD0,0xD2,0x07,0xE3,0xD2,0x11,0x97,0xF0,0x00,0xA0,0xC9,0x5E,0xA8,0x50};

static void ParseAsf(File& f, Tags& t)
{
    std::string h = f.Read(0, 30);
    if (h.size() < 30 || memcmp(h.data(), ASF_HEADER, 16)) return;
    uint64_t hsize = *(const uint64_t*)(h.data() + 16);
    std::string b = f.Read(30, (size_t)std::min<uint64_t>(hsize - 30, 4 << 20));
    const uint8_t* d = (const uint8_t*)b.data();
    size_t o = 0;
    while (o + 24 <= b.size())
    {
        uint64_t os = *(const uint64_t*)(d + o + 16);
        if (os < 24 || o + os > b.size()) break;
        const uint8_t* p = d + o + 24;
        size_t n = (size_t)os - 24;
        if (!memcmp(d + o, ASF_CONTENT, 16) && n >= 10)
        {
            uint16_t lt = p[0] | p[1] << 8, la = p[2] | p[3] << 8;
            if (10 + (size_t)lt + la <= n)
            {
                t.Set(t.title, Utf16(p + 10, lt, false));
                t.Set(t.artist, Utf16(p + 10 + lt, la, false));
            }
        }
        else if (!memcmp(d + o, ASF_EXT_CONTENT, 16) && n >= 2)
        {
            size_t q = 2;
            for (int c = p[0] | p[1] << 8; c > 0 && q + 2 <= n; c--)
            {
                uint16_t nl = p[q] | p[q + 1] << 8; q += 2;
                if (q + nl + 4 > n) break;
                std::string name = Utf16(p + q, nl, false); q += nl;
                uint16_t vt = p[q] | p[q + 1] << 8, vl = p[q + 2] | p[q + 3] << 8; q += 4;
                if (q + vl > n) break;
                if (vt == 0)
                {
                    std::string v = Utf16(p + q, vl, false);
                    if (!name.empty() && name.back() == '\0') name.pop_back();
                    if (name == "WM/AlbumArtist") t.Set(t.albumArtist, v);
                    else if (name == "Author") t.Set(t.artist, v);
                    else if (name == "Title") t.Set(t.title, v);
                }
                q += vl;
            }
        }
        o += (size_t)os;
    }
}

// ---- WAV --------------------------------------------------------------------------------------
static void ParseWav(File& f, Tags& t)
{
    std::string h = f.Read(0, 12);
    if (h.size() < 12 || memcmp(h.data(), "RIFF", 4) || memcmp(h.data() + 8, "WAVE", 4)) return;
    uint64_t o = 12;
    for (int k = 0; k < 64 && o + 8 <= f.size; k++)
    {
        std::string c = f.Read(o, 8);
        uint32_t len = LE32((const uint8_t*)c.data() + 4);
        if (!memcmp(c.data(), "LIST", 4) && len < (1 << 20))
        {
            std::string b = f.Read(o + 8, len);
            if (b.size() >= 4 && !memcmp(b.data(), "INFO", 4))
                for (size_t q = 4; q + 8 <= b.size();)
                {
                    uint32_t sl = LE32((const uint8_t*)b.data() + q + 4);
                    if (q + 8 + sl > b.size()) break;
                    std::string v(b.data() + q + 8, sl);
                    v = v.c_str();
                    bool utf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, v.data(), (int)v.size(), nullptr, 0) > 0;
                    if (!utf8) v = Latin1((const uint8_t*)v.data(), v.size());
                    if (!memcmp(b.data() + q, "IART", 4)) t.Set(t.artist, v);
                    else if (!memcmp(b.data() + q, "INAM", 4)) t.Set(t.title, v);
                    q += 8 + sl + (sl & 1);
                }
        }
        else if ((!memcmp(c.data(), "id3 ", 4) || !memcmp(c.data(), "ID3 ", 4)) && len < (16 << 20))
            ParseId3v2(f.Read(o + 8, len), t);
        o += 8 + len + (len & 1);
    }
}

void ReadTags(const std::wstring& path, std::string& artist, std::string& title)
{
    Tags t;
    File f(path);
    if (!f.ok()) return;
    std::string head = f.Read(0, 12);
    uint64_t after = 0;
    if (head.size() >= 10 && !memcmp(head.data(), "ID3", 3))
    {
        const uint8_t* d = (const uint8_t*)head.data();
        size_t size = (d[6] & 0x7f) << 21 | (d[7] & 0x7f) << 14 | (d[8] & 0x7f) << 7 | (d[9] & 0x7f);
        ParseId3v2(f.Read(0, std::min<size_t>(size + 10, 16 << 20)), t);
        after = size + 10 + ((d[5] & 0x10) ? 10 : 0);
    }
    std::string m = f.Read(after, 12);
    if (m.size() >= 4 && m.compare(0, 4, "fLaC") == 0) ParseFlac(f, after, t);
    else if (m.size() >= 4 && m.compare(0, 4, "OggS") == 0) ParseOgg(f, t);
    else if (m.size() >= 8 && m.compare(4, 4, "ftyp") == 0) Mp4Walk(f, 0, f.size, 0, "", t);
    else if (m.size() >= 4 && !memcmp(m.data(), ASF_HEADER, 4)) ParseAsf(f, t);
    else if (m.size() >= 4 && m.compare(0, 4, "RIFF") == 0) ParseWav(f, t);
    if ((t.artist.empty() || t.title.empty()) && f.size >= 128) ParseId3v1(f.Read(f.size - 128, 128), t);
    if (t.artist.empty()) t.artist = t.albumArtist;
    artist = t.artist; title = t.title;
}

bool ProbeTrack(TrackInfo& t)
{
    t.error.clear();
    ReadTags(t.path, t.artist, t.title);
    std::string err;
    Decoder* d = OpenDecoder(t.path, err);
    if (!d) { t.error = err.empty() ? "unsupported" : err; return false; }
    t.rate = d->rate; t.channels = d->channels; t.frames = d->frames;
    delete d;
    std::wstring ext = Lower(t.path.substr(t.path.find_last_of(L'.') + 1));
    if (ext == L"mp3" || ext == L"mp2" || ext == L"mpga")
    {
        uint32_t r = 0;
        uint64_t n = Mp3Frames(t.path, &r);
        if (n && r == t.rate) t.frames = n;
    }
    if (!t.frames) { t.error = "unknown length"; return false; }
    if (t.frames < t.rate) { t.error = "shorter than a second"; return false; }
    return true;
}

// ---- display ------------------------------------------------------------------------------------
std::string GameText(const std::string& utf8)
{
    std::wstring w = Widen(utf8);
    if (w.empty()) return {};
    CharUpperBuffW(&w[0], (DWORD)w.size());
    int n = NormalizeString(NormalizationKD, w.c_str(), (int)w.size(), nullptr, 0);
    std::wstring nf;
    if (n > 0)
    {
        nf.resize(n);
        n = NormalizeString(NormalizationKD, w.c_str(), (int)w.size(), &nf[0], n);
        nf.resize(n > 0 ? n : 0);
    }
    if (nf.empty()) nf = w;
    std::string out;
    for (wchar_t c : nf)
    {
        if (c >= 0x300 && c < 0x370) continue;               // combining accents
        if (c == '[' || c == '{') { out += '('; continue; }   // the game's texts: [..] and {..} are formatting codes
        if (c == ']' || c == '}') { out += ')'; continue; }
        if (c >= 0x20 && c < 0x7f) { out += (char)c; continue; }
        switch (c)
        {
        case 0xDF: case 0x1E9E: out += "SS"; break;
        case 0xC6: out += "AE"; break;
        case 0x152: out += "OE"; break;
        case 0xD8: out += 'O'; break;
        case 0x110: case 0xD0: out += 'D'; break;
        case 0x141: out += 'L'; break;
        case 0xDE: out += "TH"; break;
        case 0x2018: case 0x2019: case 0x2032: out += '\''; break;
        case 0x201C: case 0x201D: case 0x2033: out += '"'; break;
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: out += '-'; break;
        case 0x2026: out += "..."; break;
        case 0xA0: case 0x3000: out += ' '; break;
        default: if (c >= 0x20) out += '?';
        }
    }
    out = Clean(out);
    if (out.size() > 120) out.resize(120);
    return out;
}

Display MakeDisplay(const TrackInfo& t)
{
    Display d;
    std::wstring name = t.path.substr(t.path.find_last_of(L"\\/") + 1);
    std::string file = GameText(Narrow(name));
    d.artist = GameText(t.artist);
    d.track = GameText(t.title);
    if (d.track.empty()) d.track = file;
    d.label = d.artist.empty() ? d.track : d.artist + " - " + d.track;
    return d;
}

// ---- scanning -----------------------------------------------------------------------------------
static const wchar_t* EXTS[] = {L"mp3", L"mp2", L"m4a", L"m4b", L"mp4", L"aac", L"wma", L"flac", L"wav", L"ogg", L"oga", L"opus", L"alac", L"aif", L"aiff"};

static bool AudioExt(const std::wstring& name)
{
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring e = Lower(name.substr(dot + 1));
    for (auto* x : EXTS) if (e == x) return true;
    return false;
}

static std::wstring ResolveLink(const std::wstring& lnk)
{
    std::wstring out;
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return out;
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))))
    {
        if (SUCCEEDED(pf->Load(LongPath(lnk).c_str(), STGM_READ)))
        {
            wchar_t p[MAX_PATH * 4] = {};
            if (SUCCEEDED(sl->GetPath(p, MAX_PATH * 4, nullptr, 0))) out = p;
        }
        pf->Release();
    }
    sl->Release();
    return out;
}

struct Found
{
    std::wstring path, station;   // station: folder of the station.ini governing the file, "" = none
};

// A file belongs to one station or to USER TRACKS. When it is found both ways (e.g. a shortcut in a station's
// folder to an album that is also linked outside it), the station gets it, whatever is scanned first.
static void AddFile(std::map<std::wstring, Found>& files, const std::wstring& path, const std::wstring& station)
{
    auto [it, added] = files.emplace(Lower(path), Found{path, station});
    if (!added && it->second.station.empty()) it->second.station = station;
}

static void ScanDir(const std::wstring& dir, std::wstring station, std::set<std::wstring>& seenDirs,
                    std::map<std::wstring, Found>& files, std::map<std::wstring, std::wstring>& stationDirs, const LogFn& log, int depth)
{
    wchar_t full[4096];
    DWORD len = GetFullPathNameW(dir.c_str(), 4096, full, nullptr);
    if (!len || len >= 4096) return;
    std::wstring d = full;
    while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    if (GetFileAttributesW(LongPath(d + L"\\station.ini").c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        station = d;
        stationDirs.emplace(Lower(d), d);
    }
    // once per station: a folder may be found outside a station first
    if (depth > 16 || !seenDirs.insert(Lower(d) + L"|" + Lower(station)).second) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(LongPath(d + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
    {
        if (depth) log(("  skipped folder " + Narrow(d) + ": can't be opened").c_str());
        return;
    }
    do
    {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        std::wstring p = d + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ScanDir(p, station, seenDirs, files, stationDirs, log, depth + 1);
        else if (Lower(n).size() > 4 && Lower(n).substr(n.size() - 4) == L".lnk")
        {
            std::wstring target = ResolveLink(p);
            DWORD a = target.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(LongPath(target).c_str());
            if (a == INVALID_FILE_ATTRIBUTES)
            {
                log(("  skipped shortcut " + Narrow(p) + ": " + (target.empty() ? "no file or folder" : "not found: " + Narrow(target))).c_str());
                continue;
            }
            if (a & FILE_ATTRIBUTE_DIRECTORY) ScanDir(target, station, seenDirs, files, stationDirs, log, depth + 1);
            else if (AudioExt(target)) AddFile(files, target, station);
        }
        else if (AudioExt(n)) AddFile(files, p, station);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static std::vector<std::string> SplitTabs(const std::string& line)
{
    std::vector<std::string> f;
    size_t a = 0;
    for (;;)
    {
        size_t b = line.find('\t', a);
        f.push_back(line.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return f;
        a = b + 1;
    }
}

static std::vector<std::string> ReadLines(const std::wstring& path)
{
    std::vector<std::string> out;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return out;
    std::string all;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n);
    fclose(f);
    size_t a = 0;
    while (a < all.size())
    {
        size_t b = all.find('\n', a);
        std::string l = all.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty() && l[0] != '#') out.push_back(l);
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return out;
}

static bool WriteText(const std::wstring& path, const std::string& text)
{
    std::wstring tmp = path + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static std::string NoTabs(std::string s)
{
    for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

struct SlotEntry
{
    bool used = false, active = false;
    uint64_t size = 0, removedAt = 0;
    std::wstring path;
};

static const wchar_t* IMAGE_EXTS[] = {L"png", L"jpg", L"jpeg", L"bmp", L"gif", L"tif", L"tiff", L"webp"};

int ParseStationOrder(const wchar_t* s)
{
    if (!_wcsicmp(s, L"shuffle") || !_wcsicmp(s, L"random")) return STATION_SHUFFLE;
    if (!_wcsicmp(s, L"sequential") || !_wcsicmp(s, L"inorder") || !_wcsicmp(s, L"in order") || !_wcsicmp(s, L"order"))
        return STATION_SEQUENTIAL;
    if (!_wcsicmp(s, L"radio")) return STATION_RADIO;
    return -1;
}

static LibraryStation ReadStation(const std::wstring& dir)
{
    LibraryStation s;
    s.dir = dir;
    std::wstring ini = LongPath(dir + L"\\station.ini");
    wchar_t buf[1024];
    std::wstring folder = dir.substr(dir.find_last_of(L"\\/") + 1);
    GetPrivateProfileStringW(L"Station", L"Name", folder.c_str(), buf, 1024, ini.c_str());
    s.name = GameText(Narrow(buf));
    if (s.name.empty()) s.name = GameText(Narrow(folder));
    GetPrivateProfileStringW(L"Station", L"Genre", L"", buf, 1024, ini.c_str());
    s.genre = GameText(Narrow(buf));
    GetPrivateProfileStringW(L"Station", L"Order", L"", buf, 1024, ini.c_str());
    s.order = ParseStationOrder(buf);
    GetPrivateProfileStringW(L"Station", L"Icon", L"", buf, 1024, ini.c_str());
    if (buf[0])
    {
        std::wstring p = buf;
        if (p.size() < 2 || (p[1] != L':' && p[0] != L'\\')) p = dir + L"\\" + p;
        if (GetFileAttributesW(LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES) s.icon = p;
    }
    for (auto* stem : {L"icon", L"logo", L"station", L"folder", L"cover"})
        for (auto* ext : IMAGE_EXTS)
            if (s.icon.empty())
            {
                std::wstring p = dir + L"\\" + stem + L"." + ext;
                if (GetFileAttributesW(LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES) s.icon = p;
            }
    return s;
}

int HighestStationSlot(const std::wstring& stationsPath)
{
    int n = 0;
    for (auto& l : ReadLines(stationsPath))
        if (SplitTabs(l).size() == 2) n = std::max(n, atoi(l.c_str()));
    return n;
}

std::vector<std::wstring> ReadFolderList(const std::wstring& path)
{
    std::vector<std::wstring> v;
    for (auto& l : ReadLines(path)) v.push_back(Widen(l));
    return v;
}

bool WriteFolderList(const std::wstring& path, const char* comment, const std::vector<std::wstring>& folders)
{
    std::string s = std::string("# ") + comment + "\n";
    for (auto& f : folders) s += NoTabs(Narrow(f)) + "\n";
    return WriteText(path, s);
}

// Gives the tracks their slots and stations. early = files are still being read: a file that isn't in `tracks` yet keeps
// its slot, nothing counts as removed, and new tracks only take slots that were never used. Those are written down at
// once, so that a track keeps its slot from the first call on.
static void Assign(const LibraryConfig& cfg, const std::vector<TrackInfo>& tracks, const std::map<std::wstring, Found>& foundAll,
                   const std::map<std::wstring, std::wstring>& stationDirs, bool early, std::vector<LibraryTrack>& out,
                   std::vector<LibraryStation>& stations, int& full, const LogFn& log)
{
    char msg[1024];
    out.clear();
    stations.clear();
    full = 0;
    // 3. slots
    std::vector<SlotEntry> slots(cfg.slots);
    for (auto& l : ReadLines(cfg.slotsPath))
    {
        auto f = SplitTabs(l);
        if (f.size() != 5) continue;
        int s = atoi(f[0].c_str());
        if (s < 0 || s >= cfg.slots) continue;
        SlotEntry& e = slots[s];
        e.used = true; e.active = f[1] == "A";
        e.size = _strtoui64(f[2].c_str(), nullptr, 10); e.removedAt = _strtoui64(f[3].c_str(), nullptr, 10);
        e.path = Widen(f[4]);
    }
    uint64_t now = (uint64_t)time(nullptr);
    std::map<std::wstring, int> byPath;
    for (int s = 0; s < cfg.slots; s++)
        if (slots[s].used) byPath[Lower(slots[s].path)] = s;
    std::vector<int> slotOf(tracks.size(), -1);
    std::vector<bool> taken(cfg.slots, false);
    for (size_t i = 0; i < tracks.size(); i++)
    {
        auto it = byPath.find(Lower(tracks[i].path));
        if (it != byPath.end() && !taken[it->second]) { slotOf[i] = it->second; taken[it->second] = true; }
    }
    if (early)
        for (int s = 0; s < cfg.slots; s++)
            if (slots[s].used && !taken[s] && foundAll.count(Lower(slots[s].path))) taken[s] = true;
    for (int s = 0; s < cfg.slots && !early; s++)             // gone since last time
        if (slots[s].used && slots[s].active && !taken[s]) { slots[s].active = false; slots[s].removedAt = now; }
    auto fileName = [](const std::wstring& p) { return Lower(p.substr(p.find_last_of(L"\\/") + 1)); };
    std::multimap<std::pair<uint64_t, std::wstring>, int> free;   // size, name -> slots without a file, lowest first
    for (int s = 0; s < cfg.slots; s++)
        if (slots[s].used && !taken[s]) free.emplace(std::make_pair(slots[s].size, fileName(slots[s].path)), s);
    for (size_t i = 0; i < tracks.size() && !free.empty(); i++)   // moved: same name + size
    {
        if (slotOf[i] >= 0) continue;
        auto it = free.find({tracks[i].size, fileName(tracks[i].path)});
        if (it == free.end()) continue;
        slotOf[i] = it->second; taken[it->second] = true;
        free.erase(it);
    }
    std::vector<int> order;   // never-used slots, then the removed ones, oldest removal first
    for (int s = 0; s < cfg.slots; s++) if (!slots[s].used && !taken[s]) order.push_back(s);
    size_t unused = order.size();
    for (int s = 0; s < cfg.slots; s++) if (slots[s].used && !taken[s]) order.push_back(s);
    std::stable_sort(order.begin() + unused, order.end(), [&](int a, int b) { return slots[a].removedAt < slots[b].removedAt; });
    size_t nextFree = 0;
    if (early) order.resize(unused);
    for (size_t i = 0; i < tracks.size(); i++)                // new: never-used slot, else oldest removal
    {
        if (slotOf[i] >= 0) continue;
        if (nextFree >= order.size()) { full++; continue; }
        int pick = order[nextFree++];
        slotOf[i] = pick; taken[pick] = true;
    }
    std::string map = "# UserTrackPlayer slot map: slot, A(ctive)/R(emoved), size, removed at (unix s), path\n";
    for (size_t i = 0; i < tracks.size(); i++)
        if (slotOf[i] >= 0)
        {
            SlotEntry& e = slots[slotOf[i]];
            e.used = true; e.active = true; e.size = tracks[i].size; e.removedAt = 0; e.path = tracks[i].path;
        }
    for (int s = 0; s < cfg.slots; s++)
        if (slots[s].used)
        {
            char b[96];
            sprintf(b, "%d\t%s\t%llu\t%llu\t", s, slots[s].active ? "A" : "R", slots[s].size, slots[s].removedAt);
            map += b + NoTabs(Narrow(slots[s].path)) + "\n";
        }
    if (!early || nextFree) WriteText(cfg.slotsPath, map);
    for (size_t i = 0; i < tracks.size(); i++)
        if (slotOf[i] >= 0)
        {
            LibraryTrack lt;
            lt.slot = slotOf[i]; lt.info = tracks[i]; lt.shown = MakeDisplay(tracks[i]);
            out.push_back(lt);
        }
    auto baseName = [](const std::wstring& p) { return p.substr(p.find_last_of(L"\\/") + 1); };
    std::sort(out.begin(), out.end(), [&](const LibraryTrack& a, const LibraryTrack& b) {
        int c = 0;
        if (cfg.order == 2) c = _stricmp(a.shown.label.c_str(), b.shown.label.c_str());
        else if (cfg.order == 1) c = StrCmpLogicalW(baseName(a.info.path).c_str(), baseName(b.info.path).c_str());
        if (!c) c = StrCmpLogicalW(a.info.path.c_str(), b.info.path.c_str());   // folder, then file name
        return c ? c < 0 : a.slot < b.slot;
    });
    // 4. stations: UserTrackPlayer\stations.txt keeps each station folder in its slot
    //    (<slot> TAB <folder>); new stations take the lowest free slot, in name order.
    for (auto& [k, dir] : stationDirs) stations.push_back(ReadStation(dir));
    std::sort(stations.begin(), stations.end(), [](const LibraryStation& a, const LibraryStation& b) {
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    std::map<std::wstring, int> oldSlot;
    for (auto& l : ReadLines(cfg.stationsPath))
    {
        auto f = SplitTabs(l);
        if (f.size() == 2) oldSlot[Lower(Widen(f[1]))] = atoi(f[0].c_str());
    }
    std::vector<bool> used(cfg.stationSlots + 1, false);
    for (auto& s : stations)
    {
        auto it = oldSlot.find(Lower(s.dir));
        if (it != oldSlot.end() && it->second >= 1 && it->second <= cfg.stationSlots && !used[it->second])
            s.slot = it->second, used[s.slot] = true;
    }
    int noSlot = 0;
    for (auto& s : stations)
        for (int n = 1; n <= cfg.stationSlots && !s.slot; n++)
            if (!used[n]) s.slot = n, used[n] = true;
    std::string smap = "# UserTrackPlayer station slot map: slot, station folder\n";
    for (auto& s : stations)
    {
        if (!s.slot) { noSlot++; continue; }
        smap += std::to_string(s.slot) + "\t" + NoTabs(Narrow(s.dir)) + "\n";
    }
    for (auto& [k, v] : oldSlot)   // keep stations that are gone for now (folder may come back)
    {
        bool have = false;
        for (auto& s : stations) have |= Lower(s.dir) == k;
        if (!have && v >= 1 && v <= cfg.stationSlots && !used[v])
            smap += std::to_string(v) + "\t" + NoTabs(Narrow(k)) + "\n", used[v] = true;
    }
    if (!early) WriteText(cfg.stationsPath, smap);
    std::map<std::wstring, int> stationIndex;
    for (size_t i = 0; i < stations.size(); i++)
        if (stations[i].slot) stationIndex[Lower(stations[i].dir)] = (int)i;
    for (auto& t : out)
    {
        auto f = foundAll.find(Lower(t.info.path));
        if (f == foundAll.end() || f->second.station.empty()) continue;
        auto it = stationIndex.find(Lower(f->second.station));
        if (it != stationIndex.end()) { t.station = it->second; stations[it->second].tracks++; }
    }
    if (early) return;
    for (auto& s : stations)
    {
        log(("station " + s.name + ": slot " + std::to_string(s.slot) + ", " + std::to_string(s.tracks) + " track(s), icon "
             + (s.icon.empty() ? std::string("(none: name drawn)") : Narrow(s.icon)) + "  <- " + Narrow(s.dir)).c_str());
    }
    if (noSlot)
    {
        sprintf(msg, "  %d station(s) left out: there is room for %d (their tracks stay in USER TRACKS)", noSlot, cfg.stationSlots);
        log(msg);
    }
}

void BuildLibrary(const LibraryConfig& cfg, std::vector<LibraryTrack>& out, std::vector<LibraryStation>& stations,
                  const LogFn& log, const EarlyFn& early)
{
    char msg[1024];
    out.clear();
    stations.clear();
    // 1. files
    std::set<std::wstring> seen;
    std::map<std::wstring, Found> foundAll;       // lower-case path -> path, station folder
    std::map<std::wstring, std::wstring> stationDirs;
    for (auto& f : cfg.folders) ScanDir(f, L"", seen, foundAll, stationDirs, log, 0);
    std::map<std::wstring, std::wstring> found;   // lower-case path -> path
    for (auto& [k, f] : foundAll) found.emplace(k, f.path);
    // 2. probe (cache)
    std::map<std::wstring, TrackInfo> cache;
    for (auto& l : ReadLines(cfg.indexPath))
    {
        auto f = SplitTabs(l);
        if (f.size() != 8) continue;
        TrackInfo t;
        t.size = _strtoui64(f[0].c_str(), nullptr, 10); t.mtime = _strtoui64(f[1].c_str(), nullptr, 10);
        t.rate = strtoul(f[2].c_str(), nullptr, 10); t.channels = (uint16_t)strtoul(f[3].c_str(), nullptr, 10);
        t.frames = _strtoui64(f[4].c_str(), nullptr, 10); t.artist = f[5]; t.title = f[6]; t.path = Widen(f[7]);
        cache[Lower(t.path)] = t;
    }
    struct Item { std::wstring key; TrackInfo t; enum { TODO, CACHED, READ, BAD } state; };
    std::vector<Item> items;                      // in path order
    std::vector<size_t> todo;                     // files that have to be read
    int probed = 0, cached = 0, bad = 0, full = 0;
    for (auto& [key, path] : found)
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExW(LongPath(path).c_str(), GetFileExInfoStandard, &a))
        {
            bad++;
            log(("  skipped " + Narrow(path) + ": can't be read").c_str());
            continue;
        }
        uint64_t size = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
        uint64_t mtime = (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
        auto c = cache.find(key);
        Item it;
        it.key = key;
        if (c != cache.end() && c->second.size == size && c->second.mtime == mtime && c->second.frames && c->second.rate)
        {
            it.t = c->second; it.state = Item::CACHED;
            cached++;
        }
        else
        {
            it.t.size = size; it.t.mtime = mtime; it.state = Item::TODO;
            todo.push_back(items.size());
        }
        it.t.path = path;
        items.push_back(std::move(it));
    }
    auto readable = [&]
    {
        std::vector<TrackInfo> v;
        for (auto& it : items) if (it.state == Item::CACHED || it.state == Item::READ) v.push_back(it.t);
        return v;
    };
    // what is there so far. A station's new songs only come when all of them are read: every change starts its queue again
    auto publish = [&]
    {
        std::set<std::wstring> open;
        auto stationOf = [&](const Item& it) -> const std::wstring& { return foundAll.find(it.key)->second.station; };
        for (auto& it : items) if (it.state == Item::TODO) open.insert(stationOf(it));
        std::vector<TrackInfo> v;
        for (auto& it : items)
            if (it.state == Item::CACHED || (it.state == Item::READ && (stationOf(it).empty() || !open.count(stationOf(it))))) v.push_back(it.t);
        Assign(cfg, v, foundAll, stationDirs, true, out, stations, full, log);
        early(out, stations);
    };
    if (early && cached && !todo.empty()) publish();
    auto writeCache = [&]
    {
        std::string idx = "# UserTrackPlayer probe cache: size, mtime, rate, channels, frames, artist, title, path\n";
        auto add = [&](const TrackInfo& t)
        {
            char b[160];
            sprintf(b, "%llu\t%llu\t%u\t%u\t%llu\t", t.size, t.mtime, t.rate, t.channels, t.frames);
            idx += b + NoTabs(t.artist) + "\t" + NoTabs(t.title) + "\t" + NoTabs(Narrow(t.path)) + "\n";
        };
        for (auto& it : items)
            if (it.state == Item::CACHED || it.state == Item::READ) add(it.t);
        WriteText(cfg.indexPath, idx);
    };
    // new and changed files: several threads, the rest of the time this one reports and keeps what is done so far
    std::mutex lock;                              // item states and texts, the log
    std::atomic<size_t> next{0}, done{0};
    auto work = [&]
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (size_t n; (n = next++) < todo.size(); done++)
        {
            TrackInfo t;
            {
                std::lock_guard<std::mutex> l(lock);
                t = items[todo[n]].t;
            }
            DWORD t0 = GetTickCount();
            bool ok = false;
            try { ok = ProbeTrack(t); }
            catch (const std::exception&) { t.error = "not enough memory"; }
            DWORD ms = GetTickCount() - t0;
            std::lock_guard<std::mutex> l(lock);
            if (!ok) log(("  skipped " + Narrow(t.path) + ": " + t.error).c_str());
            if (ms > 2000) log(("  (reading " + Narrow(t.path) + " took " + std::to_string(ms) + " ms)").c_str());
            Item& it = items[todo[n]];
            it.t = std::move(t);
            it.state = ok ? Item::READ : Item::BAD;
        }
        CoUninitialize();
    };
    if (cfg.read) *cfg.read = 0;
    if (cfg.toRead) *cfg.toRead = (int)todo.size();
    std::vector<std::thread> threads;
    size_t count = std::min<size_t>(todo.size(), std::min(6u, std::max(1u, std::thread::hardware_concurrency() / 2)));
    for (size_t i = 0; i < count; i++) threads.emplace_back(work);
    size_t shown = 0;
    for (DWORD said = GetTickCount(), sent = said; done < todo.size(); )
    {
        Sleep(10);
        if (cfg.read) *cfg.read = (int)done;
        if (early && done != shown && GetTickCount() - sent >= 2000)
        {
            std::lock_guard<std::mutex> l(lock);
            shown = done;
            publish();
            sent = GetTickCount();
        }
        if (GetTickCount() - said < 10000) continue;
        said = GetTickCount();
        std::lock_guard<std::mutex> l(lock);
        writeCache();
        sprintf(msg, "  reading the files: %zu of %zu", (size_t)done, todo.size());
        log(msg);
    }
    for (auto& t : threads) t.join();
    for (auto& it : items) { probed += it.state == Item::READ; bad += it.state == Item::BAD; }
    writeCache();
    Assign(cfg, readable(), foundAll, stationDirs, false, out, stations, full, log);
    sprintf(msg, "library: %zu file(s) found, %d probed, %d from cache, %d skipped, %zu with a slot%s",
            found.size(), probed, cached, bad, out.size(), full ? (" (SLOTS FULL: " + std::to_string(full) + " left out)").c_str() : "");
    log(msg);
}
