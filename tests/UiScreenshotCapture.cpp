#include "core/AppState.h"
#include "core/themes.h"
#include "ui/Renderer.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
constexpr std::size_t kMockBlockCount = 1400;
constexpr uint64_t kMockTrackFrames =
    kMockBlockCount * brickdjp::kAudioBlockFrames;

std::shared_ptr<const std::vector<brickdjp::DetailPoint>> makeMockDetail() {
    const std::size_t count = kMockTrackFrames / 160;
    auto points = std::make_shared<std::vector<brickdjp::DetailPoint>>();
    points->reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const double t = static_cast<double>(i);
        const double beat = std::fmod(t / 145.0, 1.0);
        const double kick = std::exp(-beat * 6.0);
        const double wobble = 0.5 + 0.5 * std::sin(t * 0.021);
        const auto q = [](double v) {
            return static_cast<uint8_t>(std::clamp(v, 0.0, 1.0) * 255.0);
        };
        points->push_back({q(0.15 + 0.85 * kick), q(0.2 + 0.5 * wobble * (1.0 - 0.5 * kick)),
                           q(0.1 + 0.4 * std::abs(std::sin(t * 0.37)) * wobble)});
    }
    return points;
}

bool pushMockBlocks(brickdjp::AppState& app, uint64_t generation,
                    std::string& error) {
    std::array<int16_t, brickdjp::kAudioBlockFrames * 2> samples{};
    for (std::size_t block = 0; block < kMockBlockCount; ++block) {
        for (std::size_t frame = 0; frame < brickdjp::kAudioBlockFrames; ++frame) {
            const uint64_t absoluteFrame = block * brickdjp::kAudioBlockFrames + frame;
            const double phase = 2.0 * 3.14159265358979323846 * 220.0 *
                                 static_cast<double>(absoluteFrame) / 48000.0;
            const int16_t sample = static_cast<int16_t>(std::sin(phase) * 10000.0);
            samples[frame * 2] = sample;
            samples[frame * 2 + 1] = sample;
        }
        if (!app.audio.pushDecodedBlock(generation,
                block * brickdjp::kAudioBlockFrames, samples.data(),
                brickdjp::kAudioBlockFrames)) {
            error = "Could not fill mock audio ring";
            return false;
        }
    }

    app.audio.markEndOfStream(generation, kMockTrackFrames);
    return true;
}

bool prepareMockTrack(brickdjp::AppState& app, std::string& error) {
    const uint64_t generation = app.audio.beginTrackLoad();
    app.audio.publishTrackInfo(generation, kMockTrackFrames, 48000);
    if (!pushMockBlocks(app, generation, error)) return false;

    app.trackName = "NEON CIRCUIT - AFTERHOURS";
    app.status = "READY / 48 kHz";
    app.bpmModel.load(124.0, 9000);
    app.bpm = 124.0;
    app.originalBpm = 124.0;
    app.tempoPercent = 0.0;
    app.cuePosition = 0;
    app.hotCues = {{0, static_cast<int64_t>(kMockTrackFrames / 4), -1,
                    static_cast<int64_t>(kMockTrackFrames / 2), -1, -1, -1, -1}};
    app.waveform.reserve(920);
    for (std::size_t index = 0; index < 920; ++index) {
        const float phase = static_cast<float>(index) * 0.09f;
        app.waveform.push_back({
            0.2f + 0.65f * std::abs(std::sin(phase)),
            0.15f + 0.75f * std::abs(std::sin(phase * 1.37f)),
            0.1f + 0.8f * std::abs(std::sin(phase * 2.13f))
        });
    }
    return true;
}

