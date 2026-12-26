// Compile with -Isrc as a console program. The test redirects the App's
// preference path to an exclusively created folder beside the test binary.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <string>
#include <array>

static std::wstring testModule;
static DWORD WINAPI testModuleName(HMODULE, LPWSTR out, DWORD capacity) {
    if (testModule.size() >= capacity) return 0;
    std::copy(testModule.begin(), testModule.end(), out);
    out[testModule.size()] = 0;
    return static_cast<DWORD>(testModule.size());
}
static bool leftDown = false;
static SHORT WINAPI testKeyState(int key) {
    return key == VK_LBUTTON && leftDown ? SHORT(-32768) : SHORT(0);
}
static int iconChanges = 0, failedPresents = 0;
static BOOL WINAPI privateTray(DWORD msg, PNOTIFYICONDATAW data) {
    if (msg == NIM_MODIFY && (data->uFlags & NIF_ICON)) ++iconChanges;
    return TRUE;
}
static BOOL hiddenFrame(HWND h, HDC dst, POINT* p, SIZE* sz, HDC src, POINT* sp,
                        COLORREF key, BLENDFUNCTION* bf, DWORD flags) {
    BLENDFUNCTION hidden = *bf;
    hidden.SourceConstantAlpha = 0;
    BOOL ok = UpdateLayeredWindow(h,dst,p,sz,src,sp,key,&hidden,flags);
    if (!ok) ++failedPresents;
    return ok;
}
#define GetModuleFileNameW testModuleName
#define GetAsyncKeyState testKeyState
#define Shell_NotifyIconW privateTray
#define UpdateLayeredWindow hiddenFrame
#include "main.cpp"
#undef UpdateLayeredWindow
#undef Shell_NotifyIconW
#undef GetAsyncKeyState
#undef GetModuleFileNameW

