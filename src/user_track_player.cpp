// User Track Player (UserTrackPlayer.asi)
//
// Saints Row: The Third (SaintsRowTheThird_DX11.exe, no-ASLR retail build) -- GTA-style user
// tracks: the player's own music files in the phone's Mixtape, as an extra station entry
// "USER TRACKS". Loaded by the Ultimate ASI Loader. The mod pack
// (UserTrackPlayer.vpp_pc) provides SOUNDS fixed Wwise sounds, this ASI fills them:
//
// 1. Library (background thread from DllMain): scans the folders of UserTrackPlayer.ini,
//    reads tags and lengths (probe cache), keeps every file in a fixed slot (slot map).
// 2. Radio cues. FUN_0055DFA0 (radio init) builds the global cue table from the station
//    tables; right after the station loop it calls FUN_0055AF10 (CALL at 0x0055E048). That
//    call is redirected: first every slot's cue SRTT_USERTRACK_<k> is registered with
//    FUN_0055B630(name, length ms, 0, 0) -- in slot order after all station cues, so the
//    indexes don't depend on the files -- and its song-extra pointer (+8, read without a null
//    check by FUN_0055E5F0) set to a zeroed block. Lengths are filled in when the scan is done.
//    The game's cue table (925 entries) has too little room: LimitAdjuster.asi is asked for more.
//    There are far more songs than sounds (SLOTS / SOUNDS): a song borrows a sound when it starts. The
//    cue's hash (+0) is only read there, as the value of the switch Radio_Songs: by FUN_0055E7D0 (radio,
//    CALLs 0x0055ECFE / 0x0055EEFA) and FUN_0083D6F0 (Mixtape preview, Lua playlist_play_track). Both
//    are wrapped: during the call the cue holds the hash of the borrowed sound. See section 11.
// 3. Mixtape. The data responder "cell_playlist_populate" (FUN_0083D2B0, stored into the
//    responder at 0x0083D6D6 as an immediate) is wrapped: after the game's rows it adds the
//    station row ("SRTT_USER_TRACKS", id STATION_ID) or one row per track: artist ("" = no tag), title
//    (or file name), cue index, STATION_ID, the cue's playlist position (+0xC), label. The patched
//    cell_playlist.lua takes the 6th value as the list label. All scripts share one 8 MB heap
//    (dlmalloc over 0x06187964), so the menu gets only the songs of the playlist at first (mode 1)
//    and asks for the rest in parts: MODE_GROUPS + station = the groups of a station (label, number),
//    MODE_PAGE + station * 1000 + group = the songs of one group, MODE_CUE + cue = one song, MODE_CUT + .. = a name cut
//    to fit the screen.
//    Playlist saving, My Radio
//    playback and previews then go through the game's own code (cue -> RADIO_SONGS switch).
// 4. Audio. Wwise asks the game's stream manager (audiolib_stream_manager) for media by id:
//    IAkFileLocationResolver::Open(AkFileID) = vtable 0x012A439C [1] (FUN_004929D0), the
//    deferred IO hook's Close / Read / Cancel = vtable 0x012A43AC [1] / [5] / [7]. Those four
//    slots are replaced; for the slots' media ids this ASI answers: a VirtualWem (decode.h) as
//    the file handle, reads served by one worker thread that decodes on demand and then calls
//    the transfer's callback (cdecl callback(info, AK_Success)) like the game's own completion
//    jobs do. Everything else goes to the game's functions.
//
// 5. Custom stations. The library makes every folder holding a station.ini a station (library.h) and keeps it in a
//    slot, 1..STATIONS. Radio init builds the game's station list (array 0x047CCECC, count 0x047CCEDC, records of
//    0x690 bytes) from its tables; at the end of it MakeStations puts the list into an array of this ASI with
//    records for the slots behind all other stations: saved vehicles keep the number of their station, so
//    those of the other stations must not depend on the custom ones. The count only covers what is needed and goes up while playing.
//    The game's "next station" never reaches the last record, so that one is always unused. On the
//    game thread (radio init, then the per-frame input wrapper when a scan changed something)
//    each slot station gets its songs: +0x190 count, +0x194 cue indexes, +0x198 played flags
//    point at this ASI's arrays, the queue is rebuilt (FUN_0055C4B0) and the Selectable flags
//    (+0x689 0x60) / selectable count (0x047CCED8) follow whether the slot is in use. Names and
//    genres: the string lookup FUN_00848960(hash) is hooked for SRTT_USERSTATION_<n>[_GENRE].
//    Icons: d3dhook.cpp. Mixtape rows of station tracks carry the station's id.
// 6. Track skip. FUN_005AC360 builds the radio key bits each frame (0x04815C94:
//    4 = next, 2 = prev; FUN_005BCB10 = pressed, FUN_005BC2E0 = held; vehicle actions 0x2B /
//    0x2C, else 0x18 / 0x17); its only call (0x005B5EF8) is wrapped. While the player's vehicle
//    plays the Mixtape or a user station, a press is held back: released before SkipHoldMs it is
//    passed on (station change), held longer it skips: the playing song is stopped (FUN_00485FB0
//    on station +0x67C), for "previous" the queue index +0x5A6 is stepped back, and the station
//    timer (+0x674, FUN_00DA2320) is expired so the tick plays the next queue item.
//
// 7. Play order of custom stations: Gameplay menu row USER STATIONS SHUFFLE / IN
//    ORDER (patched pause_options_difficulty.lua, PC row 7). The Lua function
//    pause_menu_update_option (FUN_007E03E0, registered from the immediate at 0x007E0984) is
//    wrapped: (menu 0, row 7, bool, value 1/2) is ours -> ini StationOrder + re-apply. The row's
//    value comes from the responder pause_menu_options (FUN_007DF4F0, immediate at 0x007E007B,
//    which ignores modes > 7): request mode 99 gets one row (0 shuffle / 1 in order). Sequential
//    stations get a fixed queue in track-list order with station flag 8 (the Mixtape's).
//    Radio mode: the row is now SEQUENTIAL / SHUFFLE / RADIO (values 1/2/3, ini
//    sequential / shuffle / radio). Radio = shuffle with adverts: the station borrows the
//    commercial list (+0x154 count, +0x158 cues) of the game station with the most, gets its own
//    played flags (+0x15C) and the playlist pattern Song Song Commercial Song Song Song Commercial
//    (+0x1A0 / +0x19C); FUN_0055C4B0 builds the queue. No track skip on radio-mode stations.
// 8. Newscasts: the station tick asks FUN_0055DF20(station) (CALL at 0x0055EE28) whether the
//    player hears the station before playing a pending newsbreak; on the Mixtape and on user
//    stations not in radio mode this ASI answers no, so the newsbreak waits.
// 9. Mixtape in radio mode (the global USER STATIONS setting): the station tick's queue calls
//    (next / peek / current) are redirected; for the Mixtape they serve a shuffled copy of the
//    playlist with adverts, the playlist itself (+0x1A4, saved by the game) stays untouched.
// 10. Skip message: after a skip the HUD message box shows NEXT / PREVIOUS TRACK with
//    the song's name (ini SkipMessage). No ducking while voices are muted (ini
//    NoDuckWhenVoiceMuted): the voice buses' duck entries on the music / radio buses are found in
//    memory and set to 0 dB while the Voice volume is 0. See section 10.
//
// Every patched operand is checked against the vanilla value first. Log: UserTrackPlayer.log.

#include "library.h"
#include "decode.h"
#include "icons.h"
#include "d3dhook.h"
#include "safetyhook.hpp"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <random>
#include <unordered_map>

#define USERTRACKPLAYER_VERSION "1.1.1"

static const int SOUNDS = 500;              // = the slot sounds in the pack: songs that can be in use at once
static const int SLOTS = 10000;             // songs; each has its own radio cue
static const int MAX_CUES = 0x7FFF;         // the game keeps cue indexes as signed 16 bit (FUN_0055CC60 refuses negatives)
static const int PAGE = 100;                // Mixtape: songs per group of a big station ...
static const int PAGE_FROM = 200;           // ... and the size up to which a station is one list
static const int STATION_ID = 200;          // Mixtape station id of USER TRACKS (game ids are 1..127)
static const uint32_t EMPTY_SLOT_MS = 1000; // length of a slot without a file
static const int STATIONS = 100;            // custom stations at most (= ICON_SLOTS, the pack's image names)
static const int RECORDS = 127;             // stations in all: the game's station number is a signed byte

// ---- game addresses -----------------------------------------------------------------------------
static const DWORD CALL_RADIO_INIT = 0x005D1EAC, FN_RADIO_INIT = 0x0055DFA0;  // the only CALL of radio init
static const DWORD CALL_EVENTS = 0x0055E048, FN_EVENTS = 0x0055AF10;  // CALL FUN_0055AF10 in radio init
static const DWORD FN_REGISTER_CUE = 0x0055B630;                      // (name, length, delay, type) -> index
static const DWORD CUE_LIMIT_IMM = 0x0055B631;                        // MOV EAX, limit
static const DWORD CUE_TABLE_IMM = 0x0055B65C;                        // MOV ECX, table
static const DWORD CUE_COUNT = 0x047C7A5C;                            // s16
static const DWORD RESPONDER_IMM = 0x0083D6DC, FN_RESPONDER = 0x0083D2B0;
static const DWORD GRID_RESPONDER_IMM = 0x0083BEEB, FN_GRID_RESPONDER = 0x0083BCC0;  // cell_music_menu_populate (phone radio grid)
static const DWORD GRID_RESPONDER_HANDLE = 0x0571C850;
static const DWORD FN_RESPONDER_GET = 0x00E8CC40, RESPONDER_HANDLE = 0x0571E7AC;
static const DWORD FN_VARIANT_INT = 0x006CA320, FN_SET_ARG = 0x00E8CD10, FN_COMMIT_ROW = 0x00E8CF90;
static const DWORD VT_OPEN_ID = 0x012A43A0, VT_CLOSE = 0x012A43B0, VT_READ = 0x012A43C0, VT_CANCEL = 0x012A43C8;
static const DWORD ORIG_OPEN_ID = 0x004929D0, ORIG_CLOSE = 0x00492A80, ORIG_READ = 0x00492AC0, ORIG_CANCEL = 0x00492B00;
// What the four slots held when we hooked them: the game's functions, or another mod's that chain
// on (a plugin that serves its own sounds may hook the same slots and load first). Non-user-track
// calls go there.
static DWORD g_PrevOpen = ORIG_OPEN_ID, g_PrevClose = ORIG_CLOSE, g_PrevRead = ORIG_READ, g_PrevCancel = ORIG_CANCEL;
static const DWORD DEVICE_ID_OFFSET = 0x8D00;                         // stream manager -> device id
static const DWORD STATION_ARRAY = 0x047CCECC, STATION_COUNT = 0x047CCEDC, SELECTABLE_COUNT = 0x047CCED8;
static const DWORD STATION_SIZE = 0x690;
static const DWORD FN_REBUILD_QUEUE = 0x0055C4B0;                     // cdecl (station)
static const DWORD FN_STOP_PLAYING = 0x00485FB0;                      // cdecl (&playing id)
static const DWORD FN_TIMER_SET = 0x00DA2320;                         // thiscall (timer, ms)
static const DWORD FN_TUNE = 0x0055F010;                               // cdecl (handle lo, hi, station number) -> bool
static const DWORD FN_STATION_OF = 0x0055D940;                        // cdecl (handle lo, hi, 0) -> station
static const DWORD FN_PLAYER = 0x009D99C0;                            // cdecl () -> player
static const DWORD CALL_RADIO_KEYS = 0x005B5EF8, FN_RADIO_KEYS = 0x005AC360;
static const DWORD RADIO_KEY_BITS = 0x04815C94;
static const DWORD FN_ACTION_HELD = 0x005BC2E0;                       // cdecl (action, 0) -> bool
static const DWORD FN_STRING_FIND = 0x00848960;                       // cdecl (hash) -> UTF-16 text
// Gameplay menu row USER STATIONS (pause_options_difficulty.lua, PC row 7)
static const DWORD OPTION_FN_IMM = 0x007E0984, FN_OPTION_UPDATE = 0x007E03E0;   // Lua pause_menu_update_option
static const DWORD OPTIONS_RESP_IMM = 0x007E007B, FN_OPTIONS_RESP = 0x007DF4F0;  // responder pause_menu_options
static const DWORD OPTIONS_RESP_HANDLE = 0x056A42C8;
static const DWORD FN_LUA_GETTOP = 0x00E02050, FN_LUA_TONUMBER = 0x00E02360;     // cdecl (L) / (L, idx) -> double
static const int GAMEPLAY_MENU = 0, ORDER_ROW = 7, ORDER_REQUEST = 99;
// Radio mode: adverts + newscasts
static const DWORD FN_COMMERCIAL_ON = 0x0055ACE0;                     // cdecl (cue) -> bool (story gates)
static const DWORD CALL_NEWS_GATE = 0x0055EE28, FN_NEWS_GATE = 0x0055DF20;  // CALL: cdecl (station) -> player hears it
static const DWORD NEWSBREAK_PENDING = 0x047CD6E8;                    // pending newsbreak switch value, 0 = none

// ---- log / config ---------------------------------------------------------------------------------
static wchar_t g_Dir[MAX_PATH];       // this plugin's folder: ini, log; its lists are in the subfolder UserTrackPlayer
static wchar_t g_GameDir[MAX_PATH];   // the exe's folder = <game> (the .asi can also be in scripts\ or plugins\ )
static std::mutex g_LogLock;

