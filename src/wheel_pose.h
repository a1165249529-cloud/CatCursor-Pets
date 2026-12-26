#pragma once
#include <algorithm>
#include <cmath>

namespace cat {

struct WheelPose {
    double up=0, right=0, active=0;
    double sway=0, flick=0;
};

// One envelope for the entire scroll gesture, shared by cats and birds.
// Time comes from the same monotonic clock as pointer input, so even small
// high-resolution wheel deltas and multiple messages in a frame coalesce.
class WheelMotion {
    static constexpr double attack=220., reverse=300., hold=320., release=900.;
    double last=-1e8, start=0, phaseStart=0, ramp=attack;
    WheelPose from{}, goal{};

    static double smooth(double t) {
        t=std::clamp(t,0.,1.);
        return t*t*(3.-2.*t);
    }

public:
    bool active(double now) const {return now-last < hold+release;}
    void clear() { *this={}; }

    WheelPose sample(double now) const {
        if(!active(now)) return {};
        const double f=smooth((now-start)/ramp);
        const double weight=1.-smooth((now-last-hold)/release);
        WheelPose w;
        w.up=(from.up+(goal.up-from.up)*f)*weight;
        w.right=(from.right+(goal.right-from.right)*f)*weight;
        w.active=(from.active+(1.-from.active)*f)*weight;
        const double phase=(now-phaseStart)*.0067;
        w.sway=w.active*std::sin(phase);
        w.flick=w.active*std::sin(phase-.68);
        return w;
    }

    void input(double dx, double dy, double now) {
        const bool vertical=std::abs(dy)>=std::abs(dx);
        const double up=vertical ? (dy<0?1.:-1.) : 0.;
        const double right=vertical ? 0. : (dx>0?1.:-1.);
        if(now-last<=hold && goal.up==up && goal.right==right) {
            last=now;  // Sustain; do not restart the head or the tail.
            return;
        }
        from=sample(now);
        if(!active(now)) phaseStart=now;
        ramp=from.active>.05?reverse:attack;
        goal={up,right,1.};
        start=last=now;
    }
};

} // namespace cat
