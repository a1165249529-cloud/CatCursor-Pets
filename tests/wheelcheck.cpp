// Console regression. Only the controller receives synthetic wheel events.
// Identical clocks keep blinking, breathing and idle glances in phase.
#include "parrot.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace {
using cat::BirdKind;
constexpr double clockStart = 148000.;
struct Pet {
    int hz, tick=0;
    BirdKind kind;
    cat::CatController ctrl{960,540,.78};
    cat::ParrotMotion motion;
    cat::CatController::FrameOut p;
    cat::BirdPose bird;

    Pet(int hz, BirdKind kind, bool seated) : hz(hz), kind(kind) {
        ctrl.setBounds(1920,1080);
        ctrl.setSleepDelay(15);
        ctrl.pointerMove(960,540,clockStart);
        frame();
        advance(seated ? 6*hz : hz/2);
    }
    double now() const { return clockStart+1000.*tick/hz; }
    void frame() {
        p=ctrl.update(1./hz,now());
        bird=motion.step(p,1./hz,now(),false,kind);
    }
    void advance(int frames=1) {
        for (int i=0;i<frames;++i) { ++tick; frame(); }
    }
    std::string_view state() const { return p.state; }
    bool planted() const {
        const auto& w=p.wheel;
        return std::isfinite(w.up+w.right+w.active+p.pose.head.pitch+bird.nod) &&
               w.active>=0 && w.active<=1 && !p.returning && state()!="roll" &&
               std::abs(p.pose.root.roll)<.35 && bird.flying<.05 &&
               std::abs(bird.spin)<.02 && std::abs(bird.tumble)<.02;
    }
    double amount() const {
        return std::max({std::abs(p.wheel.up),std::abs(p.wheel.right),p.wheel.active});
    }
};

// Apply opposing inputs to two identical pets; compare actual joints against
// each other and against a third pet, which receives no wheel input.
bool vertical(int hz, BirdKind kind, bool seated, int interval) {
    Pet up(hz,kind,seated), down(hz,kind,seated), base(hz,kind,seated);
    const auto start=up.now(), x=up.p.x, y=up.p.y;
    const int last=interval ? 1000 : 0;
    int next=0, decayFrames=0;
    double peak=0, floor=1e6, drift=0, catHead=1e6, birdHead=1e6;
    double tail=0, fan=0, crest=0, delayed=0;
    bool ok=up.state()==(seated?"sit":"idle");
    for (int frame=1;frame<=int(std::ceil((last+1300)*hz/1000.));++frame) {
        const double age=frame*1000./hz;
        // Queue at the actual timestamps, including between rendered frames.
        while (next<=last && next<=age) {
            up.ctrl.scroll(0,-120,start+next);
            down.ctrl.scroll(0,120,start+next);
            next+=interval ? interval : 1;
        }
        up.advance(); down.advance(); base.advance();
        ok &= up.planted() && down.planted() && base.amount()<1e-6;
        drift=std::max({drift,std::hypot(up.p.x-x,up.p.y-y),std::hypot(down.p.x-x,down.p.y-y)});
        const double strength=std::min(up.p.wheel.up,-down.p.wheel.up);
        const double released=age-last;
        if (age>=200 && released<=320) {
            peak=std::max(peak,strength);
            floor=std::min(floor,strength);
            ok &= up.p.wheel.active>.01 && down.p.wheel.active>.01;
            // Both rigs use negative pitch for looking up.
            catHead=std::min(catHead,down.p.pose.head.pitch-up.p.pose.head.pitch);
            birdHead=std::min(birdHead,down.bird.nod-up.bird.nod);
            for (const auto* pet : {&up,&down}) {
                const auto& a=pet->p.pose.tail;
                const auto& b=base.p.pose.tail;
                tail=std::max({tail,std::abs(a.lift-b.lift),std::abs(a.side-b.side),
                               std::abs(a.curlUp-b.curlUp),std::abs(a.curlSide-b.curlSide),
                               std::abs(a.wave-b.wave)});
                fan=std::max({fan,std::abs(pet->bird.tailFan-base.bird.tailFan),
                              std::abs(pet->bird.tailSwing-base.bird.tailSwing)});
                crest=std::max(crest,std::abs(pet->bird.crest-base.bird.crest));
            }
        }
        if (released>=450 && released<=550) delayed=std::max(delayed,strength);
        if (released>320 && strength>.05*peak && strength<.95*peak) ++decayFrames;
    }
    // Opposite wheel inputs should converge again, even if their respective
    // joint offsets were accidentally left applied after the signal ended.
    const double residual=std::max({up.amount(),down.amount(),
        std::abs(up.p.pose.head.pitch-down.p.pose.head.pitch),
        std::abs(up.p.pose.tail.lift-down.p.pose.tail.lift),
        std::abs(up.p.pose.tail.side-down.p.pose.tail.side),
        std::abs(up.bird.nod-down.bird.nod),std::abs(up.bird.crest-down.bird.crest),
        std::abs(up.bird.tailSwing-down.bird.tailSwing),std::abs(up.bird.tailFan-down.bird.tailFan)});
    ok &= drift<.5 && peak>.03 && floor>.3*peak && catHead>.005 && birdHead>.005 &&
          tail>.001 && fan>.001 && (kind!=BirdKind::Cockatiel || crest>.001) &&
          delayed>.05*peak && decayFrames>=hz*.1 && residual<.02;
    std::printf("%s hz=%d bird=%d seated=%d intervalMs=%d hold=%.3f..%.3f "
                "catPitch=%.3f nod=%.3f tail=%.3f fan=%.3f crest=%.3f drift=%.3f "
                "after450ms=%.3f decayFrames=%d residual=%.4f\n",
                ok?"PASS":"FAIL",hz,int(kind),seated,interval,floor,peak,catHead,birdHead,
                tail,fan,crest,drift,delayed,decayFrames,residual);
    return ok;
}