static void Log(const char* fmt, ...)
{
    std::lock_guard<std::mutex> l(g_LogLock);
    FILE* f = _wfopen((std::wstring(g_Dir) + L"UserTrackPlayer.log").c_str(), L"a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f);
    fclose(f);
}

static ServeParams g_Serve;
static std::wstring g_OffPath;       // list of switched-off station folders
static std::wstring g_LayoutPath;    // radio tracks of the game and other mods, for saved playlists
static DWORD g_SkipHoldMs = 400;
static std::atomic<int> g_StationOrder{STATION_SHUFFLE};   // STATION_SHUFFLE / _SEQUENTIAL / _RADIO
static bool g_StationIcons = true;
static bool g_SkipMessage = true;    // HUD message after a track skip
static bool g_SkipPopup = true;      // station logo + animated arrow after a track skip
static bool g_NoVoiceDuck = true;    // no radio ducking while the Voice volume is 0
static std::wstring g_FolderList;
static LibraryConfig g_LibCfg;

static const char* DEFAULT_INI =
    "; UserTrackPlayer.asi -- your own music in the phone's Mixtape (station USER TRACKS).\r\n"
    "; Put music files (MP3, M4A/AAC, WMA, FLAC, WAV, OGG Vorbis) or shortcuts to files/folders\r\n"
    "; into one of the folders below; subfolders are included. The list is read when the game\r\n"
    "; starts. Labels come from the files' tags (artist - title), else the file name.\r\n"
    "[UserTracks]\r\n"
    "; folders, separated by ; -- <game> = the game folder, <documents> = your Documents folder\r\n"
    "Folders=<game>\\usertracks;<documents>\\Saints Row The Third\\User Music\r\n"
    "; volume change for your tracks in dB (the game's tracks already play 4 dB down; e.g. -3)\r\n"
    "VolumeDb=0\r\n"
    "; Mixtape preview: length in seconds and where in the track it starts (percent)\r\n"
    "PreviewSeconds=30\r\n"
    "PreviewStartPercent=33\r\n"
    "; custom stations: a folder holding a station.ini becomes a radio station (see README)\r\n"
    "; hold the radio key (X / C, D-pad left / right) this long (ms) to skip a track on the\r\n"
    "; Mixtape or a user station (not in radio mode); a shorter press changes the station as usual\r\n"
    "SkipHoldMs=400\r\n"
    "; 1 = draw station icons into the phone radio grid and HUD logos (0 = off)\r\n"
    "StationIcons=1\r\n"
    "; order of the track lists: path = by folder, then file name; file = by file name only;\r\n"
    "; name = by the shown ARTIST - TITLE\r\n"
    "TrackOrder=path\r\n"
    "; custom stations: sequential, shuffle or radio (shuffled, with adverts and newscasts)\r\n"
    "; (= the game's Gameplay menu row USER STATIONS; a station.ini Order= line overrides it)\r\n"
    "StationOrder=shuffle\r\n"
    "; 1 = show NEXT TRACK / PREVIOUS TRACK with the track's name on the HUD after a skip\r\n"
    "SkipMessage=1\r\n"
    "; 1 = pop up the station logo with an animated arrow on the HUD after a skip\r\n"
    "SkipPopup=1\r\n"
    "; 1 = voices don't turn the radio down while the game's Voice volume is 0\r\n"
    "NoDuckWhenVoiceMuted=1\r\n";

static std::wstring Expand(std::wstring s)
{
    auto rep = [&](const std::wstring& key, const std::wstring& val) {
        for (size_t p; (p = s.find(key)) != std::wstring::npos;) s.replace(p, key.size(), val);
    };
    std::wstring game = g_GameDir;
    if (!game.empty() && game.back() == L'\\') game.pop_back();
    PWSTR docs = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) d = docs;
    CoTaskMemFree(docs);
    rep(L"<game>", game);
    rep(L"<documents>", d);
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

// A list of this plugin: UserTrackPlayer\<name>.txt. Up to 1.0.1 it was UserTrackPlayer_<name>.txt beside the plugin: moved
// here once. When that doesn't work the old file stays in use, as saved playlists depend on the slots.
static std::wstring ListFile(const wchar_t* name)
{
    auto exists = [](const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    std::wstring dir = std::wstring(g_Dir) + L"UserTrackPlayer", path = dir + L"\\" + name + L".txt",
                 old = dir + L"_" + name + L".txt";
    CreateDirectoryW(dir.c_str(), nullptr);
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
    {
        Log("couldn't create the folder %s, using %s", Narrow(dir).c_str(), Narrow(old).c_str());
        return old;
    }
    if (!exists(old)) return path;
    if (exists(path)) { Log("  %s isn't used any more: there is a newer one in the folder UserTrackPlayer", Narrow(old).c_str()); return path; }
    if (MoveFileW(old.c_str(), path.c_str())) { Log("moved UserTrackPlayer_%s.txt to UserTrackPlayer\\%s.txt", Narrow(name).c_str(), Narrow(name).c_str()); return path; }
    Log("couldn't move %s (error %u), using it where it is", Narrow(old).c_str(), GetLastError());
    return old;
}

static void LoadConfig()
{
    std::wstring ini = std::wstring(g_Dir) + L"UserTrackPlayer.ini";
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES)
        if (FILE* f = _wfopen(ini.c_str(), L"wb")) { fputs(DEFAULT_INI, f); fclose(f); Log("wrote default UserTrackPlayer.ini"); }
    wchar_t buf[4096];
    GetPrivateProfileStringW(L"UserTracks", L"Folders", L"<game>\\usertracks;<documents>\\Saints Row The Third\\User Music", buf, 4096, ini.c_str());
    g_FolderList = buf;   // expanded by the scan thread (shell32 isn't safe under the loader lock)
    auto num = [&](const wchar_t* key, double def) {
        wchar_t v[64];
        GetPrivateProfileStringW(L"UserTracks", key, L"", v, 64, ini.c_str());
        return v[0] ? _wtof(v) : def;
    };
    g_Serve.gainDb = num(L"VolumeDb", 0);
    g_Serve.previewSeconds = std::max(5.0, num(L"PreviewSeconds", 30));
    g_Serve.previewStartPercent = std::min(95.0, std::max(0.0, num(L"PreviewStartPercent", 33)));
    g_LibCfg.indexPath = ListFile(L"index");
    g_LibCfg.slotsPath = ListFile(L"slots");
    g_LibCfg.slots = SLOTS;
    g_LibCfg.stationsPath = ListFile(L"stations");
    g_LibCfg.stationSlots = STATIONS;
    g_OffPath = ListFile(L"switched_off");
    g_LayoutPath = ListFile(L"layouts");
    D3DReserve(HighestStationSlot(g_LibCfg.stationsPath));   // the scan corrects it
    // keys added after the first release: appended to an existing ini (the player's edits stay)
    auto addKey = [&](const wchar_t* key, const wchar_t* val) {
        wchar_t v[8];
        if (!GetPrivateProfileStringW(L"UserTracks", key, L"", v, 8, ini.c_str()))
            WritePrivateProfileStringW(L"UserTracks", key, val, ini.c_str());
    };
    addKey(L"SkipHoldMs", L"400");
    addKey(L"StationIcons", L"1");
    addKey(L"TrackOrder", L"path");
    addKey(L"StationOrder", L"shuffle");
    addKey(L"SkipMessage", L"1");
    addKey(L"SkipPopup", L"1");
    addKey(L"NoDuckWhenVoiceMuted", L"1");
    wchar_t so[16];
    GetPrivateProfileStringW(L"UserTracks", L"StationOrder", L"shuffle", so, 16, ini.c_str());
    int mode = ParseStationOrder(so);
    g_StationOrder = mode >= 0 ? mode : STATION_SHUFFLE;
    wchar_t order[16];
    GetPrivateProfileStringW(L"UserTracks", L"TrackOrder", L"path", order, 16, ini.c_str());
    g_LibCfg.order = !_wcsicmp(order, L"file") ? 1 : !_wcsicmp(order, L"name") ? 2 : 0;
    g_SkipHoldMs = (DWORD)std::max(150.0, num(L"SkipHoldMs", 400));
    g_StationIcons = num(L"StationIcons", 1) != 0;
    g_SkipMessage = num(L"SkipMessage", 1) != 0;
    g_SkipPopup = num(L"SkipPopup", 1) != 0;
    g_NoVoiceDuck = num(L"NoDuckWhenVoiceMuted", 1) != 0;
}

// ---- library state ----------------------------------------------------------------------------------
static std::mutex g_Lock;                            // library + cue indexes
static std::vector<LibraryTrack> g_Tracks;           // sorted by label
static std::vector<int> g_TrackOfSlot(SLOTS, -1);    // slot -> index in g_Tracks
static std::atomic<bool> g_LibraryDone{false};
static int g_CueIndex[SLOTS];                        // slot -> radio cue index, -1 = not registered
static DWORD g_CueTable;                             // cue table base (20-byte entries)
static int g_CuesRegistered;
static __declspec(align(16)) BYTE g_ZeroExtra[0x48 * 4];
static int g_FirstCue = -1;                          // cue index of slot 0 (the slots' cues follow each other)
static std::vector<LibraryStation> g_Stations;       // from the last scan
static std::atomic<bool> g_StationsDirty{false};     // apply on the game thread

// one station slot of the game's station array (game thread; names read by any thread)
struct SlotState
{
    int index = -1;                  // record in the station array, -1 = no room
    bool active = false;             // selectable, has songs
    std::vector<short> songs;        // cue indexes (station +0x194)
    std::vector<char> played;        // station +0x198
    size_t base = 0;                 // sequential: song at queue item 0 (more songs than the queue holds)
    std::vector<char> adPlayed;      // station +0x15C (radio mode)
    bool ads = false;                // radio mode: adverts in the playlist pattern
    int mode = -1;                   // STATION_SHUFFLE / _SEQUENTIAL / _RADIO (as applied)
    std::wstring dir;                // station folder, lower case
    wchar_t name[96] = L"", genre[96] = L"";
};
static SlotState g_Slot[STATIONS + 1];   // 1..STATIONS
static int g_SlotOfIndex[RECORDS];       // record -> slot, 0 = not one of ours

static int SlotOfCue(int cue)   // -1 = not one of ours
{
    int s = cue - g_FirstCue;
    return g_FirstCue >= 0 && s >= 0 && s < g_CuesRegistered && g_CueIndex[s] == cue ? s : -1;
}

static void ApplyLengths()   // g_Lock held
{
    if (!g_CueTable) return;
    for (int s = 0; s < g_CuesRegistered; s++)
        if (g_CueIndex[s] >= 0)
        {
            int t = g_TrackOfSlot[s];
            *(volatile uint32_t*)(g_CueTable + 20 * g_CueIndex[s] + 4) = t >= 0 ? g_Tracks[t].info.DurationMs() : EMPTY_SLOT_MS;
        }
}

// Initial scan (from DllMain) and rescans (Mixtape, responder mode 2): the folder list is
// re-read from the ini each time; the old list stays in use until the new one is swapped in.
static std::atomic<bool> g_Scanning{false};
static int g_ScanTotal, g_ScanAdded, g_ScanRemoved;   // last scan's result (g_Lock)
static std::atomic<int> g_FilesRead{0}, g_FilesToRead{0};   // progress of the running scan
static std::atomic<int> g_LibraryVersion{0};                // goes up when the list of stations changed

static DWORD WINAPI ScanThread(LPVOID rescanArg)
{
    bool rescan = rescanArg != nullptr;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD t0 = GetTickCount();
    if (g_StationIcons && !rescan)
    {
        std::vector<uint32_t> gridIcon, hudIcon;
        IconFromText("NEW STATION", ICON_W, ICON_H, gridIcon);
        IconFromText("NEW STATION", HUD_W, HUD_H, hudIcon);
        D3DSetSpareIcon(gridIcon, hudIcon);
    }
    if (rescan)
    {
        wchar_t buf[4096];
        GetPrivateProfileStringW(L"UserTracks", L"Folders", g_FolderList.c_str(), buf, 4096,
                                 (std::wstring(g_Dir) + L"UserTrackPlayer.ini").c_str());
        g_FolderList = buf;
        Log("rescan requested");
    }
    LibraryConfig cfg = g_LibCfg;
    cfg.read = &g_FilesRead; cfg.toRead = &g_FilesToRead;
    cfg.folders.clear();
    for (size_t a = 0; a <= g_FolderList.size();)
    {
        size_t b = g_FolderList.find(L';', a);
        std::wstring f = Expand(g_FolderList.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a));
        if (!f.empty()) cfg.folders.push_back(f);
        if (b == std::wstring::npos) break;
        a = b + 1;
    }
    for (auto& f : cfg.folders)
    {
        if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            int r = SHCreateDirectoryExW(nullptr, f.c_str(), nullptr);
            Log("folder %s %s", Narrow(f).c_str(), r == ERROR_SUCCESS ? "created (empty)" : "missing, couldn't create it");
        }
        else Log("folder %s", Narrow(f).c_str());
    }
    std::vector<LibraryTrack> tracks;
    std::vector<LibraryStation> stations;
    int added = 0, removed = 0;
    std::vector<std::wstring> before(SLOTS);   // what the result is compared with: the songs known when the scan began
    {
        std::lock_guard<std::mutex> l(g_Lock);
        for (auto& t : g_Tracks) before[t.slot] = t.info.path;
    }
    std::string iconsOf;
    std::map<std::string, std::pair<std::vector<uint32_t>, std::vector<uint32_t>>> icons;   // this scan's, by name and file
    auto publish = [&](bool last)
    {
        std::string shown;
        for (auto& st : stations) if (st.tracks) shown += std::to_string(st.slot) + "|" + st.name + "|" + Narrow(st.icon) + "\n";
        int highest = 0;
        for (auto& st : stations) highest = std::max(highest, st.slot);
        D3DReserve(highest);
        if (g_StationIcons && (last || shown != iconsOf))
        {
            std::vector<uint32_t> grid[ICON_SLOTS], hud[ICON_SLOTS];
            for (auto& st : stations)
            {
                if (st.slot < 1 || st.slot > ICON_SLOTS || !st.tracks) continue;
                auto [icon, isNew] = icons.try_emplace(st.name + "|" + Narrow(st.icon));
                auto& [gridIcon, hudIcon] = icon->second;
                if (isNew && (st.icon.empty() || !IconFromFile(st.icon, ICON_W, ICON_H, gridIcon) || !IconFromFile(st.icon, HUD_W, HUD_H, hudIcon)))
                {
                    if (!st.icon.empty()) Log("  icon %s couldn't be read: station name drawn instead", Narrow(st.icon).c_str());
                    IconFromText(st.name, ICON_W, ICON_H, gridIcon);
                    IconFromText(st.name, HUD_W, HUD_H, hudIcon);
                }
                grid[st.slot - 1] = gridIcon; hud[st.slot - 1] = hudIcon;
            }
            D3DSetIcons(grid, hud);
        }
        iconsOf = shown;
        added = removed = 0;
        {
            std::lock_guard<std::mutex> l(g_Lock);
            for (auto& t : tracks)
                if (_wcsicmp(before[t.slot].c_str(), t.info.path.c_str()) != 0) added++;
            std::vector<const std::wstring*> cur(SLOTS, nullptr);
            for (auto& t : tracks) cur[t.slot] = &t.info.path;
            for (int s = 0; s < SLOTS; s++)
                if (!before[s].empty()) removed += !cur[s] || _wcsicmp(cur[s]->c_str(), before[s].c_str()) != 0;
            g_LibCfg.folders = cfg.folders;
            g_Tracks = tracks;
            g_Stations = stations;
            std::fill(g_TrackOfSlot.begin(), g_TrackOfSlot.end(), -1);
            for (size_t i = 0; i < g_Tracks.size(); i++) g_TrackOfSlot[g_Tracks[i].slot] = (int)i;
            ApplyLengths();
            g_ScanTotal = (int)tracks.size(); g_ScanAdded = added; g_ScanRemoved = removed;
        }
        g_StationsDirty = true;
        g_LibraryDone = true;
        static std::string listed;   // one scan at a time
        if (shown != listed) g_LibraryVersion++;
        listed = shown;
    };
    // songs and finished stations show up while new files are still being read
    bool first = true;
    EarlyFn early = [&](std::vector<LibraryTrack>& t, std::vector<LibraryStation>& st)
    {
        tracks = t; stations = st;
        publish(false);
        if (first && !rescan)
        {
            Log("%zu known track(s) ready in %lu ms, reading new files", tracks.size(), GetTickCount() - t0);
            for (auto& x : tracks) before[x.slot] = x.info.path;
        }
        first = false;
    };
    std::vector<LibraryTrack> all;
    std::vector<LibraryStation> allStations;
    BuildLibrary(cfg, all, allStations, [](const char* m) { Log("%s", m); }, early);
    tracks = std::move(all); stations = std::move(allStations);
    publish(true);
    Log("%s ready in %lu ms: %zu track(s), %d new, %d removed", rescan ? "rescan" : "library", GetTickCount() - t0,
        tracks.size(), added, removed);
    std::string list;   // written in one go: a line at a time would take seconds with thousands of songs
    for (auto& t : tracks)
    {
        if (rescan && !_wcsicmp(before[t.slot].c_str(), t.info.path.c_str())) { before[t.slot].clear(); continue; }   // only changes
        char b[64];
        sprintf(b, "  slot %3d  %6.1f s  ", t.slot, t.info.DurationMs() / 1000.0);
        list += (list.empty() ? "" : "\n") + std::string(b) + t.shown.label + "  <- " + Narrow(t.info.path);
    }
    if (!list.empty()) Log("%s:\n%s", rescan ? "new tracks" : "tracks", list.c_str());
    list.clear();
    if (rescan)
        for (auto& p : before) if (!p.empty()) list += (list.empty() ? "  " : "\n  ") + Narrow(p);
    if (!list.empty()) Log("removed tracks:\n%s", list.c_str());
    CoUninitialize();
    g_Scanning = false;
    return 0;
}

static void StartScan(bool rescan)
{
    bool idle = false;
    if (!g_Scanning.compare_exchange_strong(idle, true)) return;   // one at a time
    g_FilesRead = 0; g_FilesToRead = 0;
    HANDLE h = CreateThread(nullptr, 0, ScanThread, rescan ? (LPVOID)1 : nullptr, 0, nullptr);
    if (h) CloseHandle(h); else g_Scanning = false;
}

