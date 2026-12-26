// Console-only motion and raster test. Real controller inputs, synthetic clock,
// no window creation, mouse hooks, input injection or saved preferences.
#include "parrot.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {
using cat::BirdKind;
using cat::BirdPose;
using cat::ClipId;

struct Size { int percent, side, anchorX, anchorY; };
constexpr Size sizes[] = {
    {38,160,80,102}, {55,200,100,127}, {78,240,120,152}, {116,300,150,190}
};

struct RasterCheck {
    cat::Canvas2D canvas;
    cat::ParrotRig rig;
    int frames = 0, bad = 0, margin = 10000;
    int eyePixels = 0, starPixels = 0, heartPixels = 0;

    void inspect(const BirdPose& pose, Size size, BirdKind kind) {
        const int side = size.side;
        if (!frames) canvas.resize(side,side);
        auto draw = [&](const BirdPose& sample) {
            canvas.resetState();
            canvas.clear();
            rig.draw(canvas,sample,size.anchorX,size.anchorY,size.percent*.01,kind);
        };
        draw(pose);
        ++frames;
        const auto* pixels = canvas.pixels();
        int ink = 0;
        for (int y=0; y<side; ++y) for (int x=0; x<side; ++x) {
            if (!(pixels[y*side+x] >> 24)) continue;
            ++ink;
            margin = std::min({margin,x,y,side-1-x,side-1-y});
        }
        if (ink<40 || !margin) ++bad;

        // Drop just one effect from the exact same pose. A nonzero motion
        // parameter with no corresponding visible pixels must not pass.
        if (frames%6!=1) return;
        std::vector<uint32_t> reference(pixels,pixels+side*side);
        auto difference = [&](double BirdPose::*field, int& peak) {
            if (pose.*field<.5) return;
            BirdPose without = pose;
            without.*field=0;
            draw(without);
            int changed=0;
            for (int i=0; i<side*side; ++i) {
                const auto a=reference[i], b=canvas.pixels()[i];
                if (a==b) continue;
                for (int shift=0; shift<32; shift+=8) {
                    if (std::abs(int((a>>shift)&255)-int((b>>shift)&255))>=10) {
                        ++changed;
                        break;
                    }
                }
            }
            peak=std::max(peak,changed);
        };
        difference(&BirdPose::spiral,eyePixels);
        difference(&BirdPose::stars,starPixels);
        difference(&BirdPose::hearts,heartPixels);
    }
};

