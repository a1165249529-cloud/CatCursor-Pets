#pragma once

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "pursuit.h"

// All rectangles here are physical, inclusive pixel bounds. The controller's
// actual pointer, gesture history, and virtual-desktop origin never move.
class PointerClearance {
    HCURSOR shape=nullptr;
    RECT ink{};
    POINT previous{};
    bool drawn=false;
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
    void reset() {shape=nullptr;ink={};drawn=false;}
    void presented(POINT origin) { previous=origin;drawn=true; }

    cat::Pursuit::Shape sense(const uint32_t* pixels,int w,int h,POINT pt,double dpi,
                              double ppd,double size,double width,double height,
                              double crown,bool synthetic) {
        CURSORINFO ci{sizeof(CURSORINFO)};
        if(!synthetic && GetCursorInfo(&ci)) {
            pt=ci.ptScreenPos;
            if(ci.hCursor!=shape) {
                shape=ci.hCursor;
                ink=shape ? measure(shape) : RECT{};
            }
        }
        const double unit=std::max(dpi,GetSystemMetrics(SM_CXCURSOR)/32.);
        const LONG l=std::min(ink.left,-LONG(std::ceil(2*unit)));
        const LONG r=std::max(ink.right,LONG(std::ceil(14*unit)));
        const LONG top=std::min(ink.top,-LONG(std::ceil(2*unit)));
        const LONG bot=std::max(ink.bottom,LONG(std::ceil(21*unit)));
        // Inspect only the small cursor neighbourhood. The contact signal
        // is used for gentle braking, never for moving the sprite.
        bool blocked=false;
        if(drawn && pixels) {
            const int x0=std::max(0L,pt.x-previous.x+l);
            const int x1=std::min<LONG>(w-1,pt.x-previous.x+r);
            const int y0=std::max(0L,pt.y-previous.y+top);
            const int y1=std::min<LONG>(h-1,pt.y-previous.y+bot);
            for(int y=y0;y<=y1 && !blocked;++y) {
                for(int x=x0;x<=x1;++x) {
                    const uint32_t p=pixels[y*w+x];
                    if((p>>24)>45 && (p&0xffffffu)) {blocked=true;break;}
                }
            }
        }
        // The leash stays fixed across arrow/text/wand changes. Enlarging
        // it in response to a passing cursor would look like a shove.
        const double unitDip=dpi/ppd;
        const double rx=53.*size+11.*unitDip;
        const double above=(crown+14.)*size+24.*unitDip;
        const double below=17.*size+5.*unitDip;
        return {6.*unitDip,(above-below)*.5,rx,(above+below)*.5,
                33*size,crown*size,width-33*size,height-9*size,blocked};
    }
};
