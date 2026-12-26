#pragma once
#include "cat_controller.h"
#include "bird_gait.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace cat {

enum class BirdKind { Budgie, Cockatiel, Lovebird };

// Base pose in model units. All angles are radians. The three species
// share ground tracking and gesture timing, but have different follow-through.
struct BirdPose {
    double yaw = .76, headYaw = 0, tilt = 0, sweep = 0;
    double stepLift[2]{}, stepX[2]{}, stepZ[2]{}, stepYaw[2]{};
    double stepBob=0, stepLean=0, stepReach=0;
    double flying = 0, beat = 0, bank = 0, lift = 0, breath = 0;
    double glance = 0, blink = 0, nap = 0, peck = 0, beak = 0, spin = 0;
    double dazed = 0, hearts = 0, fxPhase = 0, spark = 0, holding = 0;
    double spiral=0, eyeAngle=0, stars=0, orbit=0, tumble=0, impact=0;
    double joy=0, cheek=0, puff=0, crest=0, tailFan=0, tailSwing=0;
    double wingBias=0, wingLift=0, spread=0, wingTwist=0;
    double sway=0, crouch=0, nod=0, headBob=0, feetTuck=0, pedal=0;
    double kick=0, heartPhase=0, gleam=0;
};

class ParrotMotion {
    using Frame = CatController::FrameOut;
    bool ready=false;
    double oldHotX=0,oldHotY=0,oldMs=0;
    double neck=0,rollBank=0,oldYaw=0,flight=0,phase=0,nap=0,grip=0;
    double click=-1e6,airSince=-1e6,landed=-1e6;
    double pointerSpeed=0,fastTime=0,slowTime=0,altitude=0;
    double tailLag=0,crestLag=0;
    bool airborne=false;
    FootPairGait gait;
    FootPairGait::Result stride{};
    double awakeTime=0,breathPhase=0;
    int button=0;
    static double sat(double x) { return std::clamp(x,0.,1.); }
    static double curve(double t) {t=sat(t);return t*t*(3-2*t);}
    static double rise(double t,double start,double end) {return curve((t-start)/(end-start));}
    static double window(double t,double a,double b,double c,double d) {
        return rise(t,a,b)*(1-rise(t,c,d));
    }
    static double bell(double t,double peak,double radius) {return 1-curve(std::abs(t-peak)/radius);}
    static double approach(double value,double target,double dt,double tau) {
        return value+(target-value)*(-std::expm1(-dt/tau));
    }

    // Flight is a decision about the cursor in screen space, independent
    // of sprite size. Use actual sample time, not the capped animation dt.
    void updateFlight(double travel,double seconds,double dt,double ms,bool forced,bool blocked) {
        constexpr double takeoff=245., landing=155.;
        pointerSpeed=blocked ? 0. : approach(pointerSpeed,travel/seconds,seconds,.052);
        fastTime=pointerSpeed>takeoff ? fastTime+dt : 0.;
        slowTime=pointerSpeed<landing ? slowTime+dt : 0.;
        const bool takeWing=fastTime>=.05 || pointerSpeed>435. || travel>42.;
        if(blocked) {
            airborne=false;
            fastTime=slowTime=0;
        } else if(forced || takeWing) {
            if(!airborne) airSince=ms;
            airborne=true;
            slowTime=0;
        } else if(airborne && slowTime>=.085 && ms-airSince>=175.) {
            airborne=false;
        }
        const double before=altitude;
        altitude=sat(altitude+dt*(airborne?1./.145:-1./.205));
        flight=curve(altitude);
        if(before>0 && altitude==0 && !blocked)landed=ms;
    }

