// Build like upwardcheck.cpp. The App receives only synthetic pointer samples.
// Keep the real window placement while making each presentation invisible.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int presented=0;
static BOOL invisiblePresent(HWND h,HDC dst,POINT* pos,SIZE* sz,HDC src,
                             POINT* origin,COLORREF key,BLENDFUNCTION* blend,DWORD flags) {
    auto invisible=*blend;
    invisible.SourceConstantAlpha=0;
    const BOOL ok=UpdateLayeredWindow(h,dst,pos,sz,src,origin,key,&invisible,flags);
    if (ok && blend->SourceConstantAlpha) ++presented;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
constexpr int hz=60;
struct Path { const char* name; int vx, vy, frames; };
constexpr Path paths[]={{"up",0,-85,144},{"fast-up",0,-330,96},{"across",140,0,126}};

struct Anchor { double x=0,y=0,yaw=0; };
struct Travel {
    Anchor previous{};
    struct Motion { double forward=0,side=0; };
    Motion history[hz/5]{};
    double forward=0, side=0, total=0, best=0, retreat=0, slide=0;
    double worstProgress=1e6, peakStep=0;
    int tick=0;

    void observe(Anchor pos,double dpi) {
        const double dx=(pos.x-previous.x)/dpi, dy=(pos.y-previous.y)/dpi;
        const double dz=dy/cat::CatRig::SE;
        // Use the midpoint of the wrapped turn, including on a reversal.
        const double q=previous.yaw+.5*cat::CatPose::wrap(pos.yaw-previous.yaw);
        previous=pos;
        const Motion d{dx*std::sin(q)+dz*std::cos(q), dx*std::cos(q)-dz*std::sin(q)};
        // A single rounded vertical pixel already spans >2 ground units.
        // Measure accumulated backward travel from the last high-water mark
        // and sustained lateral travel over 200 ms, not per-pixel signs.
        total+=d.forward;
        best=std::max(best,total);
        retreat=std::max(retreat,best-total);
        auto& old=history[tick++%std::size(history)];
        forward+=d.forward-old.forward;
        side+=d.side-old.side;
        old=d;
        slide=std::max(slide,std::abs(side)-.50*std::max(0.,forward));
        peakStep=std::max(peakStep,std::hypot(dx,dy));
    }
};

bool run(const WNDCLASSW& wc, RECT area, bool bird, int size, Path path) {
    App app;
    app.selfTest=true;
    app.hInst=wc.hInstance;
    app.cursorStyle=cat::CursorStyle::SystemNative;
    app.sizeVal=size;
    app.parrot=bird;
    app.coat=cat::CatCoat::Calico;
    app.birdKind=cat::BirdKind::Budgie;
    if (!app.catWin.create(wc.hInstance,wc.lpszClassName) ||
        !app.propWin.create(wc.hInstance,wc.lpszClassName)) return false;
    const auto box=spriteBoxForSize(size);
    const double cx=.5*(area.left+area.right), cy=.5*(area.top+area.bottom);
    const int n=path.frames;
    const double speed=std::hypot(path.vx,path.vy);
    Travel tr;
    Anchor steady{};
    // Three legs, with immediate turnarounds. Keep the history intact across
    // each turn so reverse motion at the seam cannot hide between reports.
    for (int i=0;i<=3*n;++i) {
        const int leg=std::min(2,i/n);
        const int sign=leg==1 ? -1 : 1;
        const double seconds=(i-leg*n-.5*n)*sign/hz;
        const POINT pt{std::lround(cx+seconds*path.vx),std::lround(cy+seconds*path.vy)};
        const double now=150000.+1000.*i/hz;
        const int before=presented;
        app.pollPointer(pt,now);
        app.renderFrame(now);
        RECT r{};
        if (!app.ctrl || before==presented || !app.catWin.visible() ||
            !GetWindowRect(app.catWin.hwnd(),&r)) return false;
        const auto& p=app.ctrl->update(0,now);
        const Anchor pos{r.left+box.anchorX*app.dpiScale,
                         r.top+box.anchorY*app.dpiScale,p.heading};
        if (!std::isfinite(pos.x+pos.y+pos.yaw)) return false;
        if (i) tr.observe(pos,app.dpiScale);
        else tr.previous=pos;
        // Allow time to turn first, then require useful progress toward the
        // current target over the final second of every leg.
        if ((i+hz)%n==0) steady=pos;
        if (i && i%n==0) {
            const int completed=i/n-1;
            const double along=(pos.x-steady.x)*path.vx+(pos.y-steady.y)*path.vy;
            tr.worstProgress=std::min(tr.worstProgress,(completed==1?-along:along)/(speed*speed));
        }
    }
    const bool ok=tr.retreat<14 && tr.slide<14 && tr.worstProgress>.25 && tr.peakStep<28;
    std::printf("%s %s %d%% %s back=%.2f sideExcess=%.2f minFollow=%.2f maxStep=%.2f\n",
                ok?"PASS":"FAIL",bird?"budgie":"calico",size,path.name,
                tr.retreat,tr.slide,tr.worstProgress,tr.peakStep);
    return ok;
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpfnWndProc=spriteWndProc;
    wc.lpszClassName=L"CatCursorInvisibleTravelTest";
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    if (!RegisterClassW(&wc) ||
        !GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&mi)) return 2;
    int failed=0;
    for (bool bird:{false,true}) for (int size:{38,78}) for (auto path:paths)
        failed+=!run(wc,mi.rcMonitor,bird,size,path);
    std::printf("travel frames=%d failed=%d\n",presented,failed);
    return failed?1:0;
}
