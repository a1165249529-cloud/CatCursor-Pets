#pragma once

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// All rectangles here are physical, inclusive pixel bounds. The controller's
// actual pointer, gesture history, and virtual-desktop origin never move.
class PointerClearance {
    HCURSOR shape=nullptr;
    RECT ink{};
    struct Axis { double position=0,velocity=0,goal=0; };
    Axis dx,dy;
    double blockedFor=0,clearFor=0;
    bool ready=false;
    struct Span {int first,last;};
    std::vector<Span> rows;

    // Detect both coloured and XOR cursors. A hardware cursor's bitmap can
    // contain considerable transparent padding, and the hotspot need not be
    // at its upper-left corner. Re-measure only when the cursor changes.
    static RECT measure(HCURSOR cursor) {
        ICONINFO info{};
        if(!GetIconInfo(cursor,&info)) return {};
        BITMAP map{};
        GetObjectW(info.hbmColor?info.hbmColor:info.hbmMask,sizeof(map),&map);
        const int w=map.bmWidth, h=map.bmHeight/(info.hbmColor?1:2);
        if(info.hbmColor) DeleteObject(info.hbmColor);
        if(info.hbmMask) DeleteObject(info.hbmMask);
        const int x=int(info.xHotspot),y=int(info.yHotspot);
        if(w<1 || h<1 || w>512 || h>512) return {};
        RECT box{-x,-y,w-x-1,h-y-1};
        BITMAPINFO bi{};
        bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-2*h,1,32,BI_RGB};
        void* bits=nullptr;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc) return box;
        HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
        if(bmp && bits) {
            const auto saved=SelectObject(dc,bmp);
            auto* px=static_cast<uint32_t*>(bits);
            std::fill_n(px,w*h,0u);
            std::fill_n(px+w*h,w*h,0x00ffffffu);
            if(DrawIconEx(dc,0,0,cursor,w,h,0,nullptr,DI_NORMAL) &&
               DrawIconEx(dc,0,h,cursor,w,h,0,nullptr,DI_NORMAL)) {
                GdiFlush();
                box={0,0,0,0};
                for(int i=0;i<w*h;++i) if((px[i]&0xffffffu) || (px[i+w*h]&0xffffffu)!=0xffffffu) {
                    const LONG dx=i%w-x,dy=i/w-y;
                    box.left=std::min(box.left,dx); box.right=std::max(box.right,dx);
                    box.top=std::min(box.top,dy); box.bottom=std::max(box.bottom,dy);
                }
            }
            SelectObject(dc,saved);
        }
        if(bmp) DeleteObject(bmp);
        DeleteDC(dc);
        return box;
    }

