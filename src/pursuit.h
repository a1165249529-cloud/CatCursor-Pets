#pragma once
#include "cat_rig.h"
#include <algorithm>
#include <cmath>

namespace cat {
// Screen DIPs describe the pointer and the pet's visible outline. Heading,
// walking distance and the contact solver all use the same ground plane.
class Pursuit {
public:
    struct Shape {
        double cx=0,cy=0,rx=0,ry=0;
        double left=0,top=0,right=0,bottom=0;
        bool blocked=false;
    } shape;
    struct Root {double x,y,yaw;};
    bool enabled() const { return shape.rx>0; }
    void cancel() {brake=0;stop();}
    void stop() {speed=turnSpeed=0;}

    Root beside(double px,double py,double currentX) const {
        const double x=px+shape.cx;
        const int dir=x+shape.rx>shape.right ? -1 :
                      x-shape.rx<shape.left ? 1 : currentX<x-3.?-1:1;
        return {std::clamp(x+dir*shape.rx,shape.left,shape.right),
                std::clamp(py+shape.cy,shape.top,shape.bottom),-dir*1.14};
    }
    double radius(double x,double y,double px,double py) const {
        return std::hypot((x-px-shape.cx)/shape.rx,(y-py-shape.cy)/shape.ry);
    }

    void observe(double dt,double px,double py,bool paused) {
        const double gain=-std::expm1(-dt/.065);
        if(havePointer) {
            vx+=((px-lastX)/dt-vx)*gain;
            vy+=((py-lastY)/dt-vy)*gain;
        }
        lastX=px;lastY=py;havePointer=true;
        if(paused){ cancel();return; }
        // Contact can only ease the forward speed. It cannot choose a new
        // destination, change heading or initiate movement at rest.
        brake+=((shape.blocked?.08:0.)-brake)*(-std::expm1(-dt/.09));
    }

    Root advance(Root a,double px,double py,double dt,double scale) {
        // Pursue from the current position. A cursor approaching the pet
        // shortens the gap; it never pushes the pet backwards.
        const double u=px+shape.cx-a.x,v=py+shape.cy-a.y;
        const double ratio=std::hypot(u/shape.rx,v/shape.ry);
        const double reach=ratio>1. ? 1.-1./ratio : 0.;
        const double tx=a.x+u*reach;
        const double ty=a.y+v*reach;
        const double dx=std::clamp(tx,shape.left,shape.right)-a.x;
        const double dz=(std::clamp(ty,shape.top,shape.bottom)-a.y)/CatRig::SE;
        const double dist=std::hypot(dx,dz);
        // If the pointer cuts back through the body, let it pass. Turn
        // towards its exit before resuming the chase, feet still planted.
        const double ahead=std::clamp((std::hypot(vx,vy)-65.)/300.,0.,1.)*.08;
        const double aim=dist>.1 ? std::atan2(dx,dz) :
            (ratio>.35 || ahead>.015 ? std::atan2(u+vx*ahead,(v+vy*ahead)/CatRig::SE) : a.yaw);
        const double error=CatPose::wrap(aim-a.yaw);
        const double urgency=std::clamp(std::hypot(dx,dz*CatRig::SE)/80.,0.,1.);
        // Ease into a pivot. At walking pace the feet have time to swap
        // support before the body accelerates in the new direction.
        const double turnRate=10.+10.*urgency;
        const double targetRate=std::clamp(22.*error,-turnRate,turnRate);
        turnSpeed+=(targetRate-turnSpeed)*(-std::expm1(-dt/.022));
        const double turn=std::clamp(turnSpeed*dt,-std::abs(error),std::abs(error));
        const double heading=a.yaw+.5*turn;
        a.yaw=CatPose::wrap(a.yaw+turn);
        const double alignment=std::clamp((std::cos(error)-.58)/.39,0.,1.);
        const double projected=std::hypot(std::sin(heading),std::cos(heading)*CatRig::SE);
        const double catchup=std::max(0.,std::hypot(dx,dz*CatRig::SE)-100.);
        const double cap=(85.*scale+1.35*std::hypot(vx,vy)+420.*urgency*urgency+18.*catchup)/projected;
        const double desired=std::min(cap,dist*(21.+11.*urgency))*(1.-brake);
        if(alignment<.05) speed=0;
        speed+=(desired-speed)*(-std::expm1(-dt/(desired>speed?.035:.017)));
        const double step=std::min({std::max(0.,speed)*dt,dist*.62,dist*dt*40.})*alignment;
        a.x=std::clamp(a.x+step*std::sin(heading),shape.left,shape.right);
        a.y=std::clamp(a.y+step*std::cos(heading)*CatRig::SE,shape.top,shape.bottom);
        return a;
    }
private:
    bool havePointer=false;
    double lastX=0,lastY=0,vx=0,vy=0,brake=0;
    double speed=0,turnSpeed=0;
};
} // namespace cat
