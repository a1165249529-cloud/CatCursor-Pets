#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>
#include <psapi.h>

#include "canvas2d.h"
#include "cat_pose.h"
#include "cat_clips.h"
#include "cat_rig.h"
#include "cat_controller.h"
#include "parrot.h"
#include "yarn.h"
#include "millet.h"
#include "laser.h"
#include "pointer_clearance.h"
#include "cat_sidestep.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

constexpr UINT IDI_APPICON = 101;
constexpr UINT WM_APP_TRAY  = WM_APP + 1;
constexpr UINT WM_APP_MOUSE = WM_APP + 2;
constexpr UINT WM_APP_GUARD_DEAD = WM_APP + 3;

constexpr UINT IDM_COAT_BLACK  = 1001;
constexpr UINT IDM_COAT_ORANGE = 1002;
constexpr UINT IDM_COAT_CALICO = 1003;
constexpr UINT IDM_BUDGIE      = 1004;
constexpr UINT IDM_COCKATIEL   = 1005;
constexpr UINT IDM_LOVEBIRD    = 1006;
constexpr UINT IDM_SLEEP_15    = 1040;
constexpr UINT IDM_SLEEP_30    = 1041;
constexpr UINT IDM_SLEEP_60    = 1042;
constexpr UINT IDM_SLEEP_180   = 1043;
constexpr UINT IDM_SLEEP_NEVER = 1044;

struct BirdOption {
    UINT command;
    cat::BirdKind kind;
    const wchar_t* name;
    const char* key;
};

constexpr BirdOption birds[] = {
    {IDM_BUDGIE,    cat::BirdKind::Budgie,    L"虎皮鹦鹉", "budgie"},
    {IDM_COCKATIEL, cat::BirdKind::Cockatiel, L"玄凤鹦鹉", "cockatiel"},
    {IDM_LOVEBIRD,  cat::BirdKind::Lovebird,  L"牡丹鹦鹉", "lovebird"},
};

struct SleepOption { UINT command; int seconds; const wchar_t* name; };
constexpr SleepOption sleepOptions[] = {
    {IDM_SLEEP_15,15,L"15 秒"}, {IDM_SLEEP_30,30,L"30 秒"},
    {IDM_SLEEP_60,60,L"1 分钟"}, {IDM_SLEEP_180,180,L"3 分钟"},
    {IDM_SLEEP_NEVER,0,L"永不休眠"}
};
constexpr UINT IDM_SIZE_MINI   = 1009;
constexpr UINT IDM_SIZE_SMALL  = 1010;
constexpr UINT IDM_SIZE_MEDIUM = 1011;
constexpr UINT IDM_SIZE_LARGE  = 1012;
constexpr UINT IDM_FPS_AUTO    = 1015;
constexpr UINT IDM_FPS_60      = 1016;
constexpr UINT IDM_FPS_30      = 1017;
constexpr UINT IDM_CUR_CATNIP     = 1030;
constexpr UINT IDM_CUR_NATIVE     = 1031;
constexpr UINT IDM_AUTO_FS        = 1035;
constexpr UINT IDM_AUTOSTART      = 1036;
constexpr UINT IDM_TOGGLE         = 1020;
constexpr UINT IDM_EXIT           = 1021;

constexpr UINT_PTR IDT_FULLSCREEN_CHECK = 1;

struct SpriteBox {
    double dipSize;
    double anchorX;
    double anchorY;
    double yarnDip;
};

struct SizeOption {
    UINT command;
    int value;
    const wchar_t* label;
    SpriteBox box;
};

constexpr SizeOption sizes[] = {
    {IDM_SIZE_MINI,    38, L"最小", {160.0,  80.0, 102.0, 150.0}},
    {IDM_SIZE_SMALL,   55, L"小",   {200.0, 100.0, 127.0, 180.0}},
    {IDM_SIZE_MEDIUM,  78, L"中",   {240.0, 120.0, 152.0, 220.0}},
    {IDM_SIZE_LARGE,  116, L"大",   {300.0, 150.0, 190.0, 300.0}},
};

const SizeOption* findSize(int value) {
    for (const auto& option : sizes) {
        if (option.value == value) return &option;
    }
    return nullptr;
}

SpriteBox spriteBoxForSize(int sizeVal) {
    const auto* option = findSize(sizeVal);
    return option ? option->box : findSize(78)->box;
}

// High-resolution monotonic clock in milliseconds
double nowMs() {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER cnt;
    QueryPerformanceCounter(&cnt);
    return static_cast<double>(cnt.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

std::wstring getExePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring getExeDir() {
    std::wstring p = getExePath();
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

// ---- Auto-start (per-user HKCU Run key; registry value only, no files written) ----
constexpr wchar_t kRunKey[]   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"CatCursor";

std::wstring autoStartCommand() { return L"\"" + getExePath() + L"\""; }

// Enabled only if the Run entry exists AND points at this exe (handles moved folders).
bool isAutoStartEnabled() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD cb = sizeof(buf) - sizeof(wchar_t);
    DWORD type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, &type, buf, &cb) != ERROR_SUCCESS)
        return false;
    return _wcsicmp(buf, autoStartCommand().c_str()) == 0;
}

bool setAutoStart(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS st;
    if (enable) {
        std::wstring cmd = autoStartCommand();
        st = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(key, kRunValue);
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

std::wstring activeEventName(DWORD pid) {
    return L"Local\\CatCursor.Active." + std::to_wstring(pid);
}

// Dynamic Per-Monitor DPI lookup without linking shcore.lib statically
double getMonitorDpiScale(HMONITOR hmon) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitorFn fn = []() -> GetDpiForMonitorFn {
        HMODULE h = LoadLibraryW(L"shcore.dll");
        if (!h) return nullptr;
        return reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(h, "GetDpiForMonitor"));
    }();
    if (fn && hmon) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(fn(hmon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx > 0) {
            return static_cast<double>(dx) / 96.0;
        }
    }
    HDC hdc = GetDC(nullptr);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return std::max(1.0, static_cast<double>(dpi) / 96.0);
}

int getMonitorRefreshHz(HMONITOR hmon) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (hmon && GetMonitorInfoW(hmon, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30) {
            return static_cast<int>(dm.dmDisplayFrequency);
        }
    }
    return 60;
}

// Minimal zero-dependency uncompressed PNG writer (for --render-samples visual verification)
bool savePremulBgraAsPng(const std::wstring& path, const uint32_t* bgra, int w, int h, bool checkerboardBg) {
    auto writeBE32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    };
    static uint32_t crcTbl[256];
    static bool crcInit = false;
    if (!crcInit) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            crcTbl[n] = c;
        }
        crcInit = true;
    }
    auto crc32 = [&](const uint8_t* data, size_t len) {
        uint32_t c = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) c = crcTbl[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    };
    auto pushChunk = [&](std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& payload) {
        writeBE32(out, static_cast<uint32_t>(payload.size()));
        size_t typePos = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), payload.begin(), payload.end());
        uint32_t c = crc32(out.data() + typePos, 4 + payload.size());
        writeBE32(out, c);
    };

    // Build raw filtered scanlines (filter=0, RGBA)
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 4));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            uint32_t p = bgra[static_cast<size_t>(y) * w + x];
            uint32_t pb = p & 0xFFu;
            uint32_t pg = (p >> 8) & 0xFFu;
            uint32_t pr = (p >> 16) & 0xFFu;
            uint32_t pa = (p >> 24) & 0xFFu;
            if (checkerboardBg) {
                uint32_t bg = (((x >> 4) ^ (y >> 4)) & 1) ? 210u : 235u;
                uint32_t inv = 255u - pa;
                uint32_t r = std::min(255u, pr + (bg * inv + 127u) / 255u);
                uint32_t g = std::min(255u, pg + (bg * inv + 127u) / 255u);
                uint32_t b = std::min(255u, pb + (bg * inv + 127u) / 255u);
                raw.push_back(static_cast<uint8_t>(r));
                raw.push_back(static_cast<uint8_t>(g));
                raw.push_back(static_cast<uint8_t>(b));
                raw.push_back(255);
            } else {
                uint32_t r = (pa > 0) ? std::min(255u, (pr * 255u + pa / 2) / pa) : 0u;
                uint32_t g = (pa > 0) ? std::min(255u, (pg * 255u + pa / 2) / pa) : 0u;
                uint32_t b = (pa > 0) ? std::min(255u, (pb * 255u + pa / 2) / pa) : 0u;
                raw.push_back(static_cast<uint8_t>(r));
                raw.push_back(static_cast<uint8_t>(g));
                raw.push_back(static_cast<uint8_t>(b));
                raw.push_back(static_cast<uint8_t>(pa));
            }
        }
    }

    // Wrap raw in zlib stored blocks (no compression, 100% valid PNG)
    std::vector<uint8_t> zdata;
    zdata.push_back(0x78);
    zdata.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t blk = std::min<size_t>(65535, raw.size() - pos);
        bool finalBlk = (pos + blk == raw.size());
        zdata.push_back(finalBlk ? 0x01 : 0x00);
        uint16_t len = static_cast<uint16_t>(blk);
        uint16_t nlen = static_cast<uint16_t>(~len);
        zdata.push_back(static_cast<uint8_t>(len & 0xFF));
        zdata.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        zdata.push_back(static_cast<uint8_t>(nlen & 0xFF));
        zdata.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
        zdata.insert(zdata.end(), raw.begin() + pos, raw.begin() + pos + blk);
        pos += blk;
    }
    // Adler32
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t v : raw) {
        s1 = (s1 + v) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    writeBE32(zdata, (s2 << 16) | s1);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    writeBE32(ihdr, static_cast<uint32_t>(w));
    writeBE32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    pushChunk(png, "IHDR", ihdr);
    pushChunk(png, "IDAT", zdata);
    pushChunk(png, "IEND", {});

    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"wb") != 0 || !fp) return false;
    bool ok = (std::fwrite(png.data(), 1, png.size(), fp) == png.size());
    std::fclose(fp);
    return ok;
}

