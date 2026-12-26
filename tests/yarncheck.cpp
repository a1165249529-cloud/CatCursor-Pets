// Build as a console test with -I<project/src>. No desktop access required.
#include "yarn.h"
#include <cstdio>

namespace {
using cat::Canvas2D;
using cat::YarnBall;
struct Size { int percent, layer; };
constexpr Size sizes[] = {{38,150}, {55,180}, {78,220}, {116,300}};

// Integrate alpha coverage across a straight part of the string and the top
// radius. The shadow is below the ball and ends before this string sample.
bool measure(Size s) {
    constexpr int zoom = 10, origin = 320;
    Canvas2D c;
    c.resize(1024, 640);
    c.scale(zoom, zoom);
    YarnBall ball;
    ball.beginAt(double(origin) / zoom, double(origin) / zoom, 1024, 640, s.percent * .01);
    for (auto& node : ball.tail) node.z = ball.z;
    ball.draw(c);
    const int column = origin + int(2.2 * ball.r * zoom);
    double radius = 0, tail = 0;
    for (int y = 0; y < c.height(); ++y) {
        const auto* row = c.pixels() + y * c.width();
        if (y < origin) radius += (row[origin] >> 24) / (255. * zoom);
        tail += (row[column] >> 24) / (255. * zoom);
    }
    const double rim = radius - ball.r;
    const double strandRim = (tail - .135 * ball.r) / 2;
    std::printf("size=%d radius=%.3f measured_ball_rim=%.3f measured_tail_rim=%.3f\n",
                s.percent, ball.r, rim, strandRim);
    return rim > .095 * ball.r && rim < .145 * ball.r &&
           strandRim > .065 * ball.r && strandRim < .12 * ball.r;
}

bool motion(Size size, double dpi) {
    const int side = int(std::lround(size.layer * dpi));
    Canvas2D c;
    c.resize(side, side);
    YarnBall ball;
    ball.beginAt(400, 300, 1920, 1080, size.percent * .01);
    constexpr double dt = .016;
    for (int i = 0; i < 100; ++i) {
        if (i < 48) {
            ball.carry(400 + i * 3.2, 840 + 70 * std::sin(i * .14), dt);
        } else if (i == 48) ball.releaseVelocity();
        ball.step(dt, i < 48);
        c.resetState();
        c.clear();
        c.scale(dpi, dpi);
        c.translate(-std::round(ball.x * dpi - side * .5) / dpi,
                    -std::round(ball.z * YarnBall::SE * dpi - side * .5) / dpi);
        ball.draw(c);
        int gold = 0, white = 0;
        for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
            uint32_t p = c.pixels()[y * side + x];
            const int a = p >> 24, r = (p >> 16) & 255, b = p & 255;
            if (a && (!x || !y || x == side-1 || y == side-1)) return false;
            if (a > 100 && r-b > 50) ++gold;
            if (a > 80 && b > .70 * a && r-b < .16 * a) ++white;
        }
        if (gold < 50 || white < 3) {
            std::printf("FAIL size=%d dpi=%.2f frame=%d gold=%d white=%d\n",
                        size.percent, dpi, i, gold, white);
            return false;
        }
    }
    return true;
}
}

int main() {
    bool geometry = true, moving = true;
    for (Size size : sizes) {
        geometry &= measure(size);
        for (double dpi : {1., 1.5, 2.}) moving &= motion(size, dpi);
    }
    std::printf("outline=%s motion=%s sizes=4 scales=3 framesPerScale=100\n",
                geometry ? "PASS" : "FAIL", moving ? "PASS" : "FAIL");
    return (geometry && moving) ? 0 : 1;
}