// ---- 5. custom stations (game thread) -----------------------------------------------------------------
static uint32_t StringHash(const char* key)   // CRC-32 of the lower-case key, init 0, no final xor
{
    uint32_t crc = 0;
    for (; *key; key++)
    {
        crc ^= (uint8_t)tolower((unsigned char)*key);
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return crc;
}

static void SetText(wchar_t* dst, const std::string& s)
{
    size_t n = std::min<size_t>(s.size(), 95);
    for (size_t i = 0; i < n; i++) dst[i] = (unsigned char)s[i];
    dst[n] = 0;
}

// Radio mode adverts: the commercial list (+0x154 count, +0x158 cue indexes) of the game station
// with the most commercials, shared read-only; each user station has its own played flags (+0x15C).
// Playlist patterns (+0x1A0, entries 0 Song / 1 Commercial / 2 Sweeper; count +0x19C, position
// +0x19E) are this ASI's: FUN_0055C4B0 builds the queue from them.
static const int SONG_PATTERN[] = {0};
static const int RADIO_PATTERN[] = {0, 0, 1, 0, 0, 0, 1};   // like THE MIX's, without sweepers
static short* g_AdList;
static int g_AdCount;
static DWORD g_AdCheck;   // GetTickCount of the last "any advert allowed yet?" check

static bool IsUserStationTable(const BYTE* st) { return !_strnicmp((const char*)(st + 0xC0), "srtt_userstation_", 17); }

static void FindAdverts(DWORD arr, int count)
{
    if (g_AdList) return;
    int best = -1;
    for (int i = 1; i < count; i++)   // 0 = My Radio (Mixtape)
    {
        BYTE* st = (BYTE*)(arr + STATION_SIZE * i);
        short c = *(short*)(st + 0x154);
        if (IsUserStationTable(st) || c <= g_AdCount || !*(short**)(st + 0x158)) continue;
        g_AdCount = c;
        g_AdList = *(short**)(st + 0x158);
        best = i;
    }
    if (best >= 0) Log("radio mode adverts: %d commercials of station %d (%s)", g_AdCount, best + 1, (const char*)(arr + STATION_SIZE * best + 0xC0));
    else Log("radio mode adverts: no game station has commercials -- radio mode plays tracks only");
}

// FUN_0055C370(1) loops until it finds an allowed advert: only put adverts into the pattern when
// at least one is allowed (story gates, FUN_0055ACE0)
static bool AnyAdvertAllowed()
{
    for (int k = 0; k < g_AdCount; k++)
        if (g_AdList[k] >= 0 && ((char(__cdecl*)(int))FN_COMMERCIAL_ON)(g_AdList[k])) return true;
    return false;
}

static const int QUEUE_MAX = 0x200;   // queue items of a station (+0x1A4 .. +0x5A4)

// A sequential station with more songs than its queue holds: the queue is a window into the song list
// (which goes round). Before a step the window is moved when the current item gets near an end, so
// that the next and the previous song are always in it. Items that stay are moved, not rewritten: a
// mission's forced song (FUN_0055C710 writes it into the queue) survives.
static void MoveWindow(short* q, unsigned short& idx, const std::vector<short>& songs, size_t& base)
{
    const int n = (int)songs.size(), margin = QUEUE_MAX / 4;
    if (n <= QUEUE_MAX || idx >= QUEUE_MAX) return;   // all in the queue / nothing played yet
    int shift = idx >= QUEUE_MAX - margin ? idx - margin : idx < 2 ? -margin : 0;
    if (!shift) return;
    base = (size_t)((((long long)base + shift) % n + n) % n);
    if (shift > 0) memmove(q, q + shift, (QUEUE_MAX - shift) * 2);
    else memmove(q - shift, q, (QUEUE_MAX + shift) * 2);
    for (int i = shift > 0 ? QUEUE_MAX - shift : 0, e = shift > 0 ? QUEUE_MAX : -shift; i < e; i++)
        q[i] = songs[(base + i) % n];
    idx = (unsigned short)(idx - shift);
}

static int UserSlotOf(BYTE* st)   // custom station slot 1..STATIONS of an active slot station, else 0
{
    DWORD i = ((DWORD)st - *(DWORD*)STATION_ARRAY) / STATION_SIZE;
    int n = st && i < RECORDS ? g_SlotOfIndex[i] : 0;
    return n && g_Slot[n].active ? n : 0;
}

static void SequentialWindow(BYTE* st)   // game thread
{
    int n = UserSlotOf(st);
    if (n && g_Slot[n].mode == STATION_SEQUENTIAL && *(unsigned short*)(st + 0x5A4) == QUEUE_MAX)
        MoveWindow((short*)(st + 0x1A4), *(unsigned short*)(st + 0x5A6), g_Slot[n].songs, g_Slot[n].base);
}

// The game's station list with records for the slots behind it (radio init; g_Lock held). A saved vehicle holds its
// station's number: this way it changes neither for other stations nor with the number of custom ones. Slots that are
// already there (tables of an older pack) stay where they are.
static uint32_t Fnv(const char* s);
static __declspec(align(16)) BYTE g_Records[RECORDS * STATION_SIZE];
static int g_Base;            // records of the game and other mods
static bool g_InitDone;       // radio init is over: the count only covers what is needed

static void MakeStations()
{
    BYTE* old = *(BYTE**)STATION_ARRAY;
    int count = *(int*)STATION_COUNT;
    for (auto& s : g_Slot) s.index = -1;
    std::fill(std::begin(g_SlotOfIndex), std::end(g_SlotOfIndex), 0);
    g_InitDone = false;
    if (!old || count < 1) { Log("no radio stations: no custom ones either"); return; }
    int there = 0;
    for (int i = 0; i < count && i < RECORDS; i++)
    {
        const char* file = (const char*)(old + STATION_SIZE * i + 0xC0);
        int n = 0;
        if (!_strnicmp(file, "srtt_userstation_", 17) && (n = atoi(file + 17)) >= 1 && n <= STATIONS && g_Slot[n].index < 0)
        {
            g_Slot[n].index = i; g_SlotOfIndex[i] = n; there++;
        }
    }
    int room = RECORDS - 1 - count;   // one record stays unused at the end
    if (room <= 0) { Log("%d radio stations: no room for custom ones", count); return; }
    memset(g_Records, 0, sizeof g_Records);
    memcpy(g_Records, old, STATION_SIZE * count);
    g_Base = count;
    auto make = [](int n, int index)
    {
        BYTE* st = g_Records + STATION_SIZE * index;
        char id[32];
        sprintf(id, "srtt_userstation_%d", n);
        sprintf((char*)st, "SRTT User Station %d", n);
        sprintf((char*)st + 0x40, "SRTT_USERSTATION_%d", n);         // name (string key)
        strcpy((char*)st + 0x80, id);                                // image
        sprintf((char*)st + 0xC0, "%s_radio.xtbl", id);
        sprintf((char*)st + 0x100, "SRTT_USERSTATION_%d_GENRE", n);
        *(DWORD*)(st + 0x140) = Fnv(id);                             // Wwise id, also names the station in saves
        g_Slot[n].index = index;
        g_SlotOfIndex[index] = n;
    };
    int next = g_Base, slots = 0;
    for (int n = 1; n <= STATIONS && next < RECORDS - 1; n++)
        if (g_Slot[n].index < 0) make(n, next++);
    for (int n = 1; n <= STATIONS && g_Slot[n].index >= 0; n++) slots = n;
    g_LibCfg.stationSlots = slots;
    *(BYTE**)STATION_ARRAY = g_Records;
    *(int*)STATION_COUNT = next + 1;   // for the rest of radio init: it sets every record up
    Log("station list: %d of the game and mods, room for %d custom stations (from station %d)%s", count - there, slots,
        g_Base + 1, there ? ", some from tables of an older pack" : "");
    if (slots < STATIONS)
        for (auto& s : g_Stations)
            if (s.slot > slots) Log("  station %s has no room until the next scan (slot %d)", s.name.c_str(), s.slot);
}

static void CoverStations()   // the count: up to the last slot in use behind everything + one unused record. Never goes down
{
    if (!g_InitDone) return;
    int need = g_Base + 1;
    for (int n = 1; n <= STATIONS; n++)
        if (g_Slot[n].active && g_Slot[n].index >= g_Base) need = std::max(need, g_Slot[n].index + 2);
    if (need > *(int*)STATION_COUNT) *(int*)STATION_COUNT = need;
}

// Stations switched off in the phone. The game keeps them in the save (16 at most, by Wwise id): FUN_0055CF90 writes that
// list, 0x0055F5F0 switches them off on loading, after FUN_0055EF20 has switched all on. Custom stations are kept
// out of it and in a file of this ASI, by folder: the same for all saves. All on the game thread.
static const DWORD CALL_OFF_SAVE = 0x00B95D6A, FN_OFF_SAVE = 0x0055CF90;      // cdecl (ids[16])
static const DWORD CALL_OFF_LOAD = 0x00B95D8A, FN_OFF_LOAD = 0x0055F5F0;      // cdecl (ids[16])
static const DWORD CALL_RADIO_RESET = 0x007073F5, FN_RADIO_RESET = 0x0055EF20;
static const DWORD CALL_SWITCH[] = {0x0083BF32, 0x0083BF42}, FN_SWITCH = 0x0055F550;   // cdecl (station number, off)
static const BYTE OFF = 0x80;                 // station +0x689
static const int SAVED_OFF = 16;
static bool g_OffOwn;                         // the calls are patched
static bool g_OffKnown;                       // the file exists, or its content was taken over from a save
static std::vector<std::wstring> g_OffDirs;   // lower case (g_Lock)
static std::set<int> g_OffImport;             // slots switched off in the save, their folder not known yet

static void SaveOff()
{
    if (!WriteFolderList(g_OffPath, "UserTrackPlayer: folders of the custom stations that are switched off, in every save", g_OffDirs))
        Log("couldn't write %s", Narrow(g_OffPath).c_str());
}

static std::wstring LowerCase(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

static bool IsOff(const std::wstring& dir) { return std::find(g_OffDirs.begin(), g_OffDirs.end(), dir) != g_OffDirs.end(); }

static void ApplyOff()   // g_Lock held
{
    DWORD arr = *(DWORD*)STATION_ARRAY;
    if (!g_OffOwn || !arr) return;
    bool added = false;
    for (int n = 1; n <= STATIONS; n++)
    {
        SlotState& ss = g_Slot[n];
        if (ss.index < 0 || ss.dir.empty()) continue;
        if (g_OffImport.erase(n) && !IsOff(ss.dir)) { g_OffDirs.push_back(ss.dir); added = true; }
        BYTE& flags = *(BYTE*)(arr + STATION_SIZE * ss.index + 0x689);
        if (ss.active && IsOff(ss.dir)) flags |= OFF; else flags &= ~OFF;
    }
    if (added) SaveOff();
}

static void __cdecl OffSave(DWORD* ids)
{
    DWORD arr = *(DWORD*)STATION_ARRAY;
    int n = 0;
    memset(ids, 0, SAVED_OFF * 4);
    for (int i = 1; arr && i < *(int*)STATION_COUNT && n < SAVED_OFF; i++)
    {
        BYTE* st = (BYTE*)(arr + STATION_SIZE * i);
        if ((st[0x689] & OFF) && !(i < RECORDS && g_SlotOfIndex[i])) ids[n++] = *(DWORD*)(st + 0x140);
    }
}

static void __cdecl OffLoad(const DWORD* ids)
{
    DWORD rest[SAVED_OFF] = {};
    DWORD arr = *(DWORD*)STATION_ARRAY;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        std::set<int> ours;
        for (int k = 0; k < SAVED_OFF; k++)
        {
            int slot = 0;
            for (int n = 1; n <= STATIONS && arr && ids[k]; n++)
                if (g_Slot[n].index >= 0 && *(DWORD*)(arr + STATION_SIZE * g_Slot[n].index + 0x140) == ids[k]) slot = n;
            if (slot) ours.insert(slot); else rest[k] = ids[k];
        }
        if (!g_OffKnown)   // first save loaded with this version
        {
            g_OffKnown = true;
            g_OffImport = ours;
            if (!ours.empty()) Log("%zu switched-off station(s) taken over from the save", ours.size());
            SaveOff();
        }
    }
    ((void(__cdecl*)(DWORD*))FN_OFF_LOAD)(rest);
    std::lock_guard<std::mutex> l(g_Lock);
    ApplyOff();
}

static void __fastcall RadioReset(void* ecx, void*)
{
    ((void(__fastcall*)(void*))FN_RADIO_RESET)(ecx);
    std::lock_guard<std::mutex> l(g_Lock);
    ApplyOff();
}

static void __cdecl SwitchStation(int number, int off)
{
    ((void(__cdecl*)(int, int))FN_SWITCH)(number, off);
    int i = (signed char)number - 1, n = i >= 0 && i < RECORDS ? g_SlotOfIndex[i] : 0;
    if (!n) return;
    std::lock_guard<std::mutex> l(g_Lock);
    const std::wstring& dir = g_Slot[n].dir;
    if (dir.empty()) return;
    std::erase(g_OffDirs, dir);
    if ((char)off) g_OffDirs.push_back(dir);
    g_OffImport.erase(n);
    g_OffKnown = true;
    SaveOff();
    Log("station slot %d switched %s", n, (char)off ? "off" : "on");
}

// The Mixtape playlist in the save: 512 cue numbers at most (s16, -1 ends the list). Cues are numbered at radio init in the
// order of the stations, our slots last, so another radio mod moves the numbers. FUN_0055CF40 fills the unused rest with -1
// and FUN_0055E2B0 stops at the first -1: a tag behind it says which numbering the list was written with. The numberings
// (names of all cues before ours) are kept in UserTrackPlayer\layouts.txt. All on the game thread.
static const DWORD CALL_LIST_SAVE = 0x00B95D2A, FN_LIST_SAVE = 0x0055CF40;    // cdecl (s16 list[512])
static const DWORD CALL_LIST_LOAD = 0x00B95D4A, FN_LIST_LOAD = 0x0055E2B0;    // cdecl (s16 list[512])
static const int LIST_MAX = 512;
static const WORD TAG_1 = 0x5455, TAG_2 = 0x314C;
static const int TAG_WORDS = 5;               // TAG_1, TAG_2, cue number of our first slot, layout (2 words)
static std::vector<DWORD> g_Layout;           // names of the cues before our slots, now
static DWORD g_LayoutId;

static DWORD LayoutId(const std::vector<DWORD>& names)
{
    DWORD h = 0x811C9DC5;
    for (DWORD v : names)
        for (int k = 0; k < 32; k += 8) h = (h ^ ((v >> k) & 0xFF)) * 0x01000193;
    return h;
}

// a line per numbering: id, count, names (hex). A damaged line doesn't match its id.
static bool ReadLayout(DWORD id, std::vector<DWORD>& names)
{
    FILE* f = _wfopen(g_LayoutPath.c_str(), L"rb");
    if (!f) return false;
    std::string s;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    fclose(f);
    for (size_t a = 0; a < s.size();)
    {
        size_t e = s.find('\n', a);
        if (e == std::string::npos) e = s.size();
        std::string line = s.substr(a, e - a);
        a = e + 1;
        char* p = &line[0];
        char* q;
        if (line.empty() || line[0] == '#' || strtoul(p, &q, 16) != id || q == p) continue;
        size_t count = strtoul(q, &q, 10);
        names.clear();
        for (char* r; names.size() <= count; q = r)
        {
            DWORD v = strtoul(q, &r, 16);
            if (r == q) break;
            names.push_back(v);
        }
        if (names.size() == count && LayoutId(names) == id) return true;
    }
    names.clear();
    return false;
}

static void RememberLayout(int first)   // g_Lock held; first = number of cues before our slots
{
    g_Layout.clear();
    for (int i = 0; i < first; i++) g_Layout.push_back(*(DWORD*)(g_CueTable + 20 * i));
    g_LayoutId = LayoutId(g_Layout);
    std::vector<DWORD> known;
    if (g_LayoutPath.empty() || ReadLayout(g_LayoutId, known)) return;
    bool isNew = GetFileAttributesW(g_LayoutPath.c_str()) == INVALID_FILE_ATTRIBUTES;
    FILE* f = _wfopen(g_LayoutPath.c_str(), L"ab");
    if (!f) { Log("couldn't write %s", Narrow(g_LayoutPath).c_str()); return; }
    if (isNew) fputs("# UserTrackPlayer: the radio tracks of the game and other mods, for the playlists in the saves. Keep this file.", f);
    fprintf(f, "\r\n%08lX %zu", g_LayoutId, g_Layout.size());
    for (DWORD v : g_Layout) fprintf(f, " %08lX", v);
    fputs("\r\n", f);
    bool ok = !ferror(f);
    if (fclose(f) || !ok) Log("couldn't write %s", Narrow(g_LayoutPath).c_str());
    else Log("radio tracks before ours: %d, new list %08lX in layouts.txt", first, g_LayoutId);
}

static void __cdecl ListSave(short* list)
{
    ((void(__cdecl*)(short*))FN_LIST_SAVE)(list);
    std::lock_guard<std::mutex> l(g_Lock);
    int n = 0;
    while (n < LIST_MAX && list[n] != -1) n++;
    if (!n || n + 1 + TAG_WORDS > LIST_MAX || !g_LayoutId) return;
    WORD* tag = (WORD*)list + n + 1;
    tag[0] = TAG_1;
    tag[1] = TAG_2;
    tag[2] = (WORD)g_Layout.size();
    tag[3] = (WORD)g_LayoutId;
    tag[4] = (WORD)(g_LayoutId >> 16);
}

static void __cdecl ListLoad(const short* list)
{
    std::vector<short> now;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        int n = 0, moved = 0, dropped = 0;
        while (n < LIST_MAX && list[n] != -1) n++;
        const WORD* tag = (const WORD*)list + n + 1;
        bool tagged = n && n + 1 + TAG_WORDS <= LIST_MAX && tag[0] == TAG_1 && tag[1] == TAG_2;
        int first = tagged ? tag[2] : 0;
        DWORD id = tagged ? tag[3] | (DWORD)tag[4] << 16 : 0;
        bool other = tagged && g_LayoutId && (id != g_LayoutId || first != (int)g_Layout.size());
        std::vector<DWORD> names;
        bool known = other && ReadLayout(id, names) && (int)names.size() == first;
        std::unordered_map<DWORD, int> cueOf;
        if (known)
            for (size_t i = 0; i < g_Layout.size(); i++) cueOf.emplace(g_Layout[i], (int)i);
        int count = *(short*)CUE_COUNT;
        for (int i = 0; i < n; i++)
        {
            int cue = list[i], to = cue;
            if (other && cue >= first)
                to = cue - first < g_CuesRegistered ? g_CueIndex[cue - first] : -1;
            else if (known && cue >= 0)
            {
                auto it = cueOf.find(names[cue]);
                to = it != cueOf.end() ? it->second : -1;
            }
            else if (other && cue >= (int)g_Layout.size())
                to = -1;   // a track of the game or another mod must not become one of ours
            if (to < 0 || to >= count) { dropped++; continue; }   // the game would write outside its cue table
            moved += to != cue;
            now.push_back((short)to);
        }
        if (other)
            Log("playlist: %d tracks, saved with other radio mods (%08lX%s): %d renumbered, %d not there any more", n, id,
                known ? "" : ", not in layouts.txt", moved, dropped);
        else if (dropped)
            Log("playlist: %d of %d tracks aren't there any more", dropped, n);
    }
    now.push_back(-1);
    ((void(__cdecl*)(const short*))FN_LIST_LOAD)(now.data());
}