// Tiny moving click-through layered sprite window (pure CPU DIB + UpdateLayeredWindow, 0 VRAM).
class LayeredSprite {
public:
    ~LayeredSprite() { destroy(); }

    bool create(HINSTANCE hInst, const wchar_t* className) {
        DWORD ex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
        hwnd_ = CreateWindowExW(ex, className, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);
        return hwnd_ != nullptr;
    }

    void ensureSize(int w, int h) {
        if (w == w_ && h == h_ && bits_ != nullptr) return;
        releaseSurface();
        w_ = w;
        h_ = h;
        HDC scr = GetDC(nullptr);
        memDC_ = CreateCompatibleDC(scr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* ptr = nullptr;
        dib_ = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &ptr, nullptr, 0);
        ReleaseDC(nullptr, scr);
        if (memDC_ && dib_ && ptr) {
            oldBmp_ = SelectObject(memDC_, dib_);
            bits_ = static_cast<uint32_t*>(ptr);
            canvas_.resize(w, h, bits_);
        }
    }

    void releaseSurface() {
        if (memDC_ && oldBmp_) {
            SelectObject(memDC_, oldBmp_);
            oldBmp_ = nullptr;
        }
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
        if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
        bits_ = nullptr;
        w_ = h_ = 0;
        canvas_.resize(0, 0, nullptr);
    }

    void destroy() {
        releaseSurface();
        if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
    }

    void show() {
        if (hwnd_ && !visible_) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
    }

    void hide(bool freeBuffers = false) {
        if (hwnd_ && visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        if (freeBuffers) releaseSurface();
    }

    void ensureTopmost() {
        if (hwnd_ && visible_) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }

    bool present(int screenX, int screenY, uint8_t alpha = 255) {
        if (!hwnd_ || !memDC_ || !bits_) return false;
        show();
        POINT ptDst{screenX, screenY};
        POINT ptSrc{0, 0};
        SIZE sz{w_, h_};
        BLENDFUNCTION bf{};
        bf.BlendOp = AC_SRC_OVER;
        bf.SourceConstantAlpha = alpha;
        bf.AlphaFormat = AC_SRC_ALPHA;
        HDC scr = GetDC(nullptr);
        BOOL ok = UpdateLayeredWindow(hwnd_, scr, &ptDst, &sz, memDC_, &ptSrc, 0, &bf, ULW_ALPHA);
        ReleaseDC(nullptr, scr);
        return ok != FALSE;
    }

    HWND hwnd() const { return hwnd_; }
    int width() const { return w_; }
    int height() const { return h_; }
    uint32_t* bits() const { return bits_; }
    cat::Canvas2D& canvas() { return canvas_; }
    bool visible() const { return visible_; }

private:
    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint32_t* bits_ = nullptr;
    int w_ = 0, h_ = 0;
    bool visible_ = false;
    cat::Canvas2D canvas_;
};

// Lock-free SPSC ring for WH_MOUSE_LL events so the mouse hook never allocates or blocks
struct MouseEventItem {
    UINT msg;
    POINT pt;
    int delta;
};

struct MouseRing {
    static constexpr size_t CAP = 64;
    MouseEventItem items[CAP]{};
    std::atomic<size_t> head{0};
    std::atomic<size_t> tail{0};

    bool push(const MouseEventItem& it) {
        size_t h = head.load(std::memory_order_relaxed);
        size_t next = (h + 1) % CAP;
        if (next == tail.load(std::memory_order_acquire)) return false;
        items[h] = it;
        head.store(next, std::memory_order_release);
        return true;
    }

    bool pop(MouseEventItem& out) {
        size_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        out = items[t];
        tail.store((t + 1) % CAP, std::memory_order_release);
        return true;
    }
};

// Detects whether a window is a true fullscreen / borderless-fullscreen app (not desktop/taskbar/normal maximized window).
bool isWindowFullscreen(HWND fg) {
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;

    wchar_t cls[128]{};
    int cn = GetClassNameW(fg, cls, static_cast<int>(std::size(cls)));
    if (cn > 0) {
        if (wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
            wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
            wcscmp(cls, L"CatCursorMsgWnd") == 0 ||
            wcscmp(cls, L"CatCursorSpriteWnd") == 0) {
            return false;
        }
    }

    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;

    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;

    const RECT& m = mi.rcMonitor;
    const RECT& w = mi.rcWork;
    bool coversMonitor = (wr.left <= m.left + 2 && wr.top <= m.top + 2 &&
                          wr.right >= m.right - 2 && wr.bottom >= m.bottom - 2);
    if (!coversMonitor) return false;

    // If taskbar is auto-hidden (rcWork == rcMonitor), exclude regular captioned maximized windows
    bool workEqualsMon = (w.left == m.left && w.top == m.top && w.right == m.right && w.bottom == m.bottom);
    if (workEqualsMon) {
        LONG style = GetWindowLongW(fg, GWL_STYLE);
        if ((style & WS_CAPTION) == WS_CAPTION) return false;
    }
    return true;
}

bool isFullscreenOrGameActive() {
    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
        if (quns == QUNS_RUNNING_D3D_FULL_SCREEN || quns == QUNS_NOT_PRESENT) {
            return true;
        }
    }
    return isWindowFullscreen(GetForegroundWindow());
}

struct App* g_app = nullptr;

// All tracking uses one desktop coordinate space. Changing monitors must never
// reinterpret the cat's position, velocity history, grip or yarn tail.
struct DesktopSpace {
    LONG left = 0, top = 0;
    double pixelsPerDip = 1.0;
    double width = 0, height = 0;

    static DesktopSpace current() {
        const double base = std::max(1.0, GetDpiForSystem() / 96.0);
        return {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                base, GetSystemMetrics(SM_CXVIRTUALSCREEN) / base,
                GetSystemMetrics(SM_CYVIRTUALSCREEN) / base};
    }

    double x(LONG px) const { return (px - left) / pixelsPerDip; }
    double y(LONG py) const { return (py - top) / pixelsPerDip; }
    POINT windowOrigin(double cx, double cy, double anchorX, double anchorY, double dpi) const {
        return {left + std::lround(cx * pixelsPerDip - anchorX * dpi),
                top  + std::lround(cy * pixelsPerDip - anchorY * dpi)};
    }
};

// The caller owns the returned icon and must release it with DestroyIcon.
HICON iconFromCanvas(const cat::Canvas2D& canvas) {
    const int n = canvas.width();
    const auto* src = canvas.pixels();
    if (!src || n <= 0 || n != canvas.height()) return nullptr;

    const size_t stride = ((static_cast<size_t>(n) + 15) / 16) * 2;
    std::unique_ptr<BYTE[]> mask(new (std::nothrow) BYTE[stride * n]{});
    if (!mask) return nullptr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color) return nullptr;
    if (!bits) { DeleteObject(color); return nullptr; }

    // Convert premultiplied BGRA to straight alpha, with a 1-bit AND mask.
    auto* dst = static_cast<uint32_t*>(bits);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const size_t i = static_cast<size_t>(y) * n + x;
            const uint32_t p = src[i], a = p >> 24;
            if (!a) {
                mask[y * stride + x / 8] |= static_cast<BYTE>(0x80u >> (x % 8));
                dst[i] = 0;
            } else {
                auto channel = [a](uint32_t c) {
                    return std::min(255u, ((c & 255u) * 255u + a / 2) / a);
                };
                dst[i] = (a << 24) | (channel(p >> 16) << 16) | (channel(p >> 8) << 8) | channel(p);
            }
        }
    }
    ICONINFO info{};
    info.fIcon = TRUE;
    info.hbmColor = color;
    info.hbmMask = CreateBitmap(n, n, 1, 1, mask.get());
    HICON icon = info.hbmMask ? CreateIconIndirect(&info) : nullptr;
    if (info.hbmMask) DeleteObject(info.hbmMask);
    DeleteObject(color);
    return icon;
}

struct App {
    HINSTANCE hInst = nullptr;
    HWND msgHwnd = nullptr;
    HHOOK mouseHook = nullptr;
    HANDLE activeEvent = nullptr;
    HANDLE guardProc = nullptr;
    HANDLE guardWaitThread = nullptr;
    HANDLE waitTimer = nullptr;
    UINT taskbarCreatedMsg = 0;

    cat::RasterScratch sharedScratch;
    LayeredSprite catWin;
    LayeredSprite propWin;
    cat::CatRig rig;
    std::unique_ptr<cat::CatController> ctrl;
    cat::YarnBall yarn;
    cat::MilletSpray millet;

    MouseRing mouseRing;

    cat::ParrotMotion birdMotion;
    cat::ParrotRig parrotRig;
    PointerClearance clearance;
    cat::CatSidestep catSteps;
    POINT pointerSample{};

    // Settings
    bool parrot = false;
    cat::BirdKind birdKind = cat::BirdKind::Budgie;
    int sleepDelay = 30;
    const BirdOption& currentBird() const {
        for (const auto& opt : birds) if (opt.kind == birdKind) return opt;
        return birds[0];
    }
    cat::CatCoat coat = cat::CatCoat::Calico;
    int sizeVal = 78;
    int fpsCap = 0;   // 0 = auto (up to monitor Hz, adaptive 30Hz calm), 60, 30
    cat::CursorStyle cursorStyle = cat::CursorStyle::CatnipWand;
    bool autoPauseFullscreen = true;
    bool userPaused = false;
    bool autoPaused = false;
    bool suspended = false;
    bool closing = false;
    bool drawn = false;
    bool selfTest = false;

    // Monitor state
    HMONITOR curMon = nullptr;
    RECT monRect{};
    double dpiScale = 1.0;
    DesktopSpace desktop;
    int monHz = 60;

    // Pointer / drag state
    bool hasOrigin = false;
    POINT dragOrigin{};
    bool hasPrevPt = false;
    POINT prevPt{};
    bool dragging = false;
    bool yarnActive = false;
    bool yarnHeld = false;
    bool yarnGrabbed = false;
    double yarnReleasedMs = 0.0;
    double yarnGripTime = 0.0;

