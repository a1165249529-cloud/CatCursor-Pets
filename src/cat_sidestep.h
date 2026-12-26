#pragma once
#include "bird_gait.h"
#include "cat_rig.h"
#include <cstring>

namespace cat {

// Separate the rendered ground path from the chase simulation. On a detour
// each pair keeps its support paw in world space while the other paw lifts.
// Reverse the hind pair so the cat steps on opposing diagonals.
class CatSidestep {
    FootPairGait front,hind;
    double prevX=0,prevY=0,weight=0,settle=0;
    bool valid=false;
public:
    void reset() { *this={}; }
    void step(CatPose& pose,const char* state,double x,double y,double scale,
              double offsetX,double offsetY,double dt) {
        if(std::strcmp(state,"idle") && std::strcmp(state,"walk") && std::strcmp(state,"run")) {
            reset();
            return;
        }
        const double gx=x/scale+pose.root.x, gz=y/(scale*CatRig::SE)+pose.root.z;
        const double yaw=pose.root.yaw;
        const auto a=front.advance(gx,gz,yaw,scale,dt,1.,10.,17.);
        const auto b=hind.advance(gx,gz,yaw,scale,dt,1.,-10.,-17.);
        if(valid && std::hypot(offsetX-prevX,offsetY-prevY)>dt*2*scale)
            settle=.21;
        else settle=std::max(0.,settle-dt);
        prevX=offsetX;prevY=offsetY;valid=true;
        const bool midStep=a.feet[0].lift+a.feet[1].lift+b.feet[0].lift+b.feet[1].lift>.1;
        const bool stepping=settle>0 || (weight>.95 && midStep && !std::strcmp(state,"idle"));
        weight=std::clamp(weight+dt*(stepping?18.:-8.),0.,1.);
        if(weight==0)return;
        const double f=weight*weight*(3.-2.*weight);
        auto blend=[f](double& v,double target) {v+=(target-v)*f;};
        for(int i=0;i<4;++i) {
            const auto& step=i<2 ? a.feet[1-i] : b.feet[i-2];
            auto& leg=pose.leg(i);
            blend(leg.x,(i%2?-10.:10.)+step.x);
            blend(leg.z,(i<2?17.:-17.)+step.z);
            blend(leg.y,step.lift);
            blend(leg.curl,step.lift*.073);
        }
        const double lift=a.feet[0].lift+a.feet[1].lift;
        const double rock=a.feet[0].lift-a.feet[1].lift;
        blend(pose.root.y,0.);
        pose.chest.y+=.19*lift*f;
        pose.pelvis.y+=.13*(b.feet[0].lift+b.feet[1].lift)*f;
        pose.head.y+=.12*lift*f;
        pose.chest.roll+=.008*rock*f;
        pose.tail.side-=.016*rock*f;
    }
};
} // namespace cat