static std::vector<int> g_Gone;   // records of stations a scan took away (game thread)

static void ApplyStations()   // g_Lock held, game thread
{
    DWORD arr = *(DWORD*)STATION_ARRAY;
    int count = *(int*)STATION_COUNT;
    if (!arr || !g_CueTable) return;
    FindAdverts(arr, count);
    bool adsAllowed = AnyAdvertAllowed();
    g_AdCheck = GetTickCount();
    for (int n = 1; n <= STATIONS; n++)
    {
        SlotState& ss = g_Slot[n];
        if (ss.index < 0) continue;
        BYTE* st = (BYTE*)(arr + STATION_SIZE * ss.index);
        int li = -1;
        for (size_t k = 0; k < g_Stations.size(); k++)
            if (g_Stations[k].slot == n) li = (int)k;
        std::vector<short> songs;
        if (li >= 0)
            for (auto& t : g_Tracks)
                if (t.station == li && t.slot < g_CuesRegistered && g_CueIndex[t.slot] >= 0)
                    songs.push_back((short)g_CueIndex[t.slot]);
        bool on = !songs.empty();
        ss.dir = li >= 0 ? LowerCase(g_Stations[li].dir) : std::wstring();
        SetText(ss.name, li >= 0 ? g_Stations[li].name : std::string());
        SetText(ss.genre, li >= 0 ? g_Stations[li].genre : std::string());
        int mode = li >= 0 && g_Stations[li].order >= 0 ? g_Stations[li].order : (int)g_StationOrder;
        bool ads = mode == STATION_RADIO && adsAllowed;
        if (songs != ss.songs || *(short*)(st + 0x190) != (short)songs.size() || mode != ss.mode || (on && ads != ss.ads))
        {
            ss.songs = songs;
            ss.played.assign(songs.size(), 0);
            *(short*)(st + 0x190) = (short)ss.songs.size();
            *(short**)(st + 0x194) = ss.songs.empty() ? nullptr : ss.songs.data();
            *(char**)(st + 0x198) = ss.played.empty() ? nullptr : ss.played.data();
            *(short*)(st + 0x154) = 0;                   // no adverts unless radio mode below
            if (on && mode == STATION_SEQUENTIAL)
            {
                // sequential: a fixed queue in track-list order, wrapping to the start -- station flag
                // 8 is the Mixtape's: FUN_0055C4B0 leaves the queue alone, FUN_0055C820 wraps to 0
                // (more than the 512 it holds: SequentialWindow moves it along)
                size_t n = std::min<size_t>(ss.songs.size(), QUEUE_MAX);
                ss.base = 0;
                st[0x689] |= 8;
                *(const int**)(st + 0x1A0) = SONG_PATTERN;
                *(unsigned short*)(st + 0x19C) = 1;        // 0 = the station doesn't run at all
                memcpy(st + 0x1A4, ss.songs.data(), n * 2);
                *(unsigned short*)(st + 0x5A4) = (unsigned short)n;
                *(unsigned short*)(st + 0x5A6) = 0xFFFF;   // the next item is queue[0]
            }
            else if (on)
            {
                // shuffle / radio: the game's shuffled queue from a playlist pattern
                st[0x689] &= ~8;
                if (ads)
                {
                    ss.adPlayed.assign(g_AdCount, 0);
                    *(short*)(st + 0x154) = (short)g_AdCount;
                    *(short**)(st + 0x158) = g_AdList;
                    *(char**)(st + 0x15C) = ss.adPlayed.data();
                }
                const int* pattern = ads ? RADIO_PATTERN : SONG_PATTERN;
                *(const int**)(st + 0x1A0) = pattern;
                *(unsigned short*)(st + 0x19C) = ads ? (unsigned short)_countof(RADIO_PATTERN) : 1;   // the Mixtape's wrap overwrites it
                *(unsigned short*)(st + 0x19E) = 0;
                ((void(__cdecl*)(BYTE*))FN_REBUILD_QUEUE)(st);
            }
            static const char* MODE_NAME[] = {"shuffle", "sequential", "radio"};
            if (on && ss.mode != -1 && (mode != ss.mode || ads != ss.ads))
                Log("station slot %d: %s play%s", n, MODE_NAME[mode], mode != STATION_RADIO ? "" : ads ? " with adverts" : " (no adverts allowed yet)");
            ss.mode = on ? mode : -1;
            ss.ads = on && ads;
        }
        BYTE& flags = st[0x689];
        if (!on)   // no pattern: the game would try to fill the empty queue on every update
        {
            flags &= ~8;
            *(const int**)(st + 0x1A0) = nullptr;
            *(unsigned short*)(st + 0x19C) = 0;
            *(unsigned short*)(st + 0x5A4) = 0;
        }
        if (on && !(flags & 0x40)) { flags |= 0x60; (*(int*)SELECTABLE_COUNT)++; }
        if (!on && (flags & 0x40)) { flags &= ~0x60; (*(int*)SELECTABLE_COUNT)--; }
        if (on || ss.active)
            Log("station slot %d (radio station %d): %s%s", n, ss.index + 1, on ? Narrow(std::wstring(ss.name)).c_str() : "unused",
                on ? (" - " + std::to_string(songs.size()) + " tracks, " + (mode == STATION_SEQUENTIAL ? "sequential" :
                      mode == STATION_SHUFFLE ? "shuffle" : ss.ads ? "radio with adverts" : "radio (no adverts allowed yet)")).c_str() : "");
        if (ss.active && !on) g_Gone.push_back(ss.index);
        ss.active = on;
    }
    CoverStations();
    ApplyOff();
}

// Station changes from a (re)scan are applied on the game's main thread at the next chance: the
// per-frame radio-key wrapper (not called while the phone is open), every Mixtape responder call
// (the rescan poll included) and the phone radio grid's responder (otherwise a station removed
// by a rescan in the Mixtape would still show in the radio grid, name and all).
static void UpdateIcons()   // game thread
{
    if (!g_StationIcons) return;
    D3DAdoptSheet();
    D3DUpdateGrid();
}

// Everyone tuned to a station that is gone (station +0x670 count, +0x5B0 handles, 0x18 bytes each) gets the next one that
// plays; without this they stay tuned to silence.
static void MoveListeners(int index)
{
    BYTE* arr = *(BYTE**)STATION_ARRAY;
    int count = *(int*)STATION_COUNT;
    BYTE* st = arr + STATION_SIZE * index;
    DWORD who[8][2];
    int n = std::min<int>(*(unsigned short*)(st + 0x670), 8), moved = 0;
    for (int k = 0; k < n; k++) memcpy(who[k], st + 0x5B0 + 0x18 * k, 8);
    for (int k = 0; k < n; k++)
        for (int step = 1; step < count; step++)
        {
            int to = (index + step) % count;
            BYTE* t = arr + STATION_SIZE * to;
            // not the Mixtape, RADIO OFF, police / FBI, switched-off ones; 8 listeners at most
            if (!to || !(t[0x689] & 0x20) || (t[0x689] & OFF) || (t[0x68A] & 6) || !_strnicmp((char*)t + 0x40, "RADIO_OFF", 9)
                || *(unsigned short*)(t + 0x670) >= 8) continue;
            if (((char(__cdecl*)(DWORD, DWORD, int))FN_TUNE)(who[k][0], who[k][1], to + 1)) { moved++; break; }
        }
    if (n) Log("radio station %d is gone: %d of %d listener(s) moved to another one", index + 1, moved, n);
}

static void ApplyPendingStations()
{
    if (!g_StationsDirty) return;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (g_CueTable) { ApplyStations(); g_StationsDirty = false; }
    }
    for (int i : g_Gone) MoveListeners(i);   // calls into the game: not under the lock
    g_Gone.clear();
}

// string lookup: SRTT_USERSTATION_<n> / _GENRE answer with the station's name / genre
static safetyhook::InlineHook g_StringHook;
static std::unordered_map<uint32_t, int> g_TextSlot;   // text hash -> slot, negative = its genre; complete before the hook is set
static const wchar_t* __cdecl StringFind(uint32_t hash)
{
    auto t = g_TextSlot.find(hash);
    if (t != g_TextSlot.end())
    {
        const SlotState& ss = g_Slot[abs(t->second)];
        if (t->second > 0 && ss.name[0]) return ss.name;
        if (t->second < 0 && ss.active) return ss.genre;
    }
    return g_StringHook.ccall<const wchar_t*>(hash);
}

// ---- 2. radio cues -----------------------------------------------------------------------------------
// The game's one call of radio init. The cue table is still empty, so LimitAdjuster can grow it: whatever it
// holds now covers the stations (the packfile loader counts theirs), our slots come on top.
static void __cdecl RadioInit()
{
    static bool asked;
    if (!asked)
    {
        asked = true;
        typedef DWORD(__cdecl * NeedFn)(const char*, DWORD);
        HMODULE m = GetModuleHandleW(L"LimitAdjuster.asi");
        NeedFn need = m ? (NeedFn)GetProcAddress(m, "SrttLimits_Need") : nullptr;
        DWORD before = *(DWORD*)CUE_LIMIT_IMM;
        if (need) need("radio cues", before + SLOTS);
        Log("radio cues: limit %lu -> %lu%s", before, *(DWORD*)CUE_LIMIT_IMM, need ? "" : " (no LimitAdjuster.asi to ask for more)");
    }
    ((void(__cdecl*)())FN_RADIO_INIT)();
    std::lock_guard<std::mutex> l(g_Lock);
    if (*(BYTE**)STATION_ARRAY != g_Records) return;
    g_InitDone = true;
    *(int*)STATION_COUNT = g_Base + 1;
    CoverStations();
}

static void __cdecl RadioInitTail()
{
    typedef int(__cdecl * RegisterFn)(const char*, int, int, int);
    DWORD limit = *(DWORD*)CUE_LIMIT_IMM;
    int before = *(short*)CUE_COUNT;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        g_CueTable = *(DWORD*)CUE_TABLE_IMM;
        g_CuesRegistered = 0;
        DWORD t0 = GetTickCount();
        int room = std::min<int>(limit, MAX_CUES) - before;
        int n = std::min(SLOTS, room);
        for (int s = 0; s < SLOTS; s++) g_CueIndex[s] = -1;
        for (int s = 0; s < n; s++)
        {
            char name[32];
            sprintf(name, "SRTT_USERTRACK_%03d", s);
            int idx = ((RegisterFn)FN_REGISTER_CUE)(name, EMPTY_SLOT_MS, 0, 0);
            if (idx < 0 || idx >= (int)limit) break;
            if (!s) g_FirstCue = idx;
            g_CueIndex[s] = idx;
            *(DWORD*)(g_CueTable + 20 * idx + 8) = (DWORD)g_ZeroExtra;
            g_CuesRegistered = s + 1;
        }
        RememberLayout(g_FirstCue >= 0 ? g_FirstCue : before);
        ApplyLengths();
        MakeStations();
        ApplyStations();
        if (g_CuesRegistered < SLOTS)
            Log("radio cues: only %d of %d slots registered (cue table %d/%lu%s)", g_CuesRegistered, SLOTS, before, limit,
                limit < 1000 ? " -- LimitAdjuster.asi missing?" : "");
        else
            Log("radio cues: %d slots registered as cues %d..%d in %lu ms (table 0x%08lX, %d/%lu used)", SLOTS, g_CueIndex[0],
                g_CueIndex[SLOTS - 1], GetTickCount() - t0, g_CueTable, (int)*(short*)CUE_COUNT, limit);
    }
    UpdateIcons();
    ((void(__cdecl*)())FN_EVENTS)();
}

// ---- 3. Mixtape rows -------------------------------------------------------------------------------
struct Variant
{
    int type;       // 1 = integer (int64 at +8), 4 = string (char* at +8, copied)
    int pad;
    union { const char* s; long long i; } v;
    int pad2[2];
};
static_assert(sizeof(Variant) == 0x18, "data responder value");

static void SetArg(void* resp, int index, const Variant& v)
{
    ((void(__fastcall*)(void*, void*, int, const Variant*, char))FN_SET_ARG)(resp, nullptr, index, &v, 0);
}
static void SetStr(void* resp, int index, const char* s) { Variant v{4, 0, {}, {}}; v.v.s = s; SetArg(resp, index, v); }
static void SetInt(void* resp, int index, long long i) { Variant v{1, 0, {}, {}}; v.v.i = i; SetArg(resp, index, v); }

