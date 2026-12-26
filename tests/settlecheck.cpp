// Console regression. Synthetic timestamps and public pose data only.
#include "parrot.h"
#include <cstdio>
#include <string_view>
#include <vector>

namespace {
struct Approach { const char* name; int dx, dy; };
constexpr Approach right{"right", 340, 0};
constexpr Approach paths[] = {right, {"left", -340, 0}, {"up", 0, -230}, {"down", 0, 230}};

struct Sample {
    double x, y, yaw;
    double distance(const Sample& other) const { return std::hypot(x-other.x, y-other.y); }
    double angle(const Sample& other) const { return std::abs(cat::CatPose::wrap(yaw-other.yaw)); }
};

struct Simulation {
    int fps, size;
    double scale, dt;
    int tick = 0;
    cat::CatController ctrl;
    cat::ParrotMotion bird;
    cat::BirdPose pose;
    cat::CatController::FrameOut p;
    std::string_view state;

    Simulation(int hz, int percent, Approach path)
        : fps(hz), size(percent), scale(percent*.01), dt(1./hz),
          ctrl(960.-path.dx, 540.-path.dy, scale) {
        ctrl.setBounds(1920, 1080);
        for (int i=0; i<=fps; ++i) {
            const double f = 1. - double(i)/fps;
            frame(true, 960-path.dx*f, 540-path.dy*f);
        }
    }
    void frame(bool move=false, double x=960, double y=540) {
        const double now = 120000. + 1000.*tick++/fps;
        if (move) ctrl.pointerMove(x,y,now);
        p = ctrl.update(dt,now);
        pose = bird.step(p,dt,now,false);
        state = p.state;
    }
    Sample sample() const {
        // Express ground distances in model units for all four sizes.
        return {(p.x-960)/scale, (p.y-540)/scale, p.pose.root.yaw};
    }
};

bool exercise(int fps, int size, Approach path) {
    Simulation s(fps, size, path);
    Sample held{}, prev = s.sample();
    const Sample stopped = prev;
    std::vector<Sample> route;
    int first = -1, moving = 0, feet = 0;
    double drift = 0, yawDrift = 0, speed = 0, turnRate = 0, flight = 0, pawLift = 0;
    bool early = false, fellAsleep = false, invalid = false;
    // Reconstruct four paw contacts and two bird footprints in the ground
    // plane. The planted ones must remain fixed, even when the body pivots.
    struct Contact { double x=0, z=0; bool down=false; } prevContact[6];
    double slip=0;
    const int holdFrame = int(std::ceil(.24 * fps));
    for (int i=1; i<=7*fps; ++i) {
        s.frame();
        const auto cur = s.sample();
        const double age = i*s.dt;
        const double delta = cur.distance(prev);
        invalid |= !std::isfinite(cur.x + cur.y + cur.yaw + s.pose.yaw + s.pose.flying);
        fellAsleep |= s.state=="lieDown" || s.state=="sleep" || s.pose.nap>.01;
        if (i == holdFrame) held = cur;
        if (age < 2.95) {
            early |= s.p.returning;
            if (i >= holdFrame) {
                drift = std::max(drift,cur.distance(held));
                yawDrift = std::max(yawDrift,cur.angle(held));
            }
        } else {
            route.push_back(cur);
            speed = std::max(speed,delta * fps);
            turnRate = std::max(turnRate,cur.angle(prev) * fps);
        }
        if (s.p.returning) {
            if (first < 0) first = i;
            int catDown=0,birdDown=0;
            for(int j=0;j<6;++j) {
                const int b=j-4;
                const bool cat=j<4;
                const auto& paw=s.p.pose.leg(cat?j:0);
                const double x=cat?paw.x:(b?10.:-10.)+s.pose.stepX[b];
                const double z=cat?paw.z:4.+s.pose.stepZ[b];
                const bool down=(cat?paw.y:s.pose.stepLift[b])<1.e-8;
                const double cs=std::cos(cur.yaw),sn=std::sin(cur.yaw);
                const double wx=cur.x+x*cs+z*sn;
                const double wz=cur.y/cat::CatRig::SE+z*cs-x*sn;
                auto& last=prevContact[j];
                if(down && last.down) slip=std::max(slip,std::hypot(wx-last.x,wz-last.z));
                last={wx,wz,down};
                if(down) (cat?catDown:birdDown)++;
            }
            invalid |= catDown<2 || birdDown<1 || slip>1.e-5;
            flight = std::max(flight,s.pose.flying);
            const auto& foot = s.pose.stepLift;
            if (foot[0] > foot[1]+.001) feet |= 1;
            if (foot[1] > foot[0]+.001) feet |= 2;
            if (s.state=="walk" && delta>.001) {
                ++moving;
                for (int leg=0; leg<4; ++leg)
                    pawLift = std::max(pawLift, double(s.p.pose.leg(leg).y));
            }
        }
        prev = cur;
    }
    const Sample end = s.sample();
    // Measure the last turn only after the pet has reached the destination.
    // Turning in a circle around the cursor fails this check.
    double inPlace = 0;
    for (auto it=route.rbegin(); it!=route.rend() && it->distance(end)<1.5; ++it)
        inPlace = std::max(inPlace, it->angle(end));
    const double yaw = cat::CatPose::wrap(end.yaw);
    const double away = s.p.away / s.scale;
    bool ok = !invalid && !early && !fellAsleep && drift<1.0 && yawDrift<.055 &&
              stopped.angle(held)<.18 && stopped.distance(held)<50 &&
              !s.p.returning && s.state=="sit" && speed<440 && turnRate<20 &&
              away<6 && yaw<-.35 && yaw>-1.7 && flight<.20;
    // Approaching from the right can already put the pet on its resting side.
    if (path.dx>=0) {
        ok &= first*s.dt >= 2.95 && first*s.dt <= 3.15 && moving*s.dt>.05 &&
              held.distance(end)>8 && feet==3 && pawLift>.25;
        if (path.dx>0) ok &= inPlace>.35;
    }
    std::printf("%s %3dHz %3d%% %-5s drift=%.3f yawDrift=%.2fdeg start=%.3fs "
                "walk=%.3fs stepMask=%d paw=%.2f flight=%.2f speed=%.1f turnRate=%.1f "
                "turnAtRest=%.1fdeg yaw=%.1fdeg end=%s gap=%.2f\n",
                ok?"PASS":"FAIL", fps,size,path.name,drift,yawDrift/cat::DEG,first*s.dt,
                moving*s.dt,feet,pawLift,flight,speed,turnRate,inPlace/cat::DEG,
                yaw/cat::DEG,s.p.state,away);
    if (path.dx>0) {
        // Count sleep from the last mouse movement, not the end of the walk.
        bool sleepOk = true;
        for (int i=7*fps+1; i<=33*fps; ++i) {
            s.frame();
            if (i<30*fps && (s.state=="lieDown" || s.state=="sleep")) sleepOk=false;
            if (i==30*fps+1 && s.state!="lieDown") sleepOk=false;
        }
        sleepOk &= s.state=="sleep" && s.pose.nap>=.95 && s.p.pose.fx.zzz>=.8;
        std::printf("%s %dHz %d%% sleep at 30s, final=%s nap=%.2f\n",
                    sleepOk?"PASS":"FAIL",fps,size,s.p.state,s.pose.nap);
        ok &= sleepOk;
    }
    return ok;
}

bool interrupt(int fps, int size) {
    Simulation s(fps, size, right);
    for (int i=0; i<fps*2; ++i) s.frame();
    const auto held = s.sample();
    for (int i=0; i<fps*3; ++i) {
        s.frame();
        if (!s.p.returning || s.sample().distance(held)<4) continue;
        // Redirect during translation and ensure the old path is discarded.
        const double before=s.p.x;
        for (int f=1; f<=fps; ++f) {
            s.frame(true,960-300.*f/fps,540+120.*f/fps);
            if (s.p.returning) return false;
        }
        for (int f=1; f<=fps*2; ++f) {
            s.frame();
            if (s.p.returning || s.state=="sit") return false;
        }
        return before - s.p.x > 180 && std::hypot(s.p.x-660, s.p.y-660)<65*s.scale;
    }
    return false;
}
} // namespace

int main() {
    bool ok=true;
    for (int fps : {30,60,144}) for (int size : {38,55,78,116}) {
        for (auto path : paths) ok &= exercise(fps,size,path);
        const bool resumed=interrupt(fps,size);
        std::printf("%s %3dHz %3d%% interrupted walk and resumed chase\n",resumed?"PASS":"FAIL",fps,size);
        ok &= resumed;
    }
    return ok ? 0 : 1;
}
