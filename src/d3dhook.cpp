// d3dhook.cpp -- station icons drawn into the game's radio logo textures.
//
// The logos are rects of one bitmap sheet that the pack adds: ui_bms_srtt_userstations, 32bpp, loaded at boot. Per
// station it has a 164x116 spot for the phone's radio grid and a 92x64 spot for the HUD, in blocks of 30 stations
// (1024x800). The pack's texture is one empty block. The one created here has as many blocks as the stations need,
// with some spots to spare; its height is then written into the game's record of the bitmap (D3DAdoptSheet), which the game
// reads at every draw to turn the rects into texture coordinates. Spots are filled when the texture is created and
// when the icons change. The last spot is the common icon of stations that no longer fit: their rects are moved there.
// The texture is recognised by size + the CRC-32 of a marker strip in its pixels, never by size alone. In-game it is
// B8G8R8A8_TYPELESS (90), 1 mip, IMMUTABLE with initial data.
//
// Hooks: the exe's import of D3D11CreateDevice (IAT slot 0x0101F558; nothing else in the exe
// creates devices) -> the device's CreateTexture2D (initial data patched; IMMUTABLE made DEFAULT
// so the spots can be rewritten).
// Updates: D3DUpdateGrid() from the game thread, through the immediate context, with
// the device's multithread protection (ID3D10Multithread) switched on at creation so the call
// is serialised with the render thread. (Hooks on the immediate context's methods
// never fired in-game -- this D3D11 runtime keeps the context's function table inside the object
// and can swap it -- so nothing here hooks the context.)
// IDXGISwapChain::Present is left alone too: overlays hook it.

#include "d3dhook.h"
#include <windows.h>
#include <d3d11.h>
#include <d3d10.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" const int VT_DEVICE_CREATETEXTURE2D;

static D3DLogFn g_Log;
static const DWORD IAT_D3D11CREATEDEVICE = 0x0101F558;

struct Sheet
{
    const char* name;
    UINT w, h;
    int fx, fy, fw, fh;      // fingerprint rect
    uint32_t crc;
};
static const Sheet OWN = {"ui_bms_srtt_userstations", 1024, ICON_BLOCK_H, 0, 592, 1024, 8, 0x35168F1E};
static int GridX(int i) { return 1 + (ICON_W + 2) * (i % ICON_BLOCK % 6); }     // = ICON_SPOTS of the pack
static int GridY(int i) { return ICON_BLOCK_H * (i / ICON_BLOCK) + 1 + (ICON_H + 2) * (i % ICON_BLOCK / 6); }
static int HudX(int i) { return 1 + (HUD_W + 2) * (i % ICON_BLOCK % 10); }       // = HUD_SPOTS of the pack
static int HudY(int i) { return ICON_BLOCK_H * (i / ICON_BLOCK) + 602 + (HUD_H + 2) * (i % ICON_BLOCK / 10); }

static const int SPARE = 4;                  // free spots at least, for stations that come while playing

// the game's interface images: rows {name, sheet index, x, y, w, h}; sheets {name, bitmap handle, -}
static const DWORD FN_IMAGE_ROW = 0x00E8FBD0;     // cdecl (index) -> row, 0 past the end
static const DWORD SHEET_TABLE = 0x0618F6F8;
static const DWORD FN_BITMAP = 0x00DD2F90;        // cdecl (handle, 1) -> entry, +8 = record {.., u16 width +8, height +0xA}

static std::mutex g_Lock;
static std::vector<uint32_t> g_Grid[ICON_SLOTS], g_Hud[ICON_SLOTS];
static std::vector<uint32_t> g_SpareGrid, g_SpareHud;
static bool g_Redraw[ICON_SLOTS];            // changed since it was drawn
static int g_Reserve;                        // stations that need room
static int g_Blocks;                         // of the sheet that was made, 0 = none yet
static bool g_Adopted;
static std::atomic<int> g_IconsVersion{0};
static ID3D11Texture2D* g_GridTex;           // AddRef'ed; the own sheet
static bool g_GridTexRgba;
static int g_GridVersion = -1;
static ID3D11DeviceContext* g_Ctx;           // AddRef'ed
static bool g_Protected;

typedef HRESULT(WINAPI* CreateDeviceFn)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                         ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
typedef HRESULT(STDMETHODCALLTYPE* CreateTexture2DFn)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
static CreateDeviceFn g_OrigCreateDevice;
static CreateTexture2DFn g_OrigCreateTexture2D;

