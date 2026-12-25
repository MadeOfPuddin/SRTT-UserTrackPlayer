#pragma once
// User tracks: decoding the player's files and serving them as Wwise PCM WEM "files".
//
// Decoders (all output interleaved stereo int16 at the source rate):
// - Media Foundation source reader: MP3, M4A/AAC/ALAC, WMA, FLAC, WAV (whatever Windows can
//   decode); seeking via SetCurrentPosition, then samples before the target are dropped by
//   timestamp;
// - stb_vorbis (third_party\stb_vorbis.c): Ogg Vorbis, sample-exact seeking.
// Threads using a decoder must have called CoInitializeEx + MediaStartup().
//
// VirtualWem: what the stream manager hook hands to Wwise for a slot's media id. A RIFF/WAVE
// file, 52-byte header (fmt 0xFFFE, 24 bytes = WAVEFORMATEX + valid bits + channel mask, the
// layout SR3's PCM source FUN_00f8d7f0 parses) + 16-bit stereo PCM, decoded on demand: reads
// near the last position are served from a small window, others seek the decoder.

#include "library.h"
#include <cstdint>
#include <string>
#include <vector>

bool MediaStartup();   // MFStartup once per process (thread-safe, idempotent)

struct Decoder
{
    uint32_t rate = 0;
    uint16_t channels = 0;          // source channels
    uint64_t frames = 0;            // length as the decoder reports it (0 = unknown)
    virtual ~Decoder() {}
    virtual bool Seek(uint64_t frame) = 0;
    virtual size_t Read(int16_t* stereo, size_t frames) = 0;   // 0 = end of stream
};
Decoder* OpenDecoder(const std::wstring& path, std::string& err);

// Exact MP3 length by walking the frame headers (0 if not an MPEG audio file).
uint64_t Mp3Frames(const std::wstring& path, uint32_t* rate);

struct ServeParams
{
    double gainDb = 0;
    double previewSeconds = 30, previewStartPercent = 33;
};

class VirtualWem
{
public:
    // track == nullptr: one second of silence (slot without a file)
    VirtualWem(const TrackInfo* track, bool preview, const ServeParams& p);
    ~VirtualWem();
    uint64_t Size() const { return 52 + dataFrames_ * 4; }
    // Fills n bytes at pos (zeros past the end). Not thread-safe (one worker thread serves all).
    void ReadAt(uint64_t pos, uint8_t* out, uint32_t n);
    std::string Describe() const;
    uint64_t DataFrames() const { return dataFrames_; }

private:
    void Frames(uint64_t first, uint32_t count, int16_t* out);   // served frames -> stereo PCM
    bool EnsureDecoder();
    TrackInfo track_;
    bool hasTrack_, preview_;
    uint32_t rate_;
    uint64_t start_ = 0, dataFrames_ = 0;    // source frame where the served data begins
    float gain_;
    uint32_t fadeIn_ = 0, fadeOut_ = 0;
    uint8_t header_[52];
    Decoder* dec_ = nullptr;
    bool decFailed_ = false;
    uint64_t decPos_ = 0;                     // next served frame the decoder will produce
    std::vector<int16_t> win_;                // decoded window (stereo)
    uint64_t winStart_ = 0;                   // served frame of win_[0]
};