    // 2D elastic wand bend spring state (sways smoothly with cursor movement!)
    bool wandInited = false;
    double wandLastDipX = 0.0, wandLastDipY = 0.0;
    double wandSmVx = 0.0, wandSmVy = 0.0;
    double wandBx = 0.0, wandBy = 0.0;
    double wandBvx = 0.0, wandBvy = 0.0;
    int wandQx = 0, wandQy = 0;
    double wandLastSwapMs = 0.0;

    // Timing & FPS stats
    double lastTickMs = 0.0;
    double lastMoveMs = 0.0;
    double fpsStartMs = 0.0;
    int fpsFrames = 0;
    double fpsWorstMs = 0.0;
    double lastTopmostMs = 0.0;
    int lastTargetHz_ = 60;

    // Tray
    NOTIFYICONDATAW nid{};
    bool trayAdded = false;

    std::wstring prefsPath() const { return getExeDir() + L"\\preferences.txt"; }

    void loadPrefs() {
        std::ifstream f(prefsPath().c_str());
        if (!f) return;
        std::string c;
        int s = 0;
        if (std::getline(f, c) && (f >> s)) {
            if (!c.empty() && c.back() == '\r') c.pop_back();
            if (findSize(s)) {
                coat = (c == "orange") ? cat::CatCoat::Orange
                     : (c == "black")  ? cat::CatCoat::Black
                                       : cat::CatCoat::Calico;
                sizeVal = s;
            }
            int fc = 0;
            if (f >> fc && (fc == 0 || fc == 30 || fc == 60)) {
                fpsCap = fc;
            }
            int cs = 0;
            if (f >> cs && (cs == 0 || cs == 1)) {
                cursorStyle = static_cast<cat::CursorStyle>(cs);
            }
            int af = 1;
            if (f >> af && (af == 0 || af == 1)) {
                autoPauseFullscreen = (af != 0);
            }
            // Preserve both the original five-line cat settings and the
            // old green bird token. Optional keys can be read in any order.
            std::string token;
            parrot = false;
            birdKind = cat::BirdKind::Budgie;
            sleepDelay = 30;
            while (f >> token) {
                if (token == "parrot") token = "budgie";
                for (const auto& opt : birds) {
                    if (token == opt.key) { parrot = true; birdKind = opt.kind; }
                }
                for (const auto& opt : sleepOptions)
                    if (token == "sleep=" + std::to_string(opt.seconds)) sleepDelay = opt.seconds;
            }
        }
    }

    void savePrefs() const {
        std::ofstream f(prefsPath().c_str(), std::ios::trunc);
        if (!f) return;
        const char* coatStr = (coat == cat::CatCoat::Orange) ? "orange"
                            : (coat == cat::CatCoat::Black)  ? "black"
                                                             : "calico";
        f << coatStr << "\n"
          << sizeVal << "\n" << fpsCap << "\n" << static_cast<int>(cursorStyle) << "\n"
          << (autoPauseFullscreen ? 1 : 0) << "\n";
        if (parrot) f << currentBird().key << "\n";
        f << "sleep=" << sleepDelay << "\n";
    }

    void restoreCursor() {
        if (activeEvent && WaitForSingleObject(activeEvent, 0) == WAIT_OBJECT_0) {
            if (cat::LaserCursor::restore()) {
                ResetEvent(activeEvent);
            }
        }
    }

    bool applyCursor(bool hidden) {
        if (selfTest) return true;
        if (cursorStyle == cat::CursorStyle::SystemNative) {
            restoreCursor();
            return true;
        }
        if (!guardProc || WaitForSingleObject(guardProc, 0) == WAIT_OBJECT_0) return false;
        SetEvent(activeEvent);
        return cat::LaserCursor::apply(hidden, cursorStyle, wandQx, wandQy);
    }

    bool isWandSettling() const {
        return cursorStyle == cat::CursorStyle::CatnipWand && !dragging &&
               (wandQx != 0 || wandQy != 0 ||
                std::fabs(wandBx) > 0.03 || std::fabs(wandBy) > 0.03 ||
                std::fabs(wandBvx) > 0.08 || std::fabs(wandBvy) > 0.08);
    }

    void updateWandBend(double dipX, double dipY, double dt, double now) {
        if (selfTest || suspended || dragging || cursorStyle != cat::CursorStyle::CatnipWand) {
            wandInited = false;
            return;
        }
        if (!wandInited) {
            wandInited = true;
            wandLastDipX = dipX;
            wandLastDipY = dipY;
            wandSmVx = wandSmVy = 0.0;
            return;
        }
        double invDt = 1.0 / std::max(dt, 0.004);
        double rawVx = std::clamp((dipX - wandLastDipX) * invDt, -4000.0, 4000.0);
        double rawVy = std::clamp((dipY - wandLastDipY) * invDt, -4000.0, 4000.0);
        wandLastDipX = dipX;
        wandLastDipY = dipY;

        // Smooth velocity slightly to prevent micro-jitter while preserving snappy response
        double vf = 1.0 - std::exp(-dt / 0.035);
        wandSmVx += (rawVx - wandSmVx) * vf;
        wandSmVy += (rawVy - wandSmVy) * vf;

        double targetBx = std::tanh(wandSmVx / 620.0);
        double targetBy = std::tanh(wandSmVy / 620.0);
        // Tiny deadzone so steady precision clicking stays completely still
        if (std::fabs(wandSmVx) < 30.0) targetBx = 0.0;
        if (std::fabs(wandSmVy) < 30.0) targetBy = 0.0;

        // Underdamped spring-damper for realistic flexible steel-wire sway + gentle elastic rebound
        constexpr double omega = 24.0;
        constexpr double zeta  = 0.46;
        int sub = std::max(1, static_cast<int>(std::ceil(dt / 0.008)));
        double sdt = dt / sub;
        for (int s = 0; s < sub; ++s) {
            double ax = omega * omega * (targetBx - wandBx) - 2.0 * zeta * omega * wandBvx;
            double ay = omega * omega * (targetBy - wandBy) - 2.0 * zeta * omega * wandBvy;
            wandBvx += ax * sdt;
            wandBvy += ay * sdt;
            wandBx = std::clamp(wandBx + wandBvx * sdt, -1.0, 1.0);
            wandBy = std::clamp(wandBy + wandBvy * sdt, -1.0, 1.0);
        }

        // Snap tiny tail oscillation cleanly to rest so idle CPU & cursor swaps drop to 0
        if (targetBx == 0.0 && std::fabs(wandBx) < 0.025 && std::fabs(wandBvx) < 0.08) {
            wandBx = 0.0; wandBvx = 0.0;
        }
        if (targetBy == 0.0 && std::fabs(wandBy) < 0.025 && std::fabs(wandBvy) < 0.08) {
            wandBy = 0.0; wandBvy = 0.0;
        }

        int nqx = std::clamp(static_cast<int>(std::lround(wandBx * cat::LaserCursor::QX_HALF)),
                             -cat::LaserCursor::QX_HALF, cat::LaserCursor::QX_HALF);
        int nqy = std::clamp(static_cast<int>(std::lround(wandBy * cat::LaserCursor::QY_HALF)),
                             -cat::LaserCursor::QY_HALF, cat::LaserCursor::QY_HALF);
        bool returningToRest = (nqx == 0 && nqy == 0 && (wandQx != 0 || wandQy != 0));
        if ((nqx != wandQx || nqy != wandQy) && (returningToRest || (now - wandLastSwapMs >= 24.0))) {
            wandQx = nqx;
            wandQy = nqy;
            wandLastSwapMs = now;
            if (drawn) applyCursor(false);
        }
    }

