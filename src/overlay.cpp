#include "overlay.h"

#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace kuro {
namespace {

constexpr int kPanelWidth  = kOverlayPanelWidth;
constexpr int kPanelHeight = kOverlayPanelHeight;
constexpr UINT kMsgRefresh  = WM_APP + 1;
constexpr UINT kMsgShutdown = WM_APP + 2;
constexpr wchar_t kClassName[]      = L"Americas_KuroMDRenu_Overlay_v2";
constexpr wchar_t kToastClassName[] = L"Americas_KuroMDRenu_Toast_v1";

// =========================================================================
// Win98 E-Girl ("Don't @ Me" + Pink-Tinted Chrome) Palette
// =========================================================================
constexpr COLORREF kColWinFace      = RGB(224, 204, 216);  // Warm rosy Win98 silver-blush (#E0CCD8)
constexpr COLORREF kColWinFaceDark  = RGB(205, 181, 196);  // Inactive tab / pressed face (#CDB5C4)
constexpr COLORREF kColWinLight     = RGB(255, 245, 250);  // Outer top/left highlight (#FFF5FA)
constexpr COLORREF kColWinHilite    = RGB(242, 226, 236);  // Inner top/left highlight (#F2E2EC)
constexpr COLORREF kColWinShadow    = RGB(148, 118, 138);  // Inner bottom/right shadow (#94768A)
constexpr COLORREF kColWinDark      = RGB(24, 10, 34);     // Crisp 1px ridge outline (#180A22)
constexpr COLORREF kColWinText      = RGB(22, 10, 30);     // High-contrast ink (#160A1E)
constexpr COLORREF kColWinTextSoft  = RGB(78, 52, 76);     // Secondary plum ink (#4E344C)
constexpr COLORREF kColWinDisabled  = RGB(142, 120, 136);  // Disabled / Story-Lock dimmed ink

constexpr COLORREF kColPaper        = RGB(255, 249, 252);  // Warm sakura-white listbox (#FFF9FC)
constexpr COLORREF kColPaperStripe  = RGB(248, 236, 244);  // Soft alternating row stripe (#F8ECF4)
constexpr COLORREF kColBoardNavy    = RGB(21, 23, 33);     // Danmaku / counter navy (#151721)
constexpr COLORREF kColBoardDim     = RGB(106, 86, 104);   // Subline metadata ink

constexpr COLORREF kColCrimson      = RGB(216, 41, 76);    // Don't @ Me crimson (#D8294C)
constexpr COLORREF kColCobalt       = RGB(31, 63, 191);    // Don't @ Me cobalt (#1F3FBF)
constexpr COLORREF kColNeonStrap    = RGB(246, 93, 161);   // Kuro neon strap pink (#F65DA1)
constexpr COLORREF kColNeonDeep     = RGB(192, 46, 106);   // Tripcode rose-crimson (#C02E6A)
constexpr COLORREF kColAccentRed    = RGB(255, 46, 99);    // Banner shadow red (#FF2E63)
constexpr COLORREF kColAccentBlue   = RGB(46, 91, 255);    // Banner shadow blue (#2E5BFF)
constexpr COLORREF kColAccentCyan   = RGB(69, 224, 255);   // Retro cyan (#45E0FF)
constexpr COLORREF kColAccentGold   = RGB(255, 211, 77);   // Retro gold (#FFD34D)
constexpr COLORREF kColEyePink      = RGB(255, 207, 216);  // Kuro heterochromia pink eye (#FFCFD8)
constexpr COLORREF kColEyeBlue      = RGB(153, 187, 255);  // Kuro heterochromia blue eye (#99BBFF)
constexpr COLORREF kColCounterBg    = RGB(10, 8, 16);      // Hit counter LED box
constexpr COLORREF kColCounterGreen = RGB(125, 255, 106);  // Hit counter digits (#7DFF6A)

constexpr RgbColor kGradTitleFrom{216, 41, 76};     // #D8294C
constexpr RgbColor kGradTitleTo{31, 63, 191};       // #1F3FBF
constexpr RgbColor kGradBannerLeft{24, 12, 56};     // #180C38
constexpr RgbColor kGradBannerMid{128, 26, 84};     // #801A54
constexpr RgbColor kGradBannerRight{28, 54, 152};   // #1C3698
constexpr RgbColor kGradSelectLeft{216, 41, 76};    // #D8294C
constexpr RgbColor kGradSelectRight{152, 24, 72};   // #981848
constexpr RgbColor kGradAdLeft{255, 220, 74};       // #FFDC4A
constexpr RgbColor kGradAdMid{255, 95, 162};        // #FF5FA2
constexpr RgbColor kGradAdRight{69, 224, 255};      // #45E0FF

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(0, n)), L'\0');
    if (n > 0) {
        (void)MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    }
    return out;
}

HWND foregroundGameWindow() {
    const HWND fg = GetForegroundWindow();
    if (!fg) return nullptr;
    DWORD pid = 0;
    (void)GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId() ? fg : nullptr;
}

OverlayRect monitorBoundsForWindow(HWND game) noexcept {
    HMONITOR mon = MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        return {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
    }
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

struct PaintState {
    OverlaySnapshot snap;
    uint64_t generation = 0;
    BackbufferSyncState backbufferSync{};
    HDC backDc = nullptr;
    HBITMAP backBmp = nullptr;
    HGDIOBJ oldBackBmp = nullptr;
    int backW = 0;
    int backH = 0;

    // Classic Win98 non-antialiased fonts (zero ClearType fuzz or smeared faux-bold)
    HFONT titleBarFont    = nullptr;
    HFONT bannerTitleFont = nullptr;
    HFONT uiFont          = nullptr;
    HFONT uiBoldFont      = nullptr;
    HFONT uiSmallFont     = nullptr;
    HFONT monoFont        = nullptr;
    HFONT jpFont          = nullptr;

    Gdiplus::Image* banner = nullptr;
    std::array<Gdiplus::Image*, kKuroEmoteCount> emotes{};
    bool hasAnyEmote = false;

    void initFonts() {
        auto makeFont = [](int height, int weight, BOOL italic, const wchar_t* face) -> HFONT {
            return CreateFontW(height, 0, 0, 0, weight, italic, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
        };
        titleBarFont    = makeFont(-12, FW_BOLD,   FALSE, L"Tahoma");
        bannerTitleFont = makeFont(-28, FW_BOLD,   TRUE,  L"Tahoma");
        uiFont          = makeFont(-12, FW_NORMAL, FALSE, L"Tahoma");
        uiBoldFont      = makeFont(-12, FW_BOLD,   FALSE, L"Tahoma");
        uiSmallFont     = makeFont(-11, FW_NORMAL, FALSE, L"Tahoma");
        monoFont        = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Lucida Console");
        jpFont          = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                      SHIFTJIS_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_MODERN, L"MS Gothic");
    }

    void loadAssets(const std::wstring& bannerPath) {
        if (!bannerPath.empty()) {
            Gdiplus::Image* img = Gdiplus::Image::FromFile(bannerPath.c_str());
            if (img && img->GetLastStatus() == Gdiplus::Ok) {
                banner = img;
            } else {
                delete img;
            }

            std::error_code ec;
            const std::filesystem::path assetsDir = std::filesystem::path(bannerPath).parent_path();
            const std::filesystem::path emotesDir = assetsDir / L"emotes";
            if (std::filesystem::exists(emotesDir, ec)) {
                for (uint32_t i = 0u; i < kKuroEmoteCount; ++i) {
                    const std::filesystem::path p = emotesDir / (L"kuro-emote-" + std::to_wstring(i) + L".png");
                    Gdiplus::Image* e = Gdiplus::Image::FromFile(p.c_str());
                    if (e && e->GetLastStatus() == Gdiplus::Ok) {
                        emotes[i] = e;
                        hasAnyEmote = true;
                    } else {
                        delete e;
                    }
                }
            }
        }
    }

    void releaseBackbuffer() noexcept {
        if (backDc) {
            if (oldBackBmp) {
                SelectObject(backDc, oldBackBmp);
                oldBackBmp = nullptr;
            }
            DeleteDC(backDc);
            backDc = nullptr;
        }
        if (backBmp) {
            DeleteObject(backBmp);
            backBmp = nullptr;
        }
        backW = 0;
        backH = 0;
        invalidateBackbuffer(backbufferSync);
    }

    void releaseResources() noexcept {
        releaseBackbuffer();
        if (banner) { delete banner; banner = nullptr; }
        for (auto*& e : emotes) {
            if (e) { delete e; e = nullptr; }
        }
        hasAnyEmote = false;
        auto delFont = [](HFONT& f) {
            if (f) { DeleteObject(f); f = nullptr; }
        };
        delFont(titleBarFont);
        delFont(bannerTitleFont);
        delFont(uiFont);
        delFont(uiBoldFont);
        delFont(uiSmallFont);
        delFont(monoFont);
        delFont(jpFont);
    }
};

// =========================================================================
// Low-level Crisp Win98 Drawing Primitives
// =========================================================================
void fillRectColor(HDC hdc, const RECT& rc, COLORREF color) {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(hdc, &rc, brush);
    DeleteObject(brush);
}

void fillRectColor(HDC hdc, int l, int t, int r, int b, COLORREF color) {
    fillRectColor(hdc, RECT{l, t, r, b}, color);
}

void drawTextWide(HDC hdc, HFONT font, COLORREF color, const std::wstring& wide, RECT rc, UINT format, int margin = 0) {
    if (wide.empty()) return;
    rc.left += margin;
    rc.right -= margin;
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextW(hdc, wide.c_str(), static_cast<int>(wide.size()), &rc, format | DT_END_ELLIPSIS | DT_NOPREFIX);
}

void drawTextUtf8(HDC hdc, HFONT font, COLORREF color, const std::string& value, RECT rc, UINT format, int margin = 0) {
    drawTextWide(hdc, font, color, widen(value), rc, format, margin);
}

int measureTextWidth(HDC hdc, HFONT font, const std::wstring& wide) {
    if (wide.empty()) return 0;
    SelectObject(hdc, font);
    SIZE sz{};
    GetTextExtentPoint32W(hdc, wide.c_str(), static_cast<int>(wide.size()), &sz);
    return sz.cx;
}

// Fast 4x4 Bayer ordered-dithered 256/16-bit pixelated horizontal gradient (2-stop or 3-stop).
void fillDitheredGradient3(HDC hdc, const RECT& rc, RgbColor c0, RgbColor c1, RgbColor c2, int pixelScale = 2) {
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    std::vector<uint32_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h));
    const float invW = (w > 1) ? (1.0f / static_cast<float>(w - 1)) : 0.0f;

    for (int y = 0; y < h; ++y) {
        uint32_t* rowPtr = pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            const float u = static_cast<float>(x) * invW;
            RgbColor col{};
            if (u <= 0.5f) {
                col = sampleBayerDitheredGradient(x, y, c0, c1, u * 2.0f, pixelScale);
            } else {
                col = sampleBayerDitheredGradient(x, y, c1, c2, (u - 0.5f) * 2.0f, pixelScale);
            }
            // Top-down 32-bit DIB is BGRA (0x00RRGGBB in little-endian uint32_t).
            rowPtr[x] = (static_cast<uint32_t>(col.r) << 16u) |
                        (static_cast<uint32_t>(col.g) << 8u) |
                        static_cast<uint32_t>(col.b);
        }
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;  // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    StretchDIBits(hdc, rc.left, rc.top, w, h, 0, 0, w, h, pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
}