bool saveBmp(brickdjp::AppState& app, const fs::path& path, bool checkLoopIcon) {
    brickdjp::renderFrame(app, false);
    SDL_Surface* image = SDL_CreateRGBSurfaceWithFormat(
        0, brickdjp::kWidth, brickdjp::kHeight, 32, SDL_PIXELFORMAT_RGBA32);
    if (!image) {
        std::cerr << "Could not allocate screenshot surface: " << SDL_GetError() << '\n';
        return false;
    }
    const int readResult = SDL_RenderReadPixels(
        app.renderer, nullptr, SDL_PIXELFORMAT_RGBA32, image->pixels, image->pitch);
    const std::string outputPath = path.u8string();
    bool iconValid = true;
    if (readResult == 0 && checkLoopIcon) {
        const auto lit = [image](int x, int y) {
            const auto* row = reinterpret_cast<const Uint32*>(
                static_cast<const Uint8*>(image->pixels) + y * image->pitch);
            Uint8 r, g, b, a;
            SDL_GetRGBA(row[x], image->format, &r, &g, &b, &a);
            return r > 100 && g > 100 && b > 100;
        };
        iconValid = lit(381, 694) && lit(402, 704) &&
                    !lit(381, 704) && !lit(402, 694);
        if (!iconValid) std::cerr << "LOOP arrow bends are incorrect\n";
    }
    const int saveResult = readResult == 0 && iconValid
        ? SDL_SaveBMP(image, outputPath.c_str()) : -1;
    if (readResult != 0) {
        std::cerr << "Could not read screenshot pixels: " << SDL_GetError() << '\n';
    } else if (iconValid && saveResult != 0) {
        std::cerr << "Could not save " << path.string() << ": " << SDL_GetError() << '\n';
    }
    SDL_FreeSurface(image);
    SDL_RenderPresent(app.renderer);
    return readResult == 0 && iconValid && saveResult == 0;
}

enum class CaptureState {
    Normal,
    Playing,
    Loop,
    Browser,
    BrowserTabs,
    BrowserLong,
    Playlists,
    PlaylistTracks,
    Settings,
        Tuner,
    KeyMap,
    BpmUnset,
    BpmSet
};

