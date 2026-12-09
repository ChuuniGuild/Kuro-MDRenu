#include "overlay.h"

#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>

#include <algorithm>
#include <memory>
#include <string>

namespace kuro {
namespace {

constexpr int kPanelWidth = kOverlayPanelWidth;
constexpr int kPanelHeight = kOverlayPanelHeight;
constexpr UINT kMsgRefresh = WM_APP + 1;
constexpr UINT kMsgShutdown = WM_APP + 2;
constexpr wchar_t kClassName[] = L"Americas_KuroMDRenu_Overlay_v2";

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(0, n)), L'\0');
    if (n > 0) (void)MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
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
    uint64_t backbufferGeneration = 0;
    HDC backDc = nullptr;
    HBITMAP backBmp = nullptr;
    HGDIOBJ oldBackBmp = nullptr;
    int backW = 0;
    int backH = 0;
    HFONT title = nullptr;
    HFONT heading = nullptr;
    HFONT body = nullptr;
    HFONT bold = nullptr;
    HFONT fontSmall = nullptr;
    Gdiplus::Image* banner = nullptr;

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
        backbufferGeneration = 0;
    }

    void releaseResources() noexcept {
        releaseBackbuffer();
        if (banner) { delete banner; banner = nullptr; }
        if (title) { DeleteObject(title); title = nullptr; }
        if (heading) { DeleteObject(heading); heading = nullptr; }
        if (body) { DeleteObject(body); body = nullptr; }
        if (bold) { DeleteObject(bold); bold = nullptr; }
        if (fontSmall) { DeleteObject(fontSmall); fontSmall = nullptr; }
    }
};

void fill(HDC hdc, const RECT& rc, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(hdc, &rc, brush);
    DeleteObject(brush);
}

void text(HDC hdc, HFONT font, COLORREF color, const std::string& value, RECT rc, UINT format, int margin = 0) {
    const std::wstring wide = widen(value);
    if (wide.empty()) return;
    rc.left += margin;
    rc.right -= margin;
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextW(hdc, wide.c_str(), static_cast<int>(wide.size()), &rc, format | DT_END_ELLIPSIS | DT_NOPREFIX);
}