void fillDitheredGradient(HDC hdc, const RECT& rc, RgbColor c0, RgbColor c1, int pixelScale = 2) {
    const RgbColor mid{
        static_cast<uint8_t>((static_cast<int>(c0.r) + static_cast<int>(c1.r)) / 2),
        static_cast<uint8_t>((static_cast<int>(c0.g) + static_cast<int>(c1.g)) / 2),
        static_cast<uint8_t>((static_cast<int>(c0.b) + static_cast<int>(c1.b)) / 2),
    };
    fillDitheredGradient3(hdc, rc, c0, mid, c1, pixelScale);
}

// Classic Win98 3D bevels (0px radius everywhere, crisp 1px ridge option)
void drawBevelOut(HDC hdc, const RECT& rc, COLORREF face = kColWinFace, bool darkOutline = false) {
    RECT r = rc;
    if (darkOutline) {
        fillRectColor(hdc, r, kColWinDark);
        r.left += 1; r.top += 1; r.right -= 1; r.bottom -= 1;
    }
    fillRectColor(hdc, r, face);
    // Outer top/left light, bottom/right dark
    fillRectColor(hdc, r.left, r.top, r.right, r.top + 1, kColWinLight);
    fillRectColor(hdc, r.left, r.top, r.left + 1, r.bottom, kColWinLight);
    fillRectColor(hdc, r.left, r.bottom - 1, r.right, r.bottom, kColWinDark);
    fillRectColor(hdc, r.right - 1, r.top, r.right, r.bottom, kColWinDark);
    // Inner top/left hilite, bottom/right shadow
    fillRectColor(hdc, r.left + 1, r.top + 1, r.right - 1, r.top + 2, kColWinHilite);
    fillRectColor(hdc, r.left + 1, r.top + 1, r.left + 2, r.bottom - 1, kColWinHilite);
    fillRectColor(hdc, r.left + 1, r.bottom - 2, r.right - 1, r.bottom - 1, kColWinShadow);
    fillRectColor(hdc, r.right - 2, r.top + 1, r.right - 1, r.bottom - 1, kColWinShadow);
}

void drawBevelIn(HDC hdc, const RECT& rc, COLORREF fillCol) {
    fillRectColor(hdc, rc, fillCol);
    // Outer top/left shadow, bottom/right light
    fillRectColor(hdc, rc.left, rc.top, rc.right, rc.top + 1, kColWinShadow);
    fillRectColor(hdc, rc.left, rc.top, rc.left + 1, rc.bottom, kColWinShadow);
    fillRectColor(hdc, rc.left, rc.bottom - 1, rc.right, rc.bottom, kColWinLight);
    fillRectColor(hdc, rc.right - 1, rc.top, rc.right, rc.bottom, kColWinLight);
    // Inner top/left dark, bottom/right hilite
    fillRectColor(hdc, rc.left + 1, rc.top + 1, rc.right - 1, rc.top + 2, kColWinDark);
    fillRectColor(hdc, rc.left + 1, rc.top + 1, rc.left + 2, rc.bottom - 1, kColWinDark);
    fillRectColor(hdc, rc.left + 1, rc.bottom - 2, rc.right - 1, rc.bottom - 1, kColWinHilite);
    fillRectColor(hdc, rc.right - 2, rc.top + 1, rc.right - 1, rc.bottom - 1, kColWinHilite);
}

void drawBevelThinIn(HDC hdc, const RECT& rc, COLORREF fillCol, bool paintFill = true) {
    if (paintFill) fillRectColor(hdc, rc, fillCol);
    fillRectColor(hdc, rc.left, rc.top, rc.right, rc.top + 1, kColWinShadow);
    fillRectColor(hdc, rc.left, rc.top, rc.left + 1, rc.bottom, kColWinShadow);
    fillRectColor(hdc, rc.left, rc.bottom - 1, rc.right, rc.bottom, kColWinLight);
    fillRectColor(hdc, rc.right - 1, rc.top, rc.right, rc.bottom, kColWinLight);
}

