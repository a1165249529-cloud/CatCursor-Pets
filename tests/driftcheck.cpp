// Console test, same build flags as travelcheck.cpp. Synthetic inputs only.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int presents=0;
static BOOL invisiblePresent(HWND h,HDC dst,POINT* pos,SIZE* sz,HDC src,
                             POINT* origin,COLORREF key,BLENDFUNCTION* blend,DWORD flags) {
    auto invisible=*blend;
    invisible.SourceConstantAlpha=0;
    const BOOL ok=UpdateLayeredWindow(h,dst,pos,sz,src,origin,key,&invisible,flags);
    if (ok && blend->SourceConstantAlpha) ++presents;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
// At 40 Hz both 250 ms and 2850 ms are exact sample times.
struct Scene {
    App app;
    RECT window{};
    double time=124000;
    bool valid=false;
    Scene(const WNDCLASSW& wc, bool bird,int size) {
        app.hInst=wc.hInstance;
        app.selfTest=true;
        app.cursorStyle=cat::CursorStyle::SystemNative;
        app.parrot=bird;
        app.birdKind=cat::BirdKind::Budgie;
        app.coat=cat::CatCoat::Calico;
        app.sizeVal=size;
        valid=app.catWin.create(wc.hInstance,wc.lpszClassName) &&
              app.propWin.create(wc.hInstance,wc.lpszClassName);
    }
    bool frame(POINT pt,int wheel=0) {
        if (!valid) return false;
        time+=25;
        const int before=presents;
        if (wheel) {
            if (!app.mouseRing.push({WM_MOUSEWHEEL,pt,wheel})) return false;
            app.handleMouseEvents(time);
        }
        app.pollPointer(pt,time);
        app.renderFrame(time);
        return presents>before && app.catWin.visible() && app.catWin.bits() &&
               GetWindowRect(app.catWin.hwnd(),&window);
    }
    // The foot anchor has a constant offset from the window origin at a
    // fixed scale. Measuring this origin ignores idle breathing and head turns.
    double displacement(RECT from) const {
        return std::hypot(window.left-from.left,window.top-from.top);
    }
    bool bodyPoint(POINT& pt) const {
        const auto& layer=app.catWin;
        const int w=layer.width(), h=layer.height();
        auto ink=[&](int x,int y) {
            const auto p=layer.bits()[y*w+x];
            return (p>>24)>100 && (p&0xffffffu);
        };
        double sx=0,sy=0,count=0;
        for(int y=0;y<h;++y) for(int x=0;x<w;++x)
            if(ink(x,y)) { sx+=x; sy+=y; ++count; }
        if(count<20) return false;
        // Use an opaque neighbourhood nearest the silhouette centroid,
        // not the empty space between the feet or the shadow.
        double best=1e6;
        for(int y=1;y<h-1;++y) for(int x=1;x<w-1;++x) {
            if(!ink(x,y) || !ink(x-1,y) || !ink(x+1,y) ||
               !ink(x,y-1) || !ink(x,y+1)) continue;
            const double d=std::hypot(x-sx/count,y-sy/count);
            if (d<best) { best=d; pt={window.left+x,window.top+y}; }
        }
        return best<1e6;
    }
};

bool run(const WNDCLASSW& wc,POINT center,bool bird,int size) {
    double retreat=0, drift=0, minTravel=1e6;
    // New controller for each cardinal trajectory. No momentum from a
    // preceding turn can masquerade as reversing on a straight path.
    for (POINT dir : {POINT{0,-1}, POINT{1,0}, POINT{-1,0}}) {
        Scene s(wc,bird,size);
        if (!s.frame(center)) return false;
        const auto start=s.window;
        RECT atRest{};
        double furthest=0;
        for (int i=1;i<=70+114;++i) {
            const LONG distance=std::lround(std::min(i,70)*2.*s.app.dpiScale);
            if (!s.frame({center.x+distance*dir.x,center.y+distance*dir.y})) return false;
            const double forward=(s.window.left-start.left)*dir.x+(s.window.top-start.top)*dir.y;
            // Measure retreat from the furthest point, not just frame by
            // frame: a series of one-pixel backward steps is still a drift.
            furthest=std::max(furthest,forward);
            retreat=std::max(retreat,furthest-forward);
            if (i==70) minTravel=std::min(minTravel,forward);
            if (i==80) atRest=s.window;
            if (i>80) drift=std::max(drift,s.displacement(atRest));
        }
    }
    Scene s(wc,bird,size);
    for (int i=0;i<8;++i) if (!s.frame(center)) return false;
    POINT body{};
    if (!s.bodyPoint(body)) return false;
    const auto before=s.window;
    double jitterDrift=0, wheelDrift=0, wheelSeen=0;
    constexpr POINT offsets[]={{0,0},{1,0},{0,-1},{-1,0},{0,1},{0,0},{0,0}};
    for (int i=0;i<28;++i) {
        const POINT d=offsets[i/4];
        if (!s.frame({body.x+d.x,body.y+d.y})) return false;
        jitterDrift=std::max(jitterDrift,s.displacement(before));
    }
    const auto preWheel=s.window;
    for (int i=0;i<32;++i) {
        if (!s.frame(body,i==0 || i==8 ? 120 : i==16 ? -120 : 0)) return false;
        wheelSeen=std::max(wheelSeen,s.app.ctrl->update(0,s.time).wheel.active);
        wheelDrift=std::max(wheelDrift,s.displacement(preWheel));
    }
    const bool ok=retreat<=2 && drift<=2 && jitterDrift<=2 && wheelDrift<=2 &&
                  minTravel>3 && wheelSeen>.01;
    std::printf("%s %s size=%d travelMin=%.1f backward=%.1f stopped=%.1f jitter=%.1f "
                "wheel=%.1f wheelActivity=%.2f\n",ok?"PASS":"FAIL",bird?"budgie":"calico",
                size,minTravel,retreat,drift,jitterDrift,wheelDrift,wheelSeen);
    return ok;
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpfnWndProc=spriteWndProc;
    wc.lpszClassName=L"CatCursorInvisibleDriftTest";
    if (!RegisterClassW(&wc)) return 2;
    const POINT center{GetSystemMetrics(SM_CXSCREEN)/2,GetSystemMetrics(SM_CYSCREEN)/2};
    int failed=0;
    for (bool bird:{false,true}) for (int size:{38,78}) failed+=!run(wc,center,bird,size);
    std::printf("drift frames=%d failed=%d\n",presents,failed);
    return failed?1:0;
}
