// icons.cpp -- station icons: an image file (WIC: png, jpg, bmp, gif, tiff, webp) fitted into
// w x h with its aspect kept, or the station name drawn with GDI when there is none.
// Output: w * h pixels, BGRA bytes (0xAARRGGBB as uint32), straight alpha, transparent border.
#include "icons.h"
#include "library.h"
#include <windows.h>
#include <wincodec.h>
#include <algorithm>
#include <cstring>

bool IconFromFile(const std::wstring& path, int w, int h, std::vector<uint32_t>& out)
{
    out.assign((size_t)w * h, 0);
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    bool ok = false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    IWICBitmapScaler* sc = nullptr;
    UINT iw = 0, ih = 0;
    if (SUCCEEDED(f->CreateDecoderFromFilename(LongPath(path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))
        && SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&iw, &ih)) && iw && ih
        && SUCCEEDED(f->CreateFormatConverter(&conv))
        && SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
    {
        double s = std::min((double)w / iw, (double)h / ih);
        UINT sw = std::max<UINT>(1, (UINT)(iw * s + 0.5)), sh = std::max<UINT>(1, (UINT)(ih * s + 0.5));
        sw = std::min<UINT>(sw, w); sh = std::min<UINT>(sh, h);
        if (SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(conv, sw, sh, WICBitmapInterpolationModeFant)))
        {
            std::vector<uint32_t> px((size_t)sw * sh);
            if (SUCCEEDED(sc->CopyPixels(nullptr, sw * 4, (UINT)(px.size() * 4), (BYTE*)px.data())))
            {
                int ox = (w - (int)sw) / 2, oy = (h - (int)sh) / 2;
                for (UINT y = 0; y < sh; y++)
                    memcpy(&out[(size_t)(oy + y) * w + ox], &px[(size_t)y * sw], sw * 4);
                ok = true;
            }
        }
    }
    if (sc) sc->Release();
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    f->Release();
    return ok;
}

void IconFromText(const std::string& text, int w, int h, std::vector<uint32_t>& out)
{
    out.assign((size_t)w * h, 0);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !bmp) { if (dc) DeleteDC(dc); return; }
    HGDIOBJ old = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)w * h * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    // largest font size (from h / 3 down) at which the name fits in w x h, word-wrapped
    std::wstring t(text.begin(), text.end());
    // small icons (HUD): thinner margins and font, sizes down to 6 px
    bool tiny = h < 64;
    int margin = tiny ? 1 : 4;
    RECT r = {margin, margin, w - margin, h - margin};
    HFONT font = nullptr;
    int lineH = h / 3;
    for (; lineH >= 6; lineH -= 1)
    {
        if (font) DeleteObject(font);
        font = CreateFontW(-lineH, 0, 0, 0, tiny ? FW_BOLD : FW_HEAVY, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, tiny ? L"Arial" : L"Arial Black");
        SelectObject(dc, font);
        RECT m = r;
        DrawTextW(dc, t.c_str(), (int)t.size(), &m, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
        if (m.right - m.left <= r.right - r.left && m.bottom - m.top <= r.bottom - r.top) break;
    }
    RECT m = r;
    DrawTextW(dc, t.c_str(), (int)t.size(), &m, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
    int dy = ((r.bottom - r.top) - (m.bottom - m.top)) / 2;
    RECT draw = {r.left, r.top + std::max(0, dy), r.right, r.bottom};
    DrawTextW(dc, t.c_str(), (int)t.size(), &draw, DT_CENTER | DT_WORDBREAK);
    GdiFlush();
    // white text on black -> alpha from brightness (anti-aliased edges kept)
    const uint32_t* p = (const uint32_t*)bits;
    for (int i = 0; i < w * h; i++)
    {
        uint32_t c = p[i];
        uint32_t a = std::max({c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff});
        out[i] = a ? (a << 24) | 0xffffff : 0;
    }
    SelectObject(dc, old);
    if (font) DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(dc);
}