void drawEtchedGroupBox(HDC hdc, const RECT& rc, const std::string& title, HFONT font) {
    const int boxTop = rc.top + 6;
    // Outer shadow rect
    fillRectColor(hdc, rc.left, boxTop, rc.right - 1, boxTop + 1, kColWinShadow);
    fillRectColor(hdc, rc.left, boxTop, rc.left + 1, rc.bottom - 1, kColWinShadow);
    fillRectColor(hdc, rc.left, rc.bottom - 2, rc.right - 1, rc.bottom - 1, kColWinShadow);
    fillRectColor(hdc, rc.right - 2, boxTop, rc.right - 1, rc.bottom - 1, kColWinShadow);
    // Offset +1px highlight rect
    fillRectColor(hdc, rc.left + 1, boxTop + 1, rc.right - 2, boxTop + 2, kColWinLight);
    fillRectColor(hdc, rc.left + 1, boxTop + 1, rc.left + 2, rc.bottom - 2, kColWinLight);
    fillRectColor(hdc, rc.left, rc.bottom - 1, rc.right, rc.bottom, kColWinLight);
    fillRectColor(hdc, rc.right - 1, boxTop, rc.right, rc.bottom, kColWinLight);

    const std::wstring wide = widen(title);
    const int tw = measureTextWidth(hdc, font, wide);
    RECT labelBg{rc.left + 10, rc.top, rc.left + 10 + tw + 8, rc.top + 14};
    fillRectColor(hdc, labelBg, kColWinFace);
    drawTextWide(hdc, font, kColWinText, wide, labelBg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// =========================================================================
// Crisp 16x16 / Mini Pixel Art Icons (ported from Win98 mockup SVG rect grids)
// =========================================================================
void drawPixelMonitorIcon(HDC hdc, int ox, int oy) {
    fillRectColor(hdc, ox + 1, oy + 1, ox + 15, oy + 12, kColWinDark);
    fillRectColor(hdc, ox + 2, oy + 2, ox + 14, oy + 11, kColWinFace);
    fillRectColor(hdc, ox + 3, oy + 3, ox + 13, oy + 10, RGB(52, 89, 168));
    fillRectColor(hdc, ox + 4, oy + 4, ox + 6,  oy + 5,  kColNeonStrap);
    fillRectColor(hdc, ox + 4, oy + 6, ox + 10, oy + 7,  RGB(255, 255, 255));
    fillRectColor(hdc, ox + 4, oy + 8, ox + 8,  oy + 9,  kColEyePink);
    fillRectColor(hdc, ox + 5, oy + 12, ox + 11, oy + 13, kColWinDark);
    fillRectColor(hdc, ox + 3, oy + 13, ox + 13, oy + 15, kColWinFace);
    fillRectColor(hdc, ox + 3, oy + 15, ox + 13, oy + 16, kColWinDark);
}

void drawPixelHeartSmall(HDC hdc, int ox, int oy, COLORREF fillCol) {
    // 9x8 crisp pixel heart
    fillRectColor(hdc, ox + 1, oy + 0, ox + 3, oy + 1, kColWinDark);
    fillRectColor(hdc, ox + 5, oy + 0, ox + 7, oy + 1, kColWinDark);
    fillRectColor(hdc, ox + 0, oy + 1, ox + 1, oy + 4, kColWinDark);
    fillRectColor(hdc, ox + 7, oy + 1, ox + 8, oy + 4, kColWinDark);
    fillRectColor(hdc, ox + 3, oy + 1, ox + 5, oy + 2, kColWinDark);
    fillRectColor(hdc, ox + 1, oy + 1, ox + 3, oy + 4, fillCol);
    fillRectColor(hdc, ox + 5, oy + 1, ox + 7, oy + 4, fillCol);
    fillRectColor(hdc, ox + 3, oy + 2, ox + 5, oy + 5, fillCol);
    fillRectColor(hdc, ox + 2, oy + 2, ox + 3, oy + 3, RGB(255, 255, 255));
    fillRectColor(hdc, ox + 1, oy + 4, ox + 7, oy + 5, fillCol);
    fillRectColor(hdc, ox + 2, oy + 5, ox + 6, oy + 6, fillCol);
    fillRectColor(hdc, ox + 3, oy + 6, ox + 5, oy + 7, fillCol);
    fillRectColor(hdc, ox + 1, oy + 5, ox + 2, oy + 6, kColWinDark);
    fillRectColor(hdc, ox + 6, oy + 5, ox + 7, oy + 6, kColWinDark);
    fillRectColor(hdc, ox + 2, oy + 6, ox + 3, oy + 7, kColWinDark);
    fillRectColor(hdc, ox + 5, oy + 6, ox + 6, oy + 7, kColWinDark);
    fillRectColor(hdc, ox + 3, oy + 7, ox + 5, oy + 8, kColWinDark);
}

void drawPixelEnvelope(HDC hdc, int ox, int oy) {
    fillRectColor(hdc, ox, oy, ox + 11, oy + 8, kColWinDark);
    fillRectColor(hdc, ox + 1, oy + 1, ox + 10, oy + 7, RGB(255, 255, 255));
    // Red V flap
    fillRectColor(hdc, ox + 1, oy + 1, ox + 2, oy + 2, kColCrimson);
    fillRectColor(hdc, ox + 2, oy + 2, ox + 3, oy + 3, kColCrimson);
    fillRectColor(hdc, ox + 3, oy + 3, ox + 4, oy + 4, kColCrimson);
    fillRectColor(hdc, ox + 4, oy + 4, ox + 7, oy + 5, kColCrimson);
    fillRectColor(hdc, ox + 7, oy + 3, ox + 8, oy + 4, kColCrimson);
    fillRectColor(hdc, ox + 8, oy + 2, ox + 9, oy + 3, kColCrimson);
    fillRectColor(hdc, ox + 9, oy + 1, ox + 10, oy + 2, kColCrimson);
}

void drawPixelStarburst(HDC hdc, int ox, int oy) {
    // 14x14 retro 90s web-ad starburst star
    fillRectColor(hdc, ox + 6, oy + 0, ox + 8, oy + 14, kColWinDark);
    fillRectColor(hdc, ox + 0, oy + 6, ox + 14, oy + 8, kColWinDark);
    fillRectColor(hdc, ox + 2, oy + 2, ox + 12, oy + 12, kColWinDark);
    fillRectColor(hdc, ox + 6, oy + 1, ox + 8, oy + 13, kColAccentGold);
    fillRectColor(hdc, ox + 1, oy + 6, ox + 13, oy + 8, kColAccentGold);
    fillRectColor(hdc, ox + 3, oy + 3, ox + 11, oy + 11, kColAccentGold);
    fillRectColor(hdc, ox + 5, oy + 5, ox + 9, oy + 9, RGB(255, 255, 255));
    fillRectColor(hdc, ox + 6, oy + 6, ox + 8, oy + 8, kColCrimson);
}

void drawWin98CaptionButtons(HDC hdc, int rightEdge, int topY) {
    constexpr int bw = 16;
    constexpr int bh = 14;
    const RECT closeRc{rightEdge - bw, topY, rightEdge, topY + bh};
    const RECT maxRc{closeRc.left - 2 - bw, topY, closeRc.left - 2, topY + bh};
    const RECT minRc{maxRc.left - 1 - bw, topY, maxRc.left - 1, topY + bh};

    drawBevelOut(hdc, minRc, kColWinFace, false);
    drawBevelOut(hdc, maxRc, kColWinFace, false);
    drawBevelOut(hdc, closeRc, kColWinFace, false);

    // Minimize bar
    fillRectColor(hdc, minRc.left + 4, minRc.bottom - 5, minRc.right - 5, minRc.bottom - 3, kColWinDark);
    // Maximize box
    fillRectColor(hdc, maxRc.left + 3, maxRc.top + 3, maxRc.right - 4, maxRc.top + 5, kColWinDark);
    fillRectColor(hdc, maxRc.left + 3, maxRc.top + 3, maxRc.left + 4, maxRc.bottom - 4, kColWinDark);
    fillRectColor(hdc, maxRc.right - 5, maxRc.top + 3, maxRc.right - 4, maxRc.bottom - 4, kColWinDark);
    fillRectColor(hdc, maxRc.left + 3, maxRc.bottom - 4, maxRc.right - 4, maxRc.bottom - 3, kColWinDark);
    // Close X (crisp 2px strokes)
    for (int d = 0; d < 6; ++d) {
        fillRectColor(hdc, closeRc.left + 4 + d, closeRc.top + 4 + d, closeRc.left + 6 + d, closeRc.top + 5 + d, kColWinDark);
        fillRectColor(hdc, closeRc.right - 6 - d, closeRc.top + 4 + d, closeRc.right - 4 - d, closeRc.top + 5 + d, kColWinDark);
    }
}

void drawWin98Checkbox(HDC hdc, int x, int y, bool checked, bool selected, bool disabled) {
    const RECT box{x, y, x + 11, y + 11};
    if (selected) {
        fillRectColor(hdc, box, RGB(255, 255, 255));
        fillRectColor(hdc, box.left + 1, box.top + 1, box.right - 1, box.bottom - 1,
                      disabled ? kColWinFaceDark : kColPaper);
    } else {
        drawBevelIn(hdc, box, disabled ? kColWinFaceDark : kColPaper);
    }
    if (checked) {
        const COLORREF tickCol = disabled ? kColWinDisabled : kColCrimson;
        fillRectColor(hdc, x + 2, y + 5, x + 4, y + 7, tickCol);
        fillRectColor(hdc, x + 3, y + 6, x + 5, y + 8, tickCol);
        fillRectColor(hdc, x + 4, y + 7, x + 6, y + 9, tickCol);
        fillRectColor(hdc, x + 5, y + 5, x + 7, y + 8, tickCol);
        fillRectColor(hdc, x + 6, y + 4, x + 8, y + 6, tickCol);
        fillRectColor(hdc, x + 7, y + 3, x + 9, y + 5, tickCol);
    }
}

void drawSquareLed(HDC hdc, int x, int y, bool on, COLORREF onColor = kColAccentRed) {
    fillRectColor(hdc, x, y, x + 9, y + 9, kColWinDark);
    fillRectColor(hdc, x + 1, y + 1, x + 8, y + 8, on ? onColor : RGB(96, 82, 98));
    if (on) {
        fillRectColor(hdc, x + 2, y + 2, x + 4, y + 4, RGB(255, 232, 240));
    }
}

int drawKeycap(HDC hdc, int x, int y, const std::string& cap, HFONT font) {
    const std::wstring w = widen(cap);
    const int tw = measureTextWidth(hdc, font, w);
    const int bw = std::max(16, tw + 8);
    const RECT rc{x, y, x + bw, y + 16};
    drawBevelOut(hdc, rc, kColWinFace, false);
    drawTextWide(hdc, font, kColWinText, w, rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    return bw;
}

bool rowLooksChecked(const Row& row) {
    if (row.kind != RowKind::Toggle) return false;
    return row.value == "ON" || row.value.rfind("ON ", 0) == 0 || row.value == "Active";
}

std::string formatRowValueDisplay(const Row& row) {
    switch (row.kind) {
    case RowKind::Link:   return row.value + " >>";
    case RowKind::Choice: return "< " + row.value + " >";
    case RowKind::Adjust: return "< " + row.value + " >";
    default:              return row.value;
    }
}

std::string formatActionButtonLabel(const Row& row) {
    if (!row.enabled && row.kind != RowKind::Info) return "Locked";
    switch (row.kind) {
    case RowKind::Link:   return "Open >>";
    case RowKind::Toggle: return "Toggle";
    case RowKind::Choice: return "< Change >";
    case RowKind::Adjust: return "< Adjust >";
    case RowKind::Action: return "Run";
    default:              return "Info";
    }
}

// =========================================================================
// Main Win98 E-Girl Panel Renderer (940 x 560)
// =========================================================================
void drawPanel(HDC hdc, PaintState& st) {
    // 1. Outer classic Win98 3D bevel window frame (pink-tinted face + 1px dark ridge)
    drawBevelOut(hdc, {0, 0, kPanelWidth, kPanelHeight}, kColWinFace, true);

    // 2. Active Win98 titlebar with 256/16-bit Bayer dithered red->blue gradient
    const RECT titleRc{4, 4, kPanelWidth - 4, 26};
    fillDitheredGradient(hdc, titleRc, kGradTitleFrom, kGradTitleTo, 2);
    drawPixelMonitorIcon(hdc, 8, 7);
    const std::string titleText = st.snap.devMode
        ? "Kuro MDRenu - Unified VISE menu  v0.2.4  [DEV MODE]"
        : "Kuro MDRenu - Unified VISE menu  v0.2.4";
    // Crisp 1px dark shadow for maximum readability on dithered titlebar
    drawTextUtf8(hdc, st.titleBarFont, kColWinDark, titleText,
                 {29, 5, kPanelWidth - 68, 27}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.titleBarFont, RGB(255, 255, 255), titleText,
                 {28, 4, kPanelWidth - 69, 26}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawWin98CaptionButtons(hdc, kPanelWidth - 8, 8);

    // 3. Danmaku visitor ticker strip on dark navy with subtle CRT scanlines
    const RECT danmakuRc{4, 27, kPanelWidth - 4, 44};
    fillRectColor(hdc, danmakuRc, kColBoardNavy);
    fillRectColor(hdc, danmakuRc.left, danmakuRc.top, danmakuRc.right, danmakuRc.top + 1, kColWinDark);
    fillRectColor(hdc, danmakuRc.left, danmakuRc.bottom - 1, danmakuRc.right, danmakuRc.bottom, kColWinDark);
    for (int sy = danmakuRc.top + 2; sy < danmakuRc.bottom - 1; sy += 3) {
        fillRectColor(hdc, danmakuRc.left + 1, sy, danmakuRc.right - 1, sy + 1, RGB(12, 13, 20));
    }
    const std::string marqueeHotkeyText =
        "press " + (st.snap.hotkeyLabel.empty() ? std::string("F11") : st.snap.hotkeyLabel) + " ~";
    struct DanmakuSeg { const char* text; COLORREF color; };
    const DanmakuSeg segs[] = {
        {" + ", kColNeonDeep},
        {"kuro pls", kColEyePink},
        {" + ", kColNeonDeep},
        {"she's live again", kColNeonStrap},
        {" + ", kColNeonDeep},
        {"don't @ me", kColEyeBlue},
        {" + ", kColNeonDeep},
        {"story lock when??", kColNeonStrap},
        {" ++ ", kColNeonDeep},
        {"no forced cam ok", kColEyePink},
        {" + ", kColNeonDeep},
        {"best viewed 800x600 @ 16-bit", kColEyeBlue},
        {" + ", kColNeonDeep},
        {marqueeHotkeyText.c_str(), kColNeonStrap},
    };
    int dx = danmakuRc.left + 8;
    for (const auto& s : segs) {
        const std::wstring ws = widen(s.text);
        const int sw = measureTextWidth(hdc, st.monoFont, ws);
        if (dx + sw >= danmakuRc.right - 6) break;
        drawTextWide(hdc, st.monoFont, s.color, ws,
                     {dx, danmakuRc.top + 1, dx + sw + 2, danmakuRc.bottom - 1},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        dx += sw;
    }

    // 4. Classic Win98 Menu Bar (File Edit View Favorites Help)
    const RECT menuBarRc{6, 45, kPanelWidth - 6, 63};
    fillRectColor(hdc, menuBarRc, kColWinFace);
    const char* menuItems[] = {"File", "Edit", "View", "Favorites", "Help"};
    int mx = 10;
    for (const char* item : menuItems) {
        const std::wstring wi = widen(item);
        const int tw = measureTextWidth(hdc, st.uiFont, wi);
        const int iw = tw + 12;
        drawTextWide(hdc, st.uiFont, kColWinText, wi,
                     {mx, menuBarRc.top, mx + iw, menuBarRc.bottom},
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        // Classic Win98 accelerator underline on exact glyph ('a' for Favorites, first char otherwise)
        const int textStartX = mx + (iw - tw) / 2;
        const bool isFav = (item[0] == 'F' && item[1] == 'a');
        const int uStart = textStartX + (isFav ? measureTextWidth(hdc, st.uiFont, L"F") : 0);
        const int uWidth = measureTextWidth(hdc, st.uiFont, isFav ? L"a" : wi.substr(0, 1));
        fillRectColor(hdc, uStart, menuBarRc.bottom - 3, uStart + uWidth, menuBarRc.bottom - 2, kColWinText);
        mx += iw;
    }
    drawTextUtf8(hdc, st.monoFont, kColWinTextSoft,
                 "win98 e-girl edition  |  Sun VIulcan x Helios",
                 {540, menuBarRc.top, kPanelWidth - 12, menuBarRc.bottom},
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // 5. Re-framed Main Banner (16-bit Bayer dithered backdrop + clearly visible Kuro rotating 9 emotes)
    const RECT bannerRc{6, 64, kPanelWidth - 6, 160};
    fillDitheredGradient3(hdc, bannerRc, kGradBannerLeft, kGradBannerMid, kGradBannerRight, 2);
    // Subtle retro pixel sparkles across left banner backdrop
    const int sparkles[][2] = {
        {32, 72}, {178, 70}, {340, 76}, {470, 72}, {540, 86},
        {48, 146}, {260, 148}, {430, 144}, {590, 74}, {620, 142},
    };
    for (const auto& sp : sparkles) {
        const COLORREF scol = (sp[0] % 3 == 0) ? kColAccentCyan : kColEyePink;
        fillRectColor(hdc, sp[0], sp[1], sp[0] + 2, sp[1] + 2, scol);
    }

    // Banner Title with hard 2px red + 4px blue retro pixel shadow (zero blur)
    const RECT bTitleRc{20, 70, 560, 110};
    drawTextUtf8(hdc, st.bannerTitleFont, kColAccentBlue, "Kuro MDRenu",
                 {bTitleRc.left + 4, bTitleRc.top + 4, bTitleRc.right + 4, bTitleRc.bottom + 4},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.bannerTitleFont, kColAccentRed, "Kuro MDRenu",
                 {bTitleRc.left + 2, bTitleRc.top + 2, bTitleRc.right + 2, bTitleRc.bottom + 2},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.bannerTitleFont, RGB(255, 255, 255), "Kuro MDRenu",
                 bTitleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Banner subtitle (symmetrical spacing around pixel heart)
    const std::wstring subLeft = L"~*~ unified VISE menu ~*~";
    const int subLeftW = measureTextWidth(hdc, st.monoFont, subLeft);
    drawTextWide(hdc, st.monoFont, kColAccentCyan, subLeft,
                 {22, 112, 22 + subLeftW + 2, 128}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const int heartX = 22 + subLeftW + 8;
    drawPixelHeartSmall(hdc, heartX, 116, kColNeonStrap);
    drawTextUtf8(hdc, st.monoFont, kColEyePink, "Sun VIulcan",
                 {heartX + 16, 112, 420, 128}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Rotating emote mood badge on left side of banner
    const uint32_t curEmote = st.snap.emoteIndex % kKuroEmoteCount;
    char camTag[96]{};
    std::snprintf(camTag, sizeof(camTag), "CAM %02u/%02u  |  mood: %s",
                  static_cast<unsigned>(curEmote + 1u),
                  static_cast<unsigned>(kKuroEmoteCount),
                  lookupKuroEmoteCaption(curEmote));
    const RECT moodRc{22, 134, 344, 152};
    fillRectColor(hdc, moodRc, RGB(18, 10, 34));
    drawBevelThinIn(hdc, moodRc, RGB(18, 10, 34), false);
    fillRectColor(hdc, moodRc.left + 5, moodRc.top + 6, moodRc.left + 11, moodRc.top + 12, kColNeonStrap);
    drawTextUtf8(hdc, st.monoFont, kColEyePink, camTag,
                 {moodRc.left + 16, moodRc.top, moodRc.right - 4, moodRc.bottom},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Right side of banner: Kuro's full face clearly visible + rotating 9-emote gallery!
    Gdiplus::Graphics gfx(hdc);
    gfx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    if (st.hasAnyEmote) {
        const uint32_t prevEmote = (curEmote + kKuroEmoteCount - 1u) % kKuroEmoteCount;
        const uint32_t nextEmote = (curEmote + 1u) % kKuroEmoteCount;

        auto drawFramedEmote = [&](uint32_t idx, const RECT& frameRc, bool featured) {
            if (featured) {
                drawBevelOut(hdc, frameRc, kColWinFace, true);
                const RECT inner{frameRc.left + 3, frameRc.top + 3, frameRc.right - 3, frameRc.bottom - 3};
                fillRectColor(hdc, inner, kColBoardNavy);
                if (st.emotes[idx]) {
                    gfx.DrawImage(st.emotes[idx],
                                  static_cast<INT>(inner.left), static_cast<INT>(inner.top),
                                  static_cast<INT>(inner.right - inner.left), static_cast<INT>(inner.bottom - inner.top));
                }
                // Crisp non-truncated LIVE badge in top-left corner of featured frame
                const RECT liveBadge{inner.left + 2, inner.top + 2, inner.left + 44, inner.top + 14};
                fillRectColor(hdc, liveBadge, RGB(18, 10, 26));
                fillRectColor(hdc, liveBadge.left + 3, liveBadge.top + 4, liveBadge.left + 7, liveBadge.top + 8, kColAccentRed);
                drawTextUtf8(hdc, st.uiSmallFont, RGB(255, 255, 255), "LIVE",
                             {liveBadge.left + 10, liveBadge.top, liveBadge.right - 2, liveBadge.bottom},
                             DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            } else {
                drawBevelThinIn(hdc, frameRc, kColBoardNavy, true);
                const RECT inner{frameRc.left + 2, frameRc.top + 2, frameRc.right - 2, frameRc.bottom - 2};
                if (st.emotes[idx]) {
                    gfx.DrawImage(st.emotes[idx],
                                  static_cast<INT>(inner.left), static_cast<INT>(inner.top),
                                  static_cast<INT>(inner.right - inner.left), static_cast<INT>(inner.bottom - inner.top));
                    // Gentle dark plum veil so featured emote stays the clear hero
                    Gdiplus::SolidBrush veil(Gdiplus::Color(86, 20, 10, 34));
                    gfx.FillRectangle(&veil,
                                      static_cast<INT>(inner.left), static_cast<INT>(inner.top),
                                      static_cast<INT>(inner.right - inner.left), static_cast<INT>(inner.bottom - inner.top));
                }
            }
        };

        // Prev & Next peek thumbnails + Hero featured 86x86 full-face Kuro portrait
        drawFramedEmote(prevEmote, {698, 82, 756, 140}, false);
        drawFramedEmote(nextEmote, {764, 82, 822, 140}, false);
        drawFramedEmote(curEmote,  {834, 69, 922, 157}, true);
        // Tiny filmstrip labels under the two peek frames
        drawTextUtf8(hdc, st.monoFont, kColEyeBlue, "PREV",
                     {698, 141, 756, 155}, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        drawTextUtf8(hdc, st.monoFont, kColEyePink, "NEXT",
                     {764, 141, 822, 155}, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (st.banner) {
        // Properly framed fallback from kuro-banner.png (crop right 230x150 Kuro face cleanly)
        const int bw = static_cast<int>(st.banner->GetWidth());
        const int bh = static_cast<int>(st.banner->GetHeight());
        const int srcW = std::min(bw, 240);
        const int srcX = std::max(0, bw - srcW);
        const RECT fallbackFrame{778, 69, 922, 157};
        drawBevelOut(hdc, fallbackFrame, kColWinFace, true);
        const RECT inner{fallbackFrame.left + 3, fallbackFrame.top + 3, fallbackFrame.right - 3, fallbackFrame.bottom - 3};
        gfx.DrawImage(st.banner,
                      Gdiplus::Rect(inner.left, inner.top, inner.right - inner.left, inner.bottom - inner.top),
                      srcX, 0, srcW, bh, Gdiplus::UnitPixel);
    }
    drawBevelThinIn(hdc, bannerRc, 0, false);

    // 6. Creative Non-Seizure Late-90s "You Are The 1,000,000th Visitor!" DevMode Ad Banner
    int tabsTop = 165;
    if (st.snap.devMode) {
        const RECT adRc{6, 164, kPanelWidth - 6, 198};
        fillRectColor(hdc, adRc, kColWinDark);
        const RECT adInner{adRc.left + 2, adRc.top + 2, adRc.right - 2, adRc.bottom - 2};
        fillDitheredGradient3(hdc, adInner, kGradAdLeft, kGradAdMid, kGradAdRight, 2);

        // Classic 90s web-ad dashed gold/magenta inner coupon border (completely static, zero seizures!)
        for (int ax = static_cast<int>(adInner.left) + 2; ax < static_cast<int>(adInner.right) - 2; ax += 8) {
            const int dashEnd = std::min<int>(ax + 4, static_cast<int>(adInner.right) - 2);
            fillRectColor(hdc, ax, static_cast<int>(adInner.top) + 1, dashEnd, static_cast<int>(adInner.top) + 3, kColWinDark);
            fillRectColor(hdc, ax, static_cast<int>(adInner.bottom) - 3, dashEnd, static_cast<int>(adInner.bottom) - 1, kColWinDark);
        }

        // Left pixel starburst + WINNER badge
        drawPixelStarburst(hdc, adInner.left + 6, adInner.top + 8);
        const RECT winTag{adInner.left + 24, adInner.top + 6, adInner.left + 106, adInner.bottom - 6};
        fillRectColor(hdc, winTag, kColCrimson);
        fillRectColor(hdc, winTag.left, winTag.top, winTag.right, winTag.top + 1, kColAccentGold);
        fillRectColor(hdc, winTag.left, winTag.bottom - 1, winTag.right, winTag.bottom, kColAccentGold);
        fillRectColor(hdc, winTag.left, winTag.top, winTag.left + 1, winTag.bottom, kColAccentGold);
        fillRectColor(hdc, winTag.right - 1, winTag.top, winTag.right, winTag.bottom, kColAccentGold);
        drawTextUtf8(hdc, st.uiBoldFont, kColAccentGold, "WINNER!!", winTag, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Center crisp readable cream plate with the exact DevMode warning
        const RECT plate{adInner.left + 112, adInner.top + 5, adInner.right - 134, adInner.bottom - 5};
        fillRectColor(hdc, plate, kColWinDark);
        fillRectColor(hdc, plate.left + 1, plate.top + 1, plate.right - 1, plate.bottom - 1, RGB(255, 249, 214));
        drawTextUtf8(hdc, st.uiBoldFont, kColCrimson,
                     "YOU ARE THE 1,000,000th DEV TESTER!",
                     {plate.left + 8, plate.top + 1, plate.left + 266, plate.bottom - 1},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawTextUtf8(hdc, st.uiFont, kColWinDark,
                     "Don't report issues with this on unless told to do so.",
                     {plate.left + 270, plate.top + 1, plate.right - 6, plate.bottom - 1},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Right faux Win98 pop-up ad CTA button
        const RECT claimBtn{adInner.right - 126, adInner.top + 5, adInner.right - 6, adInner.bottom - 5};
        drawBevelOut(hdc, claimBtn, kColAccentGold, true);
        drawTextUtf8(hdc, st.uiBoldFont, kColWinDark, "CLICK 2 TEST!", claimBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        tabsTop = 202;
    }

    // 7. Classic Win98 Tab Strip (synced with all active MenuModel pages)
    struct TabSpec { Page page; const char* title; };
    std::vector<TabSpec> tabs = {
        {Page::Home,            "Home"},
        // Disabled (redundant with VISE): uncomment to restore Profile / Restricted tabs.
        // {Page::Criminal,        "Profile"},
        {Page::Focus,           "Focus"},
        {Page::PlayerControl,   "PlayerCtrl"},
        {Page::CameraFix,       "NoCam"},
        // {Page::RestrictedAreas, "Restricted"},
        {Page::SavedVehicles,   "Garage"},
        {Page::ToolsUnlocks,    "Tools"},
    };
    if (st.snap.devMode && kEnableLegacyDevDumps) {
        tabs.push_back({Page::CyberpunkWip, "Cyberpunk"});
    }

    const int tabHeight = 22;
    const int panelTop  = tabsTop + tabHeight;
    const RECT tabPanelRc{6, panelTop, kPanelWidth - 6, 492};
    drawBevelOut(hdc, tabPanelRc, kColWinFace, false);

    const Page activeTabPage =
        (st.snap.page == Page::SavedVehicleDetail ||
         st.snap.page == Page::SavedVehicleNamePrompt ||
         st.snap.page == Page::SavedVehicleDeleteConfirm)
            ? Page::SavedVehicles
            : st.snap.page;

    int tx = 12;
    for (const auto& t : tabs) {
        const bool isActive = (t.page == activeTabPage);
        const std::wstring wt = widen(t.title);
        HFONT tf = isActive ? st.uiBoldFont : st.uiFont;
        const int tw = measureTextWidth(hdc, tf, wt) + (isActive ? 28 : 18);
        const RECT tabRc{
            tx,
            isActive ? (tabsTop - 2) : tabsTop,
            tx + tw,
            isActive ? (panelTop + 2) : panelTop
        };

        // Tab outer border & fill
        fillRectColor(hdc, tabRc, isActive ? kColWinFace : kColWinFaceDark);
        // Top & left highlight
        fillRectColor(hdc, tabRc.left, tabRc.top, tabRc.right, tabRc.top + 1, kColWinDark);
        fillRectColor(hdc, tabRc.left, tabRc.top, tabRc.left + 1, tabRc.bottom, kColWinDark);
        fillRectColor(hdc, tabRc.left + 1, tabRc.top + 1, tabRc.right - 1, tabRc.top + 2, kColWinLight);
        fillRectColor(hdc, tabRc.left + 1, tabRc.top + 1, tabRc.left + 2, tabRc.bottom, kColWinLight);
        // Right dark edge
        fillRectColor(hdc, tabRc.right - 1, tabRc.top, tabRc.right, tabRc.bottom, kColWinDark);
        fillRectColor(hdc, tabRc.right - 2, tabRc.top + 1, tabRc.right - 1, tabRc.bottom, kColWinShadow);
        if (isActive) {
            // Erase seam into tabPanelRc below
            fillRectColor(hdc, tabRc.left + 2, panelTop, tabRc.right - 2, panelTop + 3, kColWinFace);
            drawPixelHeartSmall(hdc, tabRc.left + 7, tabRc.top + 7, kColNeonStrap);
            drawTextWide(hdc, tf, kColWinText, wt,
                         {tabRc.left + 18, tabRc.top + 2, tabRc.right - 4, tabRc.bottom - 1},
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        } else {
            drawTextWide(hdc, tf, kColWinTextSoft, wt,
                         {tabRc.left + 4, tabRc.top + 2, tabRc.right - 4, tabRc.bottom},
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        tx += tw - 1;
    }

    // 8. Split Content Area: Left Grifchan/BBS Listbox + Right Etched Details GroupBox
    const int contentTop    = panelTop + 10;
    const int contentBottom = tabPanelRc.bottom - 10;
    const int footHeight    = 18;
    const RECT listBoxRc{16, contentTop, 616, contentBottom - footHeight - 4};
    drawBevelIn(hdc, listBoxRc, kColPaper);

    const int listInnerTop    = listBoxRc.top + 2;
    const int listInnerBottom = listBoxRc.bottom - 2;
    const int listInnerH      = std::max(1, listInnerBottom - listInnerTop);
    const int totalRows       = static_cast<int>(st.snap.rows.size());
    const int rowHeight       = st.snap.devMode ? 35 : 36;
    const int visibleRows     = std::max(1, listInnerH / rowHeight);
    const bool needScroll     = totalRows > visibleRows;
    const int scrollW         = needScroll ? 14 : 0;
    const int rowLeft         = listBoxRc.left + 2;
    const int rowRight        = listBoxRc.right - 2 - scrollW;

    int startIdx = 0;
    if (needScroll && st.snap.selected >= visibleRows) {
        startIdx = std::min(st.snap.selected - visibleRows + 1, totalRows - visibleRows);
    }
    const int drawCount = std::min(totalRows - startIdx, visibleRows);
    const int pageOrd   = static_cast<int>(st.snap.page);

    for (int i = 0; i < drawCount; ++i) {
        const int idx = startIdx + i;
        const Row& row = st.snap.rows[static_cast<size_t>(idx)];
        const bool selected = (idx == st.snap.selected);
        const bool disabled = (!row.enabled && row.kind != RowKind::Info);
        const RECT rRc{rowLeft, listInnerTop + i * rowHeight, rowRight, listInnerTop + (i + 1) * rowHeight};

        if (selected) {
            fillDitheredGradient(hdc, rRc, kGradSelectLeft, kGradSelectRight, 2);
            fillRectColor(hdc, rRc.left, rRc.top, rRc.left + 3, rRc.bottom, kColNeonStrap);
        } else {
            fillRectColor(hdc, rRc, (idx % 2 == 0) ? kColPaperStripe : kColPaper);
        }
        // Subtle dotted bottom divider
        for (int px = rRc.left + 4; px < rRc.right - 4; px += 3) {
            fillRectColor(hdc, px, rRc.bottom - 1, px + 1, rRc.bottom, selected ? kColNeonStrap : kColWinFaceDark);
        }

        // Checkbox tick on left
        drawWin98Checkbox(hdc, rRc.left + 7, rRc.top + 5, rowLooksChecked(row), selected, disabled);

        // Line 1: [>] Label + !TRIPCODE + right-aligned [LED] Value
        const std::string subjText = std::string(selected ? "> " : "") + row.label;
        const std::wstring subjWide = widen(subjText);
        const std::string trip = formatPostTripcode(std::string(MenuModel::pageName(st.snap.page)) + row.label);
        const std::string valDisplay = formatRowValueDisplay(row);

        const COLORREF subjCol = selected ? RGB(255, 255, 255) : (disabled ? kColWinDisabled : kColWinText);
        const COLORREF tripCol = selected ? kColEyePink : (disabled ? kColWinDisabled : kColNeonDeep);
        const COLORREF valCol  = selected ? RGB(255, 255, 255) : (disabled ? kColWinDisabled : kColWinTextSoft);

        const int valMaxLeft = rRc.right - 220;
        const int subjLeft   = rRc.left + 24;
        const int subjW      = std::min(measureTextWidth(hdc, st.uiBoldFont, subjWide) + 4, valMaxLeft - subjLeft - 56);
        drawTextWide(hdc, st.uiBoldFont, subjCol, subjWide,
                     {subjLeft, rRc.top + 2, subjLeft + std::max(20, subjW), rRc.top + 18},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        const int tripLeft = subjLeft + std::max(20, subjW) + 4;
        if (tripLeft + 46 < valMaxLeft) {
            drawTextUtf8(hdc, st.monoFont, tripCol, trip,
                         {tripLeft, rRc.top + 3, valMaxLeft - 4, rRc.top + 18},
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }

        // Right-aligned value + optional square LED for Toggle rows
        const std::wstring valWide = widen(valDisplay);
        const int valW = measureTextWidth(hdc, st.uiBoldFont, valWide);
        if (row.kind == RowKind::Toggle) {
            const int ledX = rRc.right - 8 - valW - 13;
            if (ledX > valMaxLeft - 20) {
                drawSquareLed(hdc, ledX, rRc.top + 6, rowLooksChecked(row),
                              selected ? kColAccentGold : kColAccentRed);
            }
        }
        drawTextWide(hdc, st.uiBoldFont, valCol, valWide,
                     {valMaxLeft, rRc.top + 2, rRc.right - 8, rRc.top + 18},
                     DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        // Line 2: Grifchan BBS post metadata + Kuro blurb
        char noBuf[16]{};
        std::snprintf(noBuf, sizeof(noBuf), "No.%04d", 41 + pageOrd * 9 + idx);
        const std::string stamp = formatPostTimestamp(row.label, pageOrd, idx);
        const std::string blurb = lookupKuroRowBlurb(st.snap.page, row.label, row.detail);
        const std::string subline = std::string(noBuf) + " · " + stamp + " - " + blurb;
        const COLORREF subCol = selected ? RGB(255, 224, 236) : (disabled ? kColWinDisabled : kColBoardDim);
        drawTextUtf8(hdc, st.monoFont, subCol, subline,
                     {subjLeft, rRc.top + 19, rRc.right - 8, rRc.bottom - 2},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // Classic Win98 sunken scrollbar track + raised thumb when page has > visibleRows items
    if (needScroll) {
        const RECT sbTrack{rowRight, listInnerTop, listBoxRc.right - 2, listInnerBottom};
        fillRectColor(hdc, sbTrack, kColWinFaceDark);
        // Subtle 1px checkerboard pattern on track
        for (int sy = sbTrack.top; sy < sbTrack.bottom; sy += 2) {
            for (int sx = sbTrack.left + (sy % 4 == 0 ? 0 : 1); sx < sbTrack.right; sx += 2) {
                fillRectColor(hdc, sx, sy, sx + 1, sy + 1, kColWinHilite);
            }
        }
        const int trackH = std::max<int>(1, static_cast<int>(sbTrack.bottom - sbTrack.top));
        const int thumbH = std::max(24, (trackH * visibleRows) / totalRows);
        const int maxStart = std::max(1, totalRows - visibleRows);
        const int thumbY = sbTrack.top + ((trackH - thumbH) * startIdx) / maxStart;
        drawBevelOut(hdc, {sbTrack.left, thumbY, sbTrack.right, thumbY + thumbH}, kColWinFace, false);
    }

    // Thread footer below listbox (reply count + classic green-on-black digital hit counter)
    const RECT footRc{16, listBoxRc.bottom + 3, 616, contentBottom};
    char repBuf[96]{};
    std::snprintf(repBuf, sizeof(repBuf), "replies: %d  |  it's you, don't get cocky", totalRows);
    drawTextUtf8(hdc, st.monoFont, kColWinTextSoft, repBuf,
                 {footRc.left, footRc.top, 430, footRc.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.monoFont, kColWinTextSoft, "hits",
                 {496, footRc.top, 536, footRc.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    const RECT hitRc{542, footRc.top + 1, 616, footRc.bottom - 1};
    drawBevelThinIn(hdc, hitRc, kColCounterBg, true);
    drawTextUtf8(hdc, st.monoFont, kColCounterGreen, formatHitCounterDigits(st.snap.hitCounter),
                 hitRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 9. Right Column: Classic Win98 Etched "Details" GroupBox
    const RECT detailRc{626, contentTop - 4, 924, contentBottom};
    drawEtchedGroupBox(hdc, detailRc, "Details", st.uiFont);

    std::string detTitle = MenuModel::pageName(st.snap.page);
    std::string detDesc  = "Choose an item with Up / Down.";
    std::string btnLabel = "Open >>";
    bool btnEnabled = true;
    if (st.snap.selected >= 0 && st.snap.selected < totalRows) {
        const Row& selRow = st.snap.rows[static_cast<size_t>(st.snap.selected)];
        detTitle   = selRow.label;
        detDesc    = selRow.detail;
        btnLabel   = formatActionButtonLabel(selRow);
        btnEnabled = selRow.enabled || selRow.kind == RowKind::Info;
    }

    drawTextUtf8(hdc, st.uiBoldFont, kColWinText, detTitle,
                 {detailRc.left + 12, detailRc.top + 20, detailRc.right - 12, detailRc.top + 38},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.uiFont, kColWinTextSoft, detDesc,
                 {detailRc.left + 12, detailRc.top + 42, detailRc.right - 12, detailRc.bottom - 68},
                 DT_LEFT | DT_TOP | DT_WORDBREAK);

    // Action preview button inside Details box
    const RECT detBtnRc{detailRc.left + 12, detailRc.bottom - 62, detailRc.left + 114, detailRc.bottom - 38};
    drawBevelOut(hdc, detBtnRc, btnEnabled ? kColWinFace : kColWinFaceDark, true);
    drawTextUtf8(hdc, st.uiFont, btnEnabled ? kColWinText : kColWinDisabled, btnLabel,
                 detBtnRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Sunken white status bar inside Details box
    const RECT detStatRc{detailRc.left + 12, detailRc.bottom - 32, detailRc.right - 12, detailRc.bottom - 10};
    drawBevelThinIn(hdc, detStatRc, kColPaper, true);
    drawTextUtf8(hdc, st.monoFont, kColWinText,
                 st.snap.status.empty() ? "Story Lock: ON (free roam)" : st.snap.status,
                 {detStatRc.left + 6, detStatRc.top, detStatRc.right - 6, detStatRc.bottom},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // 10. Bottom Action Bar (Feedback bar on left + SEND / 無理 / Apply buttons on right)
    const RECT fbRc{12, 497, 616, 521};
    if (!st.snap.feedback.empty()) {
        drawBevelThinIn(hdc, fbRc, RGB(255, 246, 214), true);
        fillRectColor(hdc, fbRc.left + 1, fbRc.top + 1, fbRc.left + 5, fbRc.bottom - 1, kColCrimson);
        drawTextUtf8(hdc, st.uiFont, kColWinDark, st.snap.feedback,
                     {fbRc.left + 10, fbRc.top, fbRc.right - 6, fbRc.bottom},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        drawBevelThinIn(hdc, fbRc, kColWinFaceDark, true);
        drawTextUtf8(hdc, st.monoFont, kColWinTextSoft,
                     "~*~ kuro's corner  |  16-bit dithered chrome  |  story lock armed ~*~",
                     {fbRc.left + 8, fbRc.top, fbRc.right - 6, fbRc.bottom},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    const RECT sendBtn{626, 497, 720, 521};
    const RECT nopeBtn{728, 497, 822, 521};
    const RECT applyBtn{830, 497, 924, 521};
    drawBevelOut(hdc, sendBtn,  kColWinFace, true);
    drawBevelOut(hdc, nopeBtn,  kColWinFace, true);
    drawBevelOut(hdc, applyBtn, kColWinFace, false);

    const int sendW = measureTextWidth(hdc, st.uiBoldFont, L"SEND");
    const int sendGroupX = sendBtn.left + ((sendBtn.right - sendBtn.left) - (11 + 6 + sendW)) / 2;
    drawPixelEnvelope(hdc, sendGroupX, sendBtn.top + 8);
    drawTextUtf8(hdc, st.uiBoldFont, kColWinText, "SEND",
                 {sendGroupX + 17, sendBtn.top, sendBtn.right - 4, sendBtn.bottom},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextWide(hdc, st.jpFont, kColWinText, L"\x00D7 \x7121\x7406", nopeBtn,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    // Classic Win98 disabled button embossed text
    drawTextUtf8(hdc, st.uiFont, kColWinLight, "Apply",
                 {applyBtn.left + 1, applyBtn.top + 1, applyBtn.right + 1, applyBtn.bottom + 1},
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    drawTextUtf8(hdc, st.uiFont, kColWinDisabled, "Apply", applyBtn,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 11. Classic Win98 Status Bar with Keycaps, Heterochromia Focus LEDs, Story Lock, & Helios OK
    const RECT sbKeyRc{6, 528, 574, 553};
    const RECT sbEyeRc{578, 528, 682, 553};
    const RECT sbLockRc{686, 528, 824, 553};
    const RECT sbHostRc{828, 528, kPanelWidth - 6, 553};

    drawBevelThinIn(hdc, sbKeyRc,  kColWinFace, true);
    drawBevelThinIn(hdc, sbEyeRc,  kColWinFace, true);
    drawBevelThinIn(hdc, sbLockRc, kColWinFace, true);
    drawBevelThinIn(hdc, sbHostRc, kColWinFace, true);

    // Keycap hints
    int kx = sbKeyRc.left + 6;
    const int ky = sbKeyRc.top + 4;
    auto addHint = [&](const std::string& cap, const std::string& desc) {
        kx += drawKeycap(hdc, kx, ky, cap, st.monoFont) + 4;
        const std::wstring wd = widen(desc);
        const int dw = measureTextWidth(hdc, st.uiSmallFont, wd) + 8;
        drawTextWide(hdc, st.uiSmallFont, kColWinText, wd,
                     {kx, sbKeyRc.top, kx + dw, sbKeyRc.bottom},
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        kx += dw;
    };
    addHint(st.snap.hotkeyLabel.empty() ? "F11" : st.snap.hotkeyLabel, "menu");
    addHint("Up/Dn", "move");
    addHint("Lt/Rt", "change");
    addHint("Enter", "select");
    addHint("Esc/Bksp", "back");

    // Heterochromia Focus LEDs (pink eye + blue eye)
    drawSquareLed(hdc, sbEyeRc.left + 8,  sbEyeRc.top + 8, true, kColEyePink);
    drawSquareLed(hdc, sbEyeRc.left + 21, sbEyeRc.top + 8, st.snap.focusActive, kColEyeBlue);
    drawTextUtf8(hdc, st.monoFont, kColWinTextSoft,
                 st.snap.focusActive ? "focus ON" : "focus",
                 {sbEyeRc.left + 35, sbEyeRc.top, sbEyeRc.right - 4, sbEyeRc.bottom},
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Story Lock pane
    const std::string lockLabel = !st.snap.storyLock
        ? "Story Lock: OFF"
        : (st.snap.storyBlocked ? "Story Lock: BLK" : "Story Lock: ON");
    const COLORREF lockCol = !st.snap.storyLock ? kColCrimson : kColWinText;
    drawTextUtf8(hdc, st.uiSmallFont, lockCol, lockLabel, sbLockRc,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Helios / DevMode status pane
    drawTextUtf8(hdc, st.uiSmallFont, st.snap.devMode ? kColCrimson : kColWinText,
                 st.snap.devMode ? "Helios [DEV]" : "Helios OK",
                 sbHostRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

bool ensureBackbufferRendered(HDC screenDc, PaintState& st) {
    if (!st.backDc || !st.backBmp || st.backW != kPanelWidth || st.backH != kPanelHeight) {
        st.releaseBackbuffer();
        st.backDc = CreateCompatibleDC(screenDc);
        if (!st.backDc) return false;
        st.backBmp = CreateCompatibleBitmap(screenDc, kPanelWidth, kPanelHeight);
        if (!st.backBmp) {
            st.releaseBackbuffer();
            return false;
        }
        st.oldBackBmp = SelectObject(st.backDc, st.backBmp);
        st.backW = kPanelWidth;
        st.backH = kPanelHeight;
        invalidateBackbuffer(st.backbufferSync);
    }

    // Re-render into the offscreen memory DC only when invalid or the snapshot generation advanced.
    if (shouldRedrawBackbuffer(st.backbufferSync, st.generation)) {
        drawPanel(st.backDc, st);
        markBackbufferRendered(st.backbufferSync, st.generation);
    }
    return true;
}

struct ToastPaintState {
    std::string text;
    uint64_t generation = 0;
    BackbufferSyncState backbufferSync{};
    HDC backDc = nullptr;
    HBITMAP backBmp = nullptr;
    HGDIOBJ oldBackBmp = nullptr;
    HFONT font = nullptr;

    void releaseBackbuffer() noexcept {
        if (backDc) {
            if (oldBackBmp) {
                SelectObject(backDc, oldBackBmp);
                oldBackBmp = nullptr;
            }
            DeleteDC(backDc);
            backDc = nullptr;
        }
        if (backBmp) {
            DeleteObject(backBmp);
            backBmp = nullptr;
        }
        invalidateBackbuffer(backbufferSync);
    }

    void releaseResources() noexcept {
        releaseBackbuffer();
        if (font) { DeleteObject(font); font = nullptr; }
    }
};

void drawToast(HDC hdc, const ToastPaintState& st) {
    // Compact bottom-center Win98 e-girl toast pill matching the pink-tinted chrome + 16-bit accent bar
    drawBevelOut(hdc, {0, 0, kToastWidth, kToastHeight}, kColWinFace, true);
    fillDitheredGradient(hdc, {3, 3, 10, kToastHeight - 3}, kGradTitleFrom, kGradTitleTo, 2);
    drawTextUtf8(hdc, st.font, kColWinText, st.text,
                 {14, 2, kToastWidth - 6, kToastHeight - 2}, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

bool ensureToastBackbufferRendered(HDC screenDc, ToastPaintState& st) {
    if (!st.backDc || !st.backBmp) {
        st.releaseBackbuffer();
        st.backDc = CreateCompatibleDC(screenDc);
        if (!st.backDc) return false;
        st.backBmp = CreateCompatibleBitmap(screenDc, kToastWidth, kToastHeight);
        if (!st.backBmp) {
            st.releaseBackbuffer();
            return false;
        }
        st.oldBackBmp = SelectObject(st.backDc, st.backBmp);
        invalidateBackbuffer(st.backbufferSync);
    }
    if (shouldRedrawBackbuffer(st.backbufferSync, st.generation)) {
        drawToast(st.backDc, st);
        markBackbufferRendered(st.backbufferSync, st.generation);
    }
    return true;
}

LRESULT CALLBACK toastWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* st = reinterpret_cast<ToastPaintState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (hdc && st) {
            if (ensureToastBackbufferRendered(hdc, *st)) {
                BitBlt(hdc, 0, 0, kToastWidth, kToastHeight, st->backDc, 0, 0, SRCCOPY);
            } else {
                drawToast(hdc, *st);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    default:
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* st = reinterpret_cast<PaintState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (hdc && st) {
            if (ensureBackbufferRendered(hdc, *st)) {
                // Single completed-frame blit to eliminate mid-draw GDI/FrameGen flicker.
                BitBlt(hdc, 0, 0, kPanelWidth, kPanelHeight, st->backDc, 0, 0, SRCCOPY);
            } else {
                drawPanel(hdc, *st);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case kMsgShutdown:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

} // namespace

void writeOverlayPreview(const std::wstring& pngPath, const std::wstring& bannerPath, const OverlaySnapshot& snapshot) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, kPanelWidth, kPanelHeight);
    const HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    PaintState state;
    state.snap = snapshot;
    state.initFonts();
    state.loadAssets(bannerPath);
    drawPanel(dc, state);
    {
        Gdiplus::Bitmap output(bitmap, nullptr);
        CLSID encoder{};
        UINT encoderCount = 0;
        UINT encoderSize = 0;
        Gdiplus::GetImageEncodersSize(&encoderCount, &encoderSize);
        if (encoderSize > 0) {
            std::unique_ptr<unsigned char[]> bytes(new unsigned char[encoderSize]);
            auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(bytes.get());
            if (Gdiplus::GetImageEncoders(encoderCount, encoderSize, encoders) == Gdiplus::Ok) {
                for (UINT i = 0; i < encoderCount; ++i) {
                    if (std::wstring(encoders[i].MimeType) == L"image/png") {
                        encoder = encoders[i].Clsid;
                        break;
                    }
                }
            }
        }
        if (encoder.Data1) output.Save(pngPath.c_str(), &encoder, nullptr);
    }
    state.releaseResources();
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    Gdiplus::GdiplusShutdown(token);
}

void Overlay::update(const OverlaySnapshot& snapshot) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        changed = tracker_.submit(snapshot);
    }
    if (snapshot.open || !snapshot.toast.empty()) ensureStarted();
    if (!changed) return;
    const HWND hwnd = reinterpret_cast<HWND>(hwnd_.load(std::memory_order_acquire));
    if (hwnd) PostMessageW(hwnd, kMsgRefresh, 0, 0);
}

void Overlay::stop() {
    stopRequested_.store(true, std::memory_order_release);
    const HWND hwnd = reinterpret_cast<HWND>(hwnd_.load(std::memory_order_acquire));
    if (hwnd) PostMessageW(hwnd, kMsgShutdown, 0, 0);
    if (worker_.joinable()) {
        try { worker_.join(); } catch (...) {}
    }
    running_.store(false, std::memory_order_release);
    hwnd_.store(0, std::memory_order_release);
}

void Overlay::ensureStarted() {
    if (running_.load(std::memory_order_acquire)) return;
    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this]() { threadMain(bannerPath_); });
}

void Overlay::threadMain(const std::wstring& bannerPath) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &wndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    (void)RegisterClassExW(&wc);

    WNDCLASSEXW twc{};
    twc.cbSize = sizeof(twc);
    twc.lpfnWndProc = &toastWndProc;
    twc.hInstance = instance;
    twc.lpszClassName = kToastClassName;
    (void)RegisterClassExW(&twc);

    PaintState state;
    state.initFonts();
    state.loadAssets(bannerPath);

    ToastPaintState toastState;
    toastState.font = CreateFontW(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Tahoma");

    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    HWND hwnd = CreateWindowExW(exStyle, kClassName, L"Kuro MDRenu", WS_POPUP,
                                kOverlayTopLeftMargin, kOverlayTopLeftMargin, kPanelWidth, kPanelHeight,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) {
        toastState.releaseResources();
        state.releaseResources();
        Gdiplus::GdiplusShutdown(token);
        running_.store(false, std::memory_order_release);
        return;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
    SetLayeredWindowAttributes(hwnd, 0, 250, LWA_ALPHA);
    hwnd_.store(reinterpret_cast<uintptr_t>(hwnd), std::memory_order_release);

    HWND toastHwnd = CreateWindowExW(exStyle, kToastClassName, L"Kuro Toast", WS_POPUP,
                                     0, 0, kToastWidth, kToastHeight,
                                     nullptr, nullptr, instance, nullptr);
    if (toastHwnd) {
        SetWindowLongPtrW(toastHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&toastState));
        SetLayeredWindowAttributes(toastHwnd, 0, 236, LWA_ALPHA);
    }

    // Timer tracks foreground game window presence and window movement/resize ONLY — never unconditional repaint.
    const UINT_PTR timer = SetTimer(hwnd, 1, 100, nullptr);
    OverlaySyncState syncState{};
    OverlaySyncState toastSyncState{};

    auto sync = [&]() {
        uint64_t currentGen = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            currentGen = tracker_.generation();
            if (currentGen != state.generation) {
                state.snap = tracker_.snapshot();
                state.generation = currentGen;
            }
        }
        if (toastState.text != state.snap.toast) {
            toastState.text = state.snap.toast;
            ++toastState.generation;
        }

        const HWND game = foregroundGameWindow();
        RECT gameRc{};
        const bool hasGameRc = (game != nullptr) && (GetWindowRect(game, &gameRc) != FALSE);
        const OverlayRect gr{gameRc.left, gameRc.top, gameRc.right, gameRc.bottom};
        const OverlayRect mon = hasGameRc ? monitorBoundsForWindow(game) : OverlayRect{};

        const bool wantVisible = state.snap.open && hasGameRc;
        int targetX = syncState.lastX;
        int targetY = syncState.lastY;
        if (wantVisible) {
            const OverlayPoint pos = computeOverlayPosition(gr, mon, kPanelWidth, kPanelHeight, kOverlayTopLeftMargin);
            targetX = pos.x;
            targetY = pos.y;
        }

        const OverlaySyncDecision decision = evaluateOverlaySync(
            syncState, wantVisible, currentGen, targetX, targetY, kPanelWidth, kPanelHeight);

        if (decision.shouldHide) {
            ShowWindow(hwnd, SW_HIDE);
        } else {
            if (decision.shouldMove || decision.shouldShow) {
                UINT flags = SWP_NOACTIVATE;
                if (decision.shouldShow) flags |= SWP_SHOWWINDOW;
                SetWindowPos(hwnd, HWND_TOPMOST, targetX, targetY, kPanelWidth, kPanelHeight, flags);
            }
            if (decision.shouldInvalidate) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        if (toastHwnd) {
            const bool wantToast = !toastState.text.empty() && hasGameRc;
            int toastX = toastSyncState.lastX;
            int toastY = toastSyncState.lastY;
            if (wantToast) {
                const OverlayPoint tpos = computeToastPosition(gr, mon, kToastWidth, kToastHeight, kToastBottomMargin);
                toastX = tpos.x;
                toastY = tpos.y;
            }
            const OverlaySyncDecision tdec = evaluateOverlaySync(
                toastSyncState, wantToast, toastState.generation, toastX, toastY, kToastWidth, kToastHeight);
            if (tdec.shouldHide) {
                ShowWindow(toastHwnd, SW_HIDE);
            } else {
                if (tdec.shouldMove || tdec.shouldShow) {
                    UINT flags = SWP_NOACTIVATE;
                    if (tdec.shouldShow) flags |= SWP_SHOWWINDOW;
                    SetWindowPos(toastHwnd, HWND_TOPMOST, toastX, toastY, kToastWidth, kToastHeight, flags);
                }
                if (tdec.shouldInvalidate) {
                    InvalidateRect(toastHwnd, nullptr, FALSE);
                }
            }
        }
    };

    sync();
    MSG msg{};
    while (!stopRequested_.load(std::memory_order_acquire)) {
        const BOOL result = GetMessageW(&msg, nullptr, 0, 0);
        if (result <= 0) break;
        if (msg.message == kMsgRefresh || msg.message == WM_TIMER) {
            sync();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (timer) KillTimer(hwnd, timer);
    if (toastHwnd && IsWindow(toastHwnd)) DestroyWindow(toastHwnd);
    toastState.releaseResources();
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    hwnd_.store(0, std::memory_order_release);
    state.releaseResources();
    Gdiplus::GdiplusShutdown(token);
    running_.store(false, std::memory_order_release);
}

} // namespace kuro
