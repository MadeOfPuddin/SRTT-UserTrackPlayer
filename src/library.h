#pragma once
// User tracks: the player's music library -- finding the files, reading their tags and format,
// the probe cache and the persistent file -> slot assignment. No game code here (shared with
// the offline test tool uttest.exe).

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

typedef std::function<void(const char*)> LogFn;

struct TrackInfo
{
    std::wstring path;
    uint64_t size = 0, mtime = 0;        // file size, last write (FILETIME)
    uint32_t rate = 0;                   // source sample rate
    uint16_t channels = 0;               // source channels (served as stereo)
    uint64_t frames = 0;                 // length in sample frames
    std::string artist, title;           // UTF-8 tags, "" = none
    std::string error;                   // why the file can't be used, "" = ok
    uint32_t DurationMs() const { return rate ? (uint32_t)(frames * 1000 / rate) : 0; }
};

// Tags (ID3v2/ID3v1, FLAC / Ogg Vorbis comments, MP4 ilst, ASF, WAV LIST INFO).
void ReadTags(const std::wstring& path, std::string& artist, std::string& title);
// Tags + format (decoder) + length. False with t.error set if the file can't be played.
bool ProbeTrack(TrackInfo& t);

// What the game shows for a track: upper-case ASCII (the game's track names are plain ASCII;
// accents are dropped, other characters become '?'). artist "" = no artist tag (the Mixtape
// then shows "UNKNOWN"); label = the list entry.
struct Display
{
    std::string artist, track, label;
};
Display MakeDisplay(const TrackInfo& t);

struct LibraryTrack
{
    int slot = -1;
    int station = -1;                    // index into the stations list, -1 = USER TRACKS
    TrackInfo info;
    Display shown;
};

// A user station: a folder holding station.ini (subfolders and folder shortcuts included; a
// folder with its own station.ini inside is a station of its own). station.ini, all optional:
//     [Station]
//     Name=Rock Radio          (default: the folder name)
//     Genre=Guitars only       (default: none)
//     Icon=logo.png            (default: icon / logo / station / folder / cover .png/.jpg/...)
//     Order=radio              (sequential / shuffle / radio; default: the game's USER STATIONS setting)
enum { STATION_SHUFFLE = 0, STATION_SEQUENTIAL = 1, STATION_RADIO = 2 };   // play modes
int ParseStationOrder(const wchar_t* s);   // ini value -> play mode, -1 = not one

struct LibraryStation
{
    std::wstring dir;                    // folder holding station.ini
    std::string name, genre;             // shown (upper-case ASCII)
    std::wstring icon;                   // image file, "" = none
    int slot = 0;                        // station slot 1..stationSlots, 0 = none free
    int tracks = 0;
    int order = -1;                      // -1 = global setting, else STATION_SHUFFLE / _SEQUENTIAL / _RADIO
};

struct LibraryConfig
{
    std::vector<std::wstring> folders;   // scanned recursively, .lnk shortcuts followed
    std::wstring indexPath;              // probe cache
    std::wstring slotsPath;              // slot map
    int slots = 0;                       // how many songs there is room for
    std::wstring stationsPath;           // station slot map
    int stationSlots = 0;                // how many stations there can be
    std::atomic<int>* read = nullptr;    // progress while new files are read: files done ...
    std::atomic<int>* toRead = nullptr;  // ... of this many
    int order = 0;                       // track list order: 0 path, 1 file name, 2 shown label
};

// Scan, probe (using/refreshing the cache), assign slots (persistent; see library.cpp).
// out = playable tracks that got a slot, sorted by cfg.order (natural order: "2" before "10").
// early: called while new files are read (many take a while), with the tracks known from the last time and then every
// two seconds with those read so far; not called when there is nothing to read.
typedef std::function<void(std::vector<LibraryTrack>&, std::vector<LibraryStation>&)> EarlyFn;
void BuildLibrary(const LibraryConfig& cfg, std::vector<LibraryTrack>& out, std::vector<LibraryStation>& stations,
                  const LogFn& log, const EarlyFn& early = nullptr);
int HighestStationSlot(const std::wstring& stationsPath);   // of the last time, 0 = none
std::vector<std::wstring> ReadFolderList(const std::wstring& path);   // one folder per line, # = comment
bool WriteFolderList(const std::wstring& path, const char* comment, const std::vector<std::wstring>& folders);
std::string GameText(const std::string& utf8);   // upper-case ASCII as the game shows it

std::string Narrow(const std::wstring& w);  // UTF-8
std::wstring Widen(const std::string& s);   // from UTF-8
// The form of a full path for file functions: from about 248 characters on they need the \\?\ prefix.
std::wstring LongPath(const std::wstring& path);
