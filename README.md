# SRTT User Track Player

Your own music in **Saints Row: The Third** (Steam or GOG, DX10/DX11 mode),
like the user tracks in the GTA games. Your tracks show up in the phone's
Mixtape, and folders can become radio stations of their own.

- Plays MP3, M4A/AAC, WMA, FLAC, WAV and Ogg Vorbis. Nothing has to be
  converted.
- The tracks run through the game's own radio, so volume, pausing and the
  Mixtape playlist work as with the game's tracks.
- Up to 100 custom radio stations with their own name, genre and icon.
- Plays in order, shuffled, or as radio with the game's adverts and newscasts.
- Skip to the next or previous track by holding the radio key.
- No game file is changed.

## Requirements

- Saints Row: The Third (the original, not Remastered), Steam or GOG version,
  started in **DX10/DX11 mode** (`SaintsRowTheThird_DX11.exe`). In DX9 mode
  the plugin does nothing.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
  (`dinput8.dll` in the game folder).
- [SRTT Packfile Loader](https://github.com/MadeOfPuddin/SRTT-PackfileLoader)
  1.0.2 or newer. It loads `mods\UserTrackPlayer.vpp_pc`.
- [SRTT Limit Adjuster](https://github.com/MadeOfPuddin/SRTT-LimitAdjuster)
  1.0.1 or newer. It makes room for the tracks and the station icons. Without
  it, the Packfile Loader leaves the mod out.

## Installation

1. Install the Ultimate ASI Loader, the Packfile Loader and the Limit Adjuster
   (see their pages).
2. Copy everything inside `game_folder\` from this download into the game
   folder: `UserTrackPlayer.asi` and `mods\UserTrackPlayer.vpp_pc`.
3. Start the game once. This creates the music folders and
   `UserTrackPlayer.ini`.

`UserTrackPlayer.asi` can also be in the ASI loader's `scripts\` or `plugins\`
folder. Its ini and log are written next to it, its lists into a folder named
`UserTrackPlayer` there. The `.vpp_pc` always
goes into `<game>\mods\`.

**Updating the mod:** copy in both of its files again. The menus don't work right
when the two are from different versions. Keep the ini and the lists: the first
start moves lists of an older version into the `UserTrackPlayer` folder. As
always, no game file is changed.

## Adding music

Put music files into one of these folders:

- `<game>\usertracks`
- `Documents\Saints Row The Third\User Music`

Subfolders are included, and so are shortcuts to files or folders, so your
music can stay where it is. The `Folders` line in the ini can name other
folders.

The tracks are in the phone's Mixtape under **USER TRACKS**, the last entry of
the station list. Add them to your playlist like the game's tracks. A station
with more than 200 tracks opens as a list of groups of 100 tracks. **Page Up** and
**Page Down** (L1 / R1 or LB / RB on a controller) jump a page.

The folders are read when the game starts. To read them again while playing,
press **R** (**Y** or **Triangle** on a controller) in the phone's radio station
menu or in the Mixtape's station list.

Names come from the files' tags, shown as ARTIST - TITLE. Files without tags
show the file name.

## Your own radio stations

Put a text file named `station.ini` into a music folder. The folder and its
subfolders then become a radio station, in the car and in the phone:

```
[Station]
Name=Rock Radio
Genre=Guitars only
Icon=logo.png
Order=radio
```

Every line is optional:

- `Name`: the folder's name if left out.
- `Genre`: the line under the name in the phone.
- `Icon`: an image in that folder. If left out, an image named `icon`, `logo`,
  `station`, `folder` or `cover` is used. Without any image, the name is drawn
  as the icon.
- `Order`: `sequential`, `shuffle` or `radio`, for this station only.

There is room for 100 stations. They come after the game's stations and those of
other mods. A station shows up once its folder has at least one track. You can
also add stations while playing: read the folders again, no restart needed.
Shortcuts to tracks or folders work here too. A track can only be in one place: a
track in a station isn't in another station or under USER TRACKS as well. If you
have more than 100 station folders, the tracks of the others stay under USER
TRACKS.

If new stations show NEW STATION as their icon, restart the game once.

With more than three rows, the phone's station menu has a scroll bar. It also
scrolls with the mouse wheel.

You can switch your stations off in the phone, like the game's. That counts for
all your saves and is kept in `UserTrackPlayer\switched_off.txt`. A station whose
folder you rename or move counts as a new one and is on again.

## Play order

The game's **Gameplay** options have a new row, **USER STATIONS**:

- **SEQUENTIAL**: in list order.
- **SHUFFLE**: shuffled.
- **RADIO**: shuffled, with the game's adverts in between and newscasts after
  missions. The Mixtape does this too. The adverts start once the story has
  unlocked some.

## Skipping tracks

On the Mixtape and on your own stations, **hold** the key that changes the
station (X / C, or D-pad left / right) for the previous or next track. A short
press changes the station as usual. Skipping is off in RADIO mode.

## Settings

`UserTrackPlayer.ini` is explained in the file itself:

| Setting | Default | |
|---|---|---|
| `Folders` | the two above | Music folders, separated by `;` |
| `VolumeDb` | 0 | Volume of your tracks in dB, for example -3 |
| `PreviewSeconds`, `PreviewStartPercent` | 30, 33 | Length and start of the preview in the Mixtape |
| `TrackOrder` | `path` | List order: `path`, `file` or `name` |
| `StationOrder` | `shuffle` | Same as USER STATIONS in the game |
| `SkipHoldMs` | 400 | How long to hold the key to skip |
| `SkipMessage`, `SkipPopup` | 1 | Track name and station logo on the HUD after a skip |
| `StationIcons` | 1 | Draw the icons of your stations |
| `NoDuckWhenVoiceMuted` | 1 | With the Voice volume at 0, voices no longer turn the radio down |

## Known limitations

- Up to 10,000 tracks. The Mixtape playlist holds 512 of them: that is what the
  game saves. Your own stations have no such limit.
- The first start with a big collection takes a while: thousands of tracks can
  take a minute or more. They show up bit by bit, a station once all its
  tracks are read. After that, only new files are read, and the tracks known
  already are there right away.
- Up to 100 stations of your own. The game can take 127 stations in total, so
  with many stations from other mods there is room for fewer. With that many,
  changing stations in the car also takes long.
- Cars in traffic pick a random station from those that are switched on, yours
  included. With many stations of your own, most of them play your music.
- Opus files need a codec installed in Windows.
- The game's font has only plain capital letters, so accents are dropped and
  other characters become `?`. Square and curly brackets become round ones, as
  the game takes them for formatting codes.
- After you delete a track, it leaves the playlist the next time you close the
  Mixtape. Until then the radio plays a second of silence in its place.
- The Mixtape playlist stays right when you add or remove other radio mods, but
  only in saves made with version 1.1.1 or newer. Load and save older ones once
  before you change such mods. A playlist with more than 506 tracks can still
  get mixed up.
- Keep `UserTrackPlayer\slots.txt` and `UserTrackPlayer\layouts.txt`. The saved
  playlists depend on them.

## Troubleshooting

Look at `UserTrackPlayer.log`, next to the `.asi`. It lists the tracks and
stations found, with their full paths. You may want to remove your Windows user
name from it before you post it.

| Problem | Cause |
|---|---|
| No log at all | The ASI loader didn't load the plugin. Check `dinput8.dll` in the game folder. |
| `not SaintsRowTheThird_DX11.exe` | The game runs in DX9 mode. |
| `nothing patched` | Another build of the game, or another plugin changes the same code. The lines above say where. |
| `only ... of 10000 slots registered` | The Limit Adjuster is missing. |
| No USER TRACKS in the Mixtape, or no sound | `UserTrackPlayer.vpp_pc` isn't in `mods`, or the Packfile Loader or the Limit Adjuster is missing. See `PackfileLoader.log`: `LEFT OUT` means the Limit Adjuster is missing. |
| A track is missing | The log names every file, folder and shortcut that was left out (`skipped`), with the reason. |
| A big station shows no tracks in the Mixtape | `UserTrackPlayer.asi` and `UserTrackPlayer.vpp_pc` are from different versions. |
| New stations show NEW STATION as their icon | Many stations were added while playing. Restart the game once. |
| A station doesn't show up | Its folder has no tracks, or they are all in another station already. The log lists each station with its number of tracks. |

## Uninstalling

Take your tracks out of the Mixtape playlist and save. Then delete
`UserTrackPlayer.asi`, the files and the folder next to it whose names start
with `UserTrackPlayer`, and `mods\UserTrackPlayer.vpp_pc`. Your music files are
never changed.

## Building from source

Needs Visual Studio 2022 (or its Build Tools) with the C++ x86 tools. Making
the release zip also needs Python 3.

```
build.bat                -> build\UserTrackPlayer.asi
build.bat selftest       -> also build\uttest.exe (offline checks)
python make_release.py   -> builds, then dist\SRTT-UserTrackPlayer_v<version>\ and its .zip
```

`pack\UserTrackPlayer.vpp_pc` is included ready-made. It holds 500 sounds,
which the plugin lends to the tracks that play, an empty image for the station
icons and the edited menu scripts. The plugin makes the stations themselves in
memory. How it all works is described in the header comments of `src\*.cpp`.

## License

MIT, see [LICENSE](LICENSE). Includes
[safetyhook](https://github.com/cursey/safetyhook) (Boost Software License
1.0), [Zydis/Zycore](https://github.com/zyantific/zydis) (MIT) and
[stb_vorbis](https://github.com/nothings/stb) (MIT); see
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

Made by MadeOfPuddin with Claude. Ideas, direction and in-game testing by MadeOfPuddin.