bool exercise(BirdKind kind, Size size, int fps, ClipId action, bool gesture) {
    const bool dizzy=action==ClipId::SpinFall;
    const std::string_view goal=cat::CatClips::instance().meta(action).name;
    const std::string_view other=cat::CatClips::instance().meta(
        dizzy ? ClipId::Purr360 : ClipId::SpinFall).name;
    const double scale=size.percent*.01, dt=1./fps;
    // Use frame-aligned triangular strokes, with no direct trigger in
    // gesture mode. Reversing on frame boundaries avoids sampling aliasing.
    const int stroke=std::max(2,int(std::lround((dizzy?.10:.265)*fps)));
    const double travel=dizzy ? 168. : 48.;
    const double startX=gesture ? 960.-travel/2 : 960.;
    cat::CatController ctrl(startX,540.,scale);
    ctrl.setBounds(1920,1080);
    cat::ParrotMotion bird;
    RasterCheck raster;
    const bool render=!gesture && fps==60;
    constexpr double start=100000;
    ctrl.pointerMove(startX,540,start);
    const auto initial=bird.step(ctrl.update(dt,start),dt,start,false,kind);
    if (!gesture) ctrl.trigger(action);

    int entered=0, active=0, settled=0, visible=0;
    bool invalid=false, wrong=false;
    double spiral=0, stars=0, tumble=0, bias=0, joy=0, hearts=0, residual=0;
    // Stop moving when the detector fires. Allow the controller to finish
    // naturally before judging recovery; the loop bound is only a timeout.
    for (int i=1; i<=fps*12; ++i) {
        const double ms=start+1000.*i/fps;
        if (gesture && !entered && i<=stroke*8) {
            const double u=1.-std::abs((i%(2*stroke))/double(stroke)-1.);
            ctrl.pointerMove(startX+travel*u,540,ms);
        }
        const auto& p=ctrl.update(dt,ms);
        const auto b=bird.step(p,dt,ms,false,kind);
        const std::string_view state=p.state;
        if (state==other) wrong=true;
        if (state==goal) {
            if (!entered) entered=i;
            ++active;
        }
        for (double v : {b.spiral,b.stars,b.joy,b.hearts})
            invalid |= !std::isfinite(v) || v<-.001 || v>1.001;
        invalid |= !std::isfinite(b.tumble+b.wingBias+b.yaw+b.bank+b.lift+p.x+p.y);
        spiral=std::max(spiral,b.spiral);
        stars=std::max(stars,b.stars);
        tumble=std::max(tumble,std::abs(b.tumble));
        bias=std::max(bias,std::abs(b.wingBias-initial.wingBias));
        joy=std::max(joy,b.joy);
        hearts=std::max(hearts,b.hearts);
        if (dizzy ? (b.spiral>.5 && b.stars>.5) : (b.joy>.5 && b.hearts>.5)) ++visible;
        if (render) raster.inspect(b,size,kind);

        residual=std::max({b.spiral,b.stars,b.joy,b.hearts,b.dazed,
                           std::abs(b.tumble),std::abs(b.wingBias-initial.wingBias)});
        if (entered && (state=="idle" || state=="sit") && residual<.04)
            ++settled;
        else settled=0;
        if (settled>=fps/2) break;
    }
    bool ok=entered && active>1 && visible>1 && !invalid && !wrong && settled>=fps/2;
    if (dizzy) ok &= spiral>.55 && stars>.55 && tumble>.5 && bias>.03;
    else ok &= joy>.5 && hearts>.5;
    if (render) {
        ok &= raster.frames>0 && !raster.bad && raster.margin>=1;
        if (dizzy) ok &= raster.eyePixels>=2 && raster.starPixels>=6;
        else ok &= raster.heartPixels>=4;
    }
    std::printf("%s bird=%d size=%d hz=%d source=%s action=%s startFrame=%d active=%d "
                "spiral=%.2f stars=%.2f tumble=%.2f bias=%.2f joy=%.2f hearts=%.2f "
                "visible=%d recovered=%d residual=%.3f invalid=%d wrong=%d",
                ok?"PASS":"FAIL",int(kind),size.percent,fps,gesture?"pointer":"clip",
                goal.data(),entered,active,spiral,stars,tumble,bias,joy,hearts,
                visible,settled>=fps/2,residual,invalid,wrong);
    if (render) std::printf(" rendered=%d bad=%d margin=%d changedPixels(eyes,stars,hearts)=%d,%d,%d",
                            raster.frames,raster.bad,raster.margin,
                            raster.eyePixels,raster.starPixels,raster.heartPixels);
    std::puts("");
    return ok;
}
bool interruptWithMillet() {
    cat::CatController ctrl(600,360,.78);
    cat::ParrotMotion motion;
    const auto kind=BirdKind::Lovebird;
    ctrl.trigger(ClipId::SpinFall);
    for(int i=0;i<125;++i)
        motion.step(ctrl.update(.02,10000+i*20),.02,10000+i*20,false,kind);
    ctrl.setForaging(true);
    for(int i=0;i<80;++i) {
        const double ms=12500+i*20;
        ctrl.pointerMove(600+36.*std::abs(i%10-5),360,ms);
        const auto& f=ctrl.update(.02,ms);
        const auto b=motion.step(f,.02,ms,true,kind);
        if(!f.foraging || b.tumble || b.spiral || b.stars || b.hearts || b.joy) return false;
    }
    ctrl.setForaging(false);
    for(int i=0;i<70;++i) {
        const double ms=14100+i*20;
        ctrl.pointerMove(600+36.*std::abs(i%10-5),360,ms);
        const auto& f=ctrl.update(.02,ms);
        if(!f.foraging && std::string_view(f.state)=="spinFall")return true;
    }
    return false;
}
} // namespace

int main() {
    int failed=0, total=0;
    for (auto kind : {BirdKind::Budgie,BirdKind::Cockatiel,BirdKind::Lovebird})
        for (const auto size : sizes)
            for (int fps : {30,60,144})
                for (auto action : {ClipId::SpinFall,ClipId::Purr360})
                    for (bool gesture : {true,false}) {
                        ++total;
                        if (!exercise(kind,size,fps,action,gesture)) ++failed;
                    }
    std::printf("reactions=%d failed=%d\n",total,failed);
    const bool millet=interruptWithMillet();
    std::printf("%s interrupt, suppress and resume during millet drag\n",millet?"PASS":"FAIL");
    return (failed || !millet) ? 1 : 0;
}