namespace {
using Kind = cat::BirdKind;
using Pixels = std::vector<uint32_t>;
struct Species { UINT command; Kind kind; const char* name; };
constexpr Species testBirdChoices[] = {
    {IDM_BUDGIE, Kind::Budgie, "budgie"},
    {IDM_COCKATIEL, Kind::Cockatiel, "cockatiel"}, {IDM_LOVEBIRD, Kind::Lovebird, "lovebird"}
};
constexpr int testBirdCount = static_cast<int>(std::size(testBirdChoices));
const POINT center{GetSystemMetrics(SM_CXSCREEN)/2, GetSystemMetrics(SM_CYSCREEN)/2};
WNDCLASSW wc{};

// Exercise the actual Win32 icon, including conversion from the RGBA buffer,
// without adding an icon to Explorer's notification area.
Pixels readIcon(HICON icon) {
    if (!icon) return {};
    const int side = std::max(16,GetSystemMetrics(SM_CXSMICON));
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = side;
    bi.bmiHeader.biHeight = -side;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return {};
    void* data = nullptr;
    HBITMAP bmp = CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&data,nullptr,0);
    Pixels image;
    if (bmp && data) {
        auto old = SelectObject(dc,bmp);
        auto* px = static_cast<uint32_t*>(data);
        std::fill_n(px,side*side,0xFF202020u);
        if (DrawIconEx(dc,0,0,icon,side,side,0,nullptr,DI_NORMAL)) {
            GdiFlush();
            image.assign(px,px+side*side);
        }
        SelectObject(dc,old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(dc);
    if (std::count_if(image.begin(), image.end(), [](auto p) {
            return (p & 0xFFFFFFu) != 0x202020u;
        }) < side*side/8) return {};
    return image;
}

bool clean(const App& a) {
    return !a.hasOrigin && !a.dragging && !a.yarnHeld && !a.yarnActive &&
           !a.millet.held && !a.millet.active && !a.propWin.visible();
}

bool expected(const App& a, const Species* bird, int seconds=30) {
    return a.parrot == (bird != nullptr) && (!bird || a.birdKind == bird->kind) &&
           a.coat == cat::CatCoat::Orange && a.sizeVal == 55 && a.fpsCap == 30 &&
           a.cursorStyle == cat::CursorStyle::SystemNative && !a.autoPauseFullscreen &&
           a.sleepDelay == seconds;
}

bool initWindows(App& a) {
    a.selfTest = true;
    a.hInst = wc.hInstance;
    return a.catWin.create(a.hInst,wc.lpszClassName) && a.propWin.create(a.hInst,wc.lpszClassName);
}

// Compare all species at the same time and pose in freshly loaded apps.
// A change in animation phase must not be mistaken for a different silhouette.
bool snapshot(const Species& species, int delay, Pixels& sprite, Pixels& icon) {
    auto fixture=std::make_unique<App>();
    App& fresh=*fixture;
    if (!initWindows(fresh)) return false;
    fresh.loadPrefs();
    if (!expected(fresh,&species,delay)) return false;
    HICON head = fresh.makePetIcon();
    icon = readIcon(head);
    if (head) DestroyIcon(head);
    if (icon.empty()) return false;
    for (int i=0; i<6; ++i) {
        double t = 10000.0 + i*16;
        fresh.pollPointer(center,t);
        fresh.renderFrame(t);
    }
    auto& layer = fresh.catWin;
    if (!layer.bits() || !layer.visible()) return false;
    sprite.assign(layer.bits(),layer.bits()+layer.width()*layer.height());
    int ink = 0;
    for (int y=0; y<layer.height(); ++y) for (int x=0; x<layer.width(); ++x) {
        const int alpha = sprite[y*layer.width()+x] >> 24;
        if (!alpha) continue;
        if (!x || !y || x==layer.width()-1 || y==layer.height()-1) return false;
        if (alpha > 127) ++ink;
    }
    std::printf("sprite=%s ink=%d trayPixels=%zu\n",species.name,ink,icon.size());
    return ink >= 70;
}

int rgbDelta(uint32_t a, uint32_t b) {
    int delta = 0;
    for (int shift : {0,8,16}) delta = std::max(delta,
        std::abs(int((a>>shift)&255)-int((b>>shift)&255)));
    return delta;
}

bool distinct(int i, int j, const Pixels& a, const Pixels& b,
              const Pixels& iconA, const Pixels& iconB) {
    if (a.size()!=b.size() || iconA.size()!=iconB.size()) return false;
    int shape=0, color=0, overlap=0, iconDelta=0;
    for (size_t k=0; k<a.size(); ++k) {
        bool left = (a[k]>>24)>127, right = (b[k]>>24)>127;
        if (left != right) ++shape;
        if (left && right) {
            ++overlap;
            if (rgbDelta(a[k],b[k]) >= 24) ++color;
        }
    }
    for (size_t k=0; k<iconA.size(); ++k)
        if (rgbDelta(iconA[k],iconB[k]) >= 20) ++iconDelta;
    const bool ok = shape >= 2 && color >= std::max(5,overlap/20) && iconDelta >= 4;
    std::printf("%s %s/%s silhouette=%d color=%d common=%d icon=%d\n",
                ok?"PASS":"FAIL",testBirdChoices[i].name,testBirdChoices[j].name,shape,color,overlap,iconDelta);
    return ok;
}

bool tick(App& a, double& t, int dx, UINT event=0) {
    t += 20;
    POINT p{center.x+dx, center.y};
    if (event) {
        leftDown = event == WM_LBUTTONDOWN;
        if (!a.mouseRing.push({event,p,0})) return false;
    }
    a.handleMouseEvents(t);
    a.pollPointer(p,t);
    a.renderFrame(t);
    return !failedPresents;
}

bool drag(App& a, double& t, bool peck=false) {
    if (!tick(a,t,0,WM_LBUTTONDOWN) || !tick(a,t,12) || !tick(a,t,20) ||
        !a.dragging || !a.propWin.visible()) return false;
    if (!a.parrot) return a.yarnHeld && a.yarnActive && !a.millet.active;
    if (!a.millet.active || !a.millet.held || a.yarnActive) return false;
    if (!peck) return true;
    if (!tick(a,t,20,WM_LBUTTONUP)) return false;
    for (int i=0; i<14; ++i) if (!tick(a,t,20)) return false;
    return a.millet.active && !a.millet.held && a.propWin.visible() && !a.dragging;
}

bool change(App& a, double& t, const Species* bird) {
    const int before = iconChanges;
    const int seconds = a.sleepDelay;
    const UINT id = bird ? bird->command : IDM_COAT_ORANGE;
    msgWndProc(nullptr,WM_COMMAND,MAKEWPARAM(id,0),0);
    auto fixture=std::make_unique<App>();
    App& restart=*fixture;
    restart.selfTest = true;
    restart.loadPrefs();
    bool ok = clean(a) && expected(a,bird,seconds) && expected(restart,bird,seconds) &&
              iconChanges > before && !readIcon(a.nid.hIcon).empty();
    // A delayed mouse-up from the previous pet must not spawn another prop.
    if (leftDown) ok = ok && tick(a,t,20,WM_LBUTTONUP) && clean(a);
    if (!ok) std::printf("FAIL switch to %s clean=%d live=%d reload=%d trayChanges=%d\n",
                         bird?bird->name:"cat", clean(a), expected(a,bird,seconds),
                         expected(restart,bird,seconds), iconChanges-before);
    return ok;
}

bool sleepSelections(App& app, const Species* bird) {
    struct Choice { UINT command; int seconds; };
    constexpr Choice delays[] = {{IDM_SLEEP_15,15}, {IDM_SLEEP_30,30}, {IDM_SLEEP_60,60},
                                 {IDM_SLEEP_180,180}, {IDM_SLEEP_NEVER,0}};
    for (const auto& delay : delays) {
        msgWndProc(nullptr,WM_COMMAND,MAKEWPARAM(delay.command,0),0);
        auto fixture=std::make_unique<App>();
        App& restart=*fixture;
        restart.selfTest = true;
        restart.loadPrefs();
        const bool ok = expected(app,bird,delay.seconds) && expected(restart,bird,delay.seconds);
        std::printf("%s sleep pet=%s requested=%d live=%d restart=%d\n",
                    ok?"PASS":"FAIL",bird?bird->name:"cat",delay.seconds,app.sleepDelay,restart.sleepDelay);
        if (!ok) return false;
    }
    return true;
}

bool exercise(App& app) {
    std::array<Pixels,testBirdCount> images, icons;
    double t = nowMs();
    if (!tick(app,t,0) || !sleepSelections(app,&testBirdChoices[0])) return false;
    for (int i=0; i<testBirdCount; ++i) {
        const auto& species = testBirdChoices[i];
        if (i && (!drag(app,t,i==2) || !change(app,t,&species))) return false;
        if (!snapshot(species,app.sleepDelay,images[i],icons[i]) || readIcon(app.nid.hIcon)!=icons[i]) {
            std::printf("FAIL rendered or live tray mismatch %s\n",species.name);
            return false;
        }
    }
    bool ok = true;
    for (int i=0; i<testBirdCount; ++i) for (int j=0; j<i; ++j)
        ok &= distinct(i,j,images[i],images[j],icons[i],icons[j]);
    // Cover switching to cats while holding millet and while pecking,
    // and switching back to each bird with a yarn ball currently held.
    for (int i=0; i<testBirdCount; ++i) {
        if (!drag(app,t,i%2!=0) || !change(app,t,nullptr) ||
            (!i && !sleepSelections(app,nullptr)) ||
            !drag(app,t) || !change(app,t,&testBirdChoices[i])) {
            std::printf("FAIL interrupted drag/peck for round %d\n",i);
            return false;
        }
    }
    return ok && !failedPresents;
}

bool run(const std::wstring& file) {
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = spriteWndProc;
    wc.lpszClassName = L"CatCursorPrivateSpeciesRegression";
    if (!RegisterClassW(&wc)) return false;
    auto fixture=std::make_unique<App>();
    App& a=*fixture;
    if (a.prefsPath()!=file || !initWindows(a)) return false;
    a.birdKind = Kind::Lovebird;
    a.loadPrefs();
    if (!expected(a,&testBirdChoices[0])) { std::puts("FAIL legacy parrot record"); return false; }
    std::puts("PASS legacy parrot record -> budgie, default sleep=30");
    g_app = &a;
    a.addTrayIcon();
    bool ok = a.trayAdded && exercise(a);
    a.removeTrayIcon();
    g_app = nullptr;
    std::printf("%s iconChanges=%d failedPresents=%d\n",
                ok?"PASS":"FAIL",iconChanges,failedPresents);
    return ok;
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[MAX_PATH*4]{};
    DWORD n = GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    if (!n || n>=std::size(path)) return 2;
    std::wstring dir(path,n);
    dir.resize(dir.find_last_of(L"\\/")+1);
    dir += L"species-test-" + std::to_wstring(GetCurrentProcessId());
    if (!CreateDirectoryW(dir.c_str(),nullptr)) return 2;
    testModule = dir + L"\\speciescheck.exe";
    const std::wstring file = dir + L"\\preferences.txt";
    HANDLE h = CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY,nullptr);
    if (h==INVALID_HANDLE_VALUE) { RemoveDirectoryW(dir.c_str()); return 2; }
    const char old[] = "orange\r\n55\r\n30\r\n1\r\n0\r\n";
    DWORD bytes = 0;
    bool written = WriteFile(h,old,sizeof(old)-1,&bytes,nullptr) && bytes==sizeof(old)-1;
    CloseHandle(h);
    bool ok = false;
    if (written) {
        auto legacy=std::make_unique<App>();
        App& cat=*legacy;
        cat.selfTest = true;
        if (cat.prefsPath()==file) cat.loadPrefs();
        if (expected(cat,nullptr)) {
            std::puts("PASS legacy cat record, default sleep=30");
            std::ofstream out(file.c_str(),std::ios::app);
            out << "parrot\n";
            out.close();
            ok = out.good() && run(file);
        }
    }
    if (!DeleteFileW(file.c_str()) || !RemoveDirectoryW(dir.c_str())) return 2;
    return ok ? 0 : 1;
}