    void walk(BirdPose& b,const Frame& p,double dt,BirdKind kind) {
        const bool budgie=kind==BirdKind::Budgie, tiel=kind==BirdKind::Cockatiel;
        const double scale=std::max(.05,p.scale);
        if(flight==0)
            stride=gait.advance(p.x/scale,p.y/(scale*CatRig::SE),b.yaw,scale,dt,
                                budgie?1.085:(tiel?.91:1.));
        // Blend from the last real step into the tucked feet on takeoff.
        const double ground=1.-rise(flight,0.,.65);
        for(int i=0;i<2;++i) {
            const auto& toe=stride.feet[i];
            b.stepLift[i]=toe.lift*ground; b.stepX[i]=toe.x*ground;
            b.stepZ[i]=toe.z*ground; b.stepYaw[i]=toe.yaw*ground;
        }
        const double lift=b.stepLift[0]+b.stepLift[1];
        const double transfer=(b.stepLift[0]-b.stepLift[1])/8.;
        b.stepBob=lift*(tiel?.205:(budgie?.30:.355));
        b.stepLean=transfer*(tiel?.055:(budgie?.075:.114));
        // The head steadies during weight transfer and darts forward on
        // footfall. The tail and the cockatiel's crest follow a beat later.
        b.bank+=.065*stride.moving*ground;
        b.stepReach=(tiel?1.85:2.35)*stride.impulse*ground;
        b.headBob-=b.stepBob*.58;
        b.nod+=.055*stride.impulse*ground;
        b.glance-=b.stepLean*.5;
        tailLag=approach(tailLag,transfer*(budgie?.19:.14),dt,.059);
        crestLag=approach(crestLag,.14*stride.impulse*ground-.035*b.stepBob,dt,.071);
        b.tailSwing+=tailLag*ground;
        b.crest+=crestLag*ground;
    }

    // 3.6 s: recoil, pinwheel, stagger, land on one wing, get up and shake.
    // Phase comes from the gesture controller; no frame counters or sleeps.
    static void dizzy(BirdPose& b,const Frame& p,BirdKind kind) {
        const double t=p.actionPhase;
        const double weight=window(t,0,.06,.955,1);
        const double accent=kind==BirdKind::Budgie?1.:kind==BirdKind::Cockatiel?.92:1.12;
        const double windup=bell(t,.048,.048);
        const double fly=window(t,.045,.123,.304,.415);
        const double spin=rise(t,.045,.392);
        const double brace=window(t,.336,.406,.515,.582);
        const double fall=rise(t,.504,.593);
        const double down=fall*(1-rise(t,.795,.89));
        const double bounce=bell(t,.629,.040);
        const double daze=window(t,.565,.65,.81,.893);
        const double right=bell(t,.855,.072);
        const double shake=window(t,.865,.898,.956,.996);
        const double wobble=std::sin(TAU*6.1*(t-.355));
        const double panic=TAU*(t*(kind==BirdKind::Budgie?18.:kind==BirdKind::Lovebird?15.:16.5)+.07);
        const double struggle=TAU*(kind==BirdKind::Lovebird?11.5:10.)*(t-.61);
        const double flutter=std::sin(panic);
        const double foot=std::sin(struggle);
        const double rattle=shake*std::sin(TAU*21.5*(t-.872));
        const double hit=bell(t,.59,.037);
        b.hearts=b.joy=b.spark=b.peck=b.spin=b.nap=0;
        b.dazed=window(t,.11,.213,.834,.926);
        b.spiral=window(t,.101,.166,.841,.892);
        b.eyeAngle=TAU*(4.3*t+spin*.58);
        b.stars=window(t,.323,.414,.828,.93);
        b.orbit=TAU*(3.48*t+.1);
        b.impact=sat((t-.575)/.103);
        // Face the viewer as the rotation slows. The body and head do not
        // spin rigidly together: the neck trails a turn and then overshoots.
        const double front=window(t,.32,.42,.866,.992);
        b.yaw=p.heading+2*TAU*spin-.40*windup+
              CatPose::wrap(-.08-p.heading)*front+.19*wobble*brace;
        b.headYaw=b.headYaw*(1-weight)-.34*fly+.25*wobble*brace+
                  .12*foot*daze+.57*rattle;
        b.glance=b.glance*(1-weight)+.18*windup-.27*fly*flutter
                -.32*brace*std::cos(TAU*6.1*(t-.355))+.27*down+.13*foot*daze-.23*rattle;
        b.nod=.24*windup-.12*fly+.20*hit+.15*foot*daze-.12*right;
        b.tilt=b.tilt*(1-weight)+.23*fly*std::sin(TAU*spin*2)+.33*brace*wobble;
        b.tumble=1.43*down+.13*hit-.17*bounce+.06*daze*foot-.16*bell(t,.898,.047);
        b.bank=b.bank*(1-weight)+.11*fly+.13*brace+.12*down-.13*right;
        b.sway=6.5*fly*std::sin(TAU*spin*2)+8.6*brace*wobble+12*down+2*right;
        b.crouch=.9*windup+.535*bell(t,.412,.046)+.52*hit+.55*bell(t,.91,.035);
        b.puff=accent*(.27*fly+.62*brace+.56*down+.57*shake);
        b.lift=b.lift*(1-weight)+fly*(16.5+3.3*flutter)+
               brace*std::abs(wobble)*3.1+4*down+5*bounce+10*right;
        b.flying=b.flying*(1-weight)+fly*.76;
        b.feetTuck=fly*.85;
        b.pedal=daze*foot;
        b.kick=brace*wobble;
        // The high wing paddles and the low wing folds against the floor.
        b.wingBias=fly*.145*std::cos(panic)-brace*wobble*.33-
                   down*(.22+.11*foot)-.20*right;
        b.spread=.57*brace+.23*down+.53*right;
        b.beat=(fly+brace+right)>.03 ? flutter*.75 : .4*foot;
        b.wingLift=.45*down-.12*brace;
        b.wingTwist=.54*brace*std::cos(panic)+.28*down*foot;
        b.sweep=std::cos(panic);
        b.tailFan=.83*fly+brace+.6*right;
        b.tailSwing=accent*(.34*fly*flutter-.45*brace*wobble+.26*daze*foot+.28*rattle);
        b.crest=windup*.52-.28*fly+.39*brace*wobble+.55*down+.28*foot*daze-.22*rattle;
        b.beak=sat(.12*fly+.72*brace+.51*down+.32*daze*foot+.44*right);
        b.blink=std::max({b.blink*(1-weight),windup,shake,bell(t,.978,.015)});
        if(kind==BirdKind::Cockatiel) {
            // Catch the fall on the other wing and let the tall crest
            // flick forward a fraction after the head stops shaking.
            b.tumble*=-1; b.wingBias*=-1; b.wingTwist*=-1; b.sway*=-1;
            b.glance-=.54*down+.26*foot*daze;
            b.pedal*=-1;
            b.crest+=.23*bell(t,.958,.036)-.16*bell(t,.985,.015);
        }
    }

