// Console-only App regression, compile as crosscheck.cpp. The real layered
// windows are fully transparent. No mouse injection, hooks, tray or settings.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int failedPresents=0, presents=0;
static HWND petWindow=nullptr;
static BOOL invisiblePresent(HWND h, HDC dst, POINT* p, SIZE* sz, HDC src,
                             POINT* sp, COLORREF key, BLENDFUNCTION* bf, DWORD flags) {
    auto invisible=*bf;
    invisible.SourceConstantAlpha=0;
    const BOOL ok=UpdateLayeredWindow(h,dst,p,sz,src,sp,key,&invisible,flags);
    // The millet layer reaches alpha zero before being retired. Only the
    // pet itself must remain visible and update on every sampled frame.
    if(h==petWindow) ++presents;
    if(!ok || (h==petWindow && !bf->SourceConstantAlpha)) ++failedPresents;
    return ok;
}
#define UpdateLayeredWindow invisiblePresent
#include "main.cpp"
#undef UpdateLayeredWindow

namespace {
std::vector<RECT> screens;
BOOL CALLBACK addScreen(HMONITOR, HDC, LPRECT r, LPARAM) {
    screens.push_back(*r);
    return TRUE;
}
bool onScreen(int x,int y) {
    for (const auto& m:screens)
        if (x>=m.left && x<m.right && y>=m.top && y<m.bottom) return true;
    return false;
}

// Rasterise all 45 wand templates. The original hotspot is rounded in
// physical pixels. Do not call LaserCursor::apply or set any system cursor.
RECT wandBounds(int side) {
    using Wand=cat::LaserCursor;
    const double d=side/32.;
    const LONG hx=std::lround(Wand::HOT_X*d), hy=std::lround(Wand::HOT_Y*d);
    RECT bounds{side,side,-side,-side}; // inclusive, relative to hotspot
    cat::Canvas2D tile;
    tile.resize(side,side);
    for (int j=-Wand::QY_HALF;j<=Wand::QY_HALF;++j)
        for (int i=-Wand::QX_HALF;i<=Wand::QX_HALF;++i) {
            tile.resetState();
            tile.clear();
            Wand::drawCatnipWand(tile,0,0,d,double(i)/Wand::QX_HALF,double(j)/Wand::QY_HALF);
            for (LONG y=0;y<side;++y) for (LONG x=0;x<side;++x) {
                if ((tile.pixels()[y*side+x]>>24)<=45) continue;
                bounds.left=std::min(bounds.left,x-hx);
                bounds.top=std::min(bounds.top,y-hy);
                bounds.right=std::max(bounds.right,x-hx);
                bounds.bottom=std::max(bounds.bottom,y-hy);
            }
        }
    std::printf("wand side=%dpx relative bounds=[%ld,%ld]..[%ld,%ld]\n",side,
                bounds.left,bounds.top,bounds.right,bounds.bottom);
    return bounds;
}

struct Report {
    int frames=0, overlap=0, worst=0, missing=0, distant=0, invalid=0;
    int returning=0, sitting=0;
    double maxGap=0,run=0,maxRun=0,settledRun=0,peakSpeed=0;
    int parkedHits=0, parkSamples=0;
    double maxPlacementError=0;
    double lastOffsetX=0,lastOffsetY=0;
    POINT lastPt{};
    double still=0;
    const char* worstStage="";
    bool previous=false;
    void newPath() {run=still=0;lastPt={};previous=false;}
    bool pass() const {
        // The user can deliberately park the pointer on the pet. Record
        // crossing durations, but only require clearance after walking home.
        // A detached display offset is now a failure even for a single frame.
        return frames>0 && parkSamples>0 && !parkedHits && maxPlacementError<=.01 &&
               peakSpeed<=.01 &&
               !missing && !distant && !invalid && returning && sitting;
    }
    void inspect(App& app, POINT pt, RECT wand, const char* stage, int before,double ms) {
        ++frames;
        const auto& layer=app.catWin;
        RECT win{};
        if (presents==before || !layer.visible() || !layer.bits() ||
            !GetWindowRect(layer.hwnd(),&win) || win.right-win.left!=layer.width() ||
            win.bottom-win.top!=layer.height() || !app.ctrl) {
            ++invalid;
            return;
        }
        const auto& state=app.ctrl->update(0,app.lastTickMs);
        returning+=state.returning;
        sitting+=std::strcmp(state.state,"sit")==0;
        const double dpi=app.dpiScale;
        const bool native=app.cursorStyle==cat::CursorStyle::SystemNative;
        const LONG pad=LONG(std::ceil(2*dpi));
        // Relative, inclusive pixel extents. Test the standard arrow on
        // native paths and the full envelope of all bends on wand paths.
        const RECT cursor=native ? RECT{-pad,-pad,LONG(std::ceil(14*dpi)),LONG(std::ceil(21*dpi))} : wand;
        int visible=0, total=0, hits=0;
        double sumX=0, sumY=0;
        for (int y=0;y<layer.height();++y) {
            const auto* row=layer.bits()+y*layer.width();
            for (int x=0;x<layer.width();++x) {
                const uint32_t px=row[x];
                if ((px>>24)<=45 || !(px&0xffffffu)) continue;
                ++total;
                const int sx=win.left+x, sy=win.top+y;
                if (!onScreen(sx,sy)) continue;
                ++visible;
                const int dx=sx-pt.x, dy=sy-pt.y;
                sumX+=dx; sumY+=dy;
                if (dx>=cursor.left && dx<=cursor.right &&
                    dy>=cursor.top && dy<=cursor.bottom) ++hits;
            }
        }
        const double gap=visible ? std::hypot(sumX,sumY)/visible/dpi : 0;
        const bool lost=visible<20 || visible*10<total;
        const bool tooFar=gap>205;
        run=hits ? run+ms : 0;
        if(run>maxRun) {maxRun=run;worstStage=stage;}
        // During a meal the controller intentionally ignores mouse motion.
        // Measure a pause from the physical test path itself.
        still=(lastPt.x==pt.x && lastPt.y==pt.y) ? still+ms : 0.;
        lastPt=pt;
        if(still>=500 && hits && !state.returning)
            settledRun=std::max(settledRun,run);
        if(still>=4500 && !state.returning && std::strcmp(state.state,"sit")==0) {
            ++parkSamples;
            if(hits) ++parkedHits;
        }
        // Check the submitted anchor against the actual path, excluding
        // desktop clamping and the separate beak-to-seed animation.
        const auto box=spriteBoxForSize(app.sizeVal);
        const auto base=app.desktop.windowOrigin(state.x,state.y,box.anchorX,box.anchorY,dpi);
        const double x=(win.left-base.x)/dpi,y=(win.top-base.y)/dpi;
        const bool freeMove=pt.x>areaLeft+200 && pt.x<areaRight-200 &&
                            pt.y>areaTop+200 && pt.y<areaBottom-200 && !app.millet.active;
        if(freeMove)maxPlacementError=std::max(maxPlacementError,std::hypot(x,y));
        if(previous && freeMove)
            peakSpeed=std::max(peakSpeed,std::max(0.,std::hypot(x-lastOffsetX,y-lastOffsetY)-1.5)*1000./ms);
        lastOffsetX=x;lastOffsetY=y;previous=freeMove;
        if ((lost && !missing) || (tooFar && !distant))
            std::printf("  frame=%d stage=%s cursor=%ld,%ld layer=%ld,%ld state=%s "
                        "overlap=%d visible=%d/%d gap=%.1f\n",
                        frames,stage,pt.x,pt.y,win.left,win.top,state.state,hits,visible,total,gap);
        overlap+=hits>0; worst=std::max(worst,hits);
        missing+=lost; distant+=tooFar; maxGap=std::max(maxGap,gap);
    }
    LONG areaLeft=0,areaTop=0,areaRight=0,areaBottom=0;
};

void path(const WNDCLASSW& wc, int pet, int size, const RECT& area, int corner,
          RECT wand, Report& report) {
    App app;
    report.newPath();
    report.areaLeft=area.left;report.areaTop=area.top;report.areaRight=area.right;report.areaBottom=area.bottom;
    app.selfTest=true;
    app.hInst=wc.hInstance;
    app.sizeVal=size;
    app.parrot=pet>=0;
    if (app.parrot) app.birdKind=birds[pet].kind;
    const bool primary=area.left==0 && area.top==0;
    app.cursorStyle=primary ? cat::CursorStyle::SystemNative : cat::CursorStyle::CatnipWand;
    if (!app.catWin.create(wc.hInstance,wc.lpszClassName) ||
        !app.propWin.create(wc.hInstance,wc.lpszClassName)) { ++report.invalid; return; }
    petWindow=app.catWin.hwnd();
    double t=145000.;
    auto frame=[&](POINT pt, const char* label, double ms=32.) {
        t+=ms;
        const int before=presents;
        app.pollPointer(pt,t);
        app.renderFrame(t);
        report.inspect(app,pt,wand,label,before,ms);
    };
    const LONG cx=(area.left+area.right)/2, cy=(area.top+area.bottom)/2;
    const int stride=std::max(1L,std::min({12L,(area.right-area.left)/48,(area.bottom-area.top)/48}));
    if (corner>=0) {
        // Fresh controller for each approach. Never simulate an artificial
        // jump between distant corners or through desktop gaps.
        const LONG dx=corner&1 ? -1 : 1, dy=corner&2 ? -1 : 1;
        const LONG x=dx>0 ? area.left : area.right-1;
        const LONG y=dy>0 ? area.top : area.bottom-1;
        for (int i=8;i>=0;--i) frame({x+dx*i*stride,y+dy*i*stride},"corner");
        for (int i=0;i<14;++i) frame({x,y},"corner-stop",50);
        for (int i=1;i<=5;++i) frame({x+dx*i*stride,y},"edge");
        return;
    }
    POINT p{cx,cy};
    frame(p,"start");
    auto line=[&](int dx,int dy,int steps,const char* label) {
        for (int i=0;i<steps;++i) { p.x+=dx; p.y+=dy; frame(p,label); }
    };
    line(0,-2,16,"slow-up");
    line(0,-stride,12,"up");
    line(0,stride,12,"down");
    line(-stride,-stride,10,"up-left");
    line(stride,stride,10,"down-right");
    line(stride,-stride,10,"up-right");
    line(-stride,stride,10,"down-left");
    line(-stride,0,11,"left");
    line(stride,0,19,"reverse-right");
    for (int i=0;i<119;++i) frame(p,"stop-return-sit",50);
    // The controller tracks the seed while the real pointer can move on.
    // Also check sprites during vertical drag and when the arrow reappears.
    app.dragging=true;
    app.beginDrag(app.desktop.x(p.x),app.desktop.y(p.y));
    line(0,-3,14,"drag-up");
    line(-3,3,14,"drag-reverse");
    app.releaseDragFromInput(p,t);
    for(int i=0;i<39;++i) {
        if(i>=10 && i<16) {p.x+=3; p.y-=4;}
        frame(p,"release");
    }
    for(int i=0;i<15;++i) {
        if(i%4==0) app.ctrl->scroll(0.,i<8?-120.:120.,t);
        frame(p,"wheel");
    }
    // Wake and move straight up to the actual top edge of the monitor.
    p.x=std::clamp(p.x,area.left,area.right-1);
    const LONG startY=p.y;
    for (int i=1;i<=32;++i) {
        p.y=startY+(area.top-startY)*i/32;
        frame(p,"top-edge");
    }
    for (int i=0;i<18;++i) frame(p,"top-stop",50);
}
} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"CatCursorInvisibleClearanceTest";
    wc.lpfnWndProc=spriteWndProc;
    if (!RegisterClassW(&wc) || !EnumDisplayMonitors(nullptr,nullptr,addScreen,0) ||
        screens.empty()) return 2;
    const auto primary=std::find_if(screens.begin(),screens.end(),
        [](RECT r){return r.left==0 && r.top==0;});
    if (primary==screens.end()) return 2;
    const auto wand=wandBounds(std::max(32,GetSystemMetrics(SM_CXCURSOR)));
    int total=0, failed=0;
    for (int pet=-1;pet<int(std::size(birds));++pet) for (int size:{38,55,78,116}) {
        Report report;
        path(wc,pet,size,*primary,-1,wand,report);
        for (const auto& area:screens)
            for (int corner=0;corner<4;++corner) path(wc,pet,size,area,corner,wand,report);
        total+=report.frames;
        failed+=!report.pass();
        std::printf("  path offset=%.2f parkedHits=%d/%d\n",
                    report.maxPlacementError,report.parkedHits,report.parkSamples);
        std::printf("  time kind=%d size=%d maxMs=%.0f stage=%s settledMs=%.0f peakSpeed=%.1f\n",
                    pet,size,report.maxRun,report.worstStage,report.settledRun,report.peakSpeed);
        std::printf("%s pet=%s size=%d frames=%d overlapFrames=%d worstPixels=%d missing=%d "
                    "distant=%d invalid=%d maxGapDIP=%.1f returning=%d sitting=%d\n",
                    report.pass()?"PASS":"FAIL",pet<0?"cat":birds[pet].key,size,report.frames,
                    report.overlap,report.worst,report.missing,report.distant,report.invalid,
                    report.maxGap,report.returning,report.sitting);
    }
    std::printf("clearance frames=%d failedCases=%d failedPresents=%d\n",total,failed,failedPresents);
    return failed || failedPresents ? 1:0;
}