void D3DSetIcons(const std::vector<uint32_t> grid[ICON_SLOTS], const std::vector<uint32_t> hud[ICON_SLOTS])
{
    std::lock_guard<std::mutex> l(g_Lock);
    for (int i = 0; i < ICON_SLOTS; i++) 
    {
        if (g_Grid[i] == grid[i] && g_Hud[i] == hud[i]) continue;
        g_Grid[i] = grid[i]; g_Hud[i] = hud[i];
        g_Redraw[i] = true;
    }
    g_IconsVersion++;
}

void D3DSetSpareIcon(const std::vector<uint32_t>& grid, const std::vector<uint32_t>& hud)
{
    std::lock_guard<std::mutex> l(g_Lock);
    g_SpareGrid = grid; g_SpareHud = hud;
}

void D3DReserve(int stations)
{
    std::lock_guard<std::mutex> l(g_Lock);
    g_Reserve = stations;
}

static int Spots() { return g_Blocks * ICON_BLOCK - 1; }   // of stations; the last one is the common icon

static uint32_t Crc32(uint32_t crc, const uint8_t* p, size_t n)
{
    crc = ~crc;
    while (n--)
    {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static bool Is32Bit(DXGI_FORMAT f, bool* rgba)
{
    *rgba = f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_R8G8B8A8_TYPELESS;
    return *rgba || f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_TYPELESS
        || f == DXGI_FORMAT_B8G8R8X8_UNORM;
}

// also the size it has after D3DAdoptSheet: then only the first OWN.h rows are the pack's
static bool OwnSize(UINT w, UINT h) { return w == OWN.w && (h == OWN.h || (g_Blocks && h == (UINT)g_Blocks * OWN.h)); }

static bool Match(UINT w, UINT h, const uint8_t* px, UINT pitch)
{
    if (!OwnSize(w, h)) return false;
    uint32_t c = 0;
    for (int y = OWN.fy; y < OWN.fy + OWN.fh; y++) c = Crc32(c, px + (size_t)y * pitch + OWN.fx * 4, (size_t)OWN.fw * 4);
    return c == OWN.crc;
}

// one icon into a pixel buffer (empty icon = transparent rect)
static void Blit(uint8_t* px, UINT pitch, int x, int y, int w, int h, const std::vector<uint32_t>& icon, bool rgba)
{
    for (int r = 0; r < h; r++)
    {
        uint32_t* row = (uint32_t*)(px + (size_t)(y + r) * pitch) + x;
        for (int c = 0; c < w; c++)
        {
            uint32_t v = icon.size() == (size_t)w * h ? icon[(size_t)r * w + c] : 0;
            if (rgba) v = (v & 0xff00ff00) | ((v >> 16) & 0xff) | ((v & 0xff) << 16);
            row[c] = v;
        }
    }
}

static HRESULT STDMETHODCALLTYPE CreateTexture2D(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* desc,
                                                 const D3D11_SUBRESOURCE_DATA* init, ID3D11Texture2D** out)
{
    bool rgba;
    if (!desc || desc->ArraySize != 1 || !OwnSize(desc->Width, desc->Height) || !Is32Bit(desc->Format, &rgba)
        || !init || !init->pSysMem || init->SysMemPitch < desc->Width * 4
        || !Match(desc->Width, desc->Height, (const uint8_t*)init->pSysMem, init->SysMemPitch))
        return g_OrigCreateTexture2D(dev, desc, init, out);
    int version;
    const UINT pitch = init->SysMemPitch;
    std::vector<uint8_t> buf;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        version = g_IconsVersion;
        if (!g_Blocks)   // a second creation keeps the height the game knows
        {
            int need = std::min(g_Reserve, ICON_SLOTS) + SPARE + 1;   // + the common icon
            g_Blocks = (need + ICON_BLOCK - 1) / ICON_BLOCK;
        }
        buf.resize((size_t)pitch * OWN.h * g_Blocks);
        memcpy(buf.data(), init->pSysMem, (size_t)pitch * OWN.h);
        for (int i = 0; i < ICON_SLOTS && i < Spots(); i++)
        {
            Blit(buf.data(), pitch, GridX(i), GridY(i), ICON_W, ICON_H, g_Grid[i], rgba);
            Blit(buf.data(), pitch, HudX(i), HudY(i), HUD_W, HUD_H, g_Hud[i], rgba);
            g_Redraw[i] = false;
        }
        Blit(buf.data(), pitch, GridX(Spots()), GridY(Spots()), ICON_W, ICON_H, g_SpareGrid, rgba);
        Blit(buf.data(), pitch, HudX(Spots()), HudY(Spots()), HUD_W, HUD_H, g_SpareHud, rgba);
    }
    D3D11_TEXTURE2D_DESC d = *desc;
    d.Height = OWN.h * g_Blocks;
    if (d.Usage == D3D11_USAGE_IMMUTABLE) d.Usage = D3D11_USAGE_DEFAULT;
    std::vector<D3D11_SUBRESOURCE_DATA> sub(init, init + (d.MipLevels ? d.MipLevels : 1));
    sub[0].pSysMem = buf.data();
    sub[0].SysMemSlicePitch = 0;
    HRESULT hr = g_OrigCreateTexture2D(dev, &d, sub.data(), out);
    g_Log("  d3d: %s created (%u x %u, room for %d stations; format %d, %u mip(s), usage %d -> %d): %s", OWN.name, d.Width, d.Height, Spots(), desc->Format, desc->MipLevels, desc->Usage,
          d.Usage, SUCCEEDED(hr) ? "station icons drawn" : "FAILED");
    if (SUCCEEDED(hr) && out && *out)
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (g_GridTex) g_GridTex->Release();
        (*out)->AddRef();
        g_GridTex = *out;
        g_GridTexRgba = rgba;
        g_GridVersion = version;
    }
    return hr;
}

