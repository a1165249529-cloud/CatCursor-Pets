// In-process motion regression. No OS input, windows or wall-clock delays.
#include "millet.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
struct Sample {
    int side=0, alternations=0, flyingFrames=0;
    double flight=0, highFoot=0, left=0, right=0, wheel=0, peck=0;
    void add(const cat::BirdPose& b, double scrolling) {
        flight=std::max(flight,b.flying);
        if (b.flying>.5) ++flyingFrames;
        wheel=std::max(wheel,scrolling);
        peck=std::max(peck,b.peck);
        const auto a=b.stepLift[0], z=b.stepLift[1];
        highFoot=std::max({highFoot,a,z});
        left=std::max(left,a-z);
        right=std::max(right,z-a);
        // Ignore double support and near-zero numerical differences. Count
        // a transfer only when the other foot has visibly left the floor.
        const int raised=a-z>.10 ? 1 : z-a>.10 ? -1 : 0;
        if (!raised) return;
        if (side && raised!=side) ++alternations;
        side=raised;
    }
    bool walked() const {
        return flight<.10 && left>.10 && right>.10 && alternations>=2;
    }
    bool stopped() const { return flight<.10 && highFoot<.15; }
};

struct Path {
    cat::BirdKind kind;
    int size, hz, tick=0;
    double x=2100, y=1100, bodyX=0, bodyY=0;
    cat::CatController ctrl;
    cat::ParrotMotion bird;
    cat::MilletSpray food;
    bool valid=true;

    Path(cat::BirdKind species,int percent,int fps)
        : kind(species),size(percent),hz(fps),ctrl(x,y,size*.01) {
        ctrl.setBounds(5000,2600);
        ctrl.pointerMove(x,y,now());
    }
    double now() const { return 123000.+1000.*tick/hz; }

    void frame(double px,double py,Sample* out) {
        ++tick;
        const double t=now(), dt=1./hz;
        if (x!=px || y!=py) {
            x=px; y=py;
            ctrl.pointerMove(x,y,t);
        }
        if (food.active) ctrl.resetSleepTimer();
        const auto& p=ctrl.update(dt,t);
        if (food.held) food.follow(x,y,p.scale,5000,2600,dt);
        else if (food.active && food.age(t)>=cat::MilletSpray::duration) {
            food.active=false;
            ctrl.setForaging(false);
        }
        auto pose=bird.step(p,dt,t,food.held,kind);
        bodyX=p.x; bodyY=p.y;
        food.choreograph(pose,bodyX,bodyY,p.scale,t);
        valid &= std::isfinite(bodyX+bodyY+pose.yaw+pose.flying+pose.stepBob) &&
                 pose.flying>=-.001 && pose.flying<=1.001;
        for (int i=0;i<2;++i) {
            valid &= std::isfinite(pose.stepLift[i]+pose.stepX[i]+pose.stepZ[i]+pose.stepYaw[i]);
        }
        if (out) out->add(pose,p.wheel.active);
    }

    // Round the absolute path like a physical mouse, not the per-frame
    // delta. At high refresh rates repeated coordinates are common.
    Sample line(double vx,double vy,double seconds,double skip=0) {
        Sample out;
        const double startX=x, startY=y;
        const int count=int(std::lround(seconds*hz));
        for (int f=1;f<=count;++f) {
            const double t=double(f)/hz;
            frame(startX+std::round(vx*t),startY+std::round(vy*t),t>skip?&out:nullptr);
        }
        return out;
    }