// The heap all scripts of the game share: base 0x06187964, size 0x06187968, end of the part in use so far
// 0x0618796C (it only grows). Logged when the Mixtape made it grow noticeably.
static void LogScriptMemory(const char* when)
{
    static DWORD logged;
    DWORD base = *(DWORD*)0x06187964, size = *(DWORD*)0x06187968, top = *(DWORD*)0x0618796C;
    if (!base || top < base || top - base < logged + 0x10000) return;
    logged = top - base;
    Log("script memory: %lu of %lu KB used at most so far (%s)", logged / 1024, size / 1024, when);
}

// all below 2^24: a request number arrives as a 32-bit float
static const int MODE_GROUPS = 1000000, MODE_PAGE = 2000000, MODE_CUE = 3000000,   // = cell_playlist.lua
                 MODE_CUT = 4000000, CUT_TITLE = 4100000, CUT_STEP = 40000;

// A name cut to a percentage of its characters, for the song lines at the bottom of the Mixtape (the interface's Lua
// has no string functions). MODE_CUT + (CUT_TITLE for the title, else the artist) + percent * CUT_STEP + cue.
static std::string CutName(const std::string& s, int percent)
{
    size_t n = s.size() * std::min(std::max(percent, 0), 100) / 100;
    if (n >= s.size()) return s;
    n = n > 3 ? n - 3 : 0;
    while (n && s[n - 1] == ' ') n--;
    return s.substr(0, n) + "...";
}

static int StationIdOf(const LibraryTrack& t)   // the Mixtape's station of a song (g_Lock held)
{
    if (t.station >= 0 && t.station < (int)g_Stations.size())
    {
        int n = g_Stations[t.station].slot;
        if (n >= 1 && n <= STATIONS && g_Slot[n].active) return g_Slot[n].index + 1;
    }
    return STATION_ID;
}

// Rescan request of the Mixtape: mode 2 = start, 3 = poll. Row: 1, tracks, new, removed -- or 0, files read, of, library version.
static void RescanRow(void* resp, int mode)
{
    if (mode == 2) StartScan(true);
    std::lock_guard<std::mutex> l(g_Lock);
    const bool busy = g_Scanning;   // then: files read, files to read (0 = still looking for files)
    SetInt(resp, 0, busy ? 0 : 1);
    SetInt(resp, 1, busy ? (int)g_FilesRead : g_ScanTotal);
    SetInt(resp, 2, busy ? (int)g_FilesToRead : g_ScanAdded);
    SetInt(resp, 3, busy ? (int)g_LibraryVersion : g_ScanRemoved);
    ((void(__fastcall*)(void*))FN_COMMIT_ROW)(resp);
}

// The station menu's row. A responder's columns keep the type of their first value and drop values of another
// type; the station rows made them string, string, integer, boolean, string.
static void GridRescanRow(void* resp)
{
    std::lock_guard<std::mutex> l(g_Lock);
    const bool busy = g_Scanning;   // then: files read, library version, -, files to read
    SetStr(resp, 0, busy ? "busy" : "done");
    SetStr(resp, 1, std::to_string(busy ? (int)g_FilesRead : g_ScanTotal).c_str());
    SetInt(resp, 2, busy ? (int)g_LibraryVersion : g_ScanAdded);
    SetStr(resp, 4, std::to_string(busy ? (int)g_FilesToRead : g_ScanRemoved).c_str());
    ((void(__fastcall*)(void*))FN_COMMIT_ROW)(resp);
}

static char __cdecl GridResponder(int p1, int p2, int p3)
{
    if (p3 > 0)   // the game passes no arguments: ours (cell_music_menu.lua cell_music_rescan)
    {
        int mode = ((int(__fastcall*)(int))FN_VARIANT_INT)(p2);
        if (mode == 2 || mode == 3)
        {
            if (mode == 2) StartScan(true);   // the menu polls (mode 3) until it is done
            if (void* resp = ((void*(__cdecl*)(DWORD))FN_RESPONDER_GET)(GRID_RESPONDER_HANDLE)) GridRescanRow(resp);
            return 1;
        }
        if (mode == 5)   // after a scan: has the list of stations changed?
        {
            ApplyPendingStations();
            UpdateIcons();
            if (void* resp = ((void*(__cdecl*)(DWORD))FN_RESPONDER_GET)(GRID_RESPONDER_HANDLE))
            {
                SetStr(resp, 0, "version");
                SetInt(resp, 2, g_LibraryVersion);
                ((void(__fastcall*)(void*))FN_COMMIT_ROW)(resp);
            }
            return 1;
        }
        if (mode == 4)   // the menu script failed: second argument = the error
        {
            const Variant* v = (const Variant*)p2 + 1;
            Log("station menu: script error: %s", p3 > 1 && v->type == 4 && v->v.s ? v->v.s : "?");
            return 1;
        }
    }
    ApplyPendingStations();   // the grid lists the selectable stations: hide / show slots first
    UpdateIcons();
    return ((char(__cdecl*)(int, int, int))FN_GRID_RESPONDER)(p1, p2, p3);
}

static char __cdecl Responder(int p1, int p2, int p3)
{
    ApplyPendingStations();
    char r = ((char(__cdecl*)(int, int, int))FN_RESPONDER)(p1, p2, p3);
    if (p3 <= 0) return r;
    void* resp = ((void*(__cdecl*)(DWORD))FN_RESPONDER_GET)(RESPONDER_HANDLE);
    if (!resp) return r;
    int mode = ((int(__fastcall*)(int))FN_VARIANT_INT)(p2);
    auto commit = [&] { ((void(__fastcall*)(void*))FN_COMMIT_ROW)(resp); };
    if (mode == 0)
    {
        SetStr(resp, 0, "SRTT_USER_TRACKS");
        SetInt(resp, 1, STATION_ID);
        commit();
    }
    else if (mode == 2 || mode == 3)
    {
        RescanRow(resp, mode);   // cell_playlist.lua plist_rescan
    }
    else if (mode == 1 || mode >= MODE_GROUPS)
    {
        LogScriptMemory(mode == 1 ? "Mixtape opened" : "Mixtape in use");
        std::lock_guard<std::mutex> l(g_Lock);
        if (!g_LibraryDone || !g_CueTable)
        {
            if (mode == 1) Log("Mixtape: library still loading");
            return r;
        }
        auto song = [&](const LibraryTrack& t)
        {
            int cue = t.slot < g_CuesRegistered ? g_CueIndex[t.slot] : -1;
            if (cue < 0) return;
            SetStr(resp, 0, t.shown.artist.c_str());
            SetStr(resp, 1, t.shown.track.c_str());
            SetInt(resp, 2, cue);
            SetInt(resp, 3, StationIdOf(t));
            SetInt(resp, 4, *(short*)(g_CueTable + 20 * cue + 0xC));
            SetStr(resp, 5, t.shown.label.c_str());
            commit();
        };
        if (mode == 1)   // the songs of the playlist; the others are asked for in parts
        {
            for (auto& t : g_Tracks)
                if (t.slot < g_CuesRegistered && g_CueIndex[t.slot] >= 0 && *(short*)(g_CueTable + 20 * g_CueIndex[t.slot] + 0xC) != -1)
                    song(t);
        }
        else if (mode >= MODE_CUT)
        {
            int what = mode - MODE_CUT;
            bool title = what >= CUT_TITLE;
            if (title) what -= CUT_TITLE;
            int s = SlotOfCue(what % CUT_STEP);
            if (s >= 0 && g_TrackOfSlot[s] >= 0)
            {
                const Display& d = g_Tracks[g_TrackOfSlot[s]].shown;
                SetStr(resp, 0, CutName(title ? d.track : d.artist, what / CUT_STEP).c_str());
                commit();
            }
        }
        else if (mode >= MODE_CUE)
        {
            int s = SlotOfCue(mode - MODE_CUE);
            if (s >= 0 && g_TrackOfSlot[s] >= 0) song(g_Tracks[g_TrackOfSlot[s]]);
        }
        else
        {
            bool page = mode >= MODE_PAGE;
            int station = page ? (mode - MODE_PAGE) / 1000 : mode - MODE_GROUPS;
            std::vector<const LibraryTrack*> of;
            for (auto& t : g_Tracks)
                if (t.slot < g_CuesRegistered && StationIdOf(t) == station) of.push_back(&t);
            size_t size = of.size() <= PAGE_FROM ? PAGE_FROM : PAGE;
            if (page)
            {
                size_t from = ((mode - MODE_PAGE) % 1000 - 1) * size;
                for (size_t i = from; i < of.size() && i < from + size; i++) song(*of[i]);
            }
            else for (size_t i = 0; i < of.size(); i += size)
            {
                std::string label = std::to_string(i + 1) + " - " + std::to_string(std::min(i + size, of.size())) + ": " + of[i]->shown.label;
                SetStr(resp, 0, label.c_str());
                SetInt(resp, 1, (long long)(i / size + 1));
                commit();
            }
        }
    }
    return r;
}

// ---- 6. track skip + per-frame station work (game thread) -----------------------------------------------
static BYTE* UserStationOfHandle(DWORD lo, DWORD hi)   // the Mixtape or an active user station this listener plays
{
    if (!lo && !hi) return nullptr;
    BYTE* st = ((BYTE*(__cdecl*)(DWORD, DWORD, void*))FN_STATION_OF)(lo, hi, nullptr);
    DWORD arr = *(DWORD*)STATION_ARRAY;
    if (!st || !arr) return nullptr;
    if (st == (BYTE*)arr) return st;   // My Radio (Mixtape)
    for (int n = 1; n <= STATIONS; n++)
        if (g_Slot[n].active && st == (BYTE*)(arr + STATION_SIZE * g_Slot[n].index)) return st;
    return nullptr;
}

static BYTE* UserStationOfPlayer()   // ... the player's vehicle plays
{
    BYTE* player = ((BYTE*(__cdecl*)())FN_PLAYER)();
    if (!player) return nullptr;
    return UserStationOfHandle(*(DWORD*)(player + 0x16C0), *(DWORD*)(player + 0x16C4));
}

// Skip message: once the skipped-to track starts (station +0x67C playing id set again),
// the HUD message box (FUN_007FE3C0, text from FUN_00DB4DE0) shows
// "NEXT TRACK: ARTIST - TITLE" / "PREVIOUS TRACK: ...". Names: user tracks from the library,
// game songs from the Mixtape's track table {wwise id = cue hash, artist, title} (12 B entries;
// base from the operand at 0x0083D28A, which moves when the table is enlarged; count 0x0571E7B0).
static const DWORD FN_MAKE_STRING = 0x00DB4DE0, STRING_POOL = 0x058351A8;   // thiscall (pool, wchar_t*, 0, 0)
static const DWORD FN_HUD_MESSAGE = 0x007FE3C0, HUD_MESSAGE_CONFIG = 0x01303D24;   // cdecl (text, 0, config) -> handle
static const DWORD FN_HUD_MESSAGE_REMOVE = 0x007FE1D0;   // cdecl (handle, 1 = now); script message_remove, stale handles ignored
static const DWORD TRACK_TABLE_IMM = 0x0083D28A, TRACK_COUNT = 0x0571E7B0;

static std::string TrackLabel(int cue)   // game thread
{
    if (cue < 0 || !g_CueTable) return "";
    {
        std::lock_guard<std::mutex> l(g_Lock);
        int s = SlotOfCue(cue);
        if (s >= 0) return g_TrackOfSlot[s] >= 0 ? g_Tracks[g_TrackOfSlot[s]].shown.label : "";
    }
    DWORD hash = *(DWORD*)(g_CueTable + 20 * cue);
    const DWORD* t = *(const DWORD**)TRACK_TABLE_IMM;
    DWORD n = *(DWORD*)TRACK_COUNT;
    for (DWORD i = 0; t && i < n && i < 4096; i++, t += 3)
        if (t[0] == hash)
        {
            const char* artist = (const char*)t[1];
            const char* title = (const char*)t[2];
            std::string s = artist && *artist ? std::string(artist) + " - " : "";
            return title ? s + title : s;
        }
    return "";
}

static DWORD g_SkipMsgHandle;   // the last skip message, removed when the next skip comes

static void RemoveSkipText()
{
    if (g_SkipMsgHandle) ((void(__cdecl*)(DWORD, char))FN_HUD_MESSAGE_REMOVE)(g_SkipMsgHandle, 1);
    g_SkipMsgHandle = 0;
}

static void ShowHudText(const std::string& text)
{
    wchar_t w[256];
    size_t n = std::min<size_t>(text.size(), 255);
    for (size_t i = 0; i < n; i++) w[i] = (unsigned char)text[i];
    w[n] = 0;
    typedef const void*(__fastcall * MakeStringFn)(void*, void*, const wchar_t*, int, int);
    if (const void* s = ((MakeStringFn)FN_MAKE_STRING)((void*)STRING_POOL, nullptr, w, 0, 0))
        g_SkipMsgHandle = ((DWORD(__cdecl*)(const void*, int, void*))FN_HUD_MESSAGE)(s, 0, *(void**)HUD_MESSAGE_CONFIG);
}

static BYTE* g_SkipMsgStation;   // a skip whose message is still due
static int g_SkipMsgDir;
static DWORD g_SkipMsgStart;

static void SkipMessageTick()   // game thread, per frame
{
    BYTE* st = g_SkipMsgStation;
    if (!st) return;
    bool started = *(DWORD*)(st + 0x67C) != 0;
    if (!started && GetTickCount() - g_SkipMsgStart < 3000) return;
    g_SkipMsgStation = nullptr;
    unsigned idx = *(unsigned short*)(st + 0x5A6);
    int cue = started && idx < *(unsigned short*)(st + 0x5A4) ? *(short*)(st + 0x1A4 + 2 * idx) : -1;
    std::string label = TrackLabel(cue);
    std::string text = std::string(g_SkipMsgDir > 0 ? "NEXT TRACK" : "PREVIOUS TRACK") + (label.empty() ? "" : ": " + label);
    ShowHudText(text);
    Log("skip message: %s", text.c_str());
}

// Skip popup: the HUD's station logo + arrows (hud.lua radio_station_anim_1) replay and
// the arrow of the skip direction pulses (scale) and slides back in (anchor). hud.str2_pc isn't
// shipped (HUD mods replace it), so a Lua chunk runs in the interface Lua state
// (0x061879C0, shared by all vint docs) using only C-registered vint functions:
// luaL_loadstring FUN_00FCF8C0, lua_pcall FUN_00E02CA0, lua_settop FUN_00E02100, lua_tolstring
// FUN_00E02410 (all cdecl). Our two tweens live under the hud doc's root_animation and are reused
// (no end_event, so no callback name is needed); they are recreated when the hud doc changes.
static const DWORD LUA_STATE = 0x061879C0;
static const DWORD FN_LUA_LOADSTRING = 0x00FCF8C0, FN_LUA_PCALL = 0x00E02CA0, FN_LUA_SETTOP = 0x00E02100,
                   FN_LUA_TOLSTRING = 0x00E02410;
static const char* SKIP_POPUP_LUA = R"LUA(
local d = vint_document_find("hud")
if d == nil or d == 0 or d == -1 then return end
local anim = vint_object_find("radio_station_anim_1", nil, d)
if anim == nil or anim == 0 then return end
local now = vint_get_time_index(d)
-- radio_station_anim_1 (hud.vint_doc): radio_grp alpha 0 -> 1 over 0.33333 s, back to 0 at 3.5 s.
-- Already showing: rejoin the fade-in at the current alpha (fully shown = no fade-in, the hold
-- starts again), so the popup doesn't pop in again.
local grp = vint_object_find("radio_grp", nil, d)
local alpha = 0
if grp ~= nil and grp ~= 0 then alpha = vint_get_property(grp, "alpha") or 0 end
if alpha > 1 then alpha = 1 end
if alpha < 0.01 then alpha = 0 end
vint_set_property(anim, "is_paused", false)
vint_set_property(anim, "start_time", now - 0.33333 * alpha)
local arrow = vint_object_find(SRTT_SKIP_DIR > 0 and "radio_right_arrow" or "radio_left_arrow", nil, d)
if arrow == nil or arrow == 0 then return end
local G = getfenv(1)
local s = rawget(G, "SRTT_SKIP")
if s == nil or s.doc ~= d then
	local root = vint_object_find("root_animation", nil, d)
	s = { doc = d, base = {}, busy = {} }
	s.scale = vint_object_create("srtt_skip_scale", "tween", root, d)
	s.move = vint_object_create("srtt_skip_move", "tween", root, d)
	rawset(G, "SRTT_SKIP", s)
