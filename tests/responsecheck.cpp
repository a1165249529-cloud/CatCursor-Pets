// Console measurement: replay identical 60 Hz pointer samples on both builds.
// The window is real but invisible. No OS cursor changes or input injection.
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
constexpr int hz=60, leg=132, steady=36, windowFrames=6;
struct Result {
    int first=0, matched=0;
    double trail=0, foot=0, ink=0, drift=0;
};

// Euclidean distance from the click point to actual visible pet pixels.
// Exclude black ground shadow and nearly transparent antialiasing.
double nearest(const LayeredSprite& layer,const RECT& r,POINT pt) {
    double best=1e12;
    for (int y=0;y<layer.height();++y) {
        const auto* row=layer.bits()+y*layer.width();
        const double dy=r.top+y+.5-pt.y;
        for (int x=0;x<layer.width();++x) if ((row[x]>>24)>45 && (row[x]&0xffffffu)) {
            const double dx=r.left+x+.5-pt.x;
            best=std::min(best,dx*dx+dy*dy);
        }
    }
    return std::sqrt(best);
}

bool run(const WNDCLASSW& wc, bool bird,int size,bool vertical,int speed,Result* results) {
    App app;
    app.selfTest=true; app.hInst=wc.hInstance; app.sizeVal=size;
    app.cursorStyle=cat::CursorStyle::SystemNative;
    app.parrot=bird; app.birdKind=cat::BirdKind::Budgie; app.coat=cat::CatCoat::Calico;
    if(!app.catWin.create(app.hInst,wc.lpszClassName) ||
       !app.propWin.create(app.hInst,wc.lpszClassName)) return false;
    const auto box=spriteBoxForSize(size);
    const int count=vertical?1:2;
    const POINT centre{GetSystemMetrics(SM_CXSCREEN)/2,GetSystemMetrics(SM_CYSCREEN)/2};
    double along[leg+1]{};
    double frozenX=0,frozenY=0;
    for(int i=-18;i<=count*leg+42;++i) {
        const int k=i>leg && count==2 ? 1 : 0;
        const int f=std::clamp(i-k*leg,0,leg), dir=k==0?-1:1;
        const LONG delta=dir*(f-leg/2)*speed/hz;
        POINT pt=centre;
        (vertical?pt.y:pt.x)+=delta;
        const double now=154000.+i*1000./hz;
        const int before=presents;
        app.pollPointer(pt,now);
        app.renderFrame(now);
        RECT r{};
        if (presents==before || !app.catWin.visible() || !app.catWin.bits() ||
            !GetWindowRect(app.catWin.hwnd(),&r)) return false;
        const double x=r.left+box.anchorX*app.dpiScale, y=r.top+box.anchorY*app.dpiScale;
        auto& out=results[k];
        if (i>count*leg) {
            if (i==count*leg+15) { frozenX=x; frozenY=y; }
            if (i>count*leg+15) out.drift=std::max(out.drift,std::hypot(x-frozenX,y-frozenY));
            continue;
        }
        along[f]=vertical?y:x;
        if (!f) continue;
        // First 2 px in the new direction, then the first 100 ms window
        // whose average speed reaches 80% of the pointer's. Both from onset.
        if (!out.first && dir*(along[f]-along[0])>=2.) out.first=f;
        if (!out.matched && f>=windowFrames &&
            dir*(along[f]-along[f-windowFrames])>=.8*speed*windowFrames/hz) out.matched=f;
        if (f>leg-steady) {
            out.trail+=dir*((vertical?pt.y:pt.x)-along[f])/steady;
            out.foot+=std::hypot(pt.x-x,pt.y-y)/steady;
            out.ink+=nearest(app.catWin,r,pt)/steady;
        }
        if (f==leg) along[0]=along[leg];
    }
    for (int k=0;k<count;++k) {
        const auto& z=results[k];
        if (!z.first || !z.matched || z.ink>=1e6 || z.drift>2.) return false;
    }
    return true;
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr); wc.lpfnWndProc=spriteWndProc;
    wc.lpszClassName=L"PetInvisibleResponseCheck";
    if (!RegisterClassW(&wc)) return 2;
    int failed=0;
    std::puts("pet,size,path,pxPerSec,startMs,matchMs,trailPx,footGapPx,inkGapPx,driftPx,lagEstimateMs");
    for(bool bird:{false,true}) for(int size:{38,78}) for(bool up:{false,true}) {
        Result data[2][2]{};
        for(int i=0;i<2;++i) failed+=!run(wc,bird,size,up,i?300:120,data[i]);
        for(int k=0;k<(up?1:2);++k) {
            // Two-speed slope removes the fixed stand-off. This is an
            // effective movement lag, not an OS or display latency measure.
            const double lag=1000.*(data[1][k].trail-data[0][k].trail)/(300-120);
            for(int i=0;i<2;++i) {
                const auto& a=data[i][k];
                std::printf("%s,%d,%s,%d,%.1f,%.1f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                    bird?"budgie":"calico",size,up?"up":k?"reverse-right":"left",i?300:120,
                    1000.*a.first/hz,1000.*a.matched/hz,a.trail,a.foot,a.ink,a.drift,lag);
            }
        }
    }
    std::printf("response frames=%d failed=%d\n",presents,failed);
    return failed?1:0;
}