    bool run() {
        line(0,0,.4);
        bool ok=true;
        auto check=[&](const char* label,const Sample& s,bool pass) {
            if (pass) return;
            ok=false;
            std::printf("FAIL %s kind=%d size=%d hz=%d flight=%.3f lifts=%.2f/%.2f "
                        "changes=%d wheel=%.2f peck=%.2f\n",label,int(kind),size,hz,
                        s.flight,s.left,s.right,s.alternations,s.wheel,s.peck);
        };
        auto walk=[&](const char* label,double vx,double vy,double seconds,double skip=0.) {
            const double x0=bodyX, y0=bodyY;
            const auto s=line(vx,vy,seconds,skip);
            // A stationary bird flapping its feet is not a successful chase.
            const double progress=(bodyX-x0)*vx+(bodyY-y0)*vy;
            check(label,s,s.walked() && progress>.25*seconds*(vx*vx+vy*vy));
        };
        walk("horizontal",-60,0,3);
        walk("abrupt reversal",100,0,3);
        walk("vertical",0,40,3);
        walk("vertical reversal",0,-40,3);
        walk("one pixel at a time",-24,0,5);
        const auto quiet=line(0,0,1.1,.60);
        check("brief pause",quiet,quiet.stopped());
        ctrl.scroll(0,-120,now());
        const auto wheel=line(0,0,1.35);
        check("wheel",wheel,wheel.stopped() && wheel.wheel>.01);

        const auto flight=line(680,0,1);
        check("takeoff",flight,flight.flyingFrames>=hz/5);
        // Decelerate continuously from 680 to 80 px/s over half a second.
        const double x0=x;
        for (int f=1;f<=hz/2;++f) {
            const double t=double(f)/hz;
            frame(x0+std::round(680*t-600*t*t),y,nullptr);
        }
        walk("slowed to walking",80,0,3,.9);
        const auto second=line(-720,0,1);
        check("takeoff again",second,second.flyingFrames>=hz/5);
        const auto landed=line(0,0,1.4,.95);
        check("stop after flight",landed,landed.stopped());

        ctrl.setForaging(true);
        food.start(x,y);
        const auto held=line(55,0,1);
        check("millet drag",held,held.flyingFrames>=hz/5);
        food.land(now(),bodyX,5000,size*.01);
        ctrl.setLandingYaw(food.sign*cat::MilletSpray::landingYaw);
        const auto eating=line(0,0,1.5,.3);
        check("millet release",eating,!food.active && eating.peck>.5);
        walk("walk after feeding",70,0,3,.5);
        if (!valid) std::printf("FAIL nonfinite or invalid pose kind=%d size=%d hz=%d\n",
                                int(kind),size,hz);
        return ok && valid;
    }

    bool cadence() {
        // Reconstruct a toe on the projected ground, including the shortened
        // vertical axis. A planted toe must stay put between samples.
        struct Foot { double x=0,y=0; bool down=false; } feet[2];
        double slip=0;
        int contact=0;
        for(int i=0;i<hz*3;++i) {
            const double dt=1./hz;
            ++tick;
            const double t=now();
            ctrl.pointerMove(x+std::round(63.*i*dt),y+std::round(18.*i*dt),t);
            const auto& p=ctrl.update(dt,t);
            const auto b=bird.step(p,dt,t,false,kind);
            const double cs=std::cos(b.yaw),sn=std::sin(b.yaw);
            for(int j=0;j<2;++j) {
                const double u=(j?10.:-10.)+b.stepX[j], v=4.+b.stepZ[j];
                const Foot here{p.x+p.scale*(cs*u+sn*v),
                                p.y+p.scale*cat::CatRig::SE*(cs*v-sn*u),b.stepLift[j]<1e-7};
                if(i>=hz && here.down && feet[j].down) {
                    ++contact;
                    slip=std::max(slip,std::hypot(here.x-feet[j].x,here.y-feet[j].y));
                }
                feet[j]=here;
            }
        }
        if(slip>.02 || contact<hz/2) {
            std::printf("FAIL contact kind=%d size=%d hz=%d count=%d slip=%.3f\n",
                        int(kind),size,hz,contact,slip);
            return false;
        }
        return true;
    }

    bool threshold() {
        // In the range between landing and takeoff, keep the current mode.
        const auto slow=line(195,0,1.2);
        const auto fast=line(510,0,.55,.3);
        const auto cruise=line(195,0,1.2);
        const auto walk=line(94,0,1.2,.65);
        const auto again=line(195,0,1.2);
        const bool pass=slow.flight<.01 && fast.flight>.98 &&
            cruise.flyingFrames>=hz && walk.flight<.01 && again.flight<.01;
        if(!pass) std::printf("FAIL threshold kind=%d size=%d hz=%d\n",int(kind),size,hz);
        return pass;
    }
};
} // namespace

int main() {
    int failed=0, cases=0;
    for (auto kind:{cat::BirdKind::Budgie,cat::BirdKind::Cockatiel,cat::BirdKind::Lovebird})
        for (int size:{38,55,78,116}) for (int hz:{30,60,144}) {
            ++cases;
            if (!Path(kind,size,hz).run() || !Path(kind,size,hz).threshold() ||
                !Path(kind,size,hz).cadence()) ++failed;
        }
    std::printf("gait cases=%d failed=%d\n",cases,failed);
    return failed ? 1 : 0;
}
