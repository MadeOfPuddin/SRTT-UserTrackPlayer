# Changelog

## 1.1.1 (2026-12-28)

Updating from 1.1.0: only `UserTrackPlayer.asi` has changed.

- **The Mixtape playlist keeps the right tracks** when you add or remove other
  radio mods. Tracks of a removed mod leave the playlist. This works for saves
  made with this version: load and save older ones once before you change radio
  mods. A playlist that is mixed up already stays that way.
- Playlist entries that no longer exist are left out when a save is loaded.
  Before, the game could write outside its list of tracks.

## 1.1.0 (2026-12-28)

Updating from an older version: copy in both files of the mod again,
`UserTrackPlayer.asi` and `mods\UserTrackPlayer.vpp_pc`. Your settings, tracks
and playlists stay. A car in your garage that is tuned to one of your stations,
or to one from another mod, can play a different station once.

This version needs the SRTT Packfile Loader 1.0.2 or newer. With older ones the
game hangs at the start if the packfile version of the Super Ethical Patch is
installed too.

- **Up to 10,000 tracks** instead of 500. Tracks already in a playlist stay there.
- **Up to 100 stations of your own** instead of 24. They now come after all
  other stations.
- Stations you switch off in the phone stay off, however many there are. Before,
  the save only remembered 16. They are now off in all your saves, and the first
  save you load fills the list (`UserTrackPlayer\switched_off.txt`).
- When a station is removed while you hear it, the radio moves on to the next
  one.
- In the Mixtape, a station with more than 200 tracks opens as a list of groups
  of 100 tracks.
- Your own stations in sequential order play all their tracks, also with more
  than 512.
- The Mixtape opens faster with a long playlist.
- New files are read several times as fast. Tracks known from the last time are
  there right away, the new ones and finished stations follow every two seconds.
- While new files are read, the Mixtape and the phone's station menu count them:
  `READING NEW TRACKS: 3517 OF 9709`. New stations show up there without
  reopening the menu.
- Page Up / Page Down and L1 / R1 (LB / RB) jump a page in the Mixtape's lists.
- The icons of your stations are as big on the HUD as the game's own.
- The phone's station menu has a scroll bar and scrolls with the mouse wheel.
- Switching stations off and on in the phone marks the right station when there
  are more than three rows. The game marked the one below, or none.
- Track and station names with `[ ]` or `{ }` show round brackets. The game took
  them for formatting codes and showed "unrecognized".
- Long titles no longer run out of the phone under the Mixtape's lists.
- Files with a path of about 260 characters or more work. They were left out
  before, without a message.
- The plugin's lists are in a folder of their own, `UserTrackPlayer`, instead of
  loose in the game folder. The first start moves the existing ones.
- The log names every file, folder and shortcut that is left out, and a rescan
  only lists what is new or removed.

## 1.0.1 (2026-12-26)

- The USER STATIONS setting shows the right value, and "Restore defaults"
  resets it, when another mod changes the Gameplay menu too. This also needs
  the SRTT Packfile Loader 1.0.1.

## 1.0.0 (2026-12-25)

First public release.

- Your own music in the phone's Mixtape, as the station USER TRACKS.
- Up to 24 radio stations of your own, with name, genre and icon.
- USER STATIONS setting in the Gameplay menu: sequential, shuffle or radio
  (shuffled, with the game's adverts and newscasts).
- Hold the radio key to skip to the next or previous track.
- Rescan of the music folders while the game runs.