    // The happy spin has its own footwork: a crouch stores the energy for
    // each hop, the tail opens on takeoff and the wings fold on landing.
    static void happy(BirdPose& b,const Frame& p,BirdKind kind) {
        const double t=p.actionPhase;
        const double joy=window(t,.01,.123,.857,.992);
        const double accent=kind==BirdKind::Lovebird?1.24:1.;
        const double u=TAU*(4*t-.22+(kind==BirdKind::Budgie?.085:kind==BirdKind::Lovebird?-.11:0));
        const double spring=std::sin(u);
        const double hop=std::max(0.,spring);
        const double land=std::max(0.,-spring);
        b.joy=joy;
        b.spiral=b.stars=b.spark=b.peck=0;
        b.hearts=window(t,.046,.17,.825,.992);
        b.heartPhase=t*2.7;
        b.cheek=joy;
        b.blink*=1-joy;
        b.nap=0;
        b.flying*=1-joy;
        b.tilt*=1-joy;
        b.bank=.12*land*joy;
        b.lift=b.lift*(1-joy)+accent*joy*(11*hop+2*hop*hop);
        b.crouch=land*joy*.72;
        b.sway=4.5*joy*std::sin(u*.5);
        b.headYaw+=.24*joy*std::cos(u*.5);
        b.glance+=.31*joy*std::sin(.5*u+.4);
        b.nod=.14*joy*std::sin(u-.50);
        b.headBob=joy*(3.8*hop-2.3*land);
        b.puff=joy*accent*(.55+.23*land);
        b.feetTuck=.62*hop*joy;
        b.kick=joy*hop*std::cos(.5*u);
        b.spread=joy*(.27+.49*hop);
        b.wingBias=.22*joy*std::cos(.5*u);
        b.beat=std::sin(u+.65);
        b.sweep=std::cos(u+.65);
        b.wingLift=.17*joy;
        b.beak=joy*(.26+.58*hop);
        b.crest=joy*(.29*std::sin(u-.75)-.18);
        b.tailSwing=.40*joy*std::cos(u-.48);
        b.tailFan=joy*(.5+.4*hop);
    }

