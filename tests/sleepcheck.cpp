// In-process clock and motion test. No windows, system hooks or real waiting.
#include "parrot.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {
using cat::CatController;
using cat::PawSide;

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); \
    std::exit(1); \
} } while (false)

struct Simulation {
    double x = 630, y = 425, now = 3812345;
    CatController ctrl{x, y, .55};
    cat::ParrotMotion parrot;
    cat::BirdPose bird;
    std::string_view state;
    double zzz = 0;

    explicit Simulation(int seconds = -1) {
        if (seconds >= 0) ctrl.setSleepDelay(seconds);
        ctrl.pointerMove(x, y, now);
        step(0);
    }
    void step(int ms = 20) {
        now += ms;
        const double dt = ms ? ms * .001 : .02;
        const auto& p = ctrl.update(dt, now);
        state = p.state;
        zzz = p.pose.fx.zzz;
        bird = parrot.step(p, std::min(.05, dt), now, false);
    }
    void wait(int ms) {
        while (ms > 0) {
            const int dt = std::min(ms, 20);
            step(dt);
            ms -= dt;
        }
    }
    bool resting() const { return state == "lieDown" || state == "sleep"; }
    void expectSleep() const {
        CHECK(state == "sleep" && bird.nap > .95 && zzz > .8);
        CHECK(ctrl.motionTier() == 2);
    }
};

void delayCheck(int setting) {
    Simulation s(setting);
    const int deadline = (setting < 0 ? 30 : setting) * 1000;
    for (int elapsed = 20; elapsed < (deadline ? deadline : 240000); elapsed += 20) {
        // Simulate a caller that reports unchanged pointer positions.
        s.ctrl.pointerMove(s.x, s.y, s.now);
        s.step();
        CHECK(!s.resting() && s.bird.nap == 0 && s.zzz == 0);
        if (elapsed < 4000) CHECK(s.state != "sit");
        else CHECK(s.state == "sit");
        if (elapsed > 5000) CHECK(s.ctrl.motionTier() == 2);
    }
    if (deadline) {
        s.step();
        CHECK(s.state == "lieDown" && s.bird.nap > 0);
        s.wait(3000);
        s.expectSleep();
        // Reapplying the same preference and stationary polling are not input.
        s.ctrl.setSleepDelay(deadline / 1000);
        s.ctrl.pointerMove(s.x, s.y, s.now);
        s.ctrl.scroll(0, 0, s.now);
        s.wait(3000);
        s.expectSleep();
    }
    std::printf("PASS setting=%d sitMs=4000 sleepDelayMs=%d\n", setting, deadline);
}

void wakeCheck() {
    for (auto action : {"move", "left", "right", "both", "wheel", "reset", "grab"}) {
        std::string_view input(action);
        Simulation s(15);
        s.wait(18000);
        s.expectSleep();
        if (input == "move") s.ctrl.pointerMove(s.x += .5, s.y, s.now);
        else if (input == "wheel") s.ctrl.scroll(0, 120, s.now);
        else if (input == "reset") s.ctrl.resetSleepTimer();
        else if (input == "grab") CHECK(s.ctrl.grab(24.65, 9));
        else s.ctrl.press(input == "left" ? PawSide::Left :
                          input == "right" ? PawSide::Right : PawSide::Both, s.x, s.y, s.now);
        s.step();
        CHECK(!s.resting());
        if (input == "left") CHECK(s.state == "pawLeft");
        if (input == "right") CHECK(s.state == "pawRight");
        if (input == "both") CHECK(s.state == "pawBoth");
        if (input == "wheel") CHECK(s.state != "roll" && s.bird.spin == 0.);
        if (input == "grab") {
            s.wait(23000);
            CHECK(s.state == "stretch");
            s.ctrl.drop();
            s.step();
        }
        s.wait(480);
        CHECK(s.bird.nap < .01 && !s.resting());
        s.wait(14480);
        CHECK(s.state == "sit");
        s.step();
        CHECK(s.state == "lieDown");
        std::printf("PASS wake=%s full delay after activity\n", action);
    }
}

void timingCheck() {
    Simulation s(15);
    s.wait(14980);
    s.ctrl.resetSleepTimer();
    s.wait(14980);
    CHECK(s.state == "sit");
    s.step();
    CHECK(s.state == "lieDown");
    s.ctrl.pointerMove(s.x, ++s.y, s.now);
    s.step();
    CHECK(!s.resting());
    s.wait(17980);
    s.expectSleep();
    s.ctrl.setSleepDelay(60);
    s.wait(3000);
    CHECK(s.state == "sit" && s.bird.nap < .01);
    s.ctrl.setSleepDelay(15);
    s.step();
    CHECK(s.state == "lieDown");
    s.wait(3000);
    s.expectSleep();
    s.ctrl.setSleepDelay(0);
    s.wait(190000);
    CHECK(s.state == "sit" && s.bird.nap < .01);

    // These frame gaps exceed the 50 ms integration cap.
    Simulation slow(15);
    for (int i = 0; i < 149; ++i) slow.step(100);
    CHECK(slow.state == "sit");
    slow.step(100);
    CHECK(slow.state == "lieDown");
    std::puts("PASS reset, wake during lie-down, extend, shorten, disable, low FPS");
}
} // namespace

int main() {
    for (int setting : {-1, 0, 15, 30, 60, 180}) delayCheck(setting);
    wakeCheck();
    timingCheck();
}