public:
    void reset() {
        dx={};dy={};blockedFor=clearFor=0;
        ready=false;shape=nullptr;ink={};
    }

    POINT place(const uint32_t* pixels,int w,int h,POINT base,POINT pointer,RECT desktop,
                double dpi,double scale,double dt,bool hold,double feeding,bool synthetic) {
        CURSORINFO ci{sizeof(CURSORINFO)};
        if(!synthetic && GetCursorInfo(&ci)) {
            pointer=ci.ptScreenPos;
            if(ci.hCursor!=shape) {
                shape=ci.hCursor;
                ink=shape ? measure(shape) : RECT{};
            }
        }
        // Cover the ordinary arrow and every wand bend, even on the first
        // frame before Windows swaps cursors. Also reserve the click point.
        const double unit=std::max(dpi,GetSystemMetrics(SM_CXCURSOR)/32.);
        const LONG gap=std::max(2L,std::lround(3*dpi));
        const RECT cursor{pointer.x+std::min(ink.left,-LONG(std::ceil(2*unit)))-gap,
                          pointer.y+std::min(ink.top,-LONG(std::ceil(2*unit)))-gap,
                          pointer.x+std::max(ink.right,LONG(std::ceil(14*unit)))+gap,
                          pointer.y+std::max(ink.bottom,LONG(std::ceil(21*unit)))+gap};
        // Ignore the moving soft shadow and transparent edge pixels.
        int left=w,right=-1,top=h,bottom=-1;
        rows.resize(h);
        for(int y=0;y<h;++y) {
            const auto* row=pixels+y*w;
            int a=0,b=w-1;
            while(a<w && (row[a]>>24)<=45) ++a;
            if(a==w) { rows[y]={w,-1}; continue; }
            while(b>=a && (row[b]>>24)<=45) --b;
            rows[y]={a,b};
            top=std::min(top,y);bottom=y;
            left=std::min(left,a);right=std::max(right,b);
        }
        if(bottom<top) return base;
        // Restrict against the outside desktop, never against a monitor seam.
        const LONG minX=desktop.left-left, maxX=std::max(minX,desktop.right-1-right);
        const LONG minY=desktop.top-top, maxY=std::max(minY,desktop.bottom-1-bottom);
        base.x=std::clamp(base.x,minX,maxX);
        base.y=std::clamp(base.y,minY,maxY);
        const auto solve=[&](double tx,double ty) {
            const LONG x=std::clamp(std::lround(tx),minX,maxX);
            const LONG y=std::clamp(std::lround(ty),minY,maxY);
            POINT best{x,y};
            double cost=1e30;
            auto scan=[&](LONG py) {
                if(py<minY || py>maxY) return;
                int a=w,b=-1;
                for(int j=std::max<LONG>(top,cursor.top-py);j<=std::min<LONG>(bottom,cursor.bottom-py);++j) {
                    a=std::min(a,rows[j].first);
                    b=std::max(b,rows[j].last);
                }
                auto tryX=[&](LONG px) {
                    if(px<minX || px>maxX)return;
                    const double d=(px-tx)*(px-tx)+(py-ty)*(py-ty);
                    if(d<cost) {cost=d;best={px,py};}
                };
                if(a>b || x+b<cursor.left || x+a>cursor.right)tryX(x);
                else {tryX(cursor.left-1-b);tryX(cursor.right+1-a);}
            };
            scan(y);
            // The nearest valid horizontal interval for every overlapping
            // scanline band gives an exact minimum without per-pixel shifts.
            for(int d=1;d<=h+cursor.bottom-cursor.top+1 && (d-.5)*(d-.5)<=cost;++d) {
                scan(y-d);scan(y+d);
            }
            return best;
        };
        auto covers=[&](LONG x,LONG y) {
            for(int j=std::max<LONG>(top,cursor.top-y);j<=std::min<LONG>(bottom,cursor.bottom-y);++j)
                if(rows[j].first<=rows[j].last && x+rows[j].first<=cursor.right &&
                    x+rows[j].last>=cursor.left) return true;
            return false;
        };
        const LONG x=std::clamp(base.x+std::lround(dx.position),minX,maxX);
        const LONG y=std::clamp(base.y+std::lround(dy.position),minY,maxY);
        const bool blocked=covers(x,y),baseBlocked=covers(base.x,base.y);
        blockedFor=blocked ? blockedFor+dt : 0.;
        clearFor=baseBlocked ? 0. : clearFor+dt;
        // A brief crossing (including a wingbeat) is harmless. Resolve a
        // persistent obstruction at the closest edge, keeping the current
        // side if it's still practical. The solver supplies a target only.
        if(!ready || blockedFor>=.070) {
            const auto goal=solve(base.x+dx.position*.38,base.y+dy.position*.38);
            dx.goal=goal.x-base.x;dy.goal=goal.y-base.y;
            if(!ready) { dx.position=dx.goal;dy.position=dy.goal;ready=true; }
        } else if(hold && !blocked) {
            dx.goal=dx.position;dy.goal=dy.position;dx.velocity=dy.velocity=0.;
        } else if(!hold && clearFor>.09) {
            dx.goal=dy.goal=0.;
        }
        // Critically damp the *extra* offset, never the pointer or the
        // original chase. Limit vector speed in physical pixels per second.
        const double omega=25.,decay=std::exp(-omega*dt);
        auto advance=[&](Axis& a) {
            const double error=a.position-a.goal;
            const double accel=(a.velocity+omega*error)*dt;
            a.velocity=(a.velocity-omega*accel)*decay;
            return (error+accel)*decay-error;
        };
        const double sx=advance(dx),sy=advance(dy);
        const double limit=(105.*dpi+80.*scale)*dt;
        const double fraction=std::min(1.,limit/std::max(.001,std::hypot(sx,sy)));
        auto integrate=[&](Axis& a,double step) {
            a.velocity*=fraction;
            a.position+=step*fraction;
            // Match the fixed drop while it is clear. If the pointer comes
            // back during a meal, the seed and bird move as a pair.
            if(feeding>0 && !baseBlocked) {
                a.goal=0.; a.velocity=0.;
                a.position*=1.-feeding;
            }
        };
        integrate(dx,sx);integrate(dy,sy);
        // Crossing the pointer is allowed in transit. Only desktop edges
        // constrain the final position, so a turn never forces a side swap.
        return {std::clamp(base.x+std::lround(dx.position),minX,maxX),
                std::clamp(base.y+std::lround(dy.position),minY,maxY)};
    }
};
