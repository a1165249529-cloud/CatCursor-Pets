#pragma once
#include "rest_walk.h"

namespace cat {

// Footprints live on the ground plane. Y on the screen is foreshortened,
// so turning and walking towards the viewer both move the toe anchors.
class FootPairGait {
    struct Point {
        double x=0,z=0;
        Point operator+(Point p) const {return {x+p.x,z+p.z};}
        Point operator-(Point p) const {return {x-p.x,z-p.z};}
        Point operator*(double s) const {return {x*s,z*s};}
        double length() const {return std::hypot(x,z);}
    };
    struct Foot { Point at,neutral,velocity; double yaw=0,release=0; };
    Foot feet[2]{};
    Point start{};
    double startYaw=0,startLift=0,scale=0,elapsed=0,duration=0,height=0;
    double quiet=0,speed=0,weight=0;
    int moving=-1,next=0;
    static double ease(double t) {
        t=std::clamp(t,0.,1.);
        return t*t*(3.-2.*t);
    }

public:
    struct Result {
        RestWalk::Step feet[2]{};
        double moving=0,impulse=0;
    };
    void reset(){ *this={}; }

    Result advance(double x,double z,double yaw,double size,double dt,double tempo,
                   double halfWidth=10.,double reach=4.) {
        Result result;
        const double sn=std::sin(yaw),cs=std::cos(yaw);
        const Point center{x,z};
        const Point right{cs,-sn}, forward{sn,cs};
        const Point nominal[2]={center+forward*reach-right*halfWidth,center+forward*reach+right*halfWidth};
        if(std::abs(scale-size)>1e-5) {
            reset();
            scale=size;
            for(int i=0;i<2;++i) feet[i]={nominal[i],nominal[i],{},yaw};
            return result;
        }

        double travel=0,error[2]{};
        const double filter=-std::expm1(-dt/.045);
        for(int i=0;i<2;++i) {
            auto& foot=feet[i];
            const Point delta=nominal[i]-foot.neutral;
            foot.neutral=nominal[i];
            foot.velocity=foot.velocity+(delta*(1./dt)-foot.velocity)*filter;
            travel=std::max(travel,delta.length());
            error[i]=(nominal[i]-foot.at).length();
        }
        quiet=travel<.015 ? quiet+dt : 0.;
        speed+=(travel/dt-speed)*filter;
        // Tiny corrections accumulate under a planted foot. A committed step
        // always finishes, even if the cursor stops halfway through it.
        if(moving<0) {
            const double limit=quiet>.08 ? 1.8 : 3.8;
            int i=next;
            if(feet[i].release==0 && error[i]<limit && error[1-i]>=limit) i=1-i;
            if(error[i]>=limit || feet[i].release>0) {
                moving=i;
                next=1-i;
                start=feet[i].at;
                startYaw=feet[i].yaw;
                startLift=5.*ease(feet[i].release);
                feet[i].release=0;
                elapsed=0;
                const double pace=ease((speed-16.)/158.);
                duration=(quiet>.065 ? .139 : .209-.091*pace)/tempo;
                height=(quiet>.065 ? 4. : 6.7+1.6*pace);
            }
        }

        if(moving>=0) {
            elapsed+=dt;
            const double t=std::min(1.,elapsed/duration);
            const double f=ease(t);
            auto& foot=feet[moving];
            // Lead the hip by half a stride on touchdown. Shorten the lead
            // immediately on a stop or a reversal instead of taking a stale step.
            Point lead=foot.velocity*(duration*(1.48-t));
            lead=lead*(std::min(1.,14./std::max(.001,lead.length()))*(1.-ease(quiet/.06)));
            const Point trail=start-foot.neutral;
            foot.at=foot.neutral+trail*((1.-f)*std::min(1.,18./std::max(.001,trail.length())))+lead*f;
            foot.yaw=startYaw+CatPose::wrap(yaw-startYaw)*f;
            const double wave=std::sin(PI*t);
            result.feet[moving].lift=height*wave*wave+startLift*(1.-ease(t*2.));
            result.impulse=-std::sin(TAU*t)*wave*(height/7.5);
            if(t>=1.) moving=-1;
        }
        for(int i=0;i<2;++i) {
            auto& foot=feet[i];
            const Point delta=foot.at-foot.neutral;
            auto& out=result.feet[i];
            const double lateral=delta.x*cs-delta.z*sn, forwardOffset=delta.x*sn+delta.z*cs;
            out.x=std::clamp(lateral,-6.,6.);
            out.z=std::clamp(forwardOffset,-16.,16.);
            out.yaw=std::clamp(CatPose::wrap(foot.yaw-yaw),-.48,.48);
            if(i!=moving) {
                // A tiny bird running towards the camera can cover more than
                // a leg's reach per step. Push off early into a short bound
                // and fold the trailing toes, keeping the wings tucked.
                if(foot.release>0 || std::abs(lateral)>6. || std::abs(forwardOffset)>16.) {
                    foot.release=std::min(1.,foot.release+dt/.063);
                    const double tuck=ease(foot.release);
                    out.lift=5.*tuck;
                    out.z*=1.-.26*tuck;
                    out.x*=1.-.18*tuck;
                }
                foot.at=foot.neutral+right*out.x+forward*out.z;
                foot.yaw=yaw+out.yaw;
            }
            if(quiet>.16 && moving<0 && error[0]<1.8 && error[1]<1.8) {
                const double relax=1.-ease((quiet-.16)/.12);
                out.x*=relax; out.z*=relax; out.yaw*=relax;
                foot.at=foot.neutral+right*out.x+forward*out.z;
                foot.yaw=yaw+out.yaw;
            }
        }
        const double target=quiet<.06 ? ease(speed/65.) : 0.;
        weight+=(target-weight)*(-std::expm1(-dt/.065));
        result.moving=weight;
        return result;
    }
};

} // namespace cat
