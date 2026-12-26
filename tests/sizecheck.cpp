// Console regression. Build with -I<project/src> into a dedicated test folder.
// Only the test process's own layered windows are used, always at zero opacity.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int presents = 0, failedPresents = 0;
static BOOL presentInvisible(HWND h, HDC dst, POINT* pos, SIZE* sz, HDC src,
                             POINT* from, COLORREF key, BLENDFUNCTION* blend, DWORD flags) {
    BLENDFUNCTION invisible = *blend;
    invisible.SourceConstantAlpha = 0;
    ++presents;
    BOOL ok = UpdateLayeredWindow(h, dst, pos, sz, src, from, key, &invisible, flags);
    if (!ok) ++failedPresents;
    return ok;
}
#define UpdateLayeredWindow presentInvisible
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
int visiblePixels(LayeredSprite& sprite) {
    if (!sprite.bits() || !sprite.visible()) return 0;
    return static_cast<int>(std::count_if(sprite.bits(), sprite.bits() + sprite.width() * sprite.height(),
                                            [](uint32_t pixel) { return (pixel >> 24) > 32; }));
}

bool runSizes(App& app) {
    const POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.coat = cat::CatCoat::Orange;
    app.cursorStyle = cat::CursorStyle::SystemNative;
    app.fpsCap = 30;
    app.autoPauseFullscreen = false;
    app.pollPointer(center, nowMs());
    if (!app.ctrl) return false;
    struct Selection { UINT id; int value; };
    const Selection sizes[] = {
        {IDM_SIZE_MINI, 38}, {IDM_SIZE_SMALL, 55}, {IDM_SIZE_MEDIUM, 78},
        {IDM_SIZE_LARGE, 116}, {IDM_SIZE_MINI, 38}
    };
    for (const auto& size : sizes) {
        const int before = presents;
        msgWndProc(nullptr, WM_COMMAND, MAKEWPARAM(size.id, 0), 0);
        App reload;
        reload.selfTest = true;
        reload.sizeVal = -1;
        reload.loadPrefs();
        const double scale = app.ctrl->update(0, app.lastTickMs).scale;
        const int pixels = visiblePixels(app.catWin);
        const int side = static_cast<int>(std::lround(spriteBoxForSize(size.value).dipSize * app.dpiScale));
        const bool ok = app.sizeVal == size.value && reload.sizeVal == size.value &&
            reload.coat == app.coat && reload.cursorStyle == app.cursorStyle &&
            reload.fpsCap == app.fpsCap && reload.autoPauseFullscreen == app.autoPauseFullscreen &&
            std::fabs(scale - size.value * .01 * app.dpiScale / app.desktop.pixelsPerDip) < 1e-6 &&
            app.catWin.width() == side && app.catWin.height() == side && pixels > 50 &&
            presents > before && !failedPresents;
        std::printf("%s requested=%d current=%d reload=%d scale=%.3f layer=%d pixels=%d\n",
                    ok ? "PASS" : "FAIL", size.value, app.sizeVal, reload.sizeVal,
                    scale, app.catWin.width(), pixels);
        if (!ok) return false;
    }

    double time = app.lastTickMs;
    int minPixels = visiblePixels(app.catWin), changed = 0;
    const int startPresents = presents;
    auto& sprite = app.catWin;
    std::vector<uint32_t> first(sprite.bits(), sprite.bits() + sprite.width() * sprite.height());
    for (int i = 0; i < 160; ++i) {
        time += 16;
        POINT p{center.x + std::min(i, 40) * 3, center.y};
        app.pollPointer(p, time);
        if (i == 40) app.ctrl->press(cat::PawSide::Both, app.desktop.x(p.x), app.desktop.y(p.y), time);
        if (i == 85) app.ctrl->scroll(0, 120, time);
        app.renderFrame(time);
        const int pixels = visiblePixels(sprite);
        if (pixels < 50 || sprite.width() * sprite.height() != static_cast<int>(first.size())) return false;
        minPixels = std::min(minPixels, pixels);
        if (!std::equal(first.begin(), first.end(), sprite.bits())) ++changed;
    }
    const bool ok = changed > 0 && presents - startPresents == 160 && !failedPresents;
    std::printf("%s mini frames=%d changed=%d minPixels=%d failedPresents=%d\n",
                ok ? "PASS" : "FAIL", presents - startPresents, changed, minPixels, failedPresents);
    return ok;
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    App app;
    app.selfTest = true;
    app.hInst = GetModuleHandleW(nullptr);
    const auto prefs = app.prefsPath();
    if (GetFileAttributesW((getExeDir() + L"\\CatCursor.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::fprintf(stderr, "Refusing to run beside CatCursor.exe. Use a separate test folder.\n");
        return 2;
    }
    // CREATE_NEW fails atomically even if a user's preferences already exist.
    HANDLE marker = CreateFileW(prefs.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (marker == INVALID_HANDLE_VALUE) {
        std::fprintf(stderr, "Refusing to overwrite preferences.txt or directory is unwritable.\n");
        return 2;
    }
    CloseHandle(marker);
    WNDCLASSW wc{};
    wc.lpfnWndProc = spriteWndProc;
    wc.hInstance = app.hInst;
    wc.lpszClassName = L"CatCursorSizeRegression";
    g_app = &app;
    const bool ok = RegisterClassW(&wc) && app.catWin.create(app.hInst, wc.lpszClassName) &&
                    app.propWin.create(app.hInst, wc.lpszClassName) && runSizes(app);
    g_app = nullptr;
    if (!DeleteFileW(prefs.c_str())) return 2;
    return ok ? 0 : 1;
}