void drawPanel(HDC hdc, PaintState& st) {
    RECT rc{0, 0, kPanelWidth, kPanelHeight};
    fill(hdc, rc, RGB(13, 10, 19));
    fill(hdc, {0, 0, kPanelWidth, 4}, RGB(235, 62, 132));

    Gdiplus::Graphics graphics(hdc);
    if (st.banner) graphics.DrawImage(st.banner, 10, 10, 920, 150);
    text(hdc, st.title, RGB(255, 255, 255), "Kuro MDRenu", {34, 30, 590, 82}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(hdc, st.body, RGB(244, 214, 229), "Unified VISE menu", {36, 82, 560, 116}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(hdc, st.fontSmall, RGB(211, 190, 207), "v0.2.0", {36, 116, 540, 144}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const std::string pageName = MenuModel::pageName(st.snap.page);
    text(hdc, st.heading, RGB(255, 255, 255), pageName, {24, 174, 890, 214}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    fill(hdc, {24, 218, 916, 220}, RGB(76, 42, 64));

    constexpr int kVisibleRows = 6;
    constexpr int rowHeight = 42;
    const int rowTop = 228;
    const int totalRows = static_cast<int>(st.snap.rows.size());
    int startIdx = 0;
    if (totalRows > kVisibleRows && st.snap.selected >= kVisibleRows) {
        startIdx = std::min(st.snap.selected - kVisibleRows + 1, totalRows - kVisibleRows);
    }
    const int count = std::min(totalRows - startIdx, kVisibleRows);
    for (int i = 0; i < count; ++i) {
        const int idx = startIdx + i;
        const Row& row = st.snap.rows[static_cast<size_t>(idx)];
        const bool selected = idx == st.snap.selected;
        RECT rowRc{24, rowTop + i * rowHeight, 590, rowTop + (i + 1) * rowHeight - 4};
        fill(hdc, rowRc, selected ? RGB(91, 27, 55) : (idx % 2 == 0 ? RGB(25, 20, 34) : RGB(20, 17, 28)));
        if (selected) fill(hdc, {24, rowRc.top, 29, rowRc.bottom}, RGB(235, 62, 132));
        if (!row.enabled && row.kind != RowKind::Info) fill(hdc, rowRc, RGB(29, 27, 34));
        text(hdc, selected ? st.bold : st.body, selected ? RGB(255, 255, 255) : RGB(220, 215, 230),
             std::string(selected ? "> " : "  ") + row.label, {38, rowRc.top, 320, rowRc.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const COLORREF valColor =
            (row.enabled || row.kind == RowKind::Info) ? RGB(244, 184, 210) : RGB(125, 119, 133);
        text(hdc, st.bold, valColor, row.value,
             {320, rowRc.top, 578, rowRc.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    RECT detail{612, 228, 916, 476};
    fill(hdc, detail, RGB(22, 18, 30));
    text(hdc, st.bold, RGB(244, 184, 210), "Details", {628, 242, 900, 274}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    std::string description = "Choose an item with Up / Down.";
    if (st.snap.selected >= 0 && st.snap.selected < totalRows) {
        description = st.snap.rows[static_cast<size_t>(st.snap.selected)].detail;
    }
    text(hdc, st.body, RGB(225, 220, 234), description, {628, 280, 900, 424}, DT_LEFT | DT_TOP | DT_WORDBREAK);
    if (!st.snap.status.empty()) {
        fill(hdc, {628, 432, 900, 464}, RGB(48, 31, 43));
        text(hdc, st.fontSmall, RGB(244, 184, 210), st.snap.status, {636, 432, 892, 464}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    fill(hdc, {24, 486, 916, 488}, RGB(76, 42, 64));
    text(hdc, st.fontSmall, RGB(196, 188, 210),
         st.snap.hotkeyLabel + " open/close   Up/Down move   Left/Right change   Enter select   Esc back",
         {24, 496, 916, 524}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (!st.snap.feedback.empty()) {
        text(hdc, st.fontSmall, RGB(255, 218, 166), st.snap.feedback, {24, 524, 916, 552}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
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
        st.backbufferGeneration = 0;
    }

    // Re-render into the offscreen memory DC only when the snapshot generation advanced.
    if (st.backbufferGeneration != st.generation || st.backbufferGeneration == 0) {
        drawPanel(st.backDc, st);
        st.backbufferGeneration = st.generation ? st.generation : 1u;
    }
    return true;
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
    state.title = CreateFontW(-32, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.heading = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.body = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.bold = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.fontSmall = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (!bannerPath.empty()) state.banner = Gdiplus::Image::FromFile(bannerPath.c_str());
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
    if (snapshot.open) ensureStarted();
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

    PaintState state;
    state.title = CreateFontW(-32, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.heading = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.body = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.bold = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    state.fontSmall = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (!bannerPath.empty()) state.banner = Gdiplus::Image::FromFile(bannerPath.c_str());

    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    HWND hwnd = CreateWindowExW(exStyle, kClassName, L"Kuro MDRenu", WS_POPUP,
                                kOverlayTopLeftMargin, kOverlayTopLeftMargin, kPanelWidth, kPanelHeight,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) {
        state.releaseResources();
        Gdiplus::GdiplusShutdown(token);
        running_.store(false, std::memory_order_release);
        return;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
    SetLayeredWindowAttributes(hwnd, 0, 248, LWA_ALPHA);
    hwnd_.store(reinterpret_cast<uintptr_t>(hwnd), std::memory_order_release);

    // Timer tracks foreground game window presence and window movement/resize ONLY — never unconditional repaint.
    const UINT_PTR timer = SetTimer(hwnd, 1, 100, nullptr);
    OverlaySyncState syncState{};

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

        const HWND game = foregroundGameWindow();
        const bool wantVisible = state.snap.open && game != nullptr;
        int targetX = syncState.lastX;
        int targetY = syncState.lastY;
        if (wantVisible) {
            RECT gameRc{};
            if (GetWindowRect(game, &gameRc)) {
                const OverlayRect gr{gameRc.left, gameRc.top, gameRc.right, gameRc.bottom};
                const OverlayRect mon = monitorBoundsForWindow(game);
                const OverlayPoint pos = computeOverlayPosition(gr, mon, kPanelWidth, kPanelHeight, kOverlayTopLeftMargin);
                targetX = pos.x;
                targetY = pos.y;
            }
        }

        const OverlaySyncDecision decision = evaluateOverlaySync(
            syncState, wantVisible, currentGen, targetX, targetY, kPanelWidth, kPanelHeight);

        if (decision.shouldHide) {
            ShowWindow(hwnd, SW_HIDE);
            return;
        }
        if (decision.shouldMove || decision.shouldShow) {
            UINT flags = SWP_NOACTIVATE;
            if (decision.shouldShow) flags |= SWP_SHOWWINDOW;
            SetWindowPos(hwnd, HWND_TOPMOST, targetX, targetY, kPanelWidth, kPanelHeight, flags);
        }
        if (decision.shouldInvalidate) {
            InvalidateRect(hwnd, nullptr, FALSE);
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
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    hwnd_.store(0, std::memory_order_release);
    state.releaseResources();
    Gdiplus::GdiplusShutdown(token);
    running_.store(false, std::memory_order_release);
}

} // namespace kuro
