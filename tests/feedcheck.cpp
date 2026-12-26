// Console regression, compile with -Isrc. Synthetic inputs stay inside App.
// No hooks, input injection, tray commands, preference files or visible frames.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static bool buttonDown = false;
static SHORT WINAPI testKeyState(int key) {
    return key == VK_LBUTTON && buttonDown ? SHORT(-32768) : SHORT(0);
}
static HWND propHandle = nullptr;
static int failedPresents = 0, propPresents = 0, propAlpha = 0;
static BOOL invisiblePresent(HWND h, HDC dst, POINT* p, SIZE* sz, HDC src,
                             POINT* sp, COLORREF key, BLENDFUNCTION* bf, DWORD flags) {
    if (h == propHandle) {
        ++propPresents;
        propAlpha = bf->SourceConstantAlpha;
    }
    BLENDFUNCTION invisible = *bf;
    invisible.SourceConstantAlpha = 0;
    BOOL ok = UpdateLayeredWindow(h, dst, p, sz, src, sp, key, &invisible, flags);
    if (!ok) ++failedPresents;
    return ok;
}
#define GetAsyncKeyState testKeyState
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow
#undef GetAsyncKeyState

namespace {
struct Path {
    POINT middle{GetSystemMetrics(SM_CXSCREEN)/2, GetSystemMetrics(SM_CYSCREEN)/2};
    bool vertical = true;
    bool seam = false;
    POINT at(int delta) const {
        return {middle.x + (vertical ? delta : 0), middle.y + (vertical ? 0 : delta)};
    }
};

BOOL CALLBACK addScreen(HMONITOR, HDC, LPRECT r, LPARAM data) {
    reinterpret_cast<std::vector<RECT>*>(data)->push_back(*r);
    return TRUE;
}

Path testPath() {
    std::vector<RECT> screens;
    EnumDisplayMonitors(nullptr, nullptr, addScreen, reinterpret_cast<LPARAM>(&screens));
    for (const auto& a : screens) for (const auto& b : screens) {
        bool vertical = a.right == b.left;
        if (!vertical && a.bottom != b.top) continue;
        LONG lo = vertical ? std::max(a.top,b.top) : std::max(a.left,b.left);
        LONG hi = vertical ? std::min(a.bottom,b.bottom) : std::min(a.right,b.right);
        if (hi - lo < 210) continue;
        LONG mid = lo + (hi - lo)/2;
        return {vertical ? POINT{b.left,mid} : POINT{mid,b.top}, vertical, true};
    }
    return {}; // Still cover both pets on single-monitor developer machines.
}

struct Ink { int gold = 0, green = 0, edge = 0; };
Ink inspect(LayeredSprite& layer) {
    Ink ink;
    if (!layer.bits() || !layer.visible()) return ink;
    const int w = layer.width(), h = layer.height();
    for (int y=0; y<h; ++y) for (int x=0; x<w; ++x) {
        auto p = layer.bits()[y*w+x];
        int a = p >> 24, r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        if (a < 48) continue;
        if (!x || !y || x == w-1 || y == h-1) ++ink.edge;
        if (r > g + 4 && g > b + 15 && r > .55 * a) ++ink.gold;
        if (g > r + 3 && g > b + 6) ++ink.green;
    }
    return ink;
}

enum Stage { Empty, Held, Released, Either };

bool exercise(App& a, Path path, int dir) {
    const bool bird = a.parrot;
    const char* pet = bird ? a.currentBird().key : "cat";
    double t = 10000;
    int frameCount = 0;
    auto fail = [&](const char* reason) {
        std::printf("FAIL %s %d frame=%d %s drag=%d yarn=%d/%d millet=%d/%d visible=%d\n",
            pet, a.sizeVal, frameCount, reason, a.dragging, a.yarnActive, a.yarnHeld,
            a.millet.active, a.millet.held, a.propWin.visible());
        return false;
    };
    auto active = [&]() { return bird ? a.millet.active : a.yarnActive; };
    auto held = [&]() { return bird ? a.millet.held : a.yarnHeld; };
    auto exclusive = [&]() {
        return bird ? !a.yarnActive && !a.yarnHeld : !a.millet.active && !a.millet.held;
    };
    auto frame = [&](int offset, Stage want, UINT event = 0) {
        const POINT p = path.at(offset * dir);
        ++frameCount;
        t += 20;
        if (event) {
            buttonDown = event == WM_LBUTTONDOWN;
            if (!a.mouseRing.push({event,p,0})) return fail("queue full");
        }
        a.handleMouseEvents(t);
        if (!exclusive()) return fail("wrong prop after event");
        a.pollPointer(p,t);
        if (!exclusive()) return fail("wrong prop after polling");
        const int before = propPresents;
        a.renderFrame(t);
        if (!exclusive() || failedPresents || !a.catWin.visible() || !a.catWin.bits())
            return fail("render");
        if ((want == Empty && active()) || (want == Held && (!active() || !held())) ||
            (want == Released && (!active() || held())) || (held() && !active()) ||
            a.dragging != held()) return fail("transition");
        if (a.propWin.visible() != active() || (active() && (!a.propWin.bits() || before == propPresents)))
            return fail("prop layer state");
        return true;
    };

    buttonDown = false;
    if (!frame(-96,Empty) ||
        !frame(-96,Empty,WM_LBUTTONDOWN) || !frame(-96,Empty,WM_LBUTTONUP) ||
        !frame(-96,Empty,WM_LBUTTONDOWN) || !frame(-94,Empty) ||
        !frame(-94,Empty,WM_LBUTTONUP)) return false;
    if (!frame(-96,Empty,WM_LBUTTONDOWN) || !frame(-94,Empty) || !frame(-92,Held)) return false;
    HMONITOR start = a.curMon;
    double maxStep = 0, lastX = 0, lastY = 0;
    int gold = 0, green = 0;
    for (int i=0; i<80; ++i) {
        // Crossing the seam is followed by 640 ms holding the button still.
        const int offset = std::min(96,-92 + 4*i);
        if (!frame(offset,Held)) return false;
        RECT r{};
        if (!GetWindowRect(propHandle,&r) || !propAlpha) return fail("held prop invisible");
        const double x = .5 * (r.left+r.right), y = .5 * (r.top+r.bottom);
        if (i) maxStep = std::max(maxStep,std::hypot(x-lastX,y-lastY));
        lastX=x; lastY=y;
        const auto ink = inspect(a.propWin);
        if (ink.edge || !ink.gold) return fail("empty or clipped prop");
        gold += ink.gold;
        green += ink.green;
    }
    if (path.seam && a.curMon == start) return fail("did not cross seam");
    if (maxStep > 75 * std::max(1.,a.dpiScale)) return fail("crossing jump");
    if (bird ? green < 80 : green != 0) return fail("leaf/stem color");

    if (!frame(96,Released,WM_LBUTTONUP)) return false;
    auto& petLayer = a.catWin;
    std::vector<uint32_t> first(petLayer.bits(),petLayer.bits() + petLayer.width()*petLayer.height());
    int moved = 0, expired = -1, contacts = 0, raises = 0;
    const double releaseTime = t;
    RECT drop{};
    if (!GetWindowRect(propHandle,&drop)) return fail("release rectangle");
    for (int i=1; i<=75; ++i) {
        if (!frame(96,i <= 25 ? Released : Either)) return false;
        if (held()) return fail("still held after release");
        if (!active()) {
            if (expired < 0) expired = i*20;
        } else if (expired >= 0) return fail("prop returned after expiry");
        if (bird && i <= 25) {
            RECT r{};
            if (!GetWindowRect(propHandle,&r) ||
                std::hypot(double(r.left-drop.left),double(r.top-drop.top)) > 12*a.dpiScale)
                return fail("millet moved after release");
            if (first.size() != size_t(petLayer.width()*petLayer.height())) return fail("sprite resize");
            if (!std::equal(first.begin(),first.end(),petLayer.bits())) ++moved;
        }
        if (bird && active() && i >= 12 && i <= 46) {
            const int elapsed = static_cast<int>(t-releaseTime);
            const bool contact = elapsed == 360 || elapsed == 600 || elapsed == 860;
            const bool raised = elapsed == 240 || elapsed == 480 || elapsed == 740;
            if (!contact && !raised) continue;
            // Check the rendered beak against the physical seed location.
            RECT r{};
            if (!GetWindowRect(petLayer.hwnd(),&r)) return fail("bird position");
            double sx = a.desktop.left + a.millet.x*a.desktop.pixelsPerDip - r.left;
            double sy = a.desktop.top + a.millet.ground(t,a.modelScale())*a.desktop.pixelsPerDip - r.top;
            double nearest=10000;
            for(int y=0;y<petLayer.height();++y) for(int x=0;x<petLayer.width();++x) {
                const auto pixel=petLayer.bits()[y*petLayer.width()+x];
                int red=(pixel>>16)&255, green=(pixel>>8)&255, blue=pixel&255;
                const auto& palette=cat::plumageFor(a.birdKind);
                auto billColor=[&](unsigned rgb) {
                    return std::abs(red-int(rgb>>16))<22 && std::abs(green-int((rgb>>8)&255))<22 &&
                           std::abs(blue-int(rgb&255))<22;
                };
                if(billColor(palette.billLow) || billColor(palette.billMain))
                    nearest=std::min(nearest,std::hypot(sx-x-.5,sy-y-.5));
            }
            const double scale=a.modelScale()*a.desktop.pixelsPerDip;
            if (contact && nearest < 7*scale+1) ++contacts;
            if (raised && nearest > 18*scale && nearest < 100*scale) ++raises;
        }
    }
    if ((bird && moved < 3) || std::abs(expired-(bird ? 1100 : 900)) > 200)
        return fail("peck animation or lifetime");
    if (bird && (contacts!=3 || raises!=3)) return fail("expected three beak contacts and lifts");

    // Re-grab while fading. Then simulate a missing WM_LBUTTONUP. Polling
    // alone must release the item, and a late up event must not rearm it.
    if (!frame(96,Empty,WM_LBUTTONDOWN) || !frame(90,Held) || !frame(84,Held) ||
        !frame(84,Released,WM_LBUTTONUP) || !frame(84,Either,WM_LBUTTONDOWN) ||
        !frame(78,Held) || !frame(72,Held)) return false;
    buttonDown = false;
    if (!frame(72,Released) || !frame(72,Released,WM_LBUTTONUP)) return false;
    for (int i=0; i<75; ++i) if (!frame(72,i==74 ? Empty : Either)) return false;
    if (bird) {
        if (!a.mouseRing.push({WM_LBUTTONDOWN,path.at(72*dir),0}) ||
            !frame(86,Released,WM_LBUTTONUP)) return fail("short drag missed between polls");
        if (!frame(86,Empty,WM_LBUTTONDOWN) || !frame(86,Empty,WM_LBUTTONUP))
            return fail("click should interrupt feeding");
        std::printf("PASS size=%d beak_contacts=%d lifts=%d\n",a.sizeVal,contacts,raises);
    }
    std::printf("PASS %s size=%d frames=%d direction=%d seam=%d maxStep=%.1f "
                "meanGold=%d meanGreen=%d changedBirdFrames=%d lifetimeMs=%d\n",
                pet,a.sizeVal,frameCount,dir,path.seam,maxStep,gold/80,green/80,moved,expired);
    return true;
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = spriteWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CatCursorFeedRegression";
    if (!RegisterClassW(&wc)) return 2;
    const auto path = testPath();
    if (!path.seam) std::puts("SKIP physical seam (no adjacent monitors)");
    bool ok = true;
    for (int size : {38,55,78,116}) for (int pet=-1;pet<int(std::size(birds));++pet) {
        App app;
        app.hInst = wc.hInstance;
        app.selfTest = true;
        app.parrot = pet>=0;
        if (app.parrot) app.birdKind=birds[pet].kind;
        app.sizeVal = size;
        if (!app.catWin.create(app.hInst,wc.lpszClassName) ||
            !app.propWin.create(app.hInst,wc.lpszClassName)) return 2;
        propHandle = app.propWin.hwnd();
        ok &= exercise(app,path,(size == 38 || size == 78) ? 1 : -1);
        propHandle = nullptr;
    }
    std::printf("propPresents=%d failedPresents=%d\n",propPresents,failedPresents);
    return ok && !failedPresents ? 0 : 1;
}