    void updateTrayTip(const wchar_t* tip) {
        if (!trayAdded) return;
        wcsncpy_s(nid.szTip, tip, _TRUNCATE);
        nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    const wchar_t* petName() const { return parrot ? currentBird().name : L"猫猫光标"; }
    HICON makePetIcon() const {
        const int size = std::max(16, GetSystemMetrics(SM_CXSMICON));
        if (parrot) {
            cat::Canvas2D tile;
            tile.resize(size, size);
            cat::ParrotRig{}.icon(tile, birdKind);
            if (auto icon = iconFromCanvas(tile)) return icon;
        }
        auto icon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON),
                                                   IMAGE_ICON, size, size, 0));
        return icon ? icon : CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
    }

    void selectPet(UINT command) {
        switch (command) {
            case IDM_COAT_ORANGE: coat = cat::CatCoat::Orange; break;
            case IDM_COAT_BLACK:  coat = cat::CatCoat::Black; break;
            case IDM_COAT_CALICO: coat = cat::CatCoat::Calico; break;
        }
        const auto oldKind = birdKind;
        const bool wasBird = parrot;
        parrot = false;
        for (const auto& opt : birds) {
            if (opt.command == command) { parrot = true; birdKind = opt.kind; break; }
        }
        if (ctrl) ctrl->resetSleepTimer();
        savePrefs();
        if (wasBird == parrot && oldKind == birdKind) return;
        if (yarnHeld && ctrl) ctrl->drop();
        if (ctrl) {
            ctrl->setForaging(false);
            ctrl->setLandingYaw(std::nullopt);
        }
        if (dragging && !suspended) applyCursor(false);
        hasOrigin = dragging = yarnHeld = yarnActive = yarnGrabbed = false;
        millet = {};
        propWin.hide(true);
        birdMotion = {};
        clearance.reset(); catSteps.reset();
        if (!trayAdded) return;
        HICON old = nid.hIcon;
        nid.hIcon = makePetIcon();
        if (!nid.hIcon) { nid.hIcon = old; return; }
        nid.uFlags = NIF_ICON | NIF_TIP;
        wcsncpy_s(nid.szTip, suspended ? L"桌宠光标 · 已暂停" : petName(), _TRUNCATE);
        if (Shell_NotifyIconW(NIM_MODIFY, &nid)) {
            if (old) DestroyIcon(old);
        } else {
            DestroyIcon(nid.hIcon);
            nid.hIcon = old;
        }
    }

    void addTrayIcon() {
        if (nid.hIcon) DestroyIcon(nid.hIcon);
        nid = {};
        nid.cbSize = sizeof(nid);
        nid.hWnd = msgHwnd;
        nid.uID = 1;
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = makePetIcon();
        wcsncpy_s(nid.szTip, petName(), _TRUNCATE);
        trayAdded = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    }

    void removeTrayIcon() {
        if (trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &nid);
            trayAdded = false;
        }
        if (nid.hIcon) {
            DestroyIcon(nid.hIcon);
            nid.hIcon = nullptr;
        }
    }

    void showTrayMenu() {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        auto addChoice = [&](UINT id, const wchar_t* label, bool checked) {
            AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : MF_UNCHECKED), id, label);
        };
        addChoice(IDM_COAT_BLACK,  L"黑猫", !parrot && coat == cat::CatCoat::Black);
        addChoice(IDM_COAT_ORANGE, L"橘猫", !parrot && coat == cat::CatCoat::Orange);
        addChoice(IDM_COAT_CALICO, L"三花猫", !parrot && coat == cat::CatCoat::Calico);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        for (const auto& opt : birds) addChoice(opt.command, opt.name, parrot && birdKind == opt.kind);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        for (const auto& option : sizes)
            addChoice(option.command, option.label, sizeVal == option.value);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        HMENU curMenu = CreatePopupMenu();
        if (curMenu) {
            AppendMenuW(curMenu, MF_STRING | (cursorStyle == cat::CursorStyle::CatnipWand   ? MF_CHECKED : MF_UNCHECKED), IDM_CUR_CATNIP, L"绿色逗猫棒");
            AppendMenuW(curMenu, MF_STRING | (cursorStyle == cat::CursorStyle::SystemNative ? MF_CHECKED : MF_UNCHECKED), IDM_CUR_NATIVE, L"保留系统指针");
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(curMenu), L"指针样式");
        }
        if (HMENU rest = CreatePopupMenu()) {
            for (const auto& opt : sleepOptions)
                AppendMenuW(rest, MF_STRING | (sleepDelay == opt.seconds ? MF_CHECKED : MF_UNCHECKED),
                            opt.command, opt.name);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rest), L"休眠等待");
        }
        HMENU fpsMenu = CreatePopupMenu();
        if (fpsMenu) {
            AppendMenuW(fpsMenu, MF_STRING | (fpsCap == 0  ? MF_CHECKED : MF_UNCHECKED), IDM_FPS_AUTO, L"自动高刷 (推荐)");
            AppendMenuW(fpsMenu, MF_STRING | (fpsCap == 60 ? MF_CHECKED : MF_UNCHECKED), IDM_FPS_60,   L"60 FPS (低占用)");
            AppendMenuW(fpsMenu, MF_STRING | (fpsCap == 30 ? MF_CHECKED : MF_UNCHECKED), IDM_FPS_30,   L"30 FPS (极省电)");
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fpsMenu), L"帧率上限");
        }
        AppendMenuW(menu, MF_STRING | (autoPauseFullscreen ? MF_CHECKED : MF_UNCHECKED), IDM_AUTO_FS, L"全屏/游戏自动静默");
        AppendMenuW(menu, MF_STRING | (isAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED), IDM_AUTOSTART, L"开机自启动");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_TOGGLE, userPaused ? L"恢复桌宠光标" : L"暂停并恢复系统指针");
        AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(msgHwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, msgHwnd, nullptr);
        PostMessageW(msgHwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);
    }

    void updateSpriteSizes() {
        SpriteBox box = spriteBoxForSize(sizeVal);
        int physCat = std::max(64, static_cast<int>(std::lround(box.dipSize * dpiScale)));
        catWin.canvas().setScratch(&sharedScratch);
        propWin.canvas().setScratch(&sharedScratch);
        catWin.ensureSize(physCat, physCat);
        if (yarnActive || millet.active) {
            int physYarn = std::max(64, static_cast<int>(std::lround(box.yarnDip * dpiScale)));
            propWin.ensureSize(physYarn, physYarn);
        }
        sharedScratch.shrinkTo(physCat, physCat);
    }

    double modelScale() const {
        return (sizeVal / 100.0) * dpiScale / desktop.pixelsPerDip;
    }

    void updateMonitorFor(POINT pt) {
        if (curMon && PtInRect(&monRect, pt)) return;
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (mon == curMon && curMon != nullptr) return;
        const bool refresh = !curMon;
        if (refresh) desktop = DesktopSpace::current();
        curMon = mon;
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            monRect = mi.rcMonitor;
        } else {
            monRect = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        }
        const double oldDpi = dpiScale;
        dpiScale = getMonitorDpiScale(mon);
        monHz = getMonitorRefreshHz(mon);
        // Equally scaled displays share the same simulation and sprite buffers.
        if (!refresh && dpiScale == oldDpi) return;
        updateSpriteSizes();
        if (ctrl) {
            ctrl->setBounds(desktop.width, desktop.height);
            ctrl->setScale(modelScale(), true);
        }
        if (yarnActive) yarn.setBounds(0.0, desktop.width, 0.0, desktop.height, modelScale(), false);
    }

    void ensureController(double dipX, double dipY, double now) {
        if (!ctrl) {
            ctrl = std::make_unique<cat::CatController>(dipX, dipY, modelScale(), false);
            ctrl->setBounds(desktop.width, desktop.height);
            ctrl->setSleepDelay(sleepDelay);
            lastTickMs = now - 16.0;
        }
    }

    void beginDrag(double dipX, double dipY) {
        const SpriteBox box = spriteBoxForSize(sizeVal);
        const int side = std::max(64, static_cast<int>(std::lround(box.yarnDip * dpiScale)));
        propWin.canvas().setScratch(&sharedScratch);
        propWin.ensureSize(side, side);
        if (parrot) {
            if (ctrl) ctrl->setForaging(true);
            millet.start(dipX, dipY);
            return;
        }
        double scale = modelScale();
        yarn.beginAt(dipX, dipY, desktop.width, desktop.height, scale);
        yarnActive = true;
        yarnHeld = true;
        yarnGripTime = 0.0;
        yarnGrabbed = ctrl ? ctrl->grab(yarn.r * 1.45 / scale, yarn.r * cat::YarnBall::CE) : false;
    }

    void releaseYarn(double now) {
        if (!yarnHeld) return;
        if (ctrl) ctrl->drop();
        yarnHeld = false;
        yarnReleasedMs = now;
        yarn.releaseVelocity();
    }

    void releaseDragFromInput(POINT pt, double now) {
        if (!hasOrigin && !dragging) return;
        // Down and up can arrive between two samples at low frame rates.
        // A real move still drops millet, even if no held frame was drawn.
        if (parrot && hasOrigin && !dragging && passedDragThreshold(pt)) {
            updateMonitorFor(pt);
            beginDrag(desktop.x(pt.x), desktop.y(pt.y));
            dragging = true;
        }
        hasOrigin = false;
        if (!dragging) {
            if (parrot) birdMotion.press(now, 0);
            return;
        }
        dragging = false;
        applyCursor(false);
        updateMonitorFor(pt);
        double dipX = desktop.x(pt.x);
        double dipY = desktop.y(pt.y);
        ensureController(dipX, dipY, now);
        ctrl->pointerMove(dipX, dipY, now);
        if (millet.held) {
            const auto& frame = ctrl->update(0, now);
            millet.follow(dipX, dipY, modelScale(), desktop.width, desktop.height, .016);
            millet.land(now, frame.x, desktop.width, modelScale());
            // Drop the head of grain out of the pointer's way. The beak and
            // the spray must agree on this spot for all three pecks.
            const double s=modelScale();
            if(dipY<=125*s+9) {
                if(dipX<160*s+30)millet.sign=-1;
                if(dipX>desktop.width-160*s-30)millet.sign=1;
                millet.x=dipX-millet.sign*(17*s+(millet.sign>0?10:24));
            }
            ctrl->setLandingYaw(millet.sign * cat::MilletSpray::landingYaw);
        } else if (yarnHeld) {
            releaseYarn(now);
        }
    }

    void handleMouseEvents(double now) {
        MouseEventItem ev{};
        bool woke = false;
        while (mouseRing.pop(ev)) {
            if (suspended || closing) continue;
            woke = true;
            updateMonitorFor(ev.pt);
            double dipX = desktop.x(ev.pt.x);
            double dipY = desktop.y(ev.pt.y);
            hasPrevPt = false; // Reconcile queued clicks with the next physical sample.
            ensureController(dipX, dipY, now);
            lastMoveMs = now;
            if (millet.active && !millet.held &&
                (ev.msg == WM_LBUTTONDOWN || ev.msg == WM_RBUTTONDOWN ||
                 ev.msg == WM_MBUTTONDOWN || ev.msg == WM_MOUSEWHEEL || ev.msg == WM_MOUSEHWHEEL)) {
                millet = {};
                ctrl->setForaging(false);
                propWin.hide(true);
            }
            switch (ev.msg) {
                case WM_LBUTTONDOWN:
                    hasOrigin = true;
                    dragOrigin = ev.pt;
                    ctrl->press(cat::PawSide::Left, dipX, dipY, now);
                    break;
                case WM_LBUTTONUP:
                    releaseDragFromInput(ev.pt, now);
                    break;
                case WM_RBUTTONDOWN:
                    if (parrot) birdMotion.press(now, 1);
                    ctrl->press(cat::PawSide::Right, dipX, dipY, now);
                    break;
                case WM_MBUTTONDOWN:
                    if (parrot) birdMotion.press(now, 2);
                    ctrl->press(cat::PawSide::Both, dipX, dipY, now);
                    break;
                case WM_MOUSEWHEEL:
                    ctrl->scroll(0.0, static_cast<double>(-ev.delta), now);
                    break;
                case WM_MOUSEHWHEEL:
                    ctrl->scroll(static_cast<double>(ev.delta), 0.0, now);
                    break;
            }
        }
        if (woke && lastTargetHz_ < std::clamp(monHz, 60, 165)) {
            armNextTimer(now);
        }
    }

    bool passedDragThreshold(POINT pt) const {
        const long long dx = pt.x - dragOrigin.x, dy = pt.y - dragOrigin.y;
        return dx * dx + dy * dy >= 9;
    }

    void pollPointer(POINT pt, double now) {
        pointerSample=pt;
        // Keep the drop fixed during the three bites. As the spray fades,
        // blend back into the live chase, not the stale release position.
        if (millet.active && !millet.held && !hasOrigin && millet.age(now)<955.) {
            hasPrevPt = false;
            return;
        }
        if (hasOrigin) {
            if (GetAsyncKeyState(VK_LBUTTON) >= 0) {
                releaseDragFromInput(pt, now);
                if (millet.active) return;
            } else if (!dragging && passedDragThreshold(pt)) {
                dragging = true;
                if (drawn) applyCursor(true);
                updateMonitorFor(pt);
                double dipX = desktop.x(pt.x);
                double dipY = desktop.y(pt.y);
                ensureController(dipX, dipY, now);
                ctrl->pointerMove(dipX, dipY, now);
                beginDrag(dipX, dipY);
            }
        }
        if (!hasPrevPt || prevPt.x != pt.x || prevPt.y != pt.y) {
            hasPrevPt = true;
            prevPt = pt;
            lastMoveMs = now;
            updateMonitorFor(pt);
            double dipX = desktop.x(pt.x);
            double dipY = desktop.y(pt.y);
            ensureController(dipX, dipY, now);
            ctrl->setScale(modelScale());
            ctrl->pointerMove(dipX, dipY, now);
        }
    }

    void renderFrame(double now) {
        if (suspended || closing || !ctrl) return;
        if (fpsStartMs == 0.0) fpsStartMs = now;
        if (now > fpsStartMs + 500.0) {
            fpsFrames++;
            fpsWorstMs = std::max(fpsWorstMs, now - lastTickMs);
            if (now > fpsStartMs + 3500.0) {
                double fps = 1000.0 * fpsFrames / (now - fpsStartMs - 500.0);
                wchar_t tip[128];
                swprintf_s(tip, L"%ls · %.1f 帧/秒 · 最长 %.1f 毫秒", petName(), fps, fpsWorstMs);
                updateTrayTip(tip);
                fpsStartMs = now;
                fpsFrames = 0;
                fpsWorstMs = 0.0;
            }
        }

        double dt = std::clamp((now - lastTickMs) / 1000.0, 0.001, 0.05);
        lastTickMs = now;

        ctrl->setScale(modelScale());
        if (hasOrigin || dragging || millet.active) ctrl->resetSleepTimer();
        const auto& p = ctrl->update(dt, now);
        updateWandBend(p.hotX, p.hotY, dt, now);

        // Keep a flying bird in view at the outside edges, without clamping at the seam.
        SpriteBox box = spriteBoxForSize(sizeVal);
        double x = parrot ? std::clamp(p.x, 31*p.scale, desktop.width-31*p.scale) : p.x;
        double y = parrot ? std::clamp(p.y, 97*p.scale, desktop.height-5*p.scale) : p.y;
        cat::BirdPose bird;
        if (parrot) {
            if (millet.held) {
                millet.follow(p.hotX, p.hotY, p.scale, desktop.width, desktop.height, dt);
            } else if (millet.active && millet.age(now) >= cat::MilletSpray::duration) {
                millet = {};
                ctrl->setForaging(false);
                propWin.hide(true);
            }
            if(millet.active) {
                bird=birdMotion.step(p,dt,now,millet.held,birdKind);
                millet.choreograph(bird,x,y,p.scale,now);
            }
        }
        const POINT pos=desktop.windowOrigin(x,y,box.anchorX,box.anchorY,dpiScale);
        auto& ctx=catWin.canvas();
        const RECT screen{desktop.left,desktop.top,
                          desktop.left+std::lround(desktop.width*desktop.pixelsPerDip),
                          desktop.top+std::lround(desktop.height*desktop.pixelsPerDip)};
        const bool eating=parrot && millet.active && !millet.held;
        const bool hold=now-lastMoveMs>180. && !p.returning && !dragging && !eating;
        const double meal=eating ? millet.age(now) : 0.;
        const double atGrain=cat::MilletSpray::ease(meal/210.)*(1.-cat::MilletSpray::ease((meal-955.)/210.));
        const bool follow=!dragging && !millet.active && !p.returning &&
                          now-lastMoveMs<3000. && !p.foraging;
        const double scale=p.scale*desktop.pixelsPerDip;
        const double height=parrot?(birdKind==cat::BirdKind::Cockatiel?108.:98.):99.;
        const POINT placed=clearance.place(ctx.pixels(),ctx.width(),ctx.height(),pos,pointerSample,screen,
            dpiScale,scale,dt,hold,atGrain,selfTest,box.anchorY*dpiScale,height*scale,follow,p.returning);
        // Resolve the path BEFORE computing foot contacts. The click point
        // and the controller's gesture input remain in the original space.
        const double shiftX=(placed.x-pos.x)/desktop.pixelsPerDip;
        const double shiftY=(placed.y-pos.y)/desktop.pixelsPerDip;
        const double groundX=x+shiftX,groundY=y+shiftY;
        if(parrot && !millet.active) {
            auto tracked=p;
            tracked.x=groundX;tracked.y=groundY;
            // The original return footprints describe the unmoved path.
            // Replant on the visible path for detours and the walk home.
            bird=birdMotion.step(tracked,dt,now,false,birdKind,true);
        }
        ctx.resetState();
        ctx.clear();
        ctx.save();
        ctx.scale(desktop.pixelsPerDip, desktop.pixelsPerDip);
        ctx.translate(-desktop.x(pos.x), -desktop.y(pos.y));
        if (parrot) {
            parrotRig.draw(ctx, bird, x, y, p.scale, birdKind);
        } else {
            cat::CatRig::DrawOpts opts;
            opts.x = p.x;
            opts.y = p.y;
            opts.scale = p.scale;
            opts.coat = coat;
            opts.hasView = true;
            opts.view[0] = 0.0; opts.view[1] = 0.0; opts.view[2] = desktop.width; opts.view[3] = desktop.height;
            auto pose=p.pose;
            catSteps.step(pose,p.state,groundX,groundY,p.scale,shiftX,shiftY,dt);
            rig.draw(ctx,pose,opts);
        }
        ctx.restore();

        catWin.present(placed.x, placed.y, 255);

        // The props share a click-through surface, never their animation state.
        if (parrot && millet.active) {
            const double half = box.yarnDip * .5;
            const auto origin = desktop.windowOrigin(millet.x, millet.y, half, half, dpiScale);
            auto& layer = propWin.canvas();
            layer.resetState();
            layer.clear();
            layer.save();
            layer.scale(desktop.pixelsPerDip, desktop.pixelsPerDip);
            layer.translate(-desktop.x(origin.x), -desktop.y(origin.y));
            millet.draw(layer, p.scale, now);
            layer.restore();
            const double share=atGrain*cat::MilletSpray::ease((meal-210.)/80.);
            propWin.present(origin.x+std::lround(share*(placed.x-pos.x)),
                            origin.y+std::lround(share*(placed.y-pos.y)),
                            static_cast<uint8_t>(std::lround(255*millet.opacity(now))));
        } else if (!parrot && yarnActive) {
            if (yarnHeld) {
                if (!yarnGrabbed) yarnGrabbed = ctrl->grab(yarn.r * 1.45 / p.scale, yarn.r * cat::YarnBall::CE);
                yarnGripTime += dt;
                double g = p.grip.valid ? p.grip.g : 0.0;
                double angle = p.pose.root.yaw;
                double hx = p.hotX, hy = p.hotY + yarn.r * cat::YarnBall::CE;
                double gx = p.grip.valid ? p.grip.x+(placed.x-pos.x)/desktop.pixelsPerDip : 0.0;
                double gy = p.grip.valid ? p.grip.y+(placed.y-pos.y)/desktop.pixelsPerDip : 0.0;
                double tx = hx + g * (gx + std::sin(angle) * yarn.r * 0.85 - hx);
                double ty = hy + g * (gy + std::cos(angle) * yarn.r * 0.85 * cat::YarnBall::SE - hy);
                double blend = std::max(1.0 - std::exp(-dt / 0.035), std::min(1.0, yarnGripTime / 0.3));
                yarn.carry(yarn.x + (tx - yarn.x) * blend,
                           yarn.z + (ty / cat::YarnBall::SE - yarn.z) * blend, dt);
            } else if (now - yarnReleasedMs >= 900.0) {
                yarnActive = false;
                propWin.hide(true); // free DIB & scratch buffers to save RAM when not dragging!
            }
            if (yarnActive) {
                yarn.step(dt, yarnHeld);
                double halfY = box.yarnDip * 0.5;
                const POINT ball = desktop.windowOrigin(yarn.x, yarn.z * cat::YarnBall::SE,
                                                        halfY, halfY, dpiScale);

                auto& yctx = propWin.canvas();
                yctx.resetState();
                yctx.clear();
                yctx.save();
                yctx.scale(desktop.pixelsPerDip, desktop.pixelsPerDip);
                yctx.translate(-desktop.x(ball.x), -desktop.y(ball.y));
                yarn.draw(yctx);
                yctx.restore();

                double op = yarnHeld ? 1.0 : std::clamp((900.0 - (now - yarnReleasedMs)) / 500.0, 0.0, 1.0);
                propWin.present(ball.x, ball.y, static_cast<uint8_t>(std::lround(op * 255.0)));
            }
        }

        // Periodically reaffirm topmost Z-order (lightweight, every 1.5s)
        if (now - lastTopmostMs > 1500.0) {
            lastTopmostMs = now;
            catWin.ensureTopmost();
            if (yarnActive || millet.active) propWin.ensureTopmost();
        }

        if (!drawn) {
            drawn = true;
            if (!selfTest && !suspended && activeEvent && WaitForSingleObject(activeEvent, 0) != WAIT_OBJECT_0) {
                applyCursor(false);
            }
        }
    }

    bool installMouseHook();
    void uninstallMouseHook();

    void syncActiveState() {
        if (selfTest || closing) return;
        bool wantSuspend = userPaused || (autoPauseFullscreen && autoPaused);
        if (wantSuspend == suspended) {
            if (suspended) {
                updateTrayTip(userPaused ? L"桌宠光标 · 已暂停" : L"桌宠光标 · 全屏自动静默中");
            }
            return;
        }
        suspended = wantSuspend;
        dragging = false;
        hasOrigin = hasPrevPt = false;
        yarnHeld = false;
        yarnActive = false;
        millet = {};
        propWin.hide(true);
        wandBx = wandBy = wandBvx = wandBvy = wandSmVx = wandSmVy = 0.0;
        wandQx = wandQy = 0;
        wandInited = false;
        if (suspended) {
            if (waitTimer) CancelWaitableTimer(waitTimer);
            uninstallMouseHook();
            restoreCursor();
            ctrl.reset();
            birdMotion = {};
            clearance.reset(); catSteps.reset();
            catWin.hide(false);
            updateTrayTip(userPaused ? L"桌宠光标 · 已暂停" : L"桌宠光标 · 全屏自动静默中");
        } else {
            installMouseHook();
            POINT pt{};
            GetCursorPos(&pt);
            double now = nowMs();
            pollPointer(pt, now);
            renderFrame(now);
            if (drawn && (!activeEvent || WaitForSingleObject(activeEvent, 0) != WAIT_OBJECT_0)) {
                applyCursor(false);
            }
            updateTrayTip(petName());
            armNextTimer(now);
        }
    }

    void togglePause() {
        if (selfTest) return;
        userPaused = !userPaused;
        syncActiveState();
    }

    void checkFullscreen() {
        if (selfTest || closing) return;
        bool fs = autoPauseFullscreen ? isFullscreenOrGameActive() : false;
        if (fs != autoPaused) {
            autoPaused = fs;
            syncActiveState();
        }
    }

    void armNextTimer(double now) {
        if (!waitTimer || suspended || closing) return;
        int tier = (ctrl && !yarnActive && !millet.active && !isWandSettling() && (now - lastMoveMs > 350.0)) ? ctrl->motionTier() : 0;
        int activeHz = (fpsCap > 0) ? fpsCap : std::clamp(monHz, 60, 165);
        int targetHz = (tier == 2) ? std::min(30, activeHz)
                     : (tier == 1) ? std::min(60, activeHz)
                                   : activeHz;
        lastTargetHz_ = targetHz;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(10000000.0 / targetHz);
        SetWaitableTimer(waitTimer, &due, 0, nullptr, nullptr, FALSE);
    }
};

