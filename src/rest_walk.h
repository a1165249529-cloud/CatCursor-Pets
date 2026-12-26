#pragma once
#include "cat_pose.h"
#include <algorithm>
#include <cmath>

namespace cat {

// A short ground path in the same unprojected X/Z plane as the chase.
// Foot placements are measured in world space. Each pair of diagonal paws
// (or one parrot foot) stays on the ground while the other advances.
class RestWalk {
public:
    struct Root { double x=0, z=0, yaw=0; };
    struct Step { double x=0, z=0, lift=0, yaw=0; };
    static constexpr double delayMs=3000.;
    bool active=false;
    bool planned=false;
    double finishedMs=-1.e9;
    double phase=0;
    Root current{};

    void plan(Root start,Root end) {
        planned=true;
        from=start; to=end;
        const double dx=to.x-from.x, dz=to.z-from.z;
        const double distance=std::hypot(dx,dz);
        const double angle=CatPose::wrap(to.yaw-from.yaw);
        if (distance<6 && std::abs(angle)<.16) return;

        // Turn to the direction of travel first. The final turn happens
        // about planted feet at the destination, not about the pointer.
        travelSteps=distance<5 ? 0 : int(std::ceil(distance/13.));
        if (!travelSteps) { to.x=from.x; to.z=from.z; }
        firstTurn=travelSteps ? CatPose::wrap(std::atan2(dx,dz)-start.yaw) : 0;
        lastTurn=CatPose::wrap(angle-firstTurn);
        aimSteps=turnSteps(firstTurn);
        faceSteps=turnSteps(lastTurn);
        count=aimSteps+travelSteps+faceSteps;
        if (!count) return;
        current=start;
        phase=0;
        active=true;
    }

    void advance(double dt,double now) {
        phase=std::min(double(count+1),phase+dt/.158);
        // Half a step of lead-in and follow-through lets the feet pick up
        // before the torso moves, then bring the trailing foot alongside.
        current=rootAt(phase-.5);
        if (phase>=count+1) {
            current=to;
            active=false;
            finishedMs=now;
        }
    }

    Step place(double x,double z,int pair,double height) const {
        const int k=std::min(count,int(phase));
        const bool swing=(k&1)==pair;
        const double s=std::clamp(phase-k,0.,1.);
        const double f=swing ? s*s*(3-2*s) : 0.;
        const Root a=anchor(rootAt(swing?k-1:k),x,z);
        const Root b=swing ? anchor(rootAt(k+1),x,z) : a;
        const double dx=a.x+(b.x-a.x)*f-current.x;
        const double dz=a.z+(b.z-a.z)*f-current.z;
        const double sn=std::sin(current.yaw),cs=std::cos(current.yaw);
        const double lift=swing ? height*std::sin(PI*s)*std::sin(PI*s) : 0.;
        const double angle=a.yaw+CatPose::wrap(b.yaw-a.yaw)*f;
        return {dx*cs-dz*sn-x,dx*sn+dz*cs-z,lift,CatPose::wrap(angle-current.yaw)};
    }

private:
    Root from{}, to{};
    int aimSteps=0,travelSteps=0,faceSteps=0,count=0;
    double firstTurn=0,lastTurn=0;

    static int turnSteps(double angle) {
        return std::abs(angle)<.06 ? 0 : int(std::ceil(std::abs(angle)/.55));
    }
    static double progress(double step,int n) {
        if(!n) return step>0?1.:0.;
        double u=std::clamp(step/n,0.,1.);
        // A short acceleration ramp, steady stride, and soft deceleration.
        constexpr double r=.18;
        if(u<r) return u*u/(2*r*(1-r));
        if(u>1-r) return 1-(1-u)*(1-u)/(2*r*(1-r));
        return (u-.5*r)/(1-r);
    }
    Root rootAt(double s) const {
        if(s<=0) return from;
        if(s>=count) return to;
        double travel=progress(s-aimSteps,travelSteps);
        double yaw=from.yaw+firstTurn*progress(s,aimSteps)
                    +lastTurn*progress(s-aimSteps-travelSteps,faceSteps);
        return {from.x+(to.x-from.x)*travel,from.z+(to.z-from.z)*travel,CatPose::wrap(yaw)};
    }
    static Root anchor(Root a,double x,double z) {
        return {a.x+x*std::cos(a.yaw)+z*std::sin(a.yaw),
                a.z-x*std::sin(a.yaw)+z*std::cos(a.yaw),a.yaw};
    }
};

} // namespace cat