end
if s.last ~= nil and s.last ~= arrow and now < (s.busy[s.last] or 0) then
	local o = s.base[s.last]
	vint_set_property(s.last, "anchor", o[1], o[2])
	vint_set_property(s.last, "scale", o[3], o[4])
end
if s.base[arrow] == nil or now >= (s.busy[arrow] or 0) then
	local ax, ay = vint_get_property(arrow, "anchor")
	local sx, sy = vint_get_property(arrow, "scale")
	s.base[arrow] = { ax, ay, sx, sy }
end
local b = s.base[arrow]
local len = 0.45
vint_set_property(s.scale, "target_handle", arrow)
vint_set_property(s.scale, "target_property", "scale")
vint_set_property(s.scale, "start_value", b[3] * 1.7, b[4] * 1.7)
vint_set_property(s.scale, "end_value", b[3], b[4])
vint_set_property(s.scale, "duration", len)
vint_set_property(s.scale, "start_time", now)
vint_set_property(s.scale, "is_paused", false)
vint_set_property(s.move, "target_handle", arrow)
vint_set_property(s.move, "target_property", "anchor")
vint_set_property(s.move, "start_value", b[1] + SRTT_SKIP_DIR * 18, b[2])
vint_set_property(s.move, "end_value", b[1], b[2])
vint_set_property(s.move, "duration", len)
vint_set_property(s.move, "start_time", now)
vint_set_property(s.move, "is_paused", false)
s.busy[arrow] = now + len + 0.05
s.last = arrow
)LUA";

static void SkipPopup(int dir)   // game thread
{
    void* L = *(void**)LUA_STATE;
    if (!L) return;
    // the interface's Lua errors on writes to undefined globals: the direction is a local of the
    // chunk, the persistent state is stored with rawset (see SKIP_POPUP_LUA)
    std::string chunk = std::string("local SRTT_SKIP_DIR = ") + (dir > 0 ? "1" : "-1") + SKIP_POPUP_LUA;   // the chunk starts with a newline
    typedef int(__cdecl * LoadFn)(void*, const char*);
    typedef int(__cdecl * PcallFn)(void*, int, int, int);
    int r = ((LoadFn)FN_LUA_LOADSTRING)(L, chunk.c_str());
    if (!r) r = ((PcallFn)FN_LUA_PCALL)(L, 0, 0, 0);
    if (r)
    {
        const char* msg = ((const char*(__cdecl*)(void*, int, size_t*))FN_LUA_TOLSTRING)(L, -1, nullptr);
        Log("skip popup: Lua error %d: %s", r, msg ? msg : "?");
        ((void(__cdecl*)(void*, int))FN_LUA_SETTOP)(L, -2);   // pop the message
    }
}

static void Skip(BYTE* st, int dir)
{
    int count = *(unsigned short*)(st + 0x5A4);
    if (!count) return;
    SequentialWindow(st);
    if (dir < 0)
    {
        int idx = *(unsigned short*)(st + 0x5A6);
        int target = idx ? idx - 1 : count - 1;
        *(unsigned short*)(st + 0x5A6) = (unsigned short)(target - 1);   // the tick advances by one
    }
    if (*(DWORD*)(st + 0x67C))
    {
        ((void(__cdecl*)(DWORD*))FN_STOP_PLAYING)((DWORD*)(st + 0x67C));
        *(DWORD*)(st + 0x67C) = 0;
    }
    ((void(__fastcall*)(void*, void*, int))FN_TIMER_SET)(st + 0x674, nullptr, 0);
    Log("skip %s on station %d", dir > 0 ? "next" : "previous", (int)((st - *(BYTE**)STATION_ARRAY) / STATION_SIZE) + 1);
    if (g_SkipPopup) SkipPopup(dir);
    if (g_SkipMessage)
    {
        RemoveSkipText();   // messages queue up: the previous skip's would hold this one back
        g_SkipMsgStation = st;
        g_SkipMsgDir = dir;
        g_SkipMsgStart = GetTickCount();
    }
}

// ---- 10. no radio ducking while voices are muted -------------------------------------------
// All radio music plays on bus 0x0CC115E9 (under 0x2ED7B401, music 0x10F22BF0). init.bnk's voice buses
// (the Voice slider's RTPC 0xDB1F38CC is on 0x1BEFBF33 / 0x1CB6D34D / 0x2D5CB6E2 / 0x368449FD) duck
// those buses when a line plays, whatever the voice volume. The six duck entries below exist only on
// those voice buses (checked against every bus in init.bnk). A background scan finds them in memory
// (target bus id, duck volume dB, fade out ms, fade in ms; 4-aligned) and, while the Voice volume
// (0x065390E0[2], 0..1) is 0, their duck volume is set to 0 dB; it is restored when it goes up.
struct DuckEntry { DWORD target; float db; int fadeOut, fadeIn; };
static const DuckEntry VOICE_DUCKS[] = {
    {0x0CC115E9, -1.0f, 500, 500},       // 0x1BEFBF33 -> radio
    {0x10F22BF0, -8.0f, 500, 2000},      // 0x1E12100B -> music
    {0x2ED7B401, -96.3f, 200, 200},      // 0x08E027AA -> music + radio (mute)
    {0x2ED7B401, -11.0f, 100, 1000},     // 0x0AA473F8 / 0x290540D6 / 0x28632EF6 / 0x3700C0A0
    {0x2ED7B401, -8.0f, 100, 1000},      // 0x368449FD
    {0x2ED7B401, -4.0f, 100, 1000},      // 0x3B9906D5
};
static const DWORD VOICE_VOLUME = 0x065390E0 + 2 * 4;
struct DuckSpot { DWORD* at; const DuckEntry* e; BYTE after[12]; };   // at -> dB field; after: bytes following the entry (log only)
static std::mutex g_DuckLock;
static std::vector<DuckSpot> g_DuckSpots;
static std::atomic<bool> g_DuckScanning{false};
static DWORD g_DuckScanAt;     // GetTickCount of the last scan start, 0 = none yet
static int g_DuckScans;
static int g_DuckMuted = -1;   // as applied: 1 = duck volumes 0 dB
static HMODULE g_Self;

static int ScanRegion(DWORD* p, DWORD* end, std::vector<DuckSpot>& out)
{
    __try
    {
        for (; p + 4 <= end; p++)
        {
            DWORD v = *p;
            if (v != 0x0CC115E9 && v != 0x10F22BF0 && v != 0x2ED7B401) continue;
            for (const DuckEntry& d : VOICE_DUCKS)
                if (v == d.target && *(float*)(p + 1) == d.db && (int)p[2] == d.fadeOut && (int)p[3] == d.fadeIn)
                {
                    DuckSpot s{p + 1, &d, {}};
                    if (p + 7 <= end) memcpy(s.after, p + 4, 12);
                    out.push_back(s);
                }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 1;
}

static DWORD WINAPI DuckScanThread(LPVOID)
{
    DWORD t0 = GetTickCount();
    std::vector<DuckSpot> found;
    size_t bytes = 0;
    MEMORY_BASIC_INFORMATION mi;
    for (BYTE* a = (BYTE*)0x10000; VirtualQuery(a, &mi, sizeof mi) == sizeof mi; a = (BYTE*)mi.BaseAddress + mi.RegionSize)
    {
        if ((BYTE*)mi.BaseAddress + mi.RegionSize <= a) break;
        bool rw = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                  (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE));
        if (!rw || mi.AllocationBase == (void*)g_Self) continue;   // not this ASI (VOICE_DUCKS itself)
        bytes += mi.RegionSize;
        ScanRegion((DWORD*)mi.BaseAddress, (DWORD*)((BYTE*)mi.BaseAddress + mi.RegionSize), found);
    }
    {
        std::lock_guard<std::mutex> l(g_DuckLock);
        g_DuckSpots = found;
        g_DuckMuted = -1;   // apply again
    }
    Log("duck scan %d: %zu voice duck entr%s in %zu MB, %lu ms", g_DuckScans, found.size(), found.size() == 1 ? "y" : "ies",
        bytes >> 20, GetTickCount() - t0);
    for (auto& s : found)
    {
        const BYTE* b = s.after;
        Log("  0x%08lX: bus 0x%08lX %.1f dB, next %02X%02X%02X%02X %02X%02X%02X%02X %02X%02X%02X%02X", (DWORD)s.at - 4,
            s.at[-1], s.e->db, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11]);
    }
    g_DuckScanning = false;
    return 0;
}