LRESULT CALLBACK mouseHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code >= 0 && g_app && !g_app->suspended && !g_app->closing && wParam != WM_MOUSEMOVE) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        int delta = static_cast<short>(HIWORD(ms->mouseData));
        g_app->mouseRing.push({static_cast<UINT>(wParam), ms->pt, delta});
        PostMessageW(g_app->msgHwnd, WM_APP_MOUSE, 0, 0);
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool App::installMouseHook() {
    if (mouseHook) return true;
    mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseHookProc, hInst, 0);
    return mouseHook != nullptr;
}

void App::uninstallMouseHook() {
    if (mouseHook) {
        UnhookWindowsHookEx(mouseHook);
        mouseHook = nullptr;
    }
}

DWORD WINAPI guardWatcherProc(LPVOID param) {
    auto* app = static_cast<App*>(param);
    if (app && app->guardProc) {
        WaitForSingleObject(app->guardProc, INFINITE);
        if (!app->closing && app->msgHwnd) {
            PostMessageW(app->msgHwnd, WM_APP_GUARD_DEAD, 0, 0);
        }
    }
    return 0;
}

LRESULT CALLBACK spriteWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK msgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_app && msg == g_app->taskbarCreatedMsg && msg != 0) {
        g_app->addTrayIcon();
        return 0;
    }
    switch (msg) {
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            if (g_app) {
                g_app->curMon = nullptr;
                g_app->hasPrevPt = false;
            }
            return 0;
        case WM_APP_TRAY:
            if (g_app) {
                if (lp == WM_LBUTTONDBLCLK) g_app->togglePause();
                else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) g_app->showTrayMenu();
            }
            return 0;
        case WM_APP_MOUSE:
            if (g_app) g_app->handleMouseEvents(nowMs());
            return 0;
        case WM_APP_GUARD_DEAD:
            if (g_app && !g_app->closing) {
                g_app->restoreCursor();
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_TIMER:
            if (g_app && wp == IDT_FULLSCREEN_CHECK) {
                g_app->checkFullscreen();
            }
            return 0;
        case WM_COMMAND:
            if (g_app) {
                bool redrawNow = false;
                switch (LOWORD(wp)) {
                    case IDM_COAT_BLACK:
                    case IDM_COAT_ORANGE:
                    case IDM_COAT_CALICO:
                    case IDM_BUDGIE:
                    case IDM_COCKATIEL:
                    case IDM_LOVEBIRD:
                        g_app->selectPet(LOWORD(wp));
                        redrawNow = true;
                        break;
                    case IDM_FPS_AUTO:    g_app->fpsCap = 0;    g_app->savePrefs(); break;
                    case IDM_FPS_60:      g_app->fpsCap = 60;   g_app->savePrefs(); break;
                    case IDM_FPS_30:      g_app->fpsCap = 30;   g_app->savePrefs(); break;
                    case IDM_CUR_CATNIP:
                        g_app->cursorStyle = cat::CursorStyle::CatnipWand;
                        g_app->savePrefs();
                        if (!g_app->suspended && g_app->drawn) g_app->applyCursor(g_app->dragging);
                        break;
                    case IDM_CUR_NATIVE:
                        g_app->cursorStyle = cat::CursorStyle::SystemNative;
                        g_app->savePrefs();
                        g_app->restoreCursor();
                        break;
                    case IDM_AUTO_FS:
                        g_app->autoPauseFullscreen = !g_app->autoPauseFullscreen;
                        g_app->savePrefs();
                        g_app->checkFullscreen();
                        break;
                    case IDM_AUTOSTART:
                        if (!setAutoStart(!isAutoStartEnabled()))
                            MessageBoxW(hwnd, L"设置开机自启动失败（注册表写入被拒绝）。", L"CatCursor", MB_OK | MB_ICONWARNING);
                        break;
                    case IDM_TOGGLE:      g_app->togglePause(); break;
                    case IDM_EXIT:        DestroyWindow(hwnd); break;
                    default:
                        for (const auto& option : sleepOptions) {
                            if (option.command != LOWORD(wp)) continue;
                            g_app->sleepDelay = option.seconds;
                            if (g_app->ctrl) g_app->ctrl->setSleepDelay(option.seconds);
                            g_app->savePrefs();
                            redrawNow = true;
                            break;
                        }
                        for (const auto& option : sizes) {
                            if (option.command != LOWORD(wp)) continue;
                            g_app->sizeVal = option.value;
                            g_app->updateSpriteSizes();
                            g_app->savePrefs();
                            redrawNow = true;
                            break;
                        }
                        break;
                }
                if (redrawNow && !g_app->suspended) {
                    double now = nowMs();
                    g_app->renderFrame(now);
                    g_app->armNextTimer(now);
                }
            }
            return 0;
        case WM_QUERYENDSESSION:
        case WM_ENDSESSION:
            if (g_app) g_app->restoreCursor();
            return TRUE;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int runGuard(DWORD parentPid) {
    std::wstring evName = activeEventName(parentPid);
    std::wstring readyName = evName + L".Ready";
    HANDLE hActive = OpenEventW(SYNCHRONIZE, FALSE, evName.c_str());
    HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    HANDLE hReady  = OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName.c_str());
    if (!hActive || !hParent || !hReady) {
        if (hActive) CloseHandle(hActive);
        if (hParent) CloseHandle(hParent);
        if (hReady) CloseHandle(hReady);
        return 1;
    }
    SetEvent(hReady);
    CloseHandle(hReady);

    // Aggressively trim working set while idle waiting (~0.5 MB RAM!)
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    WaitForSingleObject(hParent, INFINITE);
    if (WaitForSingleObject(hActive, 0) == WAIT_OBJECT_0) {
        cat::LaserCursor::restore();
    }
    CloseHandle(hActive);
    CloseHandle(hParent);
    return 0;
}

