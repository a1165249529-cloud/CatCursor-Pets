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
    void stop() {speed=turnSpeed=closing=0; reversal={};}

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
        const double gain=-std::expm1(-dt/.038);
        if(havePointer) {
            const double dx=px-lastX,dy=py-lastY;
            const double travel=std::hypot(dx,dy), pace=std::hypot(vx,vy);
            if(!paused && travel>.01) {
                // Start the clock at the first opposite sample, before the
                // smoothed velocity has caught up. Ignore isolated jitter.
                if(reversal.active && dx*reversal.x+dy*reversal.y<.4*travel)
                    reversal={};
                if(!reversal.active && pace>38. && closing>.25 &&
                   dx*vx+dy*vy<-.76*travel*pace) {
                    reversal.active=true;
                    reversal.x=dx/travel; reversal.y=dy/travel;
                    reversal.startX=lastX; reversal.startY=lastY;
                }
                if(reversal.active) {
                    auto& r=reversal;
                    r.quiet=0.;
                    const double ux=px-r.startX,uy=py-r.startY;
                    r.distance=std::hypot(ux,uy);
                    if(r.distance>.1) {r.x=ux/r.distance;r.y=uy/r.distance;}
                }
            } else if(reversal.active && (reversal.quiet+=dt)>.045) {
                reversal={};
            }
            vx+=(dx/dt-vx)*gain;
            vy+=(dy/dt-vy)*gain;
        }
        lastX=px;lastY=py;havePointer=true;
        if(paused){ cancel();return; }
        // Close the following distance during a real move. Ignore tiny
        // corrections and keep the shorter distance through a reversal.
        // Restoring the idle radius can never push a pet away.
        const double pace=std::clamp((std::hypot(vx,vy)-18.)/60.,0.,1.);
        if(pace>closing) closing+=(pace-closing)*(-std::expm1(-dt/.07));
        // Contact can only ease the forward speed. It cannot choose a new
        // destination, change heading or initiate movement at rest.
        brake+=((shape.blocked?.08:0.)-brake)*(-std::expm1(-dt/.09));
    }

    Root advance(Root a,double px,double py,double dt,double scale) {
        // Pursue from the current position. A cursor approaching the pet
        // shortens the gap; it never pushes the pet backwards.
        const double u=px+shape.cx-a.x,v=py+shape.cy-a.y;
        const double x=u/shape.rx,y=v/shape.ry;
        const double ratio=std::hypot(x,y);
        // The click hotspot is at the upper left of the arrow, while the
        // pet anchor is at its feet. Preserve room for the bill on a right
        // approach and for the front paws on a downward one.
        const double reserve=((x>0?.14*x*x:0.)+(y>0?.18*y*y:0.))/
                             std::max(1e-6,x*x+y*y);
        const double followRadius=1.-(.26-reserve)*closing;
        const double reach=ratio>followRadius ? 1.-followRadius/ratio : 0.;
        const double tx=a.x+u*reach;
        const double ty=a.y+v*reach;
        const double dx=std::clamp(tx,shape.left,shape.right)-a.x;
        const double dz=(std::clamp(ty,shape.top,shape.bottom)-a.y)/CatRig::SE;
        const double dist=std::hypot(dx,dz);
        if(reversal.active) {
            auto& r=reversal;
            r.age+=dt;
            // A reversal used to wait for the pointer to traverse the full
            // diameter of the stand-off ellipse. Let the pet turn on the
            // spot, then take a short forward stride as the cursor passes.
            constexpr double response=.200, pushOff=response-.033;
            if(r.distance<3. && r.age<.065) {
                // Brake immediately while confirming the reversal. Letting
                // the old stride finish here adds frame-rate dependent lag.
                speed=0.;
                return a;
            }
            if(r.age>.225 && (u*r.x+v*r.y)>0. && reach>0.) {
                reversal={};
            } else if(r.distance>=3. && r.age<1.8) {
                if(!r.pivot) {
                    r.pivot=true;
                    r.startYaw=a.yaw;
                    r.startTime=r.age-dt;
                    r.arc=CatPose::wrap(std::atan2(r.x,r.y/CatRig::SE)-a.yaw);
                    speed=turnSpeed=0.;
                }
                const double length=std::max(.11,pushOff-r.startTime);
                const double f=std::clamp((r.age-r.startTime)/length,0.,1.);
                // Constant angular speed between short acceleration ramps.
                constexpr double ramp=.15;
                const double progress=f<ramp ? f*f/(2*ramp*(1.-ramp)) : f>1.-ramp ?
                    1.-(1.-f)*(1.-f)/(2*ramp*(1.-ramp)) : (f-ramp*.5)/(1.-ramp);
                a.yaw=CatPose::wrap(r.startYaw+r.arc*progress);
                if(f<1.)return a;
                const double angle=std::atan2(r.x,r.y/CatRig::SE);
                a.yaw=CatPose::wrap(a.yaw+std::clamp(CatPose::wrap(angle-a.yaw),-dt*10.,dt*10.));
                const double after=r.age-(r.startTime+length);
                const double pace=std::max(0.,vx*r.x+vy*r.y);
                const double launch=std::min(132.,pace);
                const double cruise=pace*.26;
                const double blend=std::clamp((after-.11)/.10,0.,1.);
                const double forward=(launch+(cruise-launch)*blend)*std::clamp((after-.5*dt)/.030,0.,1.);
                const double sx=std::sin(a.yaw),sy=std::cos(a.yaw)*CatRig::SE;
                speed=forward/std::hypot(sx,sy);
                a.x=std::clamp(a.x+sx*speed*dt,shape.left,shape.right);
                a.y=std::clamp(a.y+sy*speed*dt,shape.top,shape.bottom);
                return a;
            } else reversal={};
        }
        // If the pointer cuts back through the body, let it pass. Turn
        // towards its exit before resuming the chase, feet still planted.
        const double ahead=std::clamp((std::hypot(vx,vy)-45.)/280.,0.,1.)*.085;
        const double aim=dist>.1 ? std::atan2(dx,dz) :
            (ratio>.35 || ahead>.015 ? std::atan2(u+vx*ahead,(v+vy*ahead)/CatRig::SE) : a.yaw);
        const double error=CatPose::wrap(aim-a.yaw);
        const double urgency=std::clamp(std::hypot(dx,dz*CatRig::SE)/80.,0.,1.);
        // Ease into a pivot. At walking pace the feet have time to swap
        // support before the body accelerates in the new direction.
        const double turnRate=10.2+10.8*urgency;
        const double targetRate=std::clamp(27.*error,-turnRate,turnRate);
        turnSpeed+=(targetRate-turnSpeed)*(-std::expm1(-dt/.017));
        const double turn=std::clamp(turnSpeed*dt,-std::abs(error),std::abs(error));
        const double heading=a.yaw+.5*turn;
        a.yaw=CatPose::wrap(a.yaw+turn);
        // Tightening the radius must not pull the pet into an oncoming
        // pointer. Finish the turn before moving in the new direction.
        const double along=vx*std::sin(heading)+vy*CatRig::SE*std::cos(heading);
        if(closing>0. && ratio<1.1 && along<-.1) {
            speed=0.;
            return a;
        }
        const double alignment=std::clamp((std::cos(error)-.58)/.39,0.,1.);
        const double projected=std::hypot(std::sin(heading),std::cos(heading)*CatRig::SE);
        const double catchup=std::max(0.,std::hypot(dx,dz*CatRig::SE)-100.);
        const double cap=(85.*scale+1.35*std::hypot(vx,vy)+420.*urgency*urgency+18.*catchup)/projected;
        const double desired=std::min(cap,dist*(33.+9.*urgency))*(1.-brake);
        if(alignment<.05) speed=0;
        speed+=(desired-speed)*(-std::expm1(-dt/(desired>speed?.021:.012)));
        const double step=std::min({std::max(0.,speed)*dt,dist*.62,dist*dt*40.})*alignment;
        a.x=std::clamp(a.x+step*std::sin(heading),shape.left,shape.right);
        a.y=std::clamp(a.y+step*std::cos(heading)*CatRig::SE,shape.top,shape.bottom);
        return a;
    }
private:
    struct Reversal {
        bool active=false,pivot=false;
        double x=0,y=0,startX=0,startY=0,distance=0,age=0,quiet=0;
        double startYaw=0,startTime=0,arc=0;
    } reversal;
    bool havePointer=false;
    double lastX=0,lastY=0,vx=0,vy=0,brake=0;
    double speed=0,turnSpeed=0,closing=0;
};
} // namespace cat