static int SetDuck(const DuckSpot& s, float db)   // 0 if the memory no longer holds the entry
{
    __try
    {
        // only while the whole entry still matches (target before the dB field, both fades after it):
        // scan hits can be temporary bank copies, freed and reused since
        const DuckEntry& e = *s.e;
        float cur = *(volatile float*)s.at;
        if (cur != e.db && cur != 0.0f) return 0;
        if (s.at[-1] != e.target || (int)s.at[1] != e.fadeOut || (int)s.at[2] != e.fadeIn) return 0;
        *(volatile float*)s.at = db;
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void DuckTick()   // game thread, per frame
{
    if (!g_NoVoiceDuck) return;
    // scan 10 s after the first frame, again after 60 s and 180 s while nothing was found
    DWORD now = GetTickCount();
    if (!g_DuckScanAt) g_DuckScanAt = now;
    static const DWORD DELAYS[] = {10000, 60000, 180000};
    bool none;
    { std::lock_guard<std::mutex> l(g_DuckLock); none = g_DuckSpots.empty(); }
    if (none && g_DuckScans < 3 && now - g_DuckScanAt >= DELAYS[g_DuckScans] && !g_DuckScanning)
    {
        g_DuckScanning = true;
        g_DuckScanAt = now;
        g_DuckScans++;
        if (HANDLE h = CreateThread(nullptr, 0, DuckScanThread, nullptr, 0, nullptr)) CloseHandle(h);
        else g_DuckScanning = false;
    }
    int muted = *(float*)VOICE_VOLUME <= 0.001f ? 1 : 0;
    std::lock_guard<std::mutex> l(g_DuckLock);
    if (muted == g_DuckMuted || g_DuckSpots.empty()) return;
    g_DuckMuted = muted;
    int n = 0;
    for (auto& s : g_DuckSpots)
        n += SetDuck(s, muted ? 0.0f : s.e->db);
    Log("voice volume %s: %d voice duck entr%s %s", muted ? "0" : "up", n, n == 1 ? "y" : "ies", muted ? "off (0 dB)" : "restored");
}


static bool Skippable(BYTE* st)   // the Mixtape (not in radio mode) or a user station not in radio mode
{
    if (!st) return false;
    if (st == *(BYTE**)STATION_ARRAY) return g_StationOrder != STATION_RADIO;
    int n = UserSlotOf(st);
    return n && g_Slot[n].mode != STATION_RADIO;
}

// For other plugins: skip on a station the player hears without a vehicle (e.g. a radio on foot).
// Game thread only. Returns 1 if the station is skippable and was skipped, 0 if not (the caller then
// changes the station instead).
extern "C" __declspec(dllexport) int srtt_usertracks_can_skip(void* station)
{
    return Skippable((BYTE*)station) ? 1 : 0;
}

extern "C" __declspec(dllexport) int srtt_usertracks_skip(void* station, int dir)
{
    if (!Skippable((BYTE*)station)) return 0;
    Skip((BYTE*)station, dir > 0 ? 1 : -1);
    return 1;
}

// Now playing, for other plugins: the song a station plays now = its queue item +0x1A4[+0x5A6], if that
// cue is a song (cue table +0x10 == 0; adverts / DJ have other types; the Mixtape's radio mode keeps
// +0x5A6 on the playlist song, 0xFFFF during an advert). "ARTIST - TITLE" as TrackLabel makes it, ""
// when no song plays. Game thread only; the text stays valid until the next call.
// Stations nobody hears keep stepping their queue (FUN_0055EAC0 steps with FUN_0055C820 when the item
// timer runs out; tuning in plays queue[+0x5A6] with a seek), so the queue item is what's on air, heard
// or not. +0x67C (playing now) doesn't count: it is 0 for an unheard station and in the paused wheel.
static int NowPlayingCue(BYTE* st)
{
    __try
    {
        if (!st || !g_CueTable) return -1;
        unsigned idx = *(unsigned short*)(st + 0x5A6);
        if (idx >= *(unsigned short*)(st + 0x5A4)) return -1;
        int cue = *(short*)(st + 0x1A4 + 2 * idx);
        if (cue < 0 || *(BYTE*)(g_CueTable + 20 * cue + 0x10) != 0) return -1;
        return cue;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

extern "C" __declspec(dllexport) const char* srtt_usertracks_now_playing(void* station)
{
    static std::string s_text;
    int cue = NowPlayingCue((BYTE*)station);
    s_text = cue < 0 ? "" : TrackLabel(cue);
    return s_text.c_str();
}

static int g_HoldDir;          // +1 next / -1 previous while a press is held back
static DWORD g_HoldAction, g_HoldStart;
static bool g_HoldFired;

static void __cdecl RadioKeys()
{
    ((void(__cdecl*)())FN_RADIO_KEYS)();
    ApplyPendingStations();
    DuckTick();
    SkipMessageTick();
    if (g_AdCount && GetTickCount() - g_AdCheck > 10000)
    {
        // radio mode stations wait for the first advert the story allows
        g_AdCheck = GetTickCount();
        bool waiting = false;
        for (int n = 1; n <= STATIONS; n++) waiting |= g_Slot[n].active && g_Slot[n].mode == STATION_RADIO && !g_Slot[n].ads;
        if (waiting && AnyAdvertAllowed()) g_StationsDirty = true;
    }
    BYTE* player = ((BYTE*(__cdecl*)())FN_PLAYER)();
    if (!player) return;
    BYTE* st = UserStationOfPlayer();
    if (!Skippable(st)) st = nullptr;
    UpdateIcons();
    BYTE& bits = *(BYTE*)RADIO_KEY_BITS;
    DWORD mode = *(DWORD*)(player + 0x2070);
    DWORD prevAction = (mode & 4) ? 0x2C : 0x17, nextAction = (mode & 4) ? 0x2B : 0x18;
    if (g_HoldDir)
    {
        bits &= ~6;                                    // no station change while deciding
        bool held = ((char(__cdecl*)(DWORD, void*))FN_ACTION_HELD)(g_HoldAction, nullptr) != 0;
        if (!held)
        {
            if (!g_HoldFired) bits |= g_HoldDir > 0 ? 4 : 2;   // a tap: change the station now
            g_HoldDir = 0;
        }
        else if (!g_HoldFired && GetTickCount() - g_HoldStart >= g_SkipHoldMs)
        {
            if (st) Skip(st, g_HoldDir);
            g_HoldFired = true;
        }
        return;
    }
    if ((bits & 6) && st && (mode & 6))
    {
        g_HoldDir = (bits & 4) ? 1 : -1;
        g_HoldAction = g_HoldDir > 0 ? nextAction : prevAction;
        g_HoldStart = GetTickCount();
        g_HoldFired = false;
        bits &= ~6;
    }
}

// ---- 8. newscasts: radio mode only ---------------------------------------------------------------------
// A newsbreak (one per finished story mission, switch value at 0x047CD6E8) is played by the station
// tick FUN_0055EAC0 on whichever station the player's vehicle plays, once FUN_0055DF20(station) says
// the player hears that station. That call (0x0055EE28) is redirected: on the Mixtape and on user
// stations not in radio mode the answer is "no", so the newsbreak stays pending until the player
// listens to a radio-mode user station or a game station.
static char __cdecl NewsGate(BYTE* st)
{
    DWORD arr = *(DWORD*)STATION_ARRAY;
    bool held = arr && st == (BYTE*)arr && g_StationOrder != STATION_RADIO;   // My Radio (Mixtape)
    if (int n = UserSlotOf(st)) held |= g_Slot[n].mode != STATION_RADIO;
    char hears = ((char(__cdecl*)(BYTE*))FN_NEWS_GATE)(st);
    static DWORD loggedNews;
    static bool loggedHeld;
    DWORD pending = *(DWORD*)NEWSBREAK_PENDING;
    if (hears && (pending != loggedNews || held != loggedHeld))
    {
        loggedNews = pending;
        loggedHeld = held;
        Log("newsbreak 0x%08lX %s on station %d", pending, held ? "held back (not radio mode)" : "plays",
            arr ? (int)((st - (BYTE*)arr) / STATION_SIZE) + 1 : 0);
    }
    return held ? 0 : hears;
}

// ---- 9. the Mixtape in radio mode -------------------------------------------------------------------------
// The Mixtape (station 0, flag 8) plays its queue +0x1A4 as is, and that queue IS the playlist the
// phone edits and the game saves, so it is left alone. Instead the station tick's queue calls are
// redirected (all in FUN_0055EAC0, all cdecl (station) -> cue entry): FUN_0055C820 next (0x0055ECB9,
// 0x0055EE58, 0x0055EE77), FUN_0055C7E0 peek (0x0055ECC1, 0x0055EEEC), FUN_0055C7A0 current
// (0x0055EDB0). In radio mode they serve a separate queue: the playlist shuffled, with adverts in the
// RADIO_PATTERN. +0x5A6 is kept at the current song's playlist index (0xFFFF during an advert), so
// tuning in (which reads +0x1A4[+0x5A6] directly) resumes the song. A mission's forced song
// (FUN_0055C710 writes it into the playlist slot after +0x5A6) shows up as a one-entry change and is
// played next.
static const DWORD FN_QUEUE_NEXT = 0x0055C820, FN_QUEUE_PEEK = 0x0055C7E0, FN_QUEUE_CUR = 0x0055C7A0;
static const DWORD CALL_QUEUE_NEXT[] = {0x0055ECB9, 0x0055EE58, 0x0055EE77};
static const DWORD CALL_QUEUE_PEEK[] = {0x0055ECC1, 0x0055EEEC};
static const DWORD CALL_QUEUE_CUR = 0x0055EDB0;

struct MixQueue
{
    std::vector<short> items;      // cue indexes: songs and adverts
    std::vector<char> isAd;
    size_t pos = SIZE_MAX;         // current item, SIZE_MAX = none yet
    std::vector<short> playlist;   // the playlist (+0x1A4) the queue was made from
    size_t pattern = 0;            // RADIO_PATTERN position, carried across rebuilds
    std::vector<char> adPlayed;
    short last = -1;               // last song of the previous round (not first in the next)
};
static MixQueue g_Mix;
static std::mt19937 g_Rng(GetTickCount());

static bool MixRadio(BYTE* st)
{
    return st && st == *(BYTE**)STATION_ARRAY && g_StationOrder == STATION_RADIO && g_CueTable && *(unsigned short*)(st + 0x5A4);
}

static std::vector<short> MixPlaylist(BYTE* st)
{
    int n = std::min<int>(*(unsigned short*)(st + 0x5A4), 0x200);
    return std::vector<short>((short*)(st + 0x1A4), (short*)(st + 0x1A4) + n);
}

static short MixAdvert()   // a random allowed advert, each once per round; -1 = none allowed
{
    if (!g_AdCount) return -1;
    if (g_Mix.adPlayed.size() != (size_t)g_AdCount) g_Mix.adPlayed.assign(g_AdCount, 0);
    for (int round = 0; round < 2; round++)
    {
        int start = (int)(g_Rng() % g_AdCount);
        for (int k = 0; k < g_AdCount; k++)
        {
            int i = (start + k) % g_AdCount;
            short cue = g_AdList[i];
            if (g_Mix.adPlayed[i] || cue < 0 || !((char(__cdecl*)(int))FN_COMMERCIAL_ON)(cue)) continue;
            g_Mix.adPlayed[i] = 1;
            return cue;
        }
        std::fill(g_Mix.adPlayed.begin(), g_Mix.adPlayed.end(), 0);
    }
    return -1;
}

static void MixBuild(BYTE* st)
{
    g_Mix.playlist = MixPlaylist(st);
    std::vector<short> songs;
    for (short c : g_Mix.playlist)
        if (c >= 0 && *(BYTE*)(g_CueTable + 20 * c + 0x10) == 0) songs.push_back(c);   // type 0 = song
    std::shuffle(songs.begin(), songs.end(), g_Rng);
    if (songs.size() > 1 && songs[0] == g_Mix.last) std::swap(songs[0], songs[1 + g_Rng() % (songs.size() - 1)]);
    g_Mix.items.clear();
    g_Mix.isAd.clear();
    for (size_t s = 0; s < songs.size();)
    {
        int entry = RADIO_PATTERN[g_Mix.pattern];
        g_Mix.pattern = (g_Mix.pattern + 1) % _countof(RADIO_PATTERN);
        short cue = entry == 1 ? MixAdvert() : songs[s++];
        if (cue < 0) continue;
        g_Mix.items.push_back(cue);
        g_Mix.isAd.push_back(entry == 1);
    }
    if (!songs.empty()) g_Mix.last = songs.back();
    g_Mix.pos = SIZE_MAX;
}

static void MixSync(BYTE* st, bool current)   // the playlist changed under us?
{
    std::vector<short> now = MixPlaylist(st);
    if (now == g_Mix.playlist) return;
    int diffs = 0, at = -1;
    if (now.size() == g_Mix.playlist.size())
        for (size_t i = 0; i < now.size(); i++)
            if (now[i] != g_Mix.playlist[i]) { diffs++; at = (int)i; }
    if (diffs == 1 && g_Mix.pos != SIZE_MAX)
    {
        // a forced song: play it next (or now, when asked for the current item)
        size_t where = current ? g_Mix.pos : g_Mix.pos + 1;
        g_Mix.items.insert(g_Mix.items.begin() + std::min(where, g_Mix.items.size()), now[at]);
        g_Mix.isAd.insert(g_Mix.isAd.begin() + std::min(where, g_Mix.isAd.size()), 0);
        g_Mix.playlist = now;
        Log("Mixtape radio: forced track (cue %d) queued", now[at]);
        return;
    }
    size_t keep = g_Mix.pos;
    MixBuild(st);   // playlist edited: a new round, starting with the next item
    g_Mix.pos = keep == SIZE_MAX || g_Mix.items.empty() ? SIZE_MAX : 0;
    if (g_Mix.pos == 0) { g_Mix.items.insert(g_Mix.items.begin(), -1); g_Mix.isAd.insert(g_Mix.isAd.begin(), 0); }   // placeholder for the playing item
}

static void* MixEntry(size_t i)   // cue table entry of queue item i, nullptr = none
{
    if (i >= g_Mix.items.size() || g_Mix.items[i] < 0) return nullptr;
    return (void*)(g_CueTable + 20 * g_Mix.items[i]);
}

static void MixSetIndex(BYTE* st)   // +0x5A6 = the current song's playlist index (0xFFFF: advert / none)
{
    unsigned short idx = 0xFFFF;
    if (g_Mix.pos < g_Mix.items.size() && !g_Mix.isAd[g_Mix.pos])
        for (size_t k = 0; k < g_Mix.playlist.size(); k++)
            if (g_Mix.playlist[k] == g_Mix.items[g_Mix.pos]) { idx = (unsigned short)k; break; }
    *(unsigned short*)(st + 0x5A6) = idx;
}

static void* __cdecl QueueNext(BYTE* st)
{
    if (!MixRadio(st))
    {
        SequentialWindow(st);
        return ((void*(__cdecl*)(BYTE*))FN_QUEUE_NEXT)(st);
    }
    MixSync(st, false);
    size_t next = g_Mix.pos == SIZE_MAX ? 0 : g_Mix.pos + 1;
    if (next >= g_Mix.items.size()) { MixBuild(st); next = 0; }
    if (next >= g_Mix.items.size()) return ((void*(__cdecl*)(BYTE*))FN_QUEUE_NEXT)(st);   // no songs: the game's way
    g_Mix.pos = next;
    MixSetIndex(st);
    return MixEntry(next);
}

static void* __cdecl QueuePeek(BYTE* st)
{
    if (!MixRadio(st)) return ((void*(__cdecl*)(BYTE*))FN_QUEUE_PEEK)(st);
    MixSync(st, false);
    return g_Mix.pos == SIZE_MAX ? MixEntry(0) : MixEntry(g_Mix.pos + 1);
}

static void* __cdecl QueueCurrent(BYTE* st)
{
    if (!MixRadio(st)) return ((void*(__cdecl*)(BYTE*))FN_QUEUE_CUR)(st);
    MixSync(st, true);
    if (g_Mix.pos == SIZE_MAX || !MixEntry(g_Mix.pos)) return QueueNext(st);
    return MixEntry(g_Mix.pos);
}

// ---- 7. Gameplay menu row --------------------------------------------------------------------------------
// Row values (1-based, as the Lua sends them): 1 SEQUENTIAL, 2 SHUFFLE, 3 RADIO
static int ModeOfRow(int v) { return v == 1 ? STATION_SEQUENTIAL : v == 3 ? STATION_RADIO : STATION_SHUFFLE; }
static int RowOfMode(int m) { return m == STATION_SEQUENTIAL ? 1 : m == STATION_RADIO ? 3 : 2; }

static int __cdecl OptionUpdate(void* L)
{
    int n = ((int(__cdecl*)(void*))FN_LUA_GETTOP)(L);
    if (n >= 4)
    {
        typedef double(__cdecl * ToNumber)(void*, int);
        int menu = (int)((ToNumber)FN_LUA_TONUMBER)(L, 1);
        int row = (int)((ToNumber)FN_LUA_TONUMBER)(L, 2);
        if (menu == GAMEPLAY_MENU && row == ORDER_ROW)
        {
            int order = ModeOfRow((int)((ToNumber)FN_LUA_TONUMBER)(L, 4));
            if (order != g_StationOrder)
            {
                static const wchar_t* INI_VALUE[] = {L"shuffle", L"sequential", L"radio"};
                g_StationOrder = order;
                WritePrivateProfileStringW(L"UserTracks", L"StationOrder", INI_VALUE[order],
                                           (std::wstring(g_Dir) + L"UserTrackPlayer.ini").c_str());
                g_StationsDirty = true;
                Log("Gameplay menu: user stations %s", Narrow(INI_VALUE[order]).c_str());
            }
            return 0;
        }
    }
    return ((int(__cdecl*)(void*))FN_OPTION_UPDATE)(L);
}

static char __cdecl OptionsResponder(int p1, int p2, int p3)
{
    char r = ((char(__cdecl*)(int, int, int))FN_OPTIONS_RESP)(p1, p2, p3);
    if (((int(__fastcall*)(int))FN_VARIANT_INT)(p2) != ORDER_REQUEST) return r;   // mode 99 only comes from our Lua
    void* resp = ((void*(__cdecl*)(DWORD))FN_RESPONDER_GET)(OPTIONS_RESP_HANDLE);
    if (!resp) return r;
    SetInt(resp, 0, RowOfMode(g_StationOrder) - 1);   // 0-based row value
    ((void(__fastcall*)(void*))FN_COMMIT_ROW)(resp);
    return r;
}

// ---- 4. stream manager --------------------------------------------------------------------------------
struct Handle
{
    VirtualWem* wem;
    LONG refs;
    int sound;
    bool preview;
};
static std::mutex g_IoLock;
static std::set<Handle*> g_Handles;
static std::unordered_map<uint32_t, int> g_MediaSlot;   // media id -> sound (+ SOUNDS for previews)
struct Request { Handle* h; DWORD* info; };
static std::deque<Request> g_Queue;
static HANDLE g_QueueEvent;

static uint32_t Fnv(const char* s);
static int g_SongOfSound[SOUNDS];          // sound -> slot of the song that has it (g_IoLock)
static DWORD g_SoundUse[SOUNDS];           // when it was last given out (counter, 0 = never)
static uint32_t g_SoundHash[SOUNDS];       // the sound's switch value
static int g_SoundOfSong[SLOTS];           // slot -> sound, -1 = none

// ---- 11. sounds for songs -------------------------------------------------------------------------------
// A starting song keeps the sound it still has, else gets the one given out longest ago that has no open
// stream. Each station plays one song at a time, so SOUNDS are far more than can be in use.
static const DWORD FN_PLAY_ITEM = 0x0055E7D0;   // cdecl (station, cue, next cue, seek ms, &playing id) -> ms
static const DWORD CALL_PLAY_ITEM[] = {0x0055ECFE, 0x0055EEFA};
static const DWORD PREVIEW_IMM = 0x0083D8EA, FN_PREVIEW = 0x0083D6F0;   // Lua playlist_play_track(cue)

static int BorrowSound(int slot)
{
    static DWORD counter;
    std::lock_guard<std::mutex> l(g_IoLock);
    int s = g_SoundOfSong[slot];
    if (s < 0)
    {
        bool open[SOUNDS] = {};
        for (Handle* h : g_Handles) open[h->sound] = true;
        for (int i = 0; i < SOUNDS; i++)
            if (!open[i] && (s < 0 || g_SoundUse[i] < g_SoundUse[s])) s = i;
        if (s < 0) return -1;
        if (g_SongOfSound[s] >= 0) g_SoundOfSong[g_SongOfSound[s]] = -1;
        g_SongOfSound[s] = slot;
        g_SoundOfSong[slot] = s;
    }
    g_SoundUse[s] = ++counter;
    return s;
}

// the cue holds the hash of the song's sound while the game starts it
struct CueHash
{
    DWORD* entry = nullptr;
    DWORD own = 0;
    CueHash(DWORD* cue)
    {
        if (!cue || !g_CueTable || (DWORD)cue < g_CueTable) return;
        int slot = SlotOfCue(((DWORD)cue - g_CueTable) / 20);
        int s = slot >= 0 ? BorrowSound(slot) : -1;
        if (s < 0) return;
        entry = cue; own = *cue;
        *cue = g_SoundHash[s];
    }
    ~CueHash() { if (entry) *entry = own; }
};

static int __cdecl PlayItem(BYTE* st, DWORD* cue, void* next, DWORD seek, DWORD* playing)
{
    CueHash h(cue);
    return ((int(__cdecl*)(BYTE*, DWORD*, void*, DWORD, DWORD*))FN_PLAY_ITEM)(st, cue, next, seek, playing);
}

static int __cdecl PlayPreview(void* L)
{
    int cue = ((int(__cdecl*)(void*))FN_LUA_GETTOP)(L) >= 1 ? (int)((double(__cdecl*)(void*, int))FN_LUA_TONUMBER)(L, 1) : -1;
    CueHash h(cue >= 0 && g_CueTable && SlotOfCue(cue) >= 0 ? (DWORD*)(g_CueTable + 20 * cue) : nullptr);
    return ((int(__cdecl*)(void*))FN_PREVIEW)(L);
}

static uint32_t Fnv(const char* s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) { h *= 16777619u; h ^= (uint8_t)tolower((unsigned char)*s); }
    return h;
}

static void Release(Handle* h)
{
    if (InterlockedDecrement(&h->refs) == 0) { delete h->wem; delete h; }
}

static bool Ours(DWORD* desc, Handle** out)
{
    Handle* h = (Handle*)desc[5];
    std::lock_guard<std::mutex> l(g_IoLock);
    if (!g_Handles.count(h)) return false;
    *out = h;
    return true;
}

static DWORD WINAPI IoThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;)
    {
        WaitForSingleObject(g_QueueEvent, INFINITE);
        for (;;)
        {
            Request r;
            {
                std::lock_guard<std::mutex> l(g_IoLock);
                if (g_Queue.empty()) break;
                r = g_Queue.front(); g_Queue.pop_front();
            }
            // AkAsyncIOTransferInfo: u64 position, u32 buffer size, u32 requested size, pBuffer, pCallback, pCookie
            uint64_t pos = (uint64_t)r.info[1] << 32 | r.info[0];
            r.h->wem->ReadAt(pos, (uint8_t*)r.info[4], r.info[3]);
            typedef void(__cdecl * Callback)(DWORD*, int);
            ((Callback)r.info[5])(r.info, 1);   // AK_Success
            Release(r.h);
        }
    }
}

static int __fastcall OpenById(void* self, void*, DWORD id, DWORD mode, void* flags, bool* sync, DWORD* desc)
{
    auto it = g_MediaSlot.find(id);
    if (it == g_MediaSlot.end() || !desc)
        return ((int(__fastcall*)(void*, void*, DWORD, DWORD, void*, bool*, DWORD*))g_PrevOpen)(self, nullptr, id, mode, flags, sync, desc);
    int sound = it->second % SOUNDS, slot;
    bool preview = it->second >= SOUNDS;
    {
        std::lock_guard<std::mutex> l(g_IoLock);
        slot = g_SongOfSound[sound];
    }
    VirtualWem* wem;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        int t = g_LibraryDone && slot >= 0 ? g_TrackOfSlot[slot] : -1;
        wem = new VirtualWem(t >= 0 ? &g_Tracks[t].info : nullptr, preview, g_Serve);
    }
    Handle* h = new Handle{wem, 1, sound, preview};
    {
        std::lock_guard<std::mutex> l(g_IoLock);
        g_Handles.insert(h);
    }
    uint64_t size = wem->Size();
    desc[0] = (DWORD)size; desc[1] = (DWORD)(size >> 32);   // AkFileDesc: i64 size, sector, custom size,
    desc[2] = 0; desc[3] = 0; desc[4] = 0;                   // custom param, handle, device id
    desc[5] = (DWORD)h;
    desc[6] = *(DWORD*)((BYTE*)self + DEVICE_ID_OFFSET);
    if (sync) *sync = true;
    Log("open slot %d (sound %d): %s", slot, sound, wem->Describe().c_str());
    return 1;   // AK_Success
}