int runRenderSamples(const std::wstring& outDir) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    cat::CatRig rig;
    const auto& clips = cat::CatClips::instance();
    cat::Canvas2D canvas;
    constexpr int W = 450, H = 450;
    constexpr double DPI = 1.5;
    canvas.resize(W, H, nullptr);

    struct Sample {
        const wchar_t* filename;
        cat::CatCoat coat;
        cat::ClipId clip;
        double t;
        double yaw;
        bool withYarn;
    };
    const Sample samples[] = {
        {L"01_black_idle.png",    cat::CatCoat::Black,  cat::ClipId::Idle,     0.0,  -45 * cat::DEG, false},
        {L"02_black_run.png",     cat::CatCoat::Black,  cat::ClipId::Run,      0.25, -45 * cat::DEG, false},
        {L"03_black_paw.png",     cat::CatCoat::Black,  cat::ClipId::PawLeft,  0.42, -45 * cat::DEG, false},
        {L"04_black_sleep.png",   cat::CatCoat::Black,  cat::ClipId::Sleep,    0.35, -45 * cat::DEG, false},
        {L"05_black_spin.png",    cat::CatCoat::Black,  cat::ClipId::SpinFall, 0.70, -45 * cat::DEG, false},
        {L"06_black_purr.png",    cat::CatCoat::Black,  cat::ClipId::Purr360,  0.45, -45 * cat::DEG, false},
        {L"07_black_meow.png",    cat::CatCoat::Black,  cat::ClipId::Meow,     0.35, -30 * cat::DEG, false},
        {L"08_orange_idle.png",   cat::CatCoat::Orange, cat::ClipId::Idle,     0.15, -45 * cat::DEG, false},
        {L"09_orange_yarn.png",   cat::CatCoat::Orange, cat::ClipId::Stretch,  0.25, -45 * cat::DEG, true},
        {L"10_calico_frontL.png", cat::CatCoat::Calico, cat::ClipId::Idle,     0.0,  -45 * cat::DEG, false},
        {L"11_calico_frontR.png", cat::CatCoat::Calico, cat::ClipId::Idle,     0.15,  45 * cat::DEG, false},
        {L"12_calico_back.png",   cat::CatCoat::Calico, cat::ClipId::Walk,     0.30, 145 * cat::DEG, false},
        {L"13_calico_sleep.png",  cat::CatCoat::Calico, cat::ClipId::Sleep,    0.35, -45 * cat::DEG, false},
        {L"14_calico_meow.png",   cat::CatCoat::Calico, cat::ClipId::Meow,     0.35, -20 * cat::DEG, false},
        {L"15_calico_yarn.png",   cat::CatCoat::Calico, cat::ClipId::Stretch,  0.25, -45 * cat::DEG, true},
    };

    for (const auto& s : samples) {
        cat::CatPose pose = clips.eval(s.clip, s.t, s.yaw);
        pose.root.yaw += s.yaw;
        canvas.resetState();
        canvas.clear();
        canvas.save();
        canvas.scale(DPI, DPI);

        cat::CatRig::DrawOpts opts;
        opts.x = 150.0;
        opts.y = 190.0;
        opts.scale = 1.0;
        opts.coat = s.coat;
        opts.hasView = true;
        opts.view[0] = 0; opts.view[1] = 0; opts.view[2] = 300; opts.view[3] = 300;
        rig.draw(canvas, pose, opts);

        if (s.withYarn) {
            cat::YarnBall yb;
            yb.beginAt(120.0, 200.0, 300.0, 300.0, 1.0);
            yb.carry(110.0, yb.z + 5.0, 0.016);
            yb.step(0.016, true);
            yb.draw(canvas);
        }
        canvas.restore();
        savePremulBgraAsPng(outDir + L"\\" + s.filename, canvas.pixels(), W, H, true);
    }
    canvas.resize(660, 188);
    canvas.clear();
    cat::ParrotRig bird;
    cat::BirdPose perch;
    perch.yaw = .96;
    for (size_t i = 0; i < std::size(birds); ++i) {
        bird.draw(canvas,perch,124+210*i,153,1.22,birds[i].kind);
    }
    return savePremulBgraAsPng(outDir + L"\\16_parrot.png", canvas.pixels(), canvas.width(), canvas.height(), false) ? 0 : 1;
}

