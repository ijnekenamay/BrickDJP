#include "input/Input.h"

#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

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

        // Playlist editing and Settings page.
        const std::filesystem::path root =
            std::filesystem::temp_directory_path() / "brickdjp-input-playlist-test";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root);
        std::ofstream(root / "A.mp3") << "x";
        std::ofstream(root / "B.mp3") << "x";
        app.musicRoot = root;
        app.directory = root;
        app.entries = {makeBrowserEntry("A.mp3", false),
                       makeBrowserEntry("B.mp3", false)};
        app.selected = 0;
        app.browsing = true;
        app.browserMode = BrowserMode::Files;
        button(app, printedX, true, 6000);
        button(app, printedX, false, 6001);
        check(app.browserMode == BrowserMode::AddToPlaylist,
              "X opens add-to-playlist picker");
        button(app, printedA, true, 6002);
        button(app, printedA, false, 6003);
        check(app.browserMode == BrowserMode::Files &&
              app.currentPlaylist.entries.size() == 1,
              "new playlist receives track");
        app.selected = 1;
        button(app, printedX, true, 6004);
        button(app, printedX, false, 6005);
        check(app.addPlaylistSelected == 1,
              "last playlist preselected in picker");
        button(app, printedA, true, 6006);
        button(app, printedA, false, 6007);
        check(app.currentPlaylist.entries.size() == 2,
              "second track added to playlist");
        button(app, SDL_CONTROLLER_BUTTON_BACK, true, 6008);
        button(app, SDL_CONTROLLER_BUTTON_BACK, false, 6009);
        check(app.browserMode == BrowserMode::Playlists,
              "Select opens playlists");
        button(app, printedA, true, 6010);
        button(app, printedA, false, 6011);
        check(app.browserMode == BrowserMode::PlaylistTracks,
              "playlist opens");
        button(app, printedY, true, 6012);
        button(app, printedY, false, 6013);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, true, 6014);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, false, 6015);
        check(app.currentPlaylist.entries[0].path.filename() == "B.mp3",
              "move mode reorders playlist");
        button(app, printedY, true, 6016);
        button(app, printedY, false, 6017);
        button(app, printedX, true, 6018);
        button(app, printedX, false, 6019);
        check(app.currentPlaylist.entries.size() == 1,
              "X removes playlist track");

        button(app, SDL_CONTROLLER_BUTTON_GUIDE, true, 7000);
        button(app, SDL_CONTROLLER_BUTTON_START, true, 7001);
        button(app, SDL_CONTROLLER_BUTTON_START, false, 7002);
        button(app, SDL_CONTROLLER_BUTTON_GUIDE, false, 7003);
        check(app.settingsOpen, "Function+Start opens Settings");
        const int theme = app.themeIndex;
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, true, 7004);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, false, 7005);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, true, 7006);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, false, 7007);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, true, 7008);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_DOWN, false, 7009);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, true, 7010);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, false, 7011);
        check(app.themeIndex != theme, "Settings changes theme");

        app.settingsSelected = 1;
        button(app, printedA, true, 7100);
        button(app, printedA, false, 7101);
        check(app.tunerOpen && !app.settingsOpen,
              "Settings opens Club Sound Tuner");
        button(app, SDL_CONTROLLER_BUTTON_DPAD_UP, true, 7102);
        button(app, SDL_CONTROLLER_BUTTON_DPAD_UP, false, 7103);
        check(app.eqSettings.preset == EqPreset::User &&
              app.eqSettings.userBands[0].gainDb == 0.5f,
              "tuner gain edit moves to USER");
        button(app, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true, 7104);
        button(app, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false, 7105);
        check(app.tunerSelectedBand == 1, "R1 selects next EQ band");
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000, 7106);
        axis(app, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0, 7107);
        check(app.eqSettings.preset == EqPreset::Flat,
              "R2 cycles EQ preset");
        button(app, printedA, true, 7108);
        button(app, printedA, false, 7109);
        check(app.testSignalUiActive, "A starts test signal while stopped");
        button(app, printedB, true, 7110);
        button(app, printedB, false, 7111);
        check(!app.tunerOpen && app.settingsOpen && !app.testSignalUiActive,
              "B closes tuner, stops test, returns to Settings");

        app.settingsSelected = 2;
        button(app, printedA, true, 7200);
        button(app, printedA, false, 7201);
        check(app.settingsPage == SettingsPage::KeyMap,
              "Settings opens Key Map");
        app.keyMapSelected = 0;  // PLAY / PAUSE
        button(app, printedA, true, 7202);
        button(app, printedA, false, 7203);
        check(app.keyMapListening, "A starts key capture");
        button(app, printedX, true, 7204);
        button(app, printedX, false, 7205);
        const KeyBinding* play = findActionBinding(app.keyMap, InputAction::Play);
        const KeyBinding* tap = findActionBinding(app.keyMap, InputAction::Tap);
        check(play && play->button == InputButton::X &&
              tap && tap->button == InputButton::A && app.keyMapDirty,
              "capture swaps conflicting bindings");
        button(app, printedY, true, 7206);
        button(app, printedY, false, 7207);
        play = findActionBinding(app.keyMap, InputAction::Play);
        tap = findActionBinding(app.keyMap, InputAction::Tap);
        check(play && play->button == InputButton::A &&
              tap && tap->button == InputButton::X,
              "Y resets one binding to default");
        button(app, printedB, true, 7208);
        button(app, printedB, false, 7209);
        check(app.settingsPage == SettingsPage::Main,
              "B returns from Key Map to Settings");

        app.settingsSelected = 10;
        button(app, printedA, true, 7300);
        button(app, printedA, false, 7301);
        check(app.dacKeepAlive == 1 && app.audio.dacKeepAlive() == 1 &&
              app.dacKeepAliveDirty, "Settings cycles DAC Keep Alive");

        app.settingsSelected = 11;
        button(app, printedA, true, 8000);
        updateInputRepeat(app, 8999);
        check(app.running, "Quit does not fire before one second");
        updateInputRepeat(app, 9000);
        check(!app.running, "Quit fires after holding A for one second");
        app.running = true;
        std::filesystem::remove_all(root, ec);
        app.audio.close();
    }
    SDL_Quit();
    return failures ? 1 : 0;
}
