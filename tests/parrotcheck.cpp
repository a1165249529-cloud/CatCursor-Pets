// Compile as a console test with -I<project/src> into an empty test directory.
// All inputs are sent to a private App. Its layered windows are invisible.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int presents = 0, failedPresents = 0;
static BOOL invisiblePresent(HWND h, HDC dst, POINT* p, SIZE* sz, HDC src,
                             POINT* sp, COLORREF key, BLENDFUNCTION* bf, DWORD flags) {
    BLENDFUNCTION invisible = *bf;
    invisible.SourceConstantAlpha = 0;
    ++presents;
    BOOL ok = UpdateLayeredWindow(h, dst, p, sz, src, sp, key, &invisible, flags);
    if (!ok) ++failedPresents;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
using Coat = cat::CatCoat;
bool matches(const App& app, bool bird, Coat coat, int size) {
    return app.parrot == bird && app.coat == coat && app.sizeVal == size &&
           app.cursorStyle == cat::CursorStyle::SystemNative && app.fpsCap == 30 &&
           !app.autoPauseFullscreen;
}

bool selectAndReload(App& app, UINT id, bool bird, Coat coat, int size) {
    const int before = presents;
    msgWndProc(nullptr, WM_COMMAND, MAKEWPARAM(id, 0), 0);
    App reload;
    reload.selfTest = true;
    reload.sizeVal = -1;
    reload.loadPrefs();
    const bool ok = matches(app, bird, coat, size) && matches(reload, bird, coat, size) &&
                    presents > before && !failedPresents;
    if (!ok) std::printf("FAIL command=%u expected=%d/%d live=%d/%d reload=%d/%d\n",
                         id, bird, size, app.parrot, app.sizeVal, reload.parrot, reload.sizeVal);
    return ok;
}

struct Pixels {
    int solid = 0, blue = 0, edge = 0;
};

Pixels inspect(LayeredSprite& sprite) {
    Pixels px;
    if (!sprite.visible() || !sprite.bits()) return px;
    const int w = sprite.width(), h = sprite.height();
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const uint32_t p = sprite.bits()[y * w + x];
        const int a = p >> 24;
        if (a && (x == 0 || x == w - 1 || y == 0 || y == h - 1)) ++px.edge;
        if (a < 100) continue;
        ++px.solid;
        const int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        if (b > r + 18 && b > g + 3) ++px.blue;
    }
    return px;
}