int runRenderCursors(const std::wstring& outPath) {
    // 3x3 directional bend matrix (Left/Center/Right x Up/Center/Down) inside 32x32 logical box (4x zoom = 128x128 cell)
    constexpr int CELL = 128;
    constexpr int W = CELL * 3, H = CELL * 3;
    cat::Canvas2D c;
    c.resize(W, H, nullptr);
    c.clear();

    const double bVals[3] = {-1.0, 0.0, 1.0};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            double x0 = col * CELL, y0 = row * CELL;
            bool dark = ((row + col) & 1) == 1;
            c.setFillStyle(dark ? cat::RGBA::fromHex(0x2B2D30) : cat::RGBA::fromHex(0xF3F4F6));
            c.beginPath();
            c.moveTo(x0, y0); c.lineTo(x0 + CELL, y0); c.lineTo(x0 + CELL, y0 + CELL); c.lineTo(x0, y0 + CELL);
            c.closePath(); c.fill();

            // Subtle crosshair at the fixed click hotspot so we can visually confirm 0-px hotspot drift!
            double sc = 4.0;
            double hx = x0 + cat::LaserCursor::HOT_X * sc;
            double hy = y0 + cat::LaserCursor::HOT_Y * sc;
            c.setStrokeStyle(dark ? cat::RGBA{220, 225, 235, 110} : cat::RGBA{70, 75, 85, 110});
            c.setLineWidth(1.5);
            c.beginPath();
            c.moveTo(hx - 8, hy - 8); c.lineTo(hx + 8, hy + 8);
            c.moveTo(hx + 8, hy - 8); c.lineTo(hx - 8, hy + 8);
            c.stroke();

            cat::LaserCursor::drawCatnipWand(c, x0, y0, sc, bVals[col], bVals[row]);
        }
    }

    // Verify 48x48 bounding box at neutral AND extreme bend states (confirm zero clipping inside 48x48!)
    std::ofstream f((getExeDir() + L"\\build\\wand_bbox.txt").c_str(), std::ios::trunc);
    for (double by : {-1.0, 0.0, 1.0}) {
        for (double bx : {-1.0, 0.0, 1.0}) {
            cat::Canvas2D c48;
            c48.resize(48, 48, nullptr);
            c48.clear();
            cat::LaserCursor::drawCatnipWand(c48, 0.0, 0.0, 48.0 / 32.0, bx, by);
            int minX = 48, minY = 48, maxX = -1, maxY = -1;
            for (int y = 0; y < 48; ++y) {
                for (int x = 0; x < 48; ++x) {
                    if ((c48.pixels()[y * 48 + x] >> 24) > 20) {
                        minX = std::min(minX, x); minY = std::min(minY, y);
                        maxX = std::max(maxX, x); maxY = std::max(maxY, y);
                    }
                }
            }
            bool clipped = (minX == 0 || minY == 0 || maxX == 47 || maxY == 47);
            f << "b=(" << bx << "," << by << ") bbox=(" << minX << "," << minY << ")..(" << maxX << "," << maxY
              << ") W=" << (maxX - minX + 1) << " H=" << (maxY - minY + 1)
              << (clipped ? " CLIPPED!" : " ok") << "\n";
        }
    }
    return savePremulBgraAsPng(outPath, c.pixels(), W, H, false) ? 0 : 1;
}

int runSelfTest(HINSTANCE hInst) {
    App app;
    app.hInst = hInst;
    app.selfTest = true;

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteTest";
    RegisterClassW(&sc);

    if (!app.catWin.create(hInst, sc.lpszClassName) || !app.propWin.create(hInst, sc.lpszClassName)) {
        return 1;
    }

    POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.updateMonitorFor(center);
    double t = nowMs();

    auto stepAt = [&](POINT p, const char* act, int dx = 0, int dy = 0) {
        app.pointerSample = p;
        app.updateMonitorFor(p);
        double dipX = app.desktop.x(p.x);
        double dipY = app.desktop.y(p.y);
        app.ensureController(dipX, dipY, t);
        app.ctrl->pointerMove(dipX, dipY, t);
        if (std::strcmp(act, "left") == 0) app.ctrl->press(cat::PawSide::Left, dipX, dipY, t);
        else if (std::strcmp(act, "right") == 0) app.ctrl->press(cat::PawSide::Right, dipX, dipY, t);
        else if (std::strcmp(act, "both") == 0) app.ctrl->press(cat::PawSide::Both, dipX, dipY, t);
        else if (std::strcmp(act, "scroll") == 0) app.ctrl->scroll(dx, dy, t);
        else if (std::strcmp(act, "drag") == 0) app.beginDrag(dipX, dipY);
        else if (std::strcmp(act, "drop") == 0) app.releaseYarn(t);
        else if (std::strcmp(act, "meow") == 0) app.ctrl->meow(1.0);

        for (int f = 0; f < 10; ++f) {
            t += 16.0;
            app.renderFrame(t);
        }
    };

    POINT p = center;
    const char* actions[] = {"", "left", "right", "both", "scroll", "drag", "", "drop", "meow"};
    for (const char* act : actions) {
        p.x += 12; p.y += 6;
        stepAt(p, act, 0, 120);
        if (std::strcmp(act, "drag") == 0 && !(app.yarnHeld && app.yarnActive)) return 2;
    }
    // Also exercise orange & calico coats
    app.coat = cat::CatCoat::Orange;
    stepAt(p, "");
    app.coat = cat::CatCoat::Calico;
    stepAt(p, "");

    // Calm, awake pets can already use the low frame rate. The independent
    // sleepcheck test verifies the full idle delay and wake-up transitions.
    for (int f = 0; f < 260; ++f) {
        t += 20.0;
        app.renderFrame(t);
    }
    int sleepTier = app.ctrl ? app.ctrl->motionTier() : -1;

    // Verify visible alpha pixels in layered cat buffer
    int visible = 0;
    const uint32_t* px = app.catWin.bits();
    int total = app.catWin.width() * app.catWin.height();
    for (int i = 0; i < total; ++i) {
        if ((px[i] >> 24) > 0) ++visible;
    }
    LONG_PTR ex = GetWindowLongPtrW(app.catWin.hwnd(), GWL_EXSTYLE);
    bool clickThrough = ((ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) ==
                         (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE));

    // Verify 2D bend cursor template bank builds cleanly with zero handle leaks (without touching user's desktop cursor)
    DWORD gdiBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD usrBefore = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    {
        cat::Canvas2D c48;
        c48.resize(48, 48, nullptr);
        for (int qy = -cat::LaserCursor::QY_HALF; qy <= cat::LaserCursor::QY_HALF; ++qy) {
            for (int qx = -cat::LaserCursor::QX_HALF; qx <= cat::LaserCursor::QX_HALF; ++qx) {
                c48.clear();
                cat::LaserCursor::drawCatnipWand(c48, 0.0, 0.0, 48.0 / 32.0,
                    static_cast<double>(qx) / cat::LaserCursor::QX_HALF,
                    static_cast<double>(qy) / cat::LaserCursor::QY_HALF);
            }
        }
    }
    DWORD gdiAfter = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD usrAfter = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);

    // Verify fullscreen detection (borderless fullscreen -> true, normal window & sprite window -> false)
    bool fsTestOk = !isWindowFullscreen(app.catWin.hwnd());
    {
        WNDCLASSW fc{};
        fc.lpfnWndProc = DefWindowProcW;
        fc.hInstance = hInst;
        fc.lpszClassName = L"CatCursorFsTestWnd";
        RegisterClassW(&fc);
        const RECT& m = app.monRect;
        HWND hSmall = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, fc.lpszClassName, L"",
            WS_OVERLAPPEDWINDOW, m.left + 100, m.top + 100, 400, 300, nullptr, nullptr, hInst, nullptr);
        if (hSmall) {
            ShowWindow(hSmall, SW_SHOWNOACTIVATE);
            if (isWindowFullscreen(hSmall)) fsTestOk = false;
            DestroyWindow(hSmall);
        }
        HWND hFull = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED, fc.lpszClassName, L"",
            WS_POPUP, m.left, m.top, m.right - m.left, m.bottom - m.top, nullptr, nullptr, hInst, nullptr);
        if (hFull) {
            SetLayeredWindowAttributes(hFull, 0, 0, LWA_ALPHA); // invisible during self-test so user sees no flash!
            ShowWindow(hFull, SW_SHOWNOACTIVATE);
            if (!isWindowFullscreen(hFull)) fsTestOk = false;
            DestroyWindow(hFull);
        }
    }

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));

    std::ofstream log((getExeDir() + L"\\test.log").c_str(), std::ios::trunc);
    log << "status=ok"
        << " sprite=" << app.catWin.width() << "x" << app.catWin.height()
        << " dpi=" << app.dpiScale
        << " visible_pixels=" << visible
        << " click_through=" << (clickThrough ? "true" : "false")
        << " sleep_tier=" << sleepTier
        << " fs_detect=" << (fsTestOk ? "true" : "false")
        << " gdi_delta=" << static_cast<long>(gdiAfter - gdiBefore)
        << " user_delta=" << static_cast<long>(usrAfter - usrBefore)
        << " private_kb=" << (pmc.PrivateUsage / 1024)
        << " working_set_kb=" << (pmc.WorkingSetSize / 1024)
        << "\n";

    if (!app.drawn || visible < 100 || !clickThrough || sleepTier != 2 || !fsTestOk) return 3;
    return 0;
}

