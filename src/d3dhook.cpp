// d3dhook.cpp -- station icons drawn into the game's radio logo textures.
//
// The logos are rects of bitmap sheets (the pack adds the rects):
// - ui_bms_srtt_userstations, 1024x512 32bpp (the pack's own sheet, loaded at boot): one 164x116 spot per station
//   slot for the phone's radio grid, empty in the pack. Filled when the texture is created and again when the
//   icons change;
// - ui_bms_02, 896x512 32bpp (HUD, loaded at boot): it's full, so all slots share one 66x46 spot
//   that is redrawn with the small icon of the user station the player tunes to.
// A texture is recognised by size + the CRC-32 of a known rect in its pixels (the own sheet's marker strip /
// the Mixtape's small logo), never by size alone.
// In-game both sheets are B8G8R8A8_TYPELESS (90), 1 mip, IMMUTABLE with initial data.
//
// Hooks: the exe's import of D3D11CreateDevice (IAT slot 0x0101F558; nothing else in the exe
// creates devices) -> the device's CreateTexture2D (initial data patched; IMMUTABLE made DEFAULT
// so the HUD spot can be rewritten).
// HUD spot updates: D3DUpdateHud() from the game thread, through the immediate context, with
// the device's multithread protection (ID3D10Multithread) switched on at creation so the call
// is serialised with the render thread. (Hooks on the immediate context's methods
// never fired in-game -- this D3D11 runtime keeps the context's function table inside the object
// and can swap it -- so nothing here hooks the context.)
// IDXGISwapChain::Present is left alone too: overlays hook it.

#include "d3dhook.h"
#include <windows.h>
#include <d3d11.h>
#include <d3d10.h>
#include <atomic>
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
static const Sheet OWN = {"ui_bms_srtt_userstations", 1024, 512, 0, 480, 1024, 8, 0xBFB10E60};
static const Sheet HUD = {"ui_bms_02", 896, 512, 304, 367, 92, 64, 0x4091C9B4};
static int GridX(int i) { return 1 + (ICON_W + 2) * (i % 6); }     // = ICON_SPOTS of the pack
static int GridY(int i) { return 1 + (ICON_H + 2) * (i / 6); }
static const int HUD_SPOT[2] = {743, 456};

static std::mutex g_Lock;
static std::vector<uint32_t> g_Grid[ICON_SLOTS], g_Hud[ICON_SLOTS];
static std::atomic<int> g_HudWant{0}, g_IconsVersion{0};
static int g_HudShown = 0, g_HudShownVersion = -1;
static ID3D11Texture2D* g_HudTex;            // AddRef'ed
static bool g_HudTexRgba;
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
    for (int i = 0; i < ICON_SLOTS; i++) { g_Grid[i] = grid[i]; g_Hud[i] = hud[i]; }
    g_IconsVersion++;
}

void D3DSetHudStation(int slot)
{
    if (slot >= 1 && slot <= ICON_SLOTS && slot != g_HudWant)
    {
        g_HudWant = slot;
        if (g_Log) g_Log("  d3d: HUD spot requested for station slot %d (HUD sheet %s)", slot, g_HudTex ? "known" : "NOT seen");
    }
}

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

