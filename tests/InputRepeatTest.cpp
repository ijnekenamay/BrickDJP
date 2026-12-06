#include "input/DeckControl.h"
#include "input/InputRepeat.h"
#include "input/input_map.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace brickdjp;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

struct Tick { uint32_t at; HoldRepeater::Stage stage; };

std::vector<Tick> run(uint32_t holdMs, uint32_t frameMs, bool allowFast = true) {
    HoldRepeater r;
    std::vector<Tick> ticks;
    r.press(1, 1000);
    for (uint32_t t = frameMs; t <= holdMs; t += frameMs) {
        r.poll(1000 + t, allowFast, [&](int, HoldRepeater::Stage s) {
            ticks.push_back({t, s});
        });
    }
    return ticks;
}
}

int main() {
    for (std::size_t i = 0; i < std::size(kInputMap); ++i) {
        for (std::size_t j = i + 1; j < std::size(kInputMap); ++j) {
            check(kInputMap[i].modifiers != kInputMap[j].modifiers ||
                  kInputMap[i].button != kInputMap[j].button, "unique input binding");
        }
    }
    {
        ExitHold exit;
        check(!exit.update(true, false, 100), "exit begins on press");
        check(!exit.update(true, false, 1599), "short exit hold does not quit");
        check(!exit.update(false, false, 1600), "release cancels exit");
        check(!exit.update(true, false, 2000), "exit starts again");
        check(!exit.update(true, true, 4000), "Function suppresses exit");
        check(!exit.update(true, false, 4001), "exit restarts after Function");
        check(exit.update(true, false, 5501), "long exit hold quits");
    }
    // Direction: Up raises tempo with the default constant; a step moves 0.1%.
    {
        TempoState t;
        stepTempo(t, kDpadUpRaisesTempo ? 1 : -1, kTempoStep, 6.0, false, 0);
        check(t.percent > 0.0, "up raises tempo");
        check(std::abs(t.percent - 0.1) < 1e-9, "step is 0.1");
    }
    // No repeat before 400 ms; first at 400 ms; 10/s afterwards.
    {
        const auto ticks = run(1100, 16);
        check(!ticks.empty() && ticks.front().at >= 400 && ticks.front().at < 420,
              "first repeat at 400 ms");
        check(ticks.size() >= 6 && ticks.size() <= 8, "about 7 ticks in 400..1100 ms");
        for (const auto& t : ticks) check(t.stage == HoldRepeater::Slow, "slow stage");
    }
    // Fast stage from 1.2 s at ~30/s.
    {
        const auto ticks = run(2200, 16);
        int fast = 0;
        for (const auto& t : ticks) if (t.stage == HoldRepeater::Fast) ++fast;
        check(fast >= 28 && fast <= 32, "~30 ticks in the fast second");
    }
    // Tick count independent of frame time (slow frames give the same total).
    {
        const auto a = run(2000, 16);
        const auto b = run(2000, 250);
        const long diff = static_cast<long>(a.size()) - static_cast<long>(b.size());
        check(std::labs(diff) <= 2, "tick count independent of frame rate");
    }
    // No acceleration (fine): constant 10/s.
    {
        const auto ticks = run(2400, 16, false);
        for (const auto& t : ticks) check(t.stage == HoldRepeater::Slow, "fine never accelerates");
        check(ticks.size() >= 19 && ticks.size() <= 21, "fine: 10/s");
    }
    // Release stops immediately.
    {
        HoldRepeater r;
        r.press(1, 0);
        r.release();
        int n = 0;
        r.poll(5000, true, [&](int, HoldRepeater::Stage) { ++n; });
        check(n == 0, "release stops repeat");
    }
    // Detent: crossing zero snaps to 0.00, repeats ignored for 300 ms.
    {
        TempoState t;
        t.percent = 0.05;
        stepTempo(t, -1, kTempoStep, 6.0, false, 1000);
        check(t.percent == 0.0, "snaps to zero");
        check(!stepTempo(t, -1, kTempoStep, 6.0, true, 1100), "repeat held at detent");
        check(t.percent == 0.0, "still zero after 100 ms");
        check(!stepTempo(t, -1, kTempoStep, 6.0, true, 1299), "still held at 299 ms");
        check(stepTempo(t, -1, kTempoStep, 6.0, true, 1300), "released at 300 ms");
        check(std::abs(t.percent + 0.1) < 1e-9, "moves off to -0.10");
        TempoState f;
        stepTempo(f, 1, kTempoStep, 6.0, false, 5000);
        check(std::abs(f.percent - 0.1) < 1e-9, "fresh press from zero moves");
    }
    // Clamp: no oscillation at the range end.
    {
        TempoState t;
        t.percent = 5.9;
        for (int i = 0; i < 20; ++i) stepTempo(t, 1, 0.5, 6.0, true, 100 + i);
        check(t.percent == 6.0, "clamped at +6");
        check(!stepTempo(t, 1, 0.5, 6.0, true, 500), "no change at clamp");
        t.percent = -5.9;
        for (int i = 0; i < 20; ++i) stepTempo(t, -1, 0.5, 6.0, true, 100 + i);
        check(t.percent == -6.0, "clamped at -6");
    }
    // Fine step is 0.02.
    {
        TempoState t;
        stepTempo(t, 1, kTempoFineStep, 6.0, false, 0);
        check(std::abs(t.percent - 0.02) < 1e-9, "fine step 0.02");
    }
    if (failures == 0) std::puts("input repeat tests passed");
    return failures == 0 ? 0 : 1;
}