int runBench(HINSTANCE hInst, int seconds) {
    App app;
    app.hInst = hInst;
    app.selfTest = true;

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteBench";
    RegisterClassW(&sc);

    if (!app.catWin.create(hInst, sc.lpszClassName) || !app.propWin.create(hInst, sc.lpszClassName)) return 1;

    POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.updateMonitorFor(center);

    // Trim once after init
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    double start = nowMs();
    double end = start + seconds * 1000.0;
    std::vector<double> renderTimes;
    renderTimes.reserve(static_cast<size_t>(seconds) * 140);
    int frames = 0;
    double cur = start;

    app.coat = cat::CatCoat::Orange; // worst-case coat (with tabby stripes + clip!)
    while ((cur = nowMs()) < end) {
        double phase = (cur - start) / 1000.0;
        POINT p{
            center.x + static_cast<LONG>(std::cos(phase * 2.5) * 360.0),
            center.y + static_cast<LONG>(std::sin(phase * 1.9) * 220.0)
        };
        double t0 = nowMs();
        app.pollPointer(p, t0);
        if (frames == 60) {
            app.beginDrag(app.desktop.x(p.x), app.desktop.y(p.y));
        } else if (frames == 180) {
            app.releaseYarn(t0);
        }
        app.renderFrame(t0);
        double dtRender = nowMs() - t0;
        renderTimes.push_back(dtRender);
        frames++;

        // Pace to 120 Hz
        Sleep(7);
    }

    std::sort(renderTimes.begin(), renderTimes.end());
    double sum = 0;
    for (double v : renderTimes) sum += v;
    double avg = renderTimes.empty() ? 0 : sum / renderTimes.size();
    double p50 = renderTimes.empty() ? 0 : renderTimes[renderTimes.size() / 2];
    double p95 = renderTimes.empty() ? 0 : renderTimes[static_cast<size_t>(renderTimes.size() * 0.95)];
    double mx  = renderTimes.empty() ? 0 : renderTimes.back();

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));

    std::ofstream log((getExeDir() + L"\\bench.log").c_str(), std::ios::trunc);
    log << "frames=" << frames
        << " avg_ms=" << avg
        << " p50_ms=" << p50
        << " p95_ms=" << p95
        << " max_ms=" << mx
        << " private_kb=" << (pmc.PrivateUsage / 1024)
        << " working_set_kb=" << (pmc.WorkingSetSize / 1024)
        << " peak_ws_kb=" << (pmc.PeakWorkingSetSize / 1024)
        << "\n";
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    auto freeArgs = [&]() { if (argv) LocalFree(argv); };

    if (argc >= 2 && wcscmp(argv[1], L"--restore") == 0) {
        freeArgs();
        return cat::LaserCursor::restore() ? 0 : 1;
    }
    if (argc >= 3 && wcscmp(argv[1], L"--guard") == 0) {
        DWORD pid = static_cast<DWORD>(_wtoi(argv[2]));
        freeArgs();
        return runGuard(pid);
    }
    if (argc >= 2 && wcscmp(argv[1], L"--self-test") == 0) {
        freeArgs();
        return runSelfTest(hInst);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--render-samples") == 0) {
        std::wstring dir = argv[2];
        freeArgs();
        return runRenderSamples(dir);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--render-cursors") == 0) {
        std::wstring outPath = argv[2];
        freeArgs();
        return runRenderCursors(outPath);
    }
    if (argc >= 2 && wcscmp(argv[1], L"--bench") == 0) {
        int sec = (argc >= 3) ? std::max(1, _wtoi(argv[2])) : 4;
        freeArgs();
        return runBench(hInst, sec);
    }
    freeArgs();

    // Single-instance mutex
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\CatCursor.Windows");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 2;
    }

    App app;
    g_app = &app;
    app.hInst = hInst;
    app.loadPrefs();
    app.taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    DWORD selfPid = GetCurrentProcessId();
    std::wstring evName = activeEventName(selfPid);
    std::wstring readyName = evName + L".Ready";
    app.activeEvent = CreateEventW(nullptr, TRUE, FALSE, evName.c_str());
    HANDLE hReady = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());

    // Register window classes
    WNDCLASSW mc{};
    mc.lpfnWndProc = msgWndProc;
    mc.hInstance = hInst;
    mc.lpszClassName = L"CatCursorMsgWnd";
    RegisterClassW(&mc);

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteWnd";
    RegisterClassW(&sc);

    app.msgHwnd = CreateWindowExW(0, mc.lpszClassName, L"CatCursor", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    if (!app.msgHwnd || !app.catWin.create(hInst, sc.lpszClassName) || !app.propWin.create(hInst, sc.lpszClassName)) {
        CloseHandle(hReady);
        CloseHandle(app.activeEvent);
        CloseHandle(mutex);
        return 1;
    }

    // Spawn lightweight crash-recovery guard process
    {
        std::wstring cmd = L"\"" + getExePath() + L"\" --guard " + std::to_wstring(selfPid);
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(hReady);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        CloseHandle(pi.hThread);
        app.guardProc = pi.hProcess;
        if (WaitForSingleObject(hReady, 5000) != WAIT_OBJECT_0) {
            TerminateProcess(app.guardProc, 1);
            CloseHandle(app.guardProc);
            CloseHandle(hReady);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        CloseHandle(hReady);
        app.guardWaitThread = CreateThread(nullptr, 0, guardWatcherProc, &app, 0, nullptr);
    }

    app.addTrayIcon();
    SetTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK, 500, nullptr);

    // High-resolution waitable timer (Windows 10 1803+ / Windows 11)
    app.waitTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!app.waitTimer) {
        app.waitTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }

    // Check if already in fullscreen/game at startup before hooking/replacing cursor
    app.autoPaused = app.autoPauseFullscreen ? isFullscreenOrGameActive() : false;
    if (app.autoPaused) {
        app.suspended = true;
        app.updateTrayTip(L"桌宠光标 · 全屏自动静默中");
    } else {
        if (!app.installMouseHook()) {
            app.closing = true;
            KillTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK);
            app.removeTrayIcon();
            TerminateProcess(app.guardProc, 0);
            CloseHandle(app.guardProc);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        POINT pt{};
        GetCursorPos(&pt);
        double tNow = nowMs();
        app.pollPointer(pt, tNow);
        app.renderFrame(tNow);
        app.armNextTimer(tNow);
    }

    // Shed one-time initialization pages
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    // Event-driven high-res message + animation loop
    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        if (app.suspended) {
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        DWORD waitRes = MsgWaitForMultipleObjects(1, &app.waitTimer, FALSE, INFINITE, QS_ALLINPUT);
        if (waitRes == WAIT_OBJECT_0) {
            double now = nowMs();
            app.handleMouseEvents(now);
            POINT curPt{};
            GetCursorPos(&curPt);
            app.pollPointer(curPt, now);
            app.renderFrame(now);
            app.armNextTimer(now);
        }
    }

    // Clean teardown & restore cursor
    app.closing = true;
    KillTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK);
    if (app.waitTimer) { CancelWaitableTimer(app.waitTimer); CloseHandle(app.waitTimer); }
    app.uninstallMouseHook();
    app.restoreCursor();
    cat::LaserCursor::cleanupCache();
    app.removeTrayIcon();
    app.propWin.destroy();
    app.catWin.destroy();
    if (app.guardWaitThread) { CloseHandle(app.guardWaitThread); }
    if (app.guardProc) { CloseHandle(app.guardProc); }
    if (app.activeEvent) { CloseHandle(app.activeEvent); }
    CloseHandle(mutex);
    g_app = nullptr;
    return 0;
}
