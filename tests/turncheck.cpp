// Console test, build with -std=c++20 -Isrc. No desktop or mouse interaction.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "parrot.h"

namespace {
cat::BirdKind species=cat::BirdKind::Budgie;
constexpr double pi = 3.14159265358979323846;
struct Size { int percent, side; double x, y; };
// SpriteBox dimensions and foot anchors from main.cpp, in DIPs.
constexpr Size sizes[] = {
    {38, 160, 80, 102}, {55, 200, 100, 127},
    {78, 240, 120, 152}, {116, 300, 150, 190}
};

bool erase(cat::Canvas2D& canvas) {
    canvas.resetState();
    canvas.clear();
    const auto* px = canvas.pixels();
    return std::all_of(px, px + canvas.width() * canvas.height(),
                       [](uint32_t p) { return p == 0; });
}

struct BillDelta { int pixels = 0; double x = 0, y = 0; };

// Compare open and closed bills with all other pose inputs fixed. This
// locates the visible part of the bill independently of color or lighting.
bool checkViews(cat::ParrotRig& bird) {
    constexpr int w = 400, h = 400;
    constexpr double ax = 200, ay = 266, scale = 2;
    cat::Canvas2D canvas;
    canvas.resize(w, h);
    std::array<BillDelta, 4> view{};
    constexpr int degrees[] = {0, 90, 180, -90};
    for (int k = 0; k < 4; ++k) {
        cat::BirdPose pose{};
        pose.yaw = degrees[k] * pi / 180;
        pose.beak = 0;
        bird.draw(canvas, pose, ax, ay, scale, species);
        const auto* px = canvas.pixels();
        const std::vector<uint32_t> closed(px, px + w * h);
        if (!erase(canvas)) { std::puts("FAIL residual pixels after closed bill"); return false; }
        pose.beak = 1;
        bird.draw(canvas, pose, ax, ay, scale, species);
        px = canvas.pixels();
        BillDelta& d = view[k];
        double weight = 0;
        for (int i = 0; i < w * h; ++i) {
            int change = 0;
            for (int bit = 0; bit < 32; bit += 8) {
                const int a = (px[i] >> bit) & 255, b = (closed[i] >> bit) & 255;
                change = std::max(change, std::abs(a - b));
            }
            if (change < 6) continue; // ignore rounding noise
            ++d.pixels;
            weight += change;
            d.x += (i % w + .5 - ax) * change / scale;
            d.y += (i / w + .5 - ay) * change / scale;
        }
        if (weight > 0) { d.x /= weight; d.y /= weight; }
        std::printf("yaw=%4d bill_delta_px=%d centroid=(%.2f,%.2f)\n",
                    degrees[k], d.pixels, d.x, d.y);
        if (!erase(canvas)) { std::puts("FAIL residual pixels after open bill"); return false; }
    }
    const auto& [front, right, back, left] = view;
    const bool visible = std::min({front.pixels, left.pixels, right.pixels}) >= 8;
    const bool hidden = back.pixels <= std::max(1, front.pixels / 100);
    const bool facing = left.x < -2 && right.x > 2 &&
                        left.x < front.x - 2 && front.x + 2 < right.x;
    std::printf("%s bill_visible=%d back_occluded=%d left_right=%d\n",
                visible && hidden && facing ? "PASS" : "FAIL", visible, hidden, facing);
    return visible && hidden && facing;
}

bool checkSize(cat::ParrotRig& bird, const Size& size, double dpi) {
    const int side = int(std::lround(size.side * dpi));
    const double ax = size.x * dpi, ay = size.y * dpi;
    const double scale = size.percent * .01 * dpi;
    cat::Canvas2D canvas;
    canvas.resize(side, side);
    int minMargin = side, minInk = side * side, failures = 0;
    int left = side, right = -1, top = side, bottom = -1;
    std::vector<double> times;
    double total = 0;
    auto frame = [&](const char* action, const cat::BirdPose& pose) {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        bird.draw(canvas, pose, ax, ay, scale, species);
        const auto end = Clock::now();
        const double ms = std::chrono::duration<double, std::milli>(end - start).count();
        times.push_back(ms);
        total += ms;
        int l = side, r = -1, t = side, b = -1, ink = 0;
        const auto* px = canvas.pixels();
        for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
            if (!(px[y * side + x] >> 24)) continue;
            ++ink;
            l = std::min(l, x); r = std::max(r, x);
            t = std::min(t, y); b = std::max(b, y);
        }
        left = std::min(left, l); right = std::max(right, r);
        top = std::min(top, t); bottom = std::max(bottom, b);
        const int margin = std::min({l, t, side - 1 - r, side - 1 - b});
        minMargin = std::min(minMargin, margin);
        minInk = std::min(minInk, ink);
        const bool clean = erase(canvas);
        if (ink < 40 || margin < 1 || !clean) {
            if (++failures <= 5)
                std::printf("FAIL %s size=%d dpi=%.2f yaw=%.1f beat=%.2f spin=%.1f "
                            "ink=%d bbox=(%d,%d)-(%d,%d) clean=%d\n",
                            action, size.percent, dpi, pose.yaw * 180 / pi, pose.beat,
                            pose.spin * 180 / pi, ink, l, t, r, b, clean);
        }
    };

    for (int k = 0; k < 24; ++k) {
        cat::BirdPose perch{};
        perch.yaw = k * pi / 12;
        frame("turn", perch);
        for (double beat : {-1., 0., 1.}) {
            auto flap = perch;
            flap.flying = 1; flap.beat = beat; flap.lift = 15; flap.bank = .24;
            frame("flap", flap);
        }
        auto nap = perch;
        nap.nap = nap.blink = 1;
        nap.fxPhase = (k % 8) / 8.;
        frame("nap", nap);
        if (k % 6 == 0) for (int j = 0; j < 16; ++j) {
            auto roll = perch;
            roll.spin = j * pi / 8;
            roll.lift = 16 * std::sin(.5 * roll.spin);
            frame("roll", roll);
        }
    }
    std::sort(times.begin(), times.end());
    std::printf("%s size=%d dpi=%.2f frames=%zu failures=%d min_ink=%d min_margin_px=%d "
                "extent_model_LRTB=(%.1f,%.1f,%.1f,%.1f) draw_ms_mean=%.3f p95=%.3f max=%.3f\n",
                failures ? "FAIL" : "PASS", size.percent, dpi, times.size(), failures,
                minInk, minMargin, (ax - left) / scale, (right + 1 - ax) / scale,
                (ay - top) / scale, (bottom + 1 - ay) / scale, total / times.size(),
                times[(times.size() * 95 + 99) / 100 - 1], times.back());
    return failures == 0;
}
} // namespace

int main() {
    cat::ParrotRig bird;
    bool ok = true;
    for (auto kind : {cat::BirdKind::Budgie, cat::BirdKind::Cockatiel, cat::BirdKind::Lovebird}) {
        species=kind;
        std::printf("turn model=%d\n",int(kind));
        ok &= checkViews(bird);
        for (double dpi : {1., 1.5}) for (const auto& size : sizes)
            if (!checkSize(bird, size, dpi)) ok = false;
    }
    return ok ? 0 : 1;
}