static int __fastcall Close(void* self, void*, DWORD* desc)
{
    Handle* h;
    if (!desc || !Ours(desc, &h)) return ((int(__fastcall*)(void*, void*, DWORD*))g_PrevClose)(self, nullptr, desc);
    {
        std::lock_guard<std::mutex> l(g_IoLock);
        g_Handles.erase(h);
    }
    Release(h);
    return 1;
}

static int __fastcall Read(void* self, void*, DWORD* desc, void* heuristics, DWORD* info)
{
    Handle* h;
    if (!desc || !Ours(desc, &h)) return ((int(__fastcall*)(void*, void*, DWORD*, void*, DWORD*))g_PrevRead)(self, nullptr, desc, heuristics, info);
    InterlockedIncrement(&h->refs);
    {
        std::lock_guard<std::mutex> l(g_IoLock);
        g_Queue.push_back({h, info});
    }
    SetEvent(g_QueueEvent);
    return 1;
}

static void __fastcall Cancel(void* self, void*, DWORD* desc, DWORD* info, bool* cancelAll)
{
    Handle* h;
    if (!desc || !Ours(desc, &h))
    {
        ((void(__fastcall*)(void*, void*, DWORD*, DWORD*, bool*))g_PrevCancel)(self, nullptr, desc, info, cancelAll);
        return;
    }
    if (cancelAll) *cancelAll = false;   // our transfers complete quickly; the callback still comes
}

// ---- install ------------------------------------------------------------------------------------------
static bool Patch(DWORD addr, DWORD expect, DWORD value, const char* what)
{
    if (*(DWORD*)addr != expect)
    {
        Log("  %s: 0x%08lX holds 0x%08lX, expected 0x%08lX -- unknown build, not patched", what, addr, *(DWORD*)addr, expect);
        return false;
    }
    DWORD old;
    VirtualProtect((void*)addr, 4, PAGE_EXECUTE_READWRITE, &old);
    *(DWORD*)addr = value;
    VirtualProtect((void*)addr, 4, old, &old);
    return true;
}

static void Install(HMODULE mod)
{
    g_Self = mod;
    GetModuleFileNameW(mod, g_Dir, MAX_PATH);
    if (wchar_t* s = wcsrchr(g_Dir, L'\\')) s[1] = 0;
    _wremove((std::wstring(g_Dir) + L"UserTrackPlayer.log").c_str());
    Log("UserTrackPlayer " USERTRACKPLAYER_VERSION ": %d slots, %d sounds", SLOTS, SOUNDS);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* base = wcsrchr(exe, L'\\');
    wcscpy(g_GameDir, exe);
    if (wchar_t* s = wcsrchr(g_GameDir, L'\\')) s[1] = 0;
    if (_wcsicmp(base ? base + 1 : exe, L"SaintsRowTheThird_DX11.exe") != 0)
    {
        Log("  not SaintsRowTheThird_DX11.exe: nothing patched");
        return;
    }
    LoadConfig();
    std::fill(std::begin(g_SoundOfSong), std::end(g_SoundOfSong), -1);
    for (int s = 0; s < SOUNDS; s++)
    {
        char n[64];
        sprintf(n, "srtt_usertrack_media_%03d", s);         g_MediaSlot[Fnv(n)] = s;
        sprintf(n, "srtt_usertrack_previewmedia_%03d", s);  g_MediaSlot[Fnv(n)] = SOUNDS + s;
        sprintf(n, "srtt_usertrack_%03d", s);               g_SoundHash[s] = Fnv(n);
        g_SongOfSound[s] = -1;
    }
    // check everything first, then patch all or nothing
    auto isCall = [](DWORD site, DWORD fn) { return *(BYTE*)site == 0xE8 && *(DWORD*)(site + 1) == fn - (site + 5); };
    bool queueCalls = isCall(CALL_QUEUE_CUR, FN_QUEUE_CUR);
    for (DWORD c : CALL_QUEUE_NEXT) queueCalls &= isCall(c, FN_QUEUE_NEXT);
    for (DWORD c : CALL_QUEUE_PEEK) queueCalls &= isCall(c, FN_QUEUE_PEEK);
    bool playCalls = *(DWORD*)PREVIEW_IMM == FN_PREVIEW;
    for (DWORD c : CALL_PLAY_ITEM) playCalls &= isCall(c, FN_PLAY_ITEM);
    // stream manager slots: the game's functions or another mod's hook (chained); code either way
    auto isCode = [](DWORD a) {
        MEMORY_BASIC_INFORMATION mbi;
        return a && VirtualQuery((void*)a, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT
            && (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
    };
    g_PrevOpen = *(DWORD*)VT_OPEN_ID; g_PrevClose = *(DWORD*)VT_CLOSE;
    g_PrevRead = *(DWORD*)VT_READ; g_PrevCancel = *(DWORD*)VT_CANCEL;
    bool slots = isCode(g_PrevOpen) && isCode(g_PrevClose) && isCode(g_PrevRead) && isCode(g_PrevCancel);
    // string lookup: the game's prologue, or another mod's inline hook (safetyhook chains onto a JMP)
    bool stringFind = !memcmp((void*)FN_STRING_FIND, "\x51\x55\x8B\x6C\x24\x0C", 6) || *(BYTE*)FN_STRING_FIND == 0xE9;
    struct { const char* what; bool ok; } checks[] = {
        {"radio queue calls", queueCalls},
        {"track start calls", playCalls},
        {"radio init call 0x0055E048", *(BYTE*)CALL_EVENTS == 0xE8 && *(DWORD*)(CALL_EVENTS + 1) == FN_EVENTS - (CALL_EVENTS + 5)},
        {"Mixtape responder 0x0083D6DC", *(DWORD*)RESPONDER_IMM == FN_RESPONDER},
        {"radio grid responder 0x0083BEEB", *(DWORD*)GRID_RESPONDER_IMM == FN_GRID_RESPONDER},
        {"stream manager slots", slots},
        {"cue limit 0x0055B630", *(BYTE*)(CUE_LIMIT_IMM - 1) == 0xB8},
        {"radio keys call 0x005B5EF8", *(BYTE*)CALL_RADIO_KEYS == 0xE8 && *(DWORD*)(CALL_RADIO_KEYS + 1) == FN_RADIO_KEYS - (CALL_RADIO_KEYS + 5)},
        {"string lookup 0x00848960", stringFind},
        {"pause_menu_update_option 0x007E0984", *(DWORD*)OPTION_FN_IMM == FN_OPTION_UPDATE},
        {"pause_menu_options 0x007E007B", *(DWORD*)OPTIONS_RESP_IMM == FN_OPTIONS_RESP},
        {"news gate call 0x0055EE28", *(BYTE*)CALL_NEWS_GATE == 0xE8 && *(DWORD*)(CALL_NEWS_GATE + 1) == FN_NEWS_GATE - (CALL_NEWS_GATE + 5)},
    };
    for (auto& c : checks)
        if (!c.ok) Log("  check failed: %s", c.what);
    Log("  stream manager slots: %s", g_PrevOpen == ORIG_OPEN_ID ? "vanilla" : "another mod's hooks, chained");
    bool ok = queueCalls && playCalls && *(BYTE*)CALL_EVENTS == 0xE8 && *(DWORD*)(CALL_EVENTS + 1) == FN_EVENTS - (CALL_EVENTS + 5)
           && *(DWORD*)RESPONDER_IMM == FN_RESPONDER && *(DWORD*)GRID_RESPONDER_IMM == FN_GRID_RESPONDER && slots && *(BYTE*)(CUE_LIMIT_IMM - 1) == 0xB8
           && *(BYTE*)CALL_RADIO_KEYS == 0xE8 && *(DWORD*)(CALL_RADIO_KEYS + 1) == FN_RADIO_KEYS - (CALL_RADIO_KEYS + 5)
           && stringFind
           && *(DWORD*)OPTION_FN_IMM == FN_OPTION_UPDATE && *(DWORD*)OPTIONS_RESP_IMM == FN_OPTIONS_RESP
           && *(BYTE*)CALL_NEWS_GATE == 0xE8 && *(DWORD*)(CALL_NEWS_GATE + 1) == FN_NEWS_GATE - (CALL_NEWS_GATE + 5);
    if (!ok)
    {
        Log("  game code differs from the expected build (or another mod patched it): nothing patched");
        return;
    }
    g_QueueEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CreateThread(nullptr, 0, IoThread, nullptr, 0, nullptr);
    Patch(CALL_EVENTS + 1, FN_EVENTS - (CALL_EVENTS + 5), (DWORD)RadioInitTail - (CALL_EVENTS + 5), "radio init");
    Patch(RESPONDER_IMM, FN_RESPONDER, (DWORD)Responder, "Mixtape responder");
    Patch(GRID_RESPONDER_IMM, FN_GRID_RESPONDER, (DWORD)GridResponder, "radio grid responder");
    Patch(VT_OPEN_ID, g_PrevOpen, (DWORD)OpenById, "stream Open");
    Patch(VT_CLOSE, g_PrevClose, (DWORD)Close, "stream Close");
    Patch(VT_READ, g_PrevRead, (DWORD)Read, "stream Read");
    Patch(VT_CANCEL, g_PrevCancel, (DWORD)Cancel, "stream Cancel");
    Patch(CALL_RADIO_KEYS + 1, FN_RADIO_KEYS - (CALL_RADIO_KEYS + 5), (DWORD)RadioKeys - (CALL_RADIO_KEYS + 5), "radio keys");
    Patch(OPTION_FN_IMM, FN_OPTION_UPDATE, (DWORD)OptionUpdate, "pause_menu_update_option");
    Patch(OPTIONS_RESP_IMM, FN_OPTIONS_RESP, (DWORD)OptionsResponder, "pause_menu_options responder");
    Patch(CALL_NEWS_GATE + 1, FN_NEWS_GATE - (CALL_NEWS_GATE + 5), (DWORD)NewsGate - (CALL_NEWS_GATE + 5), "newsbreak station check");
    auto callTo = [](DWORD site, DWORD fn, void* to, const char* what) { Patch(site + 1, fn - (site + 5), (DWORD)to - (site + 5), what); };
    for (DWORD c : CALL_QUEUE_NEXT) callTo(c, FN_QUEUE_NEXT, (void*)QueueNext, "station queue next");
    for (DWORD c : CALL_QUEUE_PEEK) callTo(c, FN_QUEUE_PEEK, (void*)QueuePeek, "station queue peek");
    callTo(CALL_QUEUE_CUR, FN_QUEUE_CUR, (void*)QueueCurrent, "station queue current");
    for (DWORD c : CALL_PLAY_ITEM) callTo(c, FN_PLAY_ITEM, (void*)PlayItem, "track start");
    Patch(PREVIEW_IMM, FN_PREVIEW, (DWORD)PlayPreview, "playlist_play_track");
    for (int n = 1; n <= STATIONS; n++)
    {
        char key[48];
        sprintf(key, "SRTT_USERSTATION_%d", n);       g_TextSlot[StringHash(key)] = n;
        sprintf(key, "SRTT_USERSTATION_%d_GENRE", n); g_TextSlot[StringHash(key)] = -n;
    }
    g_StringHook = safetyhook::create_inline((void*)FN_STRING_FIND, (void*)StringFind);
    Log("  string lookup hook %s; skip hold %lu ms", g_StringHook ? "in place" : "FAILED", g_SkipHoldMs);
    if (g_StationIcons) D3DHookInstall(Log);
    Log("  patched: radio init call 0x%08lX, Mixtape responder 0x%08lX, stream manager vtables",
        CALL_EVENTS, RESPONDER_IMM);
    if (isCall(CALL_RADIO_INIT, FN_RADIO_INIT))
        Patch(CALL_RADIO_INIT + 1, FN_RADIO_INIT - (CALL_RADIO_INIT + 5), (DWORD)RadioInit - (CALL_RADIO_INIT + 5), "radio init caller");
    else
        Log("  radio init caller 0x%08lX not as expected: not asking for more radio cues", CALL_RADIO_INIT);
    bool offCalls = isCall(CALL_OFF_SAVE, FN_OFF_SAVE) && isCall(CALL_OFF_LOAD, FN_OFF_LOAD) && isCall(CALL_RADIO_RESET, FN_RADIO_RESET);
    for (DWORD c : CALL_SWITCH) offCalls &= isCall(c, FN_SWITCH);
    if (offCalls)
    {
        g_OffKnown = GetFileAttributesW(g_OffPath.c_str()) != INVALID_FILE_ATTRIBUTES;
        for (auto& d : ReadFolderList(g_OffPath)) g_OffDirs.push_back(LowerCase(d));
        g_OffOwn = true;
        callTo(CALL_OFF_SAVE, FN_OFF_SAVE, (void*)OffSave, "switched-off stations, save");
        callTo(CALL_OFF_LOAD, FN_OFF_LOAD, (void*)OffLoad, "switched-off stations, load");
        callTo(CALL_RADIO_RESET, FN_RADIO_RESET, (void*)RadioReset, "radio reset");
        for (DWORD c : CALL_SWITCH) callTo(c, FN_SWITCH, (void*)SwitchStation, "station switch");
        Log("  switched-off stations: %s (%zu)", g_OffKnown ? "own list" : "no own list yet, taken over from the first save", g_OffDirs.size());
    }
    else Log("  switched-off stations: game code not as expected, they stay in the save (16 at most)");
    if (isCall(CALL_LIST_SAVE, FN_LIST_SAVE) && isCall(CALL_LIST_LOAD, FN_LIST_LOAD))
    {
        callTo(CALL_LIST_SAVE, FN_LIST_SAVE, (void*)ListSave, "playlist, save");
        callTo(CALL_LIST_LOAD, FN_LIST_LOAD, (void*)ListLoad, "playlist, load");
    }
    else Log("  playlist: game code not as expected, other radio mods can mix up saved playlists");
    StartScan(false);
}

BOOL WINAPI DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(mod);
        Install(mod);
    }
    return TRUE;
}