void D3DUpdateGrid()
{
    if (!g_Ctx || !g_Protected) return;
    struct Spot { int i; std::vector<uint8_t> grid, hud; };
    std::vector<Spot> spots;
    ID3D11Texture2D* tex;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (!g_GridTex || g_GridVersion == g_IconsVersion) return;
        g_GridVersion = g_IconsVersion;
        for (int i = 0; i < ICON_SLOTS && i < Spots(); i++)
        {
            if (!g_Redraw[i]) continue;
            g_Redraw[i] = false;
            Spot s;
            s.i = i;
            s.grid.resize((size_t)ICON_W * ICON_H * 4);
            Blit(s.grid.data(), ICON_W * 4, 0, 0, ICON_W, ICON_H, g_Grid[i], g_GridTexRgba);
            s.hud.resize((size_t)HUD_W * HUD_H * 4);
            Blit(s.hud.data(), HUD_W * 4, 0, 0, HUD_W, HUD_H, g_Hud[i], g_GridTexRgba);
            spots.push_back(std::move(s));
        }
        tex = g_GridTex;
        tex->AddRef();
    }
    for (auto& s : spots)
    {
        UINT x = GridX(s.i), y = GridY(s.i);
        D3D11_BOX b = {x, y, 0, x + ICON_W, y + ICON_H, 1};
        g_Ctx->UpdateSubresource(tex, 0, &b, s.grid.data(), ICON_W * 4, 0);
        x = HudX(s.i); y = HudY(s.i);
        b = {x, y, 0, x + HUD_W, y + HUD_H, 1};
        g_Ctx->UpdateSubresource(tex, 0, &b, s.hud.data(), HUD_W * 4, 0);
    }
    tex->Release();
    if (!spots.empty()) g_Log("  d3d: %zu station icon(s) redrawn", spots.size());
}

