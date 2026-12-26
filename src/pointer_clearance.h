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
    bool ready=false,havePointer=false,upward=false;
    POINT lastPointer{};
    double distanceX=0,distanceY=0;
    int passSide=0;
    double riseTime=0,fineTravel=0,quiet=0;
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
        ready=havePointer=upward=false;distanceX=distanceY=riseTime=0.;
        fineTravel=quiet=0.;passSide=0;shape=nullptr;ink={};
    }

    POINT place(const uint32_t* pixels,int w,int h,POINT base,POINT pointer,RECT desktop,
                double dpi,double scale,double dt,bool hold,double feeding,bool synthetic,
                double anchorY,double headroom,bool freeFollow,bool goingHome) {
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
        // Direction is a short history of pointer displacement in screen
        // space. A momentary sideways wobble must not reverse the chase.
        const bool wasUp=upward;
        const double moveX=pointer.x-lastPointer.x,moveY=pointer.y-lastPointer.y;
        if(havePointer && freeFollow) {
            const double decay=std::exp(-dt/.083);
            distanceX=distanceX*decay+moveX;
            distanceY=distanceY*decay+moveY;
            if(-distanceY>std::max(2.5*dpi,.43*std::abs(distanceX))) upward=true;
            if(distanceY>2.*dpi || moveY>3*dpi ||
               std::abs(distanceX)>std::max(5.*dpi,-distanceY*3.5)) upward=false;
            if(-moveY>std::max(3.*dpi,.5*std::abs(moveX))) upward=true;
            // Very slow motion arrives as isolated single-pixel messages.
            // Accumulate net movement so alternating +/-1 jitter cancels.
            quiet=(moveX==0. && moveY==0.) ? quiet+dt : 0.;
            if(quiet>.28 || std::abs(moveX)>dpi || std::abs(moveY)>dpi) fineTravel=0.;
            else {
                fineTravel+=moveY;
                if(std::abs(fineTravel)>=3*dpi) {
                    if(std::abs(distanceX)<3*dpi) upward=fineTravel<0;
                    fineTravel=0.;
                }
            }
        } else { distanceX=distanceY=fineTravel=quiet=0.;upward=false; }
        riseTime=upward ? riseTime+dt : 0.;
        havePointer=true; lastPointer=pointer;
        // The previous silhouette is available before posing this frame.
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
        if(bottom<top) {
            // New surface, no previous silhouette yet.
            left=std::max(0,int(w*.5-40*scale)); right=w-1-left;
            top=std::max(0,int(anchorY-headroom)); bottom=std::min(h-1,int(anchorY+14*scale));
            for(int j=top;j<=bottom;++j)rows[j]={left,right};
        }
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
        // The root is at the feet. Its original ground-plane following
        // distance projects to only 16 model pixels vertically. Reserve the
        // full head height below an upward-moving pointer instead.
        const double foot=base.y+anchorY;
        const double below=cursor.bottom+headroom;
        const bool room=below<=maxY+anchorY;
        const double center=base.x+w*.5;
        if(wasUp!=upward)
            passSide=center+dx.position>pointer.x+7*dpi?1:-1;
        if(wasUp!=upward && std::abs(moveX)>3*dpi)
            passSide=moveX>0?-1:1;
        if(pointer.x-desktop.left<85*scale+12*dpi)passSide=1;
        if(desktop.right-pointer.x<85*scale+24*dpi)passSide=-1;
        // While the pointer passes the feet, take a short diagonal step
        // around it. Let the pointer build most of the trailing distance.
        const double roomAtSide=(38.+12.*std::clamp(std::abs(distanceX)/(20.*dpi),0.,1.))*scale;
        const double lane=passSide==1 ? cursor.right+roomAtSide : cursor.left-roomAtSide;
        const double detour=lane-center;
        const double progress=std::clamp((below-foot-dy.position)/(24.*scale+4.*dpi),0.,1.);
        // On a return from the far side, let the planned ground path cross
        // first. Pulling straight towards the final perch cuts the corner.
        const bool besidePath=goingHome && (dy.position>25.*scale || center>pointer.x+7.*scale);
        if(!ready || besidePath) {
            // Start and return alongside the cursor. Approach on foot
            // after the pause, without snapping back into the old pose.
            const double beside=desktop.right-cursor.right>90*scale ?
                                cursor.right+42.*scale : cursor.left-42.*scale;
            const auto goal=solve(base.x+beside-center,base.y+pointer.y+.39*headroom-foot);
            dx.goal=goal.x-base.x;dy.goal=goal.y-base.y;
            if(!ready) {dx.position=dx.goal;dy.position=dy.goal;}
            ready=true;
        } else if(hold && !blocked && (!upward || y+anchorY>pointer.y+.55*headroom)) {
            dx.goal=dx.position;dy.goal=dy.position;dx.velocity=dy.velocity=0.;
        } else if(upward && room) {
            dx.goal=detour*progress;
            dy.goal=below-foot;
        } else if(passSide && dy.position>9*dpi && !feeding && freeFollow) {
            dx.goal=detour*std::clamp((foot+dy.position-cursor.top)/(35.*scale),0.,1.);
            dy.goal=-10.*scale-5*dpi;
        } else if(blockedFor>=((hold || feeding>0.)?.031:.070)) {
            const auto goal=solve(base.x+dx.position*.38,base.y+dy.position*.38);
            dx.goal=goal.x-base.x;dy.goal=goal.y-base.y;
        } else if(!hold && clearFor>.09) {
            dx.goal=dy.goal=0.;
        }
        if(!upward && dy.position<=9*dpi)passSide=0;
        // Critically damp the *extra* offset, never the pointer or the
        // original chase. Limit vector speed in physical pixels per second.
        const double omega=25.,decay=std::exp(-omega*dt);
        auto advance=[&](Axis& a) {
            const double error=a.position-a.goal;
            const double accel=(a.velocity+omega*error)*dt;
            a.velocity=(a.velocity-omega*accel)*decay;
            return (error+accel)*decay-error;
        };
        const double sx=advance(dx);
        double sy=advance(dy);
        if(upward && room && sy>0.) {
            const double settling=std::clamp((riseTime-.18)/.4,0.,1.);
            const double passRate=std::max(0.,-distanceY/.083)+scale*(13.+68.*settling);
            sy=std::min(sy,passRate*dt);
            if(std::abs(dx.goal-dx.position)>17*scale && riseTime<.22)
                sy=std::min(sy,(75*dpi+35*scale)*dt);
        }
        const double brisk=std::clamp((std::hypot(distanceX,distanceY)/dpi-12.)/13.,0.,1.);
        const double limit=std::min(224.*dpi,112.*dpi+90.*scale+66.*dpi*brisk)*dt;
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