bool runSize(App& app, UINT sizeId, int size) {
    POINT p{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.loadPrefs();
    if (app.parrot || app.coat != Coat::Orange) return false;
    app.pollPointer(p, nowMs());
    if (!selectAndReload(app, sizeId, false, Coat::Orange, size)) return false;
    const auto cat = inspect(app.catWin);
    if (cat.solid < 40 || cat.blue * 5 > cat.solid) return false;
    if (!selectAndReload(app, IDM_BUDGIE, true, Coat::Orange, size)) return false;
    const auto bird = inspect(app.catWin);
    if (bird.solid < 40 || bird.edge || bird.blue * 100 < bird.solid * 15 ||
        double(bird.blue) / bird.solid - double(cat.blue) / cat.solid < 0.14) {
        std::printf("FAIL switch size=%d blue(cat)=%d/%d blue(bird)=%d/%d edge=%d\n",
                    size, cat.blue, cat.solid, bird.blue, bird.solid, bird.edge);
        return false;
    }

    double t = nowMs();
    int count = 0, minPixels = bird.solid;
    long long blue = 0, solid = 0;
    const LONG startX = p.x;
    RECT startRect{};
    if (!GetWindowRect(app.catWin.hwnd(), &startRect)) return false;
    // Allow the pointer to cross a large bird from either side, then
    // continue beyond its following range. A 128 px pass alone can end
    // inside the standing radius and should not push the bird sideways.
    const int travelFrames=std::max(64,int(std::ceil(2*size*app.dpiScale/4.))+16);
    for (int i = 0; i < 264; ++i) {
        t += i < 124 ? 25.0 : 50.0;
        p.x = startX + std::min(i,travelFrames)*4;
        auto queue = [&](UINT msg, int delta = 0) {
            return app.mouseRing.push({msg, p, delta});
        };
        if (i == 34 && (!queue(WM_LBUTTONDOWN) || !queue(WM_LBUTTONUP))) return false;
        if (i == 54 && (!queue(WM_RBUTTONDOWN) || !queue(WM_RBUTTONUP))) return false;
        if (i == 74 && (!queue(WM_MBUTTONDOWN) || !queue(WM_MBUTTONUP))) return false;
        if (i >= 94 && i < 98 && !queue(WM_MOUSEWHEEL, WHEEL_DELTA)) return false;
        app.handleMouseEvents(t);
        app.pollPointer(p, t);
        const int before = presents;
        app.renderFrame(t);
        const auto px = inspect(app.catWin);
        if (px.solid < 40 || px.edge || failedPresents || presents == before || !app.parrot) {
            std::printf("FAIL size=%d frame=%d pixels=%d edge=%d failedPresents=%d\n",
                        size, i, px.solid, px.edge, failedPresents);
            return false;
        }
        minPixels = std::min(minPixels, px.solid);
        blue += px.blue;
        solid += px.solid;
        ++count;
    }
    RECT endRect{};
    if (!GetWindowRect(app.catWin.hwnd(), &endRect)) return false;
    const LONG dx = endRect.left - startRect.left;
    bool ok = dx > 32 && blue * 7 > solid;
    std::printf("%s size=%d frames=%d minPixels=%d blue=%.1f%% dx=%ld edge=0\n",
                ok ? "PASS" : "FAIL", size, count, minPixels, 100.0 * blue / solid, dx);
    // Exercise all coat commands as exits from parrot mode. Leave orange for the next run.
    return ok && selectAndReload(app, IDM_COAT_BLACK, false, Coat::Black, size) &&
           selectAndReload(app, IDM_BUDGIE, true, Coat::Black, size) &&
           selectAndReload(app, IDM_COAT_CALICO, false, Coat::Calico, size) &&
           selectAndReload(app, IDM_BUDGIE, true, Coat::Calico, size) &&
           selectAndReload(app, IDM_COAT_ORANGE, false, Coat::Orange, size);
}

bool runRegression() {
    App legacy;
    legacy.selfTest = true;
    legacy.loadPrefs();
    if (!matches(legacy, false, Coat::Orange, 55)) {
        std::puts("FAIL legacy five-line preferences");
        return false;
    }
    std::puts("PASS legacy five-line preferences");
    WNDCLASSW wc{};
    wc.lpfnWndProc = spriteWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CatCursorParrotRegression";
    if (!RegisterClassW(&wc)) return false;
    struct Choice { UINT command; int size; };
    constexpr Choice choices[] = {{IDM_SIZE_MINI, 38}, {IDM_SIZE_SMALL, 55},
                                  {IDM_SIZE_MEDIUM, 78}, {IDM_SIZE_LARGE, 116}};
    for (auto choice : choices) {
        App app;
        app.selfTest = true;
        app.hInst = wc.hInstance;
        if (!app.catWin.create(app.hInst, wc.lpszClassName) ||
            !app.propWin.create(app.hInst, wc.lpszClassName)) return false;
        g_app = &app;
        bool ok = runSize(app, choice.command, choice.size);
        g_app = nullptr;
        if (!ok) return false;
    }
    std::printf("PASS switch/reload presents=%d failedPresents=%d\n", presents, failedPresents);
    return failedPresents == 0;
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto prefs = getExeDir() + L"\\preferences.txt";
    if (GetFileAttributesW((getExeDir() + L"\\CatCursor.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::fputs("Use a dedicated test directory away from CatCursor.exe.\n", stderr);
        return 2;
    }
    HANDLE file = CreateFileW(prefs.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        std::fputs("Cannot create new preferences.txt. Refusing to overwrite existing files.\n", stderr);
        return 2;
    }
    constexpr char settings[] = "orange\r\n55\r\n30\r\n1\r\n0\r\n";
    DWORD bytes = 0;
    const bool written = WriteFile(file, settings, sizeof(settings) - 1, &bytes, nullptr) &&
                         bytes == sizeof(settings) - 1;
    CloseHandle(file);
    const bool ok = written && runRegression();
    if (!DeleteFileW(prefs.c_str())) return 2;
    return ok ? 0 : 1;
}
