#pragma once
// Station icons into the game's logo textures (d3dhook.cpp).
#include <cstdint>
#include <vector>

typedef void (*D3DLogFn)(const char* fmt, ...);

static const int ICON_W = 164, ICON_H = 116;   // phone grid spot (ui_bms_srtt_userstations)
static const int HUD_W = 66, HUD_H = 46;       // shared HUD spot (ui_bms_02)
static const int ICON_SLOTS = 24;              // = STATIONS

void D3DHookInstall(D3DLogFn log);              // DllMain: import table hook of D3D11CreateDevice
// Icons per station slot 1..ICON_SLOTS (empty vector = clear the spot). Thread-safe.
void D3DSetIcons(const std::vector<uint32_t> grid[ICON_SLOTS], const std::vector<uint32_t> hud[ICON_SLOTS]);
// Station slot (1..ICON_SLOTS) whose small icon the shared HUD spot should show; 0 = leave it.
void D3DSetHudStation(int slot);
// Redraws the shared HUD spot if needed; game thread (the device is multithread-protected).
void D3DUpdateHud();
// The same for the phone grid's icons, when they changed after the sheet was loaded (rescan in the open menu).
void D3DUpdateGrid();
