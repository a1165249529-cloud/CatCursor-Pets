#pragma once
#include "parrot.h"
#include <algorithm>
#include <cmath>

namespace cat {

// Millet has its own flight target and release timeline. All distances are
// in desktop DIPs or, for the illustration, in the parrot's local units.
struct MilletSpray {
    bool active=false, held=false;
    double x=0, y=0, sign=1, releaseMs=0, lastX=0, sway=0;
    static constexpr double duration=1180;
    static constexpr double landingYaw=1.15;
    static constexpr double beats[]={360,610,860};

    static double ease(double t) {
        t=std::clamp(t,0.,1.);
        return t*t*(3-2*t);
    }
    static double bite(double t) {
        double b=0;
        for(double at:beats) {
            b=std::max(b,ease((t-at+124)/114)*(1-ease((t-at-16)/112)));
        }
        return b;
    }
    void start(double px,double py) {
        *this={}; active=held=true;
        x=lastX=px; y=py;
    }
    void follow(double px,double py,double scale,double width,double height,double dt) {
        const double v=std::clamp((px-lastX)/(std::max(.004,dt)*scale*900.),-1.,1.);
        sway+=(v-sway)*(1-std::exp(-dt/.09));
        lastX=px;
        // Leave the system cursor tip free. Near an outer edge keep the
        // grains inside the visible desktop, without snapping at a seam.
        x=std::clamp(px+8*scale,21*scale,width-21*scale);
        // Leave room below the grains for the lowered bill and the pointer.
        // Use the same height while held and released, so only gravity
        // moves the seed head when the mouse button comes up.
        y=std::clamp(py-32*scale-9,30*scale,height-28*scale);
    }
    void land(double ms,double birdX,double width,double scale) {
        held=false;releaseMs=ms;
        sign=x>=birdX?1.:-1.;
        if(x<80*scale)sign=-1;
        if(x>width-80*scale)sign=1;
    }
    double age(double now) const {return held ? 0.:std::max(0.,now-releaseMs);}
    double opacity(double now) const {return 1-ease((age(now)-925)/225);}
    double ground(double now,double scale) const {
        return y+std::max(scale*7,scale*87-y)*ease(age(now)/192);
    }

    void choreograph(BirdPose& p,double& bx,double& by,double s,double now) const {
        if(!active)return;
        // A drag supersedes the single-click animation and wakes a resting bird.
        p.nap=0; p.spark=0; p.peck=0; p.spin=0; p.beak=0;
        p.bank=.24*p.flying;
        p.holding=0;
        if(held)return;
        const double t=age(now);
        const double settle=ease(t/225)*(1-ease((t-950)/(duration-950)));
        const double peck=bite(t);
        // In the fully lowered pose the projected bill tip is 40 model
        // units forward at foot height. Anchor that point over the seed head.
        bx+=(x-sign*40*s-bx)*settle;
        by+=(ground(now,s)-by)*settle;
        p.yaw+=CatPose::wrap(sign*landingYaw-p.yaw)*settle;
        p.headYaw*=1-settle;
        p.glance*=1-settle;
        p.lift*=1-settle;
        p.flying*=1-settle;
        p.tilt*=1-settle;
        p.breath*=1-settle;
        p.peck=peck;
        p.beak=.27*peck+.38*bite(t-54);
        p.bank=p.bank*(1-settle)+.42*peck;
        p.blink*=1-peck;
    }

    void draw(Canvas2D& c,double s,double now) const {
        const double t=age(now);
        const double settle=ease(t/192);
        const double nibble=bite(t);
        const double dir=held?1.:sign;
        const double turn=.61-.24*sway + (dir*.13)*std::sin(now*.005)*(1-settle);
        c.save();
        c.translate(x,ground(now,s));
        c.scale(s,s);
        if(!held) {
            c.setFillStyle(RGBA::fromHex(0x42381C,static_cast<uint8_t>(36*settle)));
            c.beginPath();c.ellipse(sign*6,6,19,4.2,0,0,TAU);c.fill();
        }
        c.save();
        // Point the stem away from the feeding bird, with the seed head at (0,0).
        const double angle=turn+(dir*1.26-turn)*settle+.056*nibble;
        c.rotate(-angle);
        auto oval=[&](double a,double b,double rx,double ry,double rot,unsigned color) {
            c.beginPath(); c.ellipse(a,b,rx,ry,rot,0,TAU);
            c.setFillStyle(RGBA::fromHex(color));c.fill();
        };
        for(int rim=1;rim>=0;--rim) {
            const unsigned white=0xFFFCED;
            c.beginPath();c.moveTo(-1,5);c.quadraticCurveTo(1,19,6,31);
            c.setStrokeStyle(RGBA::fromHex(rim?white:0x51803E));c.setLineWidth(rim?6.5:3.35);c.stroke();
            c.beginPath();c.moveTo(3,24);c.quadraticCurveTo(-9,22,-14,10);
            c.quadraticCurveTo(-2,11,3,24);
            c.setFillStyle(RGBA::fromHex(rim?white:0x6BBC45));c.fill();
            if(rim){c.setLineWidth(3.0);c.stroke();}
            c.beginPath();c.moveTo(1,20);c.quadraticCurveTo(1,8,13,4);
            c.quadraticCurveTo(12,15,1,20);
            c.setFillStyle(RGBA::fromHex(rim?white:0x399452));c.fill();
            if(rim)c.stroke();
            const int n=(t<405?7:t<655?6:t<905?5:3);
            const double shrink=1-.10*nibble;
            for(int j=0;j<n;++j) {
                const double v=j/6.,a=1-std::abs(v-.44)*.74;
                const double py=(10-4.4*j)*shrink;
                const double mid=-3*v*v;
                for(double side:{-1.,1.}) {
                    const double px=mid+side*3.8*a;
                    oval(px,py,4.85*a+(rim?1.65:0),5.1+(rim?1.65:0),side*.48,
                         rim?white:0xBF7619);
                    if(!rim) {
                        oval(px,py-1.2,4.2*a,4.05,side*.48,side>0?0xF5AF27:0xFFCD47);
                        oval(px-.75,py-2.65,1.5*a,1.28,0,0xFFF09A);
                    }
                }
            }
            oval(-2.6,9-4.4*n,3.6+(rim?1.65:0),4.65+(rim?1.65:0),-.31,rim?white:0xF9BA30);
        }
        c.restore();
        // Crumbs break free on contact, then arc downward under gravity.
        for(double at:beats) {
            const double u=(t-at)/240.;
            if(u<0||u>=1)continue;
            for(int j=0;j<3;++j) {
                const double k=1-ease((u-.6)/.4);
                oval((j-1)*14*u+sign*4,-(38+10*j)*u+55*u*u,2.6*k,1.9*k,u*5,0xE59C18);
            }
        }
        c.restore();
    }
};
} // namespace cat
