// Same console build as clearancecheck.cpp. The real layered window receives
// zero opacity. The test never moves, hooks or replaces the desktop cursor.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static HWND petWindow=nullptr;
static int presents=0;
static BOOL invisiblePresent(HWND h,HDC dst,POINT* pos,SIZE* sz,HDC src,
                             POINT* origin,COLORREF key,BLENDFUNCTION* blend,DWORD flags) {
    auto invisible=*blend;
    invisible.SourceConstantAlpha=0;
    const BOOL ok=UpdateLayeredWindow(h,dst,pos,sz,src,origin,key,&invisible,flags);
    if (ok && h==petWindow && blend->SourceConstantAlpha) ++presents;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
constexpr int hz=60, moving=78, stopped=42;
struct Path { const char* name; int vx, vy; };
constexpr Path paths[]={{"one-pixel",0,-12},{"slow",0,-85},{"fast",0,-330},
                        {"up-left",-75,-105},{"up-right",75,-105}};
struct Stats {
    double movingBody=1e6, movingFoot=1e6, stillBody=1e6, stillFoot=1e6;
    double pauseJump=0, maxGap=0;
    int samples=0;
    void include(const Stats& s) {
        movingBody=std::min(movingBody,s.movingBody);
        movingFoot=std::min(movingFoot,s.movingFoot);
        stillBody=std::min(stillBody,s.stillBody);
        stillFoot=std::min(stillFoot,s.stillFoot);
        pauseJump=std::max(pauseJump,s.pauseJump);
        maxGap=std::max(maxGap,s.maxGap);
        samples+=s.samples;
    }
    bool pass() const {
        // Wing tips and ears can cross the hot spot. Check where the pet
        // actually follows, without requiring a permanently clear rectangle.
        return samples==moving-hz+1+stopped && movingBody>0 && movingFoot>0 &&
               stillBody>0 && stillFoot>0 && pauseJump<15 && maxGap<210;
    }
    void print() const {
        std::printf(" minimumY(body,anchor) moving=(%.1f,%.1f) paused=(%.1f,%.1f)"
                    " pauseJump=%.1f maxGap=%.1f samples=%d\n",
                    movingBody,movingFoot,stillBody,stillFoot,pauseJump,maxGap,samples);
    }
};

Stats run(const WNDCLASSW& wc,const RECT& area,int pet,int size,Path path) {
    Stats stats;
    App app;
    app.selfTest=true;
    app.hInst=wc.hInstance;
    app.cursorStyle=cat::CursorStyle::SystemNative;
    app.parrot=pet>=0;
    if (app.parrot) app.birdKind=birds[pet].kind;
    app.sizeVal=size;
    if (!app.catWin.create(wc.hInstance,wc.lpszClassName) ||
        !app.propWin.create(wc.hInstance,wc.lpszClassName)) return stats;
    petWindow=app.catWin.hwnd();
    const auto box=spriteBoxForSize(size);
    const double cx=.5*(area.left+area.right), cy=.5*(area.top+area.bottom);
    RECT previous{};
    for (int i=0;i<=moving+stopped;++i) {
        const double seconds=(std::min(i,moving)-.5*moving)/hz;
        const POINT pt{std::lround(cx+seconds*path.vx),std::lround(cy+seconds*path.vy)};
        const double now=135000.+1000.*i/hz;
        const int before=presents;
        app.pollPointer(pt,now);
        app.renderFrame(now);
        const auto& layer=app.catWin;
        RECT r{};
        if (presents==before || !layer.visible() || !layer.bits() ||
            !GetWindowRect(layer.hwnd(),&r) || r.right-r.left!=layer.width() ||
            r.bottom-r.top!=layer.height()) return stats;
        if (i<hz) continue;

        // The presented window position includes all visual corrections.
        // Measure the alpha-weighted centre of the sticker itself, excluding
        // the black shadow, faint edge coverage and off-display pixels.
        double mass=0, mx=0, my=0;
        for (int y=0;y<layer.height();++y) {
            const int sy=r.top+y;
            if (sy<area.top || sy>=area.bottom) continue;
            const auto* row=layer.bits()+y*layer.width();
            for (int x=0;x<layer.width();++x) {
                const uint32_t pixel=row[x];
                const int alpha=pixel>>24;
                if (alpha<=45 || !(pixel&0xffffffu)) continue;
                const int sx=r.left+x;
                if (sx<area.left || sx>=area.right) continue;
                mass+=alpha;
                mx+=(sx+.5-pt.x)*alpha;
                my+=(sy+.5-pt.y)*alpha;
            }
        }
        if (mass<20*255) return stats;
        ++stats.samples;
        const double dpi=app.dpiScale;
        const double body=my/mass/dpi;
        const double foot=(r.top-pt.y)/dpi+box.anchorY;
        stats.maxGap=std::max(stats.maxGap,std::hypot(mx,my)/mass/dpi);
        if (i<=moving) {
            stats.movingBody=std::min(stats.movingBody,body);
            stats.movingFoot=std::min(stats.movingFoot,foot);
        } else {
            stats.stillBody=std::min(stats.stillBody,body);
            stats.stillFoot=std::min(stats.stillFoot,foot);
            // Include the first stationary frame to catch an immediate snap
            // back to the old chase position even when both anchors are below.
            const double step=std::hypot(r.left-previous.left,r.top-previous.top)/dpi;
            stats.pauseJump=std::max(stats.pauseJump,step);
        }
        previous=r;
    }
    return stats;
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc=spriteWndProc;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"CatCursorInvisibleUpwardTest";
    MONITORINFO primary{};
    primary.cbSize=sizeof(primary);
    if (!RegisterClassW(&wc) ||
        !GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&primary)) return 2;
    int total=0, failed=0;
    for (int pet=-1;pet<int(std::size(birds));++pet) {
        const char* name=pet<0?"cat":birds[pet].key;
        Stats summary;
        for (int size:{38,55,78,116}) for (auto path:paths) {
            const auto s=run(wc,primary.rcMonitor,pet,size,path);
            petWindow=nullptr;
            ++total;
            summary.include(s);
            if (!s.pass()) {
                ++failed;
                std::printf("FAIL %s size=%d path=%s",name,size,path.name);
                s.print();
            }
        }
        std::printf("%s (DIP)",name);
        summary.print();
    }
    std::printf("upward cases=%d failed=%d frames=%d\n",total,failed,presents);
    return failed?1:0;
}
