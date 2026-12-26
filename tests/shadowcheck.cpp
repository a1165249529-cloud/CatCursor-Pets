// Console-only regression for the composited bird sprite. No window or input.
#include "parrot.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace {
using cat::BirdKind;
using cat::BirdPose;
struct Size { int percent, side, anchorY; };
constexpr Size sizes[] = {{38,160,102},{55,200,127},{78,240,152},{116,300,190}};
constexpr BirdKind kinds[] = {BirdKind::Budgie,BirdKind::Cockatiel,BirdKind::Lovebird};

struct Shadow {
    int count=0, peak=0, levels=0;
    double left=0, right=0, mean=0;
    double width() const { return left+right; }
};

bool checkSize(cat::ParrotRig& rig, Size size) {
    const double scale=size.percent*.01;
    const int n=size.side, center=n/2;
    cat::Canvas2D canvas;
    canvas.resize(n,n);
    canvas.clear();
    bool ok=true;
    std::array<double,3> tailReach{};
    for (int index=0;index<3;++index) {
        const auto kind=kinds[index];
        bool valid=true;
        int margin=n;
        auto render=[&](const char* label, const BirdPose& pose) {
            rig.draw(canvas,pose,center,size.anchorY,scale,kind);
            const auto* pixels=canvas.pixels();
            Shadow s;
            std::array<bool,256> levels{};
            int colored=0;
            for (int y=0;y<n;++y) for(int x=0;x<n;++x) {
                const uint32_t px=pixels[y*n+x];
                const int a=px>>24;
                if (!a) continue;
                margin=std::min({margin,x,n-1-x,y,n-1-y});
                // Only pure black with positive alpha belongs to the shadow.
                // Partly occluded samples containing feathers are excluded.
                if (px&0x00FFFFFFu) { ++colored; continue; }
                ++s.count;
                s.mean+=a;
                s.peak=std::max(s.peak,a);
                levels[a]=true;
                // Ignore the faintest quantisation fringe for span comparisons.
                if (a>1) {
                    s.left=std::max(s.left,(center-x)/scale);
                    s.right=std::max(s.right,(x+1-center)/scale);
                }
            }
            if (s.count) s.mean/=s.count;
            s.levels=int(std::count(levels.begin(),levels.end(),true));
            canvas.resetState();
            canvas.clear();
            const bool clean=std::all_of(pixels,pixels+n*n,[](uint32_t v){return v==0;});
            if (!clean || margin<1 || colored<40 || !s.count || s.peak==255) {
                std::printf("FAIL size=%d bird=%d pose=%s clean=%d margin=%d colored=%d shadow=%d peak=%d\n",
                            size.percent,index,label,clean,margin,colored,s.count,s.peak);
                valid=false;
            }
            return s;
        };

        BirdPose p{};
        p.yaw=cat::PI*.5;
        const auto facingRight=render("right",p);
        p.yaw=-cat::PI*.5;
        const auto facingLeft=render("left",p);
        // Opposing views cancel a fixed light-source offset. For both long
        // tails the shadow should extend farther behind than ahead.
        tailReach[index]=(facingRight.left+facingLeft.right)*.5;
        const double frontReach=(facingRight.right+facingLeft.left)*.5;
        const bool follows=kind==BirdKind::Lovebird
            ? (facingRight.left!=facingLeft.left || facingRight.right!=facingLeft.right ||
               facingRight.count!=facingLeft.count)
            : tailReach[index]>frontReach;

        p.yaw=0;
        const auto folded=render("folded",p);
        p.spread=1;
        const auto open=render("open",p);
        // Keep wing extension saturated so rising does not also unfold them.
        p.lift=10; p.flying=.5;
        const auto rising=render("rising",p);
        p.lift=20; p.flying=1;
        const auto flying=render("flying",p);
        p={}; p.yaw=-.6; p.nap=1;
        render("nap",p);
        p={}; p.yaw=.1; p.tumble=kind==BirdKind::Cockatiel?-1.43:1.43;
        p.sway=p.tumble>0?12:-12; p.lift=4; p.spread=.23;
        render("tumble",p);

        // Rising reveals pixels previously hidden by the body. Compare
        // opacity, not summed coverage, allowing for 8-bit rounding.
        const bool fades=(flying.peak<open.peak && rising.peak<=open.peak+2 &&
                          flying.peak<=rising.peak+2) ||
                         (flying.mean<open.mean && rising.mean<=open.mean+1 &&
                          flying.mean<=rising.mean+1);
        const bool soft=folded.levels>=3 && open.levels>=3;
        const bool pass=valid && follows && soft && fades && open.width()>folded.width();
        ok &= pass;
        std::printf("%s size=%d bird=%d tail=%.1f front=%.1f span=%.1f->%.1f "
                    "peak=%d/%d/%d mean=%.1f/%.1f/%.1f levels=%d/%d margin=%d\n",
                    pass?"PASS":"FAIL",size.percent,index,tailReach[index],frontReach,
                    folded.width(),open.width(),open.peak,rising.peak,flying.peak,
                    open.mean,rising.mean,flying.mean,folded.levels,open.levels,margin);
    }
    const bool distinct=std::min(tailReach[0],tailReach[1])>tailReach[2];
    if (!distinct) std::printf("FAIL size=%d long and short tail projections indistinguishable\n",
                               size.percent);
    return ok && distinct;
}
} // namespace

int main() {
    cat::ParrotRig bird;
    bool ok=true;
    for (auto size:sizes) ok &= checkSize(bird,size);
    return ok?0:1;
}
