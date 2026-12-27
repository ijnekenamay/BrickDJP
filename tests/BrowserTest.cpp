#include "core/MemoryBudget.h"
#include "input/Input.h"
#include "ui/Renderer.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace fs = std::filesystem;
using namespace brickdjp;
namespace {
int failures = 0;
void check(bool value, const std::string& message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}
void key(AppState& app, SDL_Keycode code) {
    SDL_KeyboardEvent event{};
    event.keysym.sym = code;
    handleKeyDown(app, event);
}
bool waitBrowser(AppState& app) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (app.browserLoading && std::chrono::steady_clock::now() < deadline) {
        pollBrowser(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return !app.browserLoading && app.error.empty();
}
void touch(const fs::path& path) {
    std::ofstream out(path, std::ios::binary);
    check(static_cast<bool>(out), "create fixture file");
}

void testKeys() {
    const auto group = [](const char* name) { return makeBrowserEntry(name, false).group; };
    check(group("あ") == 35 && group("ア") == 35, "hiragana and katakana");
    check(group("が") == 36 && group("パ") == 40, "voiced kana");
    check(group("っ") == 38 && group("ャ") == 42, "small kana");
    check(group("ｶﾞ") == 36 && group("ﾊﾟ") == 40 && group("ｯ") == 38, "halfwidth kana");
    check(group("ＡＢＣ") == 9 && group("９") == 8, "fullwidth alphanumeric");
    check(group("  【The Ｂeat.mp3") == 10, "leading symbols and The");
    check(group("東京.mp3") == 45 && group("０.mp3") == 45 &&
          group("!!!") == 45, "kanji zero and symbols are other");
    check(group("theatre.mp3") == 28, "The without space is not skipped");
    const auto lower = makeBrowserEntry("ｶﾅ.mp3", false);
    const auto upper = makeBrowserEntry("カナ.mp3", false);
    check(lower.key == upper.key, "halfwidth kana normalized once");
    std::vector<BrowserEntry> list{
        makeBrowserEntry("Z.wav", true), makeBrowserEntry("A.wav", false),
        makeBrowserEntry("A", true), makeBrowserEntry("あ.wav", false)};
    std::sort(list.begin(), list.end(), browserEntryLess);
    check(list[0].name == "A" && list[1].name == "Z.wav" &&
          list[2].name == "A.wav" && list[3].name == "あ.wav",
          "folders first then group order");
}

void testGeometryAndGroups() {
    for (int height = 0; height <= 2000; ++height) {
        const int rows = browserVisibleRows(height);
        const int available = std::max(0, height - kBrowserHeaderHeight - kBrowserTabHeight);
        check(rows * kBrowserRowHeight <= available &&
              (rows + 1) * kBrowserRowHeight > available,
              "row layout fits available space");
    }
    for (int selected = 0; selected < 100; ++selected) {
        const int offset = browserScrollOffset(selected, 0, 100, 8);
        check(selected >= offset && selected < offset + 8, "selection visible");
        if (selected >= 2 && selected <= 97)
            check(selected >= offset + 2 && selected < offset + 6, "two-row margin");
    }
    std::array<int, kBrowserGroupCount> first;
    first.fill(-1);
    first[0] = 3; first[9] = 1; first[45] = 10;
    check(browserGroupJump(first, 0, 1) == 1 &&
          browserGroupJump(first, 9, 1) == 10 &&
          browserGroupJump(first, 45, -1) == 1, "skip absent tabs");
    check(browserGroupJump(first, 0, -1) == -1 &&
          browserGroupJump(first, 45, 1) == -1, "tab boundaries clamp");
    check(browserTabLayout(0).rows == 0 && browserTabLayout(0).columns == 0,
          "no populated groups means no tabs");
    check(browserTabLayout(1).rows == 1 && browserTabLayout(1).columns == 1,
          "one populated group gets one tab");
    check(browserTabLayout(32).rows == 1 && browserTabLayout(32).columns == 32,
          "32 populated groups stay on one readable row");
    check(browserTabLayout(33).rows == 2 && browserTabLayout(33).columns == 17,
          "33 populated groups split across two rows");
    check(browserTabLayout(kBrowserGroupCount).rows == 2 &&
          browserTabLayout(kBrowserGroupCount).columns == 23,
          "all populated groups use the full two-row layout");
}

void testHistory(const fs::path& root) {
    const fs::path folder = root / "Child";
    fs::create_directories(folder);
    touch(root / "A.mp3"); touch(root / "B.mp3"); touch(root / "C.mp3");
    touch(folder / "inside.wav");
    AppState app;
    app.musicRoot = root;
    app.directory = root;
    app.browserHistoryFile = root / "browser.state";
    openBrowser(app);
    check(waitBrowser(app), "initial asynchronous scan");
    check(app.entries[0].name == "Child", "folder sorted first");
    key(app, SDLK_RETURN);
    check(waitBrowser(app) && app.directory == folder, "enter folder");
    key(app, SDLK_BACKSPACE);
    check(waitBrowser(app) && app.entries[app.selected].name == "Child",
          "return to parent selects child");
    key(app, SDLK_DOWN); key(app, SDLK_DOWN);
    check(app.entries[app.selected].name == "B.mp3", "select named entry");
    saveBrowserState(app);
    BrowserHistory reloaded;
    std::string error;
    check(loadBrowserHistory(app.browserHistoryFile, reloaded, error) &&
          reloaded.folders[root].name == "B.mp3", "persist and restore named position");
    fs::remove(root / "B.mp3");
    AppState next;
    next.musicRoot = root;
    next.browserHistory = reloaded;
    next.directory = root;
    openBrowser(next);
    check(waitBrowser(next) && next.entries[next.selected].name == "C.mp3",
          "deleted entry chooses nearest ordered item");
    next.trackPath = root / "A.mp3";
    openBrowser(next);
    check(waitBrowser(next) && next.entries[next.selected].name == "A.mp3",
          "opening selects loaded track");
    next.trackPath.clear();
    next.browserHistory.lastDirectory = folder;
    fs::remove(folder / "inside.wav");
    fs::remove(folder);
    openBrowser(next);
    check(waitBrowser(next) && next.directory == root,
          "missing folder falls back to existing parent");
}

void testControllerNavigation(const fs::path& root) {
    const fs::path library = root / "navigation";
    fs::create_directories(library);
    for (const char* prefix : {"1", "3", "B"})
        for (int i = 0; i < 9; ++i)
            touch(library / (std::string(prefix) + "-" + std::to_string(i) + ".mp3"));
    AppState app;
    app.musicRoot = library;
    app.directory = library;
    app.browserHistoryFile = root / "navigation.state";
    openBrowser(app);
    check(waitBrowser(app) && app.entries.size() == 27, "navigation scan");
    const auto trigger = [&](SDL_GameControllerAxis axis, int value, uint32_t time) {
        SDL_ControllerAxisEvent event{};
        event.axis = static_cast<Uint8>(axis);
        event.value = static_cast<Sint16>(value);
        event.timestamp = time;
        handleControllerAxis(app, event);
    };
    trigger(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000, 100);
    check(app.selected == 9, "R2 jumps immediately across empty group");
    updateInputRepeat(app, 500);
    check(app.selected == 18, "held R2 repeats group jump");
    trigger(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0, 510);
    updateInputRepeat(app, 2000);
    check(app.selected == 18, "R2 release stops repeating");
    trigger(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000, 2100);
    trigger(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0, 2110);
    check(app.selected == 9, "L2 jumps to previous group");
    handleControllerButton(app, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true, 2200);
    check(app.selected == 17, "R1 moves one visible page immediately");
    updateInputRepeat(app, 2600);
    check(app.selected == 25, "held R1 repeats page move");
    handleControllerButton(app, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false, 2610);
    updateInputRepeat(app, 4000);
    check(app.selected == 25 && app.bend == 0.0f && !app.rightTriggerDown,
          "page release stops and deck controls remain untouched");
    const int savedOffset = app.browseOffset;
    const std::string savedName = app.entries[app.selected].name;
    saveBrowserState(app);
    AppState restored;
    std::string error;
    restored.musicRoot = library;
    restored.directory = library;
    check(loadBrowserHistory(app.browserHistoryFile, restored.browserHistory, error),
          "restore navigation history");
    openBrowser(restored);
    check(waitBrowser(restored) && restored.entries[restored.selected].name == savedName &&
          restored.browseOffset == savedOffset, "restore selection and scroll offset");
}

void testPerformance(const fs::path& root, SDL_Renderer* renderer) {
    const fs::path library = root / "large";
    fs::create_directories(library);
    for (int i = 0; i < 5000; ++i)
        touch(library / ("track-" + std::to_string(10000 + i) + ".mp3"));
    AppState app;
    app.renderer = renderer;
    std::string error;
    check(initializeUi(app, error), "initialize browser UI: " + error);
    app.musicRoot = library;
    app.directory = library;
    const uint64_t baseline = readMemoryStatus().rssKiB;
    uint64_t peak = baseline;
    openBrowser(app);
    double maxFrame = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (app.browserLoading && std::chrono::steady_clock::now() < deadline) {
        const auto start = std::chrono::steady_clock::now();
        pollBrowser(app);
        renderFrame(app);
        maxFrame = std::max(maxFrame, std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count());
        peak = std::max(peak, readMemoryStatus().rssKiB);
    }
    check(!app.browserLoading && app.error.empty() && app.entries.size() == 5000,
          "scan 5000 entries");
    const uint64_t extra = peak > baseline ? peak - baseline : 0;
    std::cout << "5000 entries: scan=" << app.browserScanMicroseconds / 1000.0
              << "ms sort=" << app.browserSortMicroseconds / 1000.0
              << "ms max_frame=" << maxFrame << "ms rss_delta=" << extra << "KiB\n";
    check(app.browserScanMicroseconds + app.browserSortMicroseconds <= 33000,
          "scan and sort <= 33 ms");
    check(maxFrame <= 33.0, "browser frame <= 33 ms");
    check(extra <= 5 * 1024, "browser added RSS <= 5 MiB");
    shutdownUi(app);
}
}

int main() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0 ||
        TTF_Init() != 0) return 2;
    SDL_Window* window = SDL_CreateWindow("browser test", 0, 0, kWidth, kHeight,
                                          SDL_WINDOW_HIDDEN);
    SDL_Renderer* renderer = window
        ? SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE) : nullptr;
    if (!renderer) return 2;
    SDL_RenderSetLogicalSize(renderer, kWidth, kHeight);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
        ("brickdjp-browser-test-" + std::to_string(stamp));
    fs::create_directories(root);
    testKeys();
    testGeometryAndGroups();
    testHistory(root);
    testControllerNavigation(root);
    testPerformance(root, renderer);
    std::error_code ec;
    fs::remove_all(root, ec);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return failures == 0 ? 0 : 1;
}