bool captureState(SDL_Window* window, SDL_Renderer* renderer,
                  const fs::path& outputDirectory, CaptureState state,
                  int themeIndex = -1, bool checkLoopIcon = false) {
    brickdjp::AppState app;
    app.window = window;
    app.renderer = renderer;
    std::string error;
    bool audioOpened = app.audio.open(error);
    bool uiInitialized = false;
    bool captured = false;

    if (!audioOpened) {
        std::cerr << "Audio device open failed: " << error << '\n';
    } else if (!brickdjp::initializeUi(app, error)) {
        std::cerr << "UI initialization failed: " << error << '\n';
    } else {
        uiInitialized = true;
        if (!prepareMockTrack(app, error)) {
            std::cerr << error << '\n';
        } else {
            std::string filename = "ui-normal.bmp";
            bool ready = true;
            if (themeIndex >= 0) {
                app.themeIndex = themeIndex;
                app.tempoPercent = 3.25;
                app.masterTempo = true;
                app.detailWaveform = makeMockDetail();
                char name[32];
                std::snprintf(name, sizeof name, "ui-theme-%02d.bmp", themeIndex + 1);
                filename = name;
            } else if (state == CaptureState::BpmUnset || state == CaptureState::BpmSet) {
                app.detailWaveform = makeMockDetail();
                app.tempoPercent = 1.50;
                if (state == CaptureState::BpmUnset) {
                    app.bpmModel.unset();
                    app.bpm = 0.0;
                    app.originalBpm = 0.0;
                    filename = "ui-bpm-unset.bmp";
                } else {
                    app.bpmModel.load(127.35, 12000);
                    app.bpm = 127.35;
                    app.originalBpm = 127.35;
                    filename = "ui-bpm-set.bmp";
                }
            } else if (state == CaptureState::Playing) {
                app.tempoPercent = 3.25;
                app.masterTempo = true;
                filename = "ui-playing.bmp";
            } else if (state == CaptureState::Loop) {
                app.tempoPercent = -2.50;
                app.loopIn = 0;
                app.loopOut = 8 * 48000;
                app.loopStage = brickdjp::LoopStage::Active;
                filename = "ui-loop.bmp";
                const uint64_t previousGeneration = app.audio.generation();
                if (!app.audio.setLoop(app.loopIn, app.loopOut, true)) {
                    std::cerr << "Could not activate mock loop\n";
                    ready = false;
                } else {
                    const auto deadline = SDL_GetTicks() + 1000U;
                    while ((app.audio.generation() == previousGeneration ||
                            app.audio.ringAvailableBlocks() != 0) &&
                           SDL_GetTicks() < deadline) {
                        SDL_Delay(1);
                    }
                    const uint64_t seekGeneration = app.audio.generation();
                    if (seekGeneration == previousGeneration ||
                        app.audio.ringAvailableBlocks() != 0 ||
                        !pushMockBlocks(app, seekGeneration, error)) {
                        std::cerr << "Could not republish mock audio after loop seek: "
                                  << error << '\n';
                        ready = false;
                    }
                }
            } else if (state == CaptureState::Browser ||
                       state == CaptureState::BrowserTabs ||
                       state == CaptureState::BrowserLong) {
                app.browsing = true;
                app.directory = fs::current_path() / "mock-library";
                app.selected = 1;
                const std::array<const char*, 12> mockNames{{
                    "01 - Neon Circuit.mp3", "02 - Midnight Signal.flac",
                    "03 - Warehouse Echo.wav", "04 - Afterhours Drive.mp3",
                    "05 - Blue Voltage.flac", "06 - Last Train Home.wav",
                    "A Very Long Track Name That Keeps Going Across The Screen Before The Final Mix.mp3",
                    "Club Lights.wav", "Sunset Drive.flac", "あしたの夜.mp3",
                    "カナリア.wav", "東京の夜.flac"
                }};
                for (const char* name : mockNames) {
                    app.entries.push_back(brickdjp::makeBrowserEntry(name, false));
                }
                std::sort(app.entries.begin(), app.entries.end(), brickdjp::browserEntryLess);
                app.browserGroupFirst.fill(-1);
                for (std::size_t i = 0; i < app.entries.size(); ++i) {
                    int& first = app.browserGroupFirst[app.entries[i].group];
                    if (first < 0) first = static_cast<int>(i);
                }
                if (state == CaptureState::BrowserTabs) app.selected = app.browserGroupFirst[35];
                if (state == CaptureState::BrowserLong) app.selected = app.browserGroupFirst[9];
                app.browseOffset = brickdjp::browserScrollOffset(
                    app.selected, 0, static_cast<int>(app.entries.size()),
                    brickdjp::browserVisibleRows());
                app.trackPath = app.directory / mockNames[1];
                filename = state == CaptureState::Browser ? "ui-browser.bmp" :
                    state == CaptureState::BrowserTabs ? "ui-browser-tabs.bmp" :
                                                         "ui-browser-long.bmp";
            } else if (state == CaptureState::Playlists ||
                       state == CaptureState::PlaylistTracks) {
                app.browsing = true;
                app.directory = outputDirectory / "mock-library";
                fs::create_directories(app.directory);
                brickdjp::Playlist playlist;
                playlist.name = "Warehouse Set";
                playlist.path = app.directory / "playlists" / "Warehouse Set.m3u8";
                const std::array<const char*, 6> names{{
                    "Neon Circuit", "Midnight Signal", "Warehouse Echo",
                    "Afterhours Drive", "Blue Voltage", "Last Train Home"
                }};
                for (const char* name : names) {
                    const fs::path track =
                        app.directory / (std::string(name) + ".mp3");
                    std::ofstream(track) << "mock";
                    playlist.entries.push_back({track, name, -1});
                }
                app.playlists = {playlist};
                brickdjp::Playlist second;
                second.name = "Sunset Drive";
                second.entries = playlist.entries;
                second.entries.resize(3);
                app.playlists.push_back(second);
                app.currentPlaylist = playlist;
                app.browserMode = state == CaptureState::Playlists
                    ? brickdjp::BrowserMode::Playlists
                    : brickdjp::BrowserMode::PlaylistTracks;
                app.playlistTrackSelected = 1;
                filename = state == CaptureState::Playlists
                    ? "ui-playlists.bmp" : "ui-playlist-tracks.bmp";
            } else if (state == CaptureState::Settings) {
                app.settingsOpen = true;
                app.settingsSelected = 1;
                app.masterTempo = true;
                filename = "ui-settings.bmp";
            } else if (state == CaptureState::KeyMap) {
                app.settingsOpen = true;
                app.settingsPage = brickdjp::SettingsPage::KeyMap;
                app.keyMapSelected = 0;
                app.keyMapMessage = "A REMAP   Y RESET ONE";
                filename = "ui-keymap.bmp";
            } else if (state == CaptureState::Tuner) {
                app.tunerOpen = true;
                app.eqSettings.preset = brickdjp::EqPreset::Donshari;
                app.tunerSelectedBand = 0;
                filename = "ui-tuner.bmp";
            }

            const bool browser = state == CaptureState::Browser ||
                state == CaptureState::BrowserTabs || state == CaptureState::BrowserLong ||
                state == CaptureState::Playlists ||
                state == CaptureState::PlaylistTracks ||
                state == CaptureState::Settings ||
                state == CaptureState::KeyMap ||
                state == CaptureState::Tuner;
            if (ready && state != CaptureState::Normal && !browser && !app.audio.play()) {
                std::cerr << "Could not start mock playback\n";
            } else if (ready) {
                if (state != CaptureState::Normal && !browser) {
                    SDL_Delay(100);
                }
                captured = saveBmp(app, outputDirectory / filename, checkLoopIcon);
                if (captured && themeIndex == 0) {
                    const Uint64 start = SDL_GetPerformanceCounter();
                    constexpr int kFrames = 60;
                    for (int i = 0; i < kFrames; ++i) brickdjp::renderFrame(app);
                    std::cout << "render frame avg ms (software renderer, host): "
                              << 1000.0 * (SDL_GetPerformanceCounter() - start) /
                                     SDL_GetPerformanceFrequency() / kFrames << '\n';
                }
            }
        }
    }

    if (audioOpened) app.audio.close();
    if (uiInitialized) brickdjp::shutdownUi(app);
    return captured;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr << "Usage: brickdjp_ui_capture <output-directory> [browser|browser-tabs|browser-long|loop-icon-check]\n";
        return 2;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL init failed: " << SDL_GetError() << '\n';
        return 1;
    }
    if (TTF_Init() != 0) {
        std::cerr << "SDL_ttf init failed: " << TTF_GetError() << '\n';
        SDL_Quit();
        return 1;
    }

    int result = 0;
    SDL_Window* window = SDL_CreateWindow("BrickDJP UI Capture",
        SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        brickdjp::kWidth, brickdjp::kHeight, SDL_WINDOW_HIDDEN);
    SDL_Renderer* renderer = window
        ? SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE) : nullptr;
    if (!window || !renderer ||
        SDL_RenderSetLogicalSize(renderer, brickdjp::kWidth, brickdjp::kHeight) != 0) {
        std::cerr << "Renderer setup failed: " << SDL_GetError() << '\n';
        result = 1;
    }

    const fs::path outputDirectory(argv[1]);
    std::error_code ec;
    if (result == 0) {
        fs::create_directories(outputDirectory, ec);
        if (ec) {
            std::cerr << "Could not create screenshot directory: " << ec.message() << '\n';
            result = 1;
        }
    }
    if (result == 0 && argc == 3) {
        const std::string selection = argv[2];
        CaptureState state = CaptureState::Browser;
        const bool checkLoopIcon = selection == "loop-icon-check";
        if (selection == "browser-tabs") state = CaptureState::BrowserTabs;
        else if (selection == "browser-long") state = CaptureState::BrowserLong;
        else if (selection == "playlists") state = CaptureState::Playlists;
        else if (selection == "playlist-tracks") state = CaptureState::PlaylistTracks;
        else if (selection == "settings") state = CaptureState::Settings;
        else if (selection == "tuner") state = CaptureState::Tuner;
        else if (selection == "keymap") state = CaptureState::KeyMap;
        else if (checkLoopIcon) state = CaptureState::Normal;
        else if (selection != "browser") {
            std::cerr << "Unknown capture state: " << selection << '\n';
            result = 2;
        }
        if (result == 0 && !captureState(window, renderer, outputDirectory, state, -1,
                                         checkLoopIcon))
            result = 1;
    }
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Normal)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Playing)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Loop)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Browser)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::BrowserTabs)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::BrowserLong)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Playlists)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::PlaylistTracks)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::Settings)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::BpmUnset)) result = 1;
    if (argc == 2 && result == 0 && !captureState(window, renderer, outputDirectory,
                                     CaptureState::BpmSet)) result = 1;

    if (argc == 2 && result == 0) {
        for (std::size_t i = 0; i < brickdjp::kThemeCount && result == 0; ++i) {
            if (!captureState(window, renderer, outputDirectory, CaptureState::Playing,
                              static_cast<int>(i))) result = 1;
        }
    }

    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return result;
}