bool reverse(int hz, bool horizontal, int delta) {
    Pet s(hz,BirdKind::Budgie,false);
    const double start=s.now(), x=s.p.x, y=s.p.y;
    double positive=0, negative=0;
    bool ok=true;
    int next=0;
    for (int i=1;i<=2*hz;++i) {
        const double ms=i*1000./hz;
        while (next<=700 && next<=ms) {
            const double d=next<400 ? delta : -delta;
            s.ctrl.scroll(horizontal?d:0,horizontal?0:-d,start+next);
            next+=100;
        }
        s.advance();
        const double value=horizontal?s.p.wheel.right:s.p.wheel.up;
        if (ms>=200 && ms<400) positive=std::max(positive,value);
        if (ms>=600 && ms<950) negative=std::min(negative,value);
        ok &= s.planted() && std::hypot(s.p.x-x,s.p.y-y)<.5;
    }
    ok &= positive>.0001 && negative<-.0001 && s.amount()<.02;
    std::printf("%s hz=%d axis=%c delta=%d forward=%.3f reverse=%.3f residual=%.4f\n",
                ok?"PASS":"FAIL",hz,horizontal?'X':'Y',delta,positive,negative,s.amount());
    return ok;
}

bool wake(int hz) {
    Pet s(hz,BirdKind::Cockatiel,true);
    s.advance(12*hz);
    bool ok=s.state()=="sleep" && s.bird.nap>.9;
    s.ctrl.scroll(0,0,s.now());
    s.advance(hz);
    ok &= s.state()=="sleep" && s.amount()<1e-6;
    s.ctrl.scroll(0,-120,s.now());
    s.advance(hz/4);
    ok &= s.state()!="sleep" && s.p.wheel.up>.01 && s.bird.nap<.2;
    s.advance(hz-hz/4);
    s.ctrl.scroll(120,0,s.now());
    for (int i=1;i<15*hz;++i) {
        s.advance();
        ok &= s.state()!="sleep" && s.state()!="lieDown" && s.state()!="roll";
    }
    s.advance(2);
    ok &= s.state()=="lieDown";
    s.advance(3*hz);
    ok &= s.state()=="sleep" && s.bird.nap>.9;
    std::printf("%s hz=%d zero ignored, scroll woke both pets, sleep reset\n",ok?"PASS":"FAIL",hz);
    return ok;
}
} // namespace

int main() {
    int total=0, failures=0;
    auto record=[&](bool pass) { ++total; if (!pass) ++failures; };
    for (int hz : {30,60,144}) {
        for (auto kind : {BirdKind::Budgie,BirdKind::Cockatiel,BirdKind::Lovebird})
            for (bool seated : {false,true})
                for (int gap : {0,100,250}) record(vertical(hz,kind,seated,gap));
        for (bool horizontal : {false,true}) for (int delta : {12,120})
            record(reverse(hz,horizontal,delta));
        record(wake(hz));
    }
    std::printf("wheel checks=%d failures=%d\n",total,failures);
    return failures?1:0;
}