    void details(BirdPose& b,const Frame& p,double dt,double ms,BirdKind kind) {
        const double age=ms-click;
        const double free=(1-b.flying)*(1-b.nap);
        const double idle=!p.returning && b.stepBob==0 && p.wheel.active==0 && (std::strcmp(p.state,"sit")==0 ||
                                          std::strcmp(p.state,"idle")==0) ? free : 0;
        if (idle>.85) awakeTime+=dt; else awakeTime=0;
        const double t=std::fmod(awakeTime,8.7);
        const double look=idle*(window(t,.53,.80,1.38,1.66)-window(t,4.4,4.7,5.21,5.5));
        const double fluff=idle*window(t,2.72,2.9,3.18,3.59);
        const double twitch=fluff*std::sin(38*t);
        const double tail=kind==BirdKind::Budgie?1.3:1.;
        b.glance+=look*.24+.105*twitch;
        b.nod+=.105*look-.09*fluff+.245*b.nap;
        b.headYaw+=.17*look-.09*twitch;
        b.puff+=fluff*(.66+.18*twitch)+.25*b.nap;
        // Draw one foot into the belly while the bird sleeps.
        b.headYaw-=.36*b.nap;
        b.headBob-=2.8*b.nap;
        b.kick=.94*b.nap;
        b.crest+=.12*b.nap;
        b.crest+=.18*look+.32*twitch-.17*fluff;
        b.tailSwing+=tail*(.18*twitch-.17*look);
        b.tailFan+=.48*fluff;
        b.spread+=.14*fluff;
        b.wingBias+=.10*twitch;
        b.headBob+=.82*look+1.25*fluff;
        if (age>=0 && age<670) {
            const double recoil=bell(age,268,134);
            const double prep=bell(age,55,55);
            const double clickBeat=window(age,0,110,165,380);
            const double side=button==1?-1.:1.;
            b.glance+=side*(-.17*prep+.19*clickBeat-.085*recoil);
            b.crest+=.32*clickBeat-.17*recoil;
            b.headYaw+=side*.23*clickBeat;
            b.tailSwing-=side*.26*clickBeat;
            b.tailFan+=.44*clickBeat;
            b.crouch+=.48*clickBeat;
            b.headBob+=2.1*prep+2.2*recoil;
            if(button==2) {
                b.heartPhase=age/560.;
                b.joy=b.hearts;
                b.cheek=b.hearts;
                b.lift+=bell(age,187,148)*7;
                b.puff+=.45*recoil;
            } else {
                b.spread+=.22*clickBeat;
                b.wingBias+=side*.18*clickBeat;
            }
        }
        const auto& wheel=p.wheel;
        if(wheel.active>0) {
            b.nod-=.51*wheel.up;
            b.headBob+=4.*wheel.up;
            b.headYaw+=.32*wheel.right+.05*wheel.active;
            b.glance+=.055*wheel.flick;
            b.crest+=-.32*wheel.up+.19*wheel.flick;
            b.tailSwing+=.37*wheel.sway;
            b.tailFan+=.78*wheel.active;
            b.puff+=.22*wheel.active;
        }
    }
public:
    void press(double ms, int which) { click=ms; button=which; }
    BirdPose step(const CatController::FrameOut& p, double dt, double ms, bool held,
                  BirdKind kind=BirdKind::Budgie,bool visiblePath=false) {
        dt=std::clamp(dt,.001,.05);
        const bool tumbling=std::strcmp(p.state,"spinFall")==0;
        const bool dancing=std::strcmp(p.state,"purr360")==0;
        const double yaw = tumbling ? p.heading : p.pose.root.yaw;
        const bool continuous=ready && ms>oldMs && ms-oldMs<250;
        const double seconds=continuous ? (ms-oldMs)*.001 : dt;
        const double travel=continuous ? std::hypot(p.hotX-oldHotX,p.hotY-oldHotY) : 0.;
        if (!continuous) {
            ready=true;
            oldYaw=yaw;
            gait.reset();
            stride={};
            airborne=false;
            pointerSpeed=fastTime=slowTime=altitude=0.;
        }
        oldHotX=p.hotX; oldHotY=p.hotY; oldMs=ms;
        // Follow the continuous azimuth used by the cat's ground-plane
        // controller. The neck leads a turn, the wing tips follow it.
        const double turn=std::clamp(CatPose::wrap(yaw-oldYaw)/std::max(dt,.001),-9.,9.);
        oldYaw=yaw;
        neck=approach(neck,.038*turn+std::clamp(.6*p.pose.head.yaw,-.25,.25),dt,.065);
        rollBank=approach(rollBank,turn*.041,dt,.105);
        const double t=ms*.001;
        const double age=ms-click;
        const bool sleep=!held && std::strcmp(p.state,"sleep")==0;
        const bool resting=!held && std::strcmp(p.state,"lieDown")==0;
        nap=approach(nap, sleep?1.0:(resting?.65:0.0),dt,sleep||resting?.27:.07);
        const bool plannedSteps=p.returning && !visiblePath;
        const bool special=plannedSteps || tumbling || dancing || sleep || resting;
        const bool jump=button==2 && age>=0 && age<360;
        updateFlight(travel,seconds,dt,ms,held || jump,special || p.returning || (p.foraging && !held));
        grip=approach(grip,held?1.0:0.0,dt,.08);
        phase=std::fmod(phase+dt*TAU*(3.7+1.75*sat(pointerSpeed/850.)),TAU);
        BirdPose b;
        b.yaw=yaw; b.headYaw=neck; b.tilt=rollBank*flight;
        b.sweep=std::cos(phase);
        b.flying=flight;
        b.beat=std::sin(phase);
        b.nap=nap;
        breathPhase=std::fmod(breathPhase+dt*(3.65-1.40*nap),TAU);
        b.breath=std::sin(breathPhase);
        b.glance=.065*std::sin(t*3.8)+.105*std::sin(t*1.69);
        b.holding=grip;
        b.peck=(1-curve(grip*2))*curve(age/140)*(1-curve((age-146)/190));
        b.spark=curve((age-105)/52)*(1-curve((age-172)/162))*(1-grip);
        b.beak=std::max(b.peck,grip*.78);
        b.hearts=std::max(p.pose.fx.hearts,button==2 ? curve(age/100)*(1-curve((age-210)/420)):0.0);
        b.dazed=0;
        b.fxPhase=t-std::floor(t);
        b.bank=.24*b.flying+.38*b.peck+.21*grip;
        b.lift=b.flying*(12+2.9*std::sin(phase-.8))+3*b.hearts;
        const bool takingOff=airborne && flight<.65;
        if(!special && (!p.foraging || held) && (flight==0 || takingOff) && nap<.1)
            walk(b,p,dt,kind);
        else {gait.reset();stride={};tailLag=crestLag=0;}
        if(!special && !held && !p.foraging && !jump) {
            const double push=airborne ? bell(ms,airSince+28.,41.) : 0.;
            const double touch=!airborne ? bell(ms,landed+55.,83.) : 0.;
            b.crouch+=.27*push+.34*touch;
            b.spread+=.13*touch;
            b.tailFan+=.24*touch+.12*push;
            b.crest+=.18*touch;
        }
        const double blinkPhase=std::fmod(t,3.27);
        if(plannedSteps) {
            for(int i=0;i<2;++i) {
                const auto& foot=p.birdFeet[i];
                b.stepLift[i]=foot.lift; b.stepX[i]=foot.x;
                b.stepZ[i]=foot.z; b.stepYaw[i]=foot.yaw;
            }
            b.stepBob=.32*(b.stepLift[0]+b.stepLift[1]);
            b.stepLean=.014*(b.stepLift[0]-b.stepLift[1]);
            b.glance+=b.stepBob*.024;
        }
        b.blink=std::max({curve((nap-.24)/.54),1-curve(std::abs(blinkPhase-1.9)/.102),
                          1-curve(std::abs(blinkPhase-2.16)/.072),b.hearts*.92});
        if (!held && !p.foraging) {
            if (tumbling) dizzy(b,p,kind);
            else if (dancing) happy(b,p,kind);
            else details(b,p,dt,ms,kind);
        } else {
            awakeTime=0;
            b.hearts=b.spark=b.spin=b.peck=0;
        }
        return b;
    }
};

} // namespace cat
