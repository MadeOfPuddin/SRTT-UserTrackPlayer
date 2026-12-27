#pragma once
// Station icons into the game's logo textures (d3dhook.cpp).
#include <cstdint>
#include <vector>

typedef void (*D3DLogFn)(const char* fmt, ...);

static const int ICON_W = 164, ICON_H = 116;   // phone grid spot (ui_bms_srtt_userstations)
static const int HUD_W = 92, HUD_H = 64;       // HUD spot, same sheet (the size of the game's largest HUD logos)
static const int ICON_SLOTS = 100;             // = STATIONS
static const int ICON_BLOCK = 30, ICON_BLOCK_H = 800;   // the sheet: blocks of 30 stations, 1024 x 800 each

void D3DHookInstall(D3DLogFn log);              // DllMain: import table hook of D3D11CreateDevice
// Icons per station slot 1..ICON_SLOTS (empty vector = clear the spot). Thread-safe.
void D3DSetIcons(const std::vector<uint32_t> grid[ICON_SLOTS], const std::vector<uint32_t> hud[ICON_SLOTS]);
// Redraws the icons when they changed after the sheet was loaded (rescan); game thread (the device is
// multithread-protected).
void D3DUpdateGrid();
// How many stations the sheet needs room for (the highest station slot in use). Counts until the sheet is made.
void D3DReserve(int stations);
// Tells the game the sheet's real height. Game thread, once the game has loaded its interface images.
void D3DAdoptSheet();
// Drawn for stations beyond the sheet's room (both sizes; a spot of their own from the next start on).
void D3DSetSpareIcon(const std::vector<uint32_t>& grid, const std::vector<uint32_t>& hud);
