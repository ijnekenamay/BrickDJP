#include "input/Input.h"

#include <SDL.h>
#include <cmath>
#include <cstdio>

using namespace brickdjp;
namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
void button(AppState& app, SDL_GameControllerButton button, bool down, uint32_t time) {
    handleControllerButton(app, button, down, time);
}
void axis(AppState& app, SDL_GameControllerAxis axis, int value, uint32_t time) {
    SDL_ControllerAxisEvent event{};
    event.axis = static_cast<Uint8>(axis);
    event.value = static_cast<Sint16>(value);
    event.timestamp = time;
    handleControllerAxis(app, event);
}
}

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) return 2;
    {
        AppState app;
        std::string error;
        if (!app.audio.open(error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
        const uint64_t generation = app.audio.beginTrackLoad();
        app.audio.publishTrackInfo(generation, 480000, 48000);
        app.bpmModel.load(120, 0);
        app.bpm = 120;
        const auto printedA = kSwapAB ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
        const auto printedB = kSwapAB ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B;
        const auto printedX = kSwapAB ? SDL_CONTROLLER_BUTTON_Y : SDL_CONTROLLER_BUTTON_X;

        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 100);
        check(app.hotCues[0] == -1, "L2 alone is quiet");
        button(app, printedA, true, 110);
        check(app.hotCues[0] >= 0, "L2+A stores A");
        button(app, printedA, false, 120);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, true, 130);
        button(app, printedA, true, 140);
        check(app.hotCues[0] == -1, "Function+L2+A deletes A");
        button(app, printedA, false, 150);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, false, 160);
        button(app, printedA, true, 170);
        check(app.hotCues[0] >= 0, "L2 restored after Function release");
        button(app, printedA, false, 180);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 190);
        app.cuePreview = true;
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 191);
        button(app, printedB, false, 192);
        check(!app.cuePreview, "B release ends preview even when L2 is held");
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 193);
        button(app, SDL_CONTROLLER_BUTTON_RIGHTSTICK, true, 200);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 210);
        button(app, printedX, true, 220);
        check(app.hotCues[6] >= 0 && app.hotCues[2] == -1, "second page maps X to G");
        button(app, printedX, false, 230);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, true, 231);
        button(app, printedX, true, 232);
        check(app.hotCues[6] == -1, "Function+L2+X deletes G");
        button(app, printedX, false, 233);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, false, 234);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 240);

        const auto printedY = kSwapAB ? SDL_CONTROLLER_BUTTON_X : SDL_CONTROLLER_BUTTON_Y;
        const SDL_GameControllerButton faces[] = {printedA, printedB, printedX, printedY};
        for (int page = 0; page < 2; ++page) {
            app.hotCuePage = page;
            axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 241);
            for (int i = 0; i < 4; ++i) {
                const int slot = page * 4 + i;
                app.hotCues[slot] = -1;
                button(app, faces[i], true, 242);
                check(app.hotCues[slot] >= 0, "page face stores selected slot");
                button(app, faces[i], false, 243);
                button(app, faces[i], true, 244);
                check(app.status == "HOT CUE " + std::string(1, char('A' + slot)) + " GO",
                      "page face triggers selected slot");
                button(app, faces[i], false, 245);
                button(app, SDL_CONTROLLER_BUTTON_GUIDE, true, 246);
                button(app, faces[i], true, 247);
                check(app.hotCues[slot] == -1, "page face deletes selected slot");
                button(app, faces[i], false, 248);
                button(app, SDL_CONTROLLER_BUTTON_GUIDE, false, 249);
            }
            axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 250);
        }

        app.cuePreview = true;
        app.bend = 0.04f;
        app.dpadHold.press(1, 240);
        app.leftTriggerDown = true;
        button(app, SDL_CONTROLLER_BUTTON_START, true, 241);
        check(app.browsing && !app.cuePreview && app.bend == 0 &&
              !app.dpadHold.active() && !app.leftTriggerDown,
              "opening browser clears held deck controls");
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 250);
        axis(app, SDL_CONTROLLER_AXIS_RIGHTY, 20000, 255);
        button(app, printedA, true, 260);
        check(app.hotCues[4] == -1 && !app.leftTriggerDown &&
              app.loopStage == LoopStage::None, "browser ignores deck axes and chord");
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 270);
        button(app, printedB, false, 271);
        check(!app.cuePreview, "B release in browser leaves preview stopped");
        button(app, SDL_CONTROLLER_BUTTON_START, true, 272);
        check(!app.browsing, "browser closes");

        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000, 300);
        check(app.loopStage == LoopStage::None, "R2 press does not loop");
        button(app, SDL_CONTROLLER_BUTTON_DPAD_UP, true, 320);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_UP, false, 330);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0, 340);
        check(app.loopStage == LoopStage::None, "other button cancels R2 tap");
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000, 400);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0, 500);
        check(app.loopStage == LoopStage::InSet, "R2 tap loops on release");

        button(app, SDL_CONTROLLER_BUTTON_GUIDE, true, 600);
        button(app, printedX, true, 601);
        check(std::abs(app.bpm - 240.0) < 0.001, "Function+X takes priority over tap");
        button(app, printedX, false, 602);
        button(app, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true, 610);
        check(app.editHold.active(), "Function+L1 repeats");
        const double afterFirst = app.bpm;
        updateInputRepeat(app, 1810);
        check(app.bpm < afterFirst - 0.1, "held BPM adjustment accelerates");
        button(app, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, false, 1820);
        const double afterRelease = app.bpm;
        updateInputRepeat(app, 3000);
        check(app.bpm == afterRelease, "BPM repeat stops on release");
        button(app, printedB, true, 3010);
        button(app, printedB, false, 3020);
        updateInputRepeat(app, SDL_GetTicks() + 2000);
        check(app.bpmModel.set, "short clear does not clear BPM");
        button(app, printedB, true, 3030);
        const uint32_t start = app.bpmClearHoldStartMs;
        updateInputRepeat(app, start + kClearBpmHoldMs);
        check(!app.bpmModel.set, "long clear clears BPM");
        button(app, printedB, false, 4040);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, false, 4050);

        const int range = app.tempoRangeIndex;
        button(app, SDL_CONTROLLER_BUTTON_BACK, true, 4060);
        check(app.tempoRangeIndex != range, "Select changes range on press");
        button(app, SDL_CONTROLLER_BUTTON_BACK, false, 4070);
        axis(app, SDL_CONTROLLER_AXIS_RIGHTX, 20000, 5000);
        check(app.beatJumpIndex == 3, "right stick selects eight beats");
        axis(app, SDL_CONTROLLER_AXIS_RIGHTX, 0, 5010);
        app.audio.close();
    }
    SDL_Quit();
    return failures ? 1 : 0;
}
