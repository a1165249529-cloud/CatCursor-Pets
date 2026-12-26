// Pure C++20: no window, input injection or wall-clock sleeps.
#include "pursuit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
struct Direction { const char* name; int x,y; };
constexpr Direction outgoing[]={{"left",-1,0},{"right",1,0},{"up",0,-1},{"down",0,1}};

// PointerClearance::sense at 100% DPI, with no silhouette obstruction.
// Budgie and lovebird share the same outline height.
cat::Pursuit::Shape shape(double s,double crown) {
    const double above=(crown+14)*s+24, below=17*s+5;
    return {6,(above-below)/2,53*s+11,(above+below)/2,
            33*s,crown*s,4096-33*s,2160-9*s,false};
}

int latency(int hz,int speed,int size,double crown,Direction d) {
    const double dt=1./hz, scale=size*.01;
    const int steps=int(std::ceil(dt/.006)), approach=int(std::lround(2.2*hz));
    cat::Pursuit pursuit;
    pursuit.shape=shape(scale,crown);
    // The first leg heads toward the centre; time zero is the last sample
    // of that leg. Quantise the mouse and sprite independently, as in App.
    auto offset=[&](int frame) {return std::lround(std::abs(frame)*speed*dt);};
    double px=2048+d.x*offset(-approach), py=1080+d.y*offset(-approach);
    auto root=pursuit.beside(px,py,px+pursuit.shape.cx);
    pursuit.observe(dt,px,py,false);
    auto along=[&]() { return d.x*std::lround(root.x)+d.y*std::lround(root.y); };
    const long initial=along();
    long turn=0;
    for (int frame=1-approach;frame<=2*hz;++frame) {
        const double x=2048+d.x*offset(frame), y=1080+d.y*offset(frame);
        pursuit.observe(dt,x,y,false);
        // Mirror CatController: one velocity sample, interpolated target
        // for every <=6 ms integration step inside this rendered frame.
        for(int k=1;k<=steps;++k) {
            const double t=double(k)/steps;
            root=pursuit.advance(root,px+(x-px)*t,py+(y-py)*t,dt/steps,scale);
        }
        px=x; py=y;
        if (!std::isfinite(root.x+root.y+root.yaw)) return -1;
        if (frame==0) {
            turn=along();
            if (initial-turn<2) return -1;
        }
        // Net displacement from the actual turnaround position. Neither
        // an in-place turn nor undoing an overshoot counts as progress.
        if (frame>0 && along()-turn>=2) return frame;
    }
    return -1;
}
} // namespace

int main() {
    int total=0, failed=0;
    for(int hz:{30,60,144}) for(int speed:{120,300}) {
        std::vector<int> times;
        const int target=int(std::lround(.2*hz));
        int near=0, errors=0;
        for(int size:{38,55,78,116}) for(int crown:{85,84,100}) for(auto d:outgoing) {
            const int n=latency(hz,speed,size,crown,d);
            ++total;
            if (n>0) times.push_back(n);
            if (std::abs(n-target)<=1) ++near;
            if (n<=0 || std::abs(n-target)>1) {
                if (errors<3)
                    std::printf("FAIL hz=%d speed=%d size=%d crown=%d to=%s frame=%d ms=%.1f\n",
                                hz,speed,size,crown,d.name,n,n>0?n*1000./hz:-1.);
                ++errors;
            }
        }
        std::sort(times.begin(),times.end());
        auto ms=[&](int percentile) {
            if (times.empty()) return -1.;
            const double index=(times.size()-1)*percentile/100.;
            const int lo=int(index), hi=int(std::ceil(index));
            return std::lerp(double(times[lo]),double(times[hi]),index-lo)*1000./hz;
        };
        std::printf("hz=%d speed=%d ms(min/median/p95/max)=%.1f/%.1f/%.1f/%.1f "
                    "within1frame=%d/48 failed=%d\n",hz,speed,ms(0),ms(50),ms(95),ms(100),near,errors);
        failed+=errors;
    }
    std::printf("turnaround cases=%d failed=%d\n",total,failed);
    return failed?1:0;
}
