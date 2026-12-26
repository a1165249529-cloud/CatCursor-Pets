// Build as a console program using -I<path-to-src>. Run on a two-screen desktop.
// Only the frame's opacity is overridden. Real USER32 windows, rendering and
// placement are exercised without cursor injection, hooks, tray or settings.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int failedPresents = 0;
static BOOL invisiblePresent(HWND h, HDC dst, POINT* p, SIZE* sz, HDC src,
                             POINT* sp, COLORREF key, BLENDFUNCTION* bf, DWORD flags) {
    BLENDFUNCTION invisible = *bf;
    invisible.SourceConstantAlpha = 0;
    BOOL ok = UpdateLayeredWindow(h, dst, p, sz, src, sp, key, &invisible, flags);
    if (!ok) ++failedPresents;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
BOOL CALLBACK collectRects(HMONITOR, HDC, LPRECT r, LPARAM data) {
    reinterpret_cast<std::vector<RECT>*>(data)->push_back(*r);
    return TRUE;
}

struct Track {
    double x = 0, y = 0, maxStep = 0, maxGap = 0, scale = 1;
    int frames = 0;
    bool valid = true;
    void measure(LayeredSprite& layer, POINT target, double dip, double ax, double ay) {
        RECT r{};
        if (!GetWindowRect(layer.hwnd(), &r) || !layer.bits() || !layer.visible() ||
            r.right - r.left != layer.width() || r.bottom - r.top != layer.height() ||
            layer.width() < 64) {
            valid = false;
            return;
        }
        const auto* start = layer.bits();
        if (std::none_of(start, start + layer.width() * layer.height(),
                         [](uint32_t pixel){ return (pixel >> 24) > 32; })) valid = false;
        // Account for changes in DPI by tracking the anchor, not the top-left.
        const double dpi = layer.width() / dip;
        const double nx = r.left + ax * dpi, ny = r.top + ay * dpi;
        if (frames) maxStep = std::max(maxStep, std::hypot(nx - x, ny - y));
        x = nx; y = ny;
        scale = std::max(scale, dpi);
        maxGap = std::max(maxGap, std::hypot(nx - target.x, ny - target.y));
        ++frames;
    }
    double distance(POINT p) const { return std::hypot(x - p.x, y - p.y); }
    bool passes(POINT p) const {
        return valid && frames > 0 && maxStep <= 32 * scale &&
               maxGap <= 105 * scale && distance(p) <= 65 * scale;
    }
};

bool checkSeam(HINSTANCE inst, LPCWSTR cls, int size, int pet, bool vertical, LONG edge, LONG middle,
               LONG reach, int direction, int repeats, bool drag, bool pauseAtEdge) {
    App app;
    app.selfTest = true;
    app.hInst = inst;
    app.sizeVal = size;
    const bool parrot = pet>=0;
    app.parrot = parrot;
    if(parrot) app.birdKind=birds[pet].kind;
    if (!app.catWin.create(inst, cls) || !app.propWin.create(inst, cls)) return false;
    const SpriteBox box = spriteBoxForSize(app.sizeVal);
    Track catPath, propPath;
    POINT pt{};
    double t = 10000;
    auto frame = [&](LONG offset) {
        pt = vertical ? POINT{edge + offset, middle} : POINT{middle, edge + offset};
        t += 16;
        app.pollPointer(pt, t);
        app.renderFrame(t);
        catPath.measure(app.catWin, pt, box.dipSize, box.anchorX, box.anchorY);
        if (app.dragging)
            propPath.measure(app.propWin, pt, box.yarnDip, box.yarnDip / 2, box.yarnDip / 2);
    };
    LONG x = -direction * reach;
    frame(x);
    if (drag) {
        const auto& f = app.ctrl->update(0, t);
        app.dragging = true;
        app.beginDrag(f.hotX, f.hotY);
    }
    for (int i = 0; i < 22; ++i) frame(x);
    for (int pass = 0; pass < repeats; ++pass) {
        const LONG end = reach * direction;
        while (x != end) {
            const LONG next = x + direction * std::min<LONG>(4, std::abs(end - x));
            // A short stop immediately before crossing also exercises the
            // controller's long-gap movement path (>70 ms between samples).
            if (pauseAtEdge && (next < 0) != (x < 0))
                for (int i = 0; i < 8; ++i) frame(x);
            x = next;
            frame(x);
        }
        direction = -direction;
    }
    for (int i = 0; i < 60; ++i) frame(x);
    bool ok = catPath.passes(pt) && (!drag || (propPath.passes(pt) &&
        propPath.frames == catPath.frames - 1 && (parrot ? (app.millet.held && !app.yarnActive) : (app.yarnHeld && !app.millet.active))));
    if (drag) {
        app.releaseDragFromInput(pt, t);
        for (int i = 0; i < 80; ++i) frame(x);
        ok = ok && !app.yarnActive && !app.millet.active && !app.propWin.visible() && catPath.passes(pt);
    }
    std::printf("%s %c=%ld startOffset=%ld passes=%d drag=%d pause=%d frames=%d "
                "catMaxStepPx=%.2f catMaxGapPx=%.2f catEndGapPx=%.2f propMaxStepPx=%.2f\n",
                ok ? "PASS" : "FAIL", vertical ? 'x' : 'y', edge,
                (repeats % 2) ? -x : x, repeats, drag, pauseAtEdge, catPath.frames,
                catPath.maxStep, catPath.maxGap, catPath.distance(pt), propPath.maxStep);
    return ok;
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = spriteWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CatCursorInvisibleCrosscheck";
    if (!RegisterClassW(&wc)) return 2;
    std::vector<RECT> monitors;
    if (!EnumDisplayMonitors(nullptr, nullptr, collectRects, reinterpret_cast<LPARAM>(&monitors))) return 2;
    bool ok = true;
    int seams = 0;
    for (const RECT& a : monitors) for (const RECT& b : monitors) {
        const bool vertical = a.right == b.left;
        if (!vertical && a.bottom != b.top) continue;
        const LONG lo = vertical ? std::max(a.top, b.top) : std::max(a.left, b.left);
        const LONG hi = vertical ? std::min(a.bottom, b.bottom) : std::min(a.right, b.right);
        if (hi <= lo) continue;
        const LONG edge = vertical ? b.left : b.top;
        const LONG reach = std::min<LONG>(112, vertical ?
            std::min(a.right - a.left, b.right - b.left) / 3 :
            std::min(a.bottom - a.top, b.bottom - b.top) / 3);
        if (reach < 8) continue;
        ++seams;
        for (int pet=-1; pet<int(std::size(birds)); ++pet) for (int size : {38, 55}) {
            std::printf("pet=%s size=%d\n", pet>=0 ? birds[pet].key : "cat", size);
            for (int dir : {-1, 1}) for (int mode = 0; mode < 4; ++mode)
                ok &= checkSeam(wc.hInstance, wc.lpszClassName, size, pet, vertical, edge, lo + (hi - lo) / 2,
                                mode == 2 ? 8 : reach, dir, mode == 2 ? 8 : 1, mode == 3, mode == 1);
        }
    }
    std::printf("seams=%d failedPresents=%d\n", seams, failedPresents);
    return !seams ? 2 : (ok && failedPresents == 0 ? 0 : 1);
}
