// The pointer and raw chase stay fixed. Only the detour moves the visible
// root, so feet lifting here cannot be a result of the normal chase clip.
#include "cat_sidestep.h"
#include "bird_motion.h"
#include <cstdio>

static bool check(int hz,double size,int kind) {
    cat::CatSidestep paws;
    cat::ParrotMotion bird;
    cat::CatController::FrameOut frame{};
    frame.scale=size;
    frame.hotX=640; frame.hotY=400;
    struct Contact {double x=0,z=0;bool down=false;};
    Contact old[4]{};
    const double dt=1./hz;
    const int count=kind<0?4:2;
    int lifted=0,contacts=0;
    double slip=0,late=0;
    for(int i=0;i<=3*hz;++i) {
        const double t=i*dt;
        const double u=std::clamp(t-.25,0.,1.5);
        const double x=620+size*39*u, y=400+size*cat::CatRig::SE*14*u;
        cat::CatPose pose=cat::CatPose::rest();
        cat::BirdPose b;
        if(kind<0) paws.step(pose,"idle",x,y,size,t>=.25 && t<=1.75,dt);
        else {
            frame.x=x; frame.y=y;
            b=bird.step(frame,dt,10000.+i*dt*1000,false,cat::BirdKind(kind));
            if(b.flying>.01) return false;
        }
        for(int j=0;j<count;++j) {
            const double sx=kind<0?pose.leg(j).x:(j?10.:-10.)+b.stepX[j];
            const double sz=kind<0?pose.leg(j).z:4.+b.stepZ[j];
            const double lift=kind<0?pose.leg(j).y:b.stepLift[j];
            const Contact now{x/size+sx,y/(size*cat::CatRig::SE)+sz,lift<1e-5};
            if(t>.43 && t<1.75) {
                if(lift>3.)lifted|=1<<j;
                if(now.down && old[j].down) {
                    ++contacts;
                    slip=std::max(slip,std::hypot(now.x-old[j].x,now.z-old[j].z));
                }
            }
            if(t>2.5)late=std::max(late,lift);
            old[j]=now;
        }
    }
    const bool pass=lifted==(1<<count)-1 && contacts>hz/2 && slip<1e-5 && late<.01;
    if(!pass)std::printf("FAIL sidestep kind=%d size=%.2f hz=%d lifted=%d contacts=%d slip=%.4f late=%.3f\n",
                          kind,size,hz,lifted,contacts,slip,late);
    return pass;
}

int main() {
    int cases=0,failed=0;
    for(int hz:{30,60,144}) for(double scale:{.38,.55,.78,1.16}) for(int kind=-1;kind<3;++kind) {
        ++cases;
        if(!check(hz,scale,kind))++failed;
    }
    std::printf("sidestep cases=%d failed=%d\n",cases,failed);
    return failed?1:0;
}