static const Sheet* Match(UINT w, UINT h, const uint8_t* px, UINT pitch)
{
    for (const Sheet* s : {&OWN, &HUD})
    {
        if (w != s->w || h != s->h) continue;
        uint32_t c = 0;
        for (int y = s->fy; y < s->fy + s->fh; y++) c = Crc32(c, px + (size_t)y * pitch + s->fx * 4, (size_t)s->fw * 4);
        if (c == s->crc) return s;
        if (s == &HUD) g_Log("  d3d: %ux%u texture is not %s (fingerprint %08X)", w, h, s->name, c);
    }
    return nullptr;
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
    if (!desc || desc->ArraySize != 1 || !((desc->Width == OWN.w && desc->Height == OWN.h) || (desc->Width == HUD.w && desc->Height == HUD.h))
        || !Is32Bit(desc->Format, &rgba))
        return g_OrigCreateTexture2D(dev, desc, init, out);
    if (!init || !init->pSysMem || init->SysMemPitch < desc->Width * 4)
    {
        if (desc->Width == HUD.w) g_Log("  d3d: %ux%u format %d texture created without data (usage %d)", desc->Width, desc->Height, desc->Format, desc->Usage);
        return g_OrigCreateTexture2D(dev, desc, init, out);
    }
    const Sheet* s = Match(desc->Width, desc->Height, (const uint8_t*)init->pSysMem, init->SysMemPitch);
    if (!s) return g_OrigCreateTexture2D(dev, desc, init, out);
    int version;
    std::vector<uint8_t> buf((const uint8_t*)init->pSysMem, (const uint8_t*)init->pSysMem + (size_t)init->SysMemPitch * desc->Height);
    {
        std::lock_guard<std::mutex> l(g_Lock);
        version = g_IconsVersion;
        if (s == &OWN)
            for (int i = 0; i < ICON_SLOTS; i++)
                Blit(buf.data(), init->SysMemPitch, GridX(i), GridY(i), ICON_W, ICON_H, g_Grid[i], rgba);
        else if (g_HudWant)   // the HUD spot as it should look right now
            Blit(buf.data(), init->SysMemPitch, HUD_SPOT[0], HUD_SPOT[1], HUD_W, HUD_H, g_Hud[g_HudWant - 1], rgba);
    }
    D3D11_TEXTURE2D_DESC d = *desc;
    if (d.Usage == D3D11_USAGE_IMMUTABLE) d.Usage = D3D11_USAGE_DEFAULT;
    std::vector<D3D11_SUBRESOURCE_DATA> sub(init, init + (d.MipLevels ? d.MipLevels : 1));
    sub[0].pSysMem = buf.data();
    HRESULT hr = g_OrigCreateTexture2D(dev, &d, sub.data(), out);
    g_Log("  d3d: %s created (format %d, %u mip(s), usage %d -> %d): %s", s->name, desc->Format, desc->MipLevels, desc->Usage,
          d.Usage, SUCCEEDED(hr) ? (s == &OWN ? "station icons drawn" : "HUD spot ready") : "FAILED");
    if (SUCCEEDED(hr) && s == &HUD && out && *out)
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (g_HudTex) g_HudTex->Release();
        (*out)->AddRef();
        g_HudTex = *out;
        g_HudTexRgba = rgba;
        g_HudShown = g_HudWant;
        g_HudShownVersion = g_IconsVersion;
    }
    if (SUCCEEDED(hr) && s == &OWN && out && *out)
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
    std::vector<uint8_t> px[ICON_SLOTS];
    ID3D11Texture2D* tex;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        if (!g_GridTex || g_GridVersion == g_IconsVersion) return;
        g_GridVersion = g_IconsVersion;
        for (int i = 0; i < ICON_SLOTS; i++)
        {
            px[i].resize((size_t)ICON_W * ICON_H * 4);
            Blit(px[i].data(), ICON_W * 4, 0, 0, ICON_W, ICON_H, g_Grid[i], g_GridTexRgba);
        }
        tex = g_GridTex;
        tex->AddRef();
    }
    for (int i = 0; i < ICON_SLOTS; i++)
    {
        UINT x = GridX(i), y = GridY(i);
        D3D11_BOX b = {x, y, 0, x + ICON_W, y + ICON_H, 1};
        g_Ctx->UpdateSubresource(tex, 0, &b, px[i].data(), ICON_W * 4, 0);
    }
    tex->Release();
    g_Log("  d3d: phone grid icons redrawn");
}

void D3DUpdateHud()
{
    int want = g_HudWant, ver = g_IconsVersion;
    if (!want || !g_HudTex || !g_Ctx || (want == g_HudShown && ver == g_HudShownVersion)) return;
    if (!g_Protected) return;   // the immediate context isn't ours to call from this thread
    std::vector<uint8_t> px((size_t)HUD_W * HUD_H * 4);
    ID3D11Texture2D* tex;
    {
        std::lock_guard<std::mutex> l(g_Lock);
        Blit(px.data(), HUD_W * 4, 0, 0, HUD_W, HUD_H, g_Hud[want - 1], g_HudTexRgba);
        tex = g_HudTex;
        tex->AddRef();
    }
    D3D11_BOX b = {(UINT)HUD_SPOT[0], (UINT)HUD_SPOT[1], 0, (UINT)HUD_SPOT[0] + HUD_W, (UINT)HUD_SPOT[1] + HUD_H, 1};
    g_Ctx->UpdateSubresource(tex, 0, &b, px.data(), HUD_W * 4, 0);
    tex->Release();
    g_HudShown = want;
    g_HudShownVersion = ver;
    g_Log("  d3d: HUD spot redrawn with station slot %d's icon", want);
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
        if (g_HudTex) { g_HudTex->Release(); g_HudTex = nullptr; }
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
        g_Log("  d3d: device created, CreateTexture2D hooked; no ID3D10Multithread -- HUD icon can't be updated");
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