void D3DAdoptSheet()
{
    struct Row { const char* name; DWORD sheet; int x, y, w, h; };
    if (g_Adopted || !g_Blocks) return;
    g_Adopted = true;
    int rows = 0, moved = 0;
    DWORD sheet = 0xFFFFFFFF;
    for (DWORD i = 0; Row* r = ((Row*(__cdecl*)(DWORD))FN_IMAGE_ROW)(i); i++)
    {
        int n = 0, end = 0;
        if (!r->name || sscanf(r->name, "srtt_userstation_%d%n", &n, &end) != 1 || n < 1 || n > ICON_SLOTS) continue;
        bool hud = !strcmp(r->name + end, "_sm");
        if (!hud && r->name[end]) continue;
        rows++;
        sheet = r->sheet;
        if (n <= Spots()) continue;
        r->x = hud ? HudX(Spots()) : GridX(Spots());
        r->y = hud ? HudY(Spots()) : GridY(Spots());
        moved++;
    }
    BYTE* record = nullptr;
    if (sheet < 0x180)
        if (BYTE* e = ((BYTE*(__cdecl*)(DWORD, char))FN_BITMAP)(*(DWORD*)(SHEET_TABLE + 12 * sheet + 4), 1)) record = *(BYTE**)(e + 8);
    if (!record || *(WORD*)(record + 8) != OWN.w || *(WORD*)(record + 10) != OWN.h)
    {
        g_Log("  d3d: the game's record of %s not found or not as expected (%d image rows, %u x %u): icons may look wrong", OWN.name, rows,
              record ? *(WORD*)(record + 8) : 0, record ? *(WORD*)(record + 10) : 0);
        return;
    }
    *(WORD*)(record + 10) = (WORD)(OWN.h * g_Blocks);
    g_Log("  d3d: %s is %d high for the game now; %d image rows, %d of them on the common icon", OWN.name, OWN.h * g_Blocks, rows, moved);
}

static void* SwapSlot(void** vtbl, int index, void* fn)
{
    void* old = vtbl[index];
    if (old == fn) return nullptr;
    DWORD prot;
    VirtualProtect(&vtbl[index], 4, PAGE_EXECUTE_READWRITE, &prot);
    vtbl[index] = fn;
    VirtualProtect(&vtbl[index], 4, prot, &prot);
    return old;
}

static HRESULT WINAPI CreateDevice(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL* fl,
                                   UINT nfl, UINT sdk, ID3D11Device** dev, D3D_FEATURE_LEVEL* got, ID3D11DeviceContext** ctx)
{
    HRESULT hr = g_OrigCreateDevice(a, t, sw, flags, fl, nfl, sdk, dev, got, ctx);
    if (FAILED(hr) || !dev || !*dev) return hr;
    if (g_Ctx) g_Ctx->Release();
    (*dev)->GetImmediateContext(&g_Ctx);   // AddRef'ed; the latest device is the one the game renders with
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (g_GridTex) { g_GridTex->Release(); g_GridTex = nullptr; }
    }
    void** dv = *(void***)*dev;
    if (void* o = SwapSlot(dv, VT_DEVICE_CREATETEXTURE2D, (void*)CreateTexture2D)) g_OrigCreateTexture2D = (CreateTexture2DFn)o;
    ID3D10Multithread* mt = nullptr;
    g_Protected = false;
    if (SUCCEEDED((*dev)->QueryInterface(__uuidof(ID3D10Multithread), (void**)&mt)) && mt)
    {
        BOOL was = mt->GetMultithreadProtected();
        mt->SetMultithreadProtected(TRUE);
        g_Protected = mt->GetMultithreadProtected() != FALSE;
        g_Log("  d3d: device created (flags 0x%X), CreateTexture2D hooked; multithread protection %s -> %s", flags,
              was ? "on" : "off", g_Protected ? "on" : "FAILED");
        mt->Release();
    }
    else
        g_Log("  d3d: device created, CreateTexture2D hooked; no ID3D10Multithread -- icons can't be updated");
    return hr;
}

void D3DHookInstall(D3DLogFn log)
{
    g_Log = log;
    HMODULE d3d = GetModuleHandleW(L"d3d11.dll");   // the exe imports it (no LoadLibrary in DllMain)
    void* real = d3d ? (void*)GetProcAddress(d3d, "D3D11CreateDevice") : nullptr;
    void* cur = *(void**)IAT_D3D11CREATEDEVICE;     // the real one, or another mod's hook: chained
    MEMORY_BASIC_INFORMATION mbi;
    if (!real || !cur || !VirtualQuery(cur, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT
        || !(mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
    {
        log("  d3d: import slot 0x%08lX holds %p, not code -- station icons off", IAT_D3D11CREATEDEVICE, cur);
        return;
    }
    g_OrigCreateDevice = (CreateDeviceFn)cur;
    DWORD prot;
    VirtualProtect((void*)IAT_D3D11CREATEDEVICE, 4, PAGE_READWRITE, &prot);
    *(void**)IAT_D3D11CREATEDEVICE = (void*)CreateDevice;
    VirtualProtect((void*)IAT_D3D11CREATEDEVICE, 4, prot, &prot);
    log("  d3d: D3D11CreateDevice import hooked (station icons)%s", cur == real ? "" : ", another mod's hook chained");
}
