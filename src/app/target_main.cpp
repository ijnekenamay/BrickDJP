// Target main for TrimUI Brick Pro (DRM/ALSA/evdev backends)
// Entry point for portmaster package

#include "core/audio/AudioEngine.h"
#include "core/audio/AudioFormat.h"
#include "core/audio/AudioOutput.h"
#include "core/audio/PcmRingBuffer.h"
#include "core/codec/DecoderWorker.h"
#include "core/concurrency/SpscQueue.h"
#include "core/domain/DeckController.h"
#include "core/domain/DeckState.h"
#include "core/input/InputProcessor.h"
#include "core/input/InputTypes.h"
#include "core/library/FileBrowser.h"
#include "core/settings/Settings.h"
#include "core/settings/SettingsStore.h"

// Platform backends (conditional)
#if DJPLAYER_HAS_ALSA
#include "platform/alsa/AlsaAudioOutput.h"
#endif
#if DJPLAYER_HAS_DRM
#include "platform/drm/DrmDisplay.h"
#endif
#if DJPLAYER_HAS_EVDEV
#include "platform/evdev/EvdevInput.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <atomic>
#include <vector>
#include <array>
#include <functional>
#include <optional>
#include <cinttypes>

using namespace djplayer;

namespace {

// Frame timing
constexpr int TARGET_FPS = 60;
constexpr int FRAME_US = 1'000'000 / TARGET_FPS;

int64_t nowMicroseconds() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

#if DJPLAYER_HAS_DRM
// Simple software renderer for DRM framebuffer (XRGB8888).
// A frame is drawn into a single acquired buffer and presented once in
// endFrame() to avoid tearing/flicker.
class SoftwareRenderer {
public:
    explicit SoftwareRenderer(platform::DrmDisplay& display) : display_(display) {}

    void beginFrame() {
        frame_ = display_.acquireBuffer();
    }

    void endFrame() {
        if (frame_) {
            display_.presentBuffer(*frame_);
            frame_.reset();
        }
    }

    void clear(uint32_t color) {
        if (!frame_) return;

        const uint32_t width = display_.width();
        const uint32_t height = display_.height();
        const uint32_t pitch = frame_->pitch;
        uint8_t* dst = frame_->map_ptr;

        for (uint32_t y = 0; y < height; ++y) {
            uint32_t* row = reinterpret_cast<uint32_t*>(dst + y * pitch);
            for (uint32_t x = 0; x < width; ++x) {
                row[x] = color;
            }
        }
    }

    void fillRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
        if (!frame_) return;

        const uint32_t pitch = frame_->pitch;
        uint8_t* dst = frame_->map_ptr;

        uint32_t x_end = std::min(x + w, display_.width());
        uint32_t y_end = std::min(y + h, display_.height());

        for (uint32_t yy = y; yy < y_end; ++yy) {
            uint32_t* row = reinterpret_cast<uint32_t*>(dst + yy * pitch);
            for (uint32_t xx = x; xx < x_end; ++xx) {
                row[xx] = color;
            }
        }
    }

    // Draw a simple waveform overview using extractOverview
    void drawWaveformOverview(const analysis::WaveformPyramid& pyramid, uint32_t y, uint32_t h, uint32_t color) {
        if (!frame_) return;

        const uint32_t width = display_.width();
        const uint32_t pitch = frame_->pitch;
        uint8_t* dst = frame_->map_ptr;

        // Extract overview peaks
        std::vector<analysis::WaveformPeak> overview_peaks(width);
        pyramid.extractOverview(overview_peaks.data(), width);

        for (uint32_t x = 0; x < width; ++x) {
            float peak = std::max(std::abs(overview_peaks[x].min_val), overview_peaks[x].max_val);
            int bar_h = static_cast<int>(peak * h);
            int center = static_cast<int>(y) + static_cast<int>(h) / 2;

            for (int yy = center - bar_h; yy <= center + bar_h; ++yy) {
                if (yy >= 0 && static_cast<uint32_t>(yy) < display_.height()) {
                    uint32_t* row = reinterpret_cast<uint32_t*>(dst + yy * pitch);
                    row[x] = color;
                }
            }
        }
    }

private:
    platform::DrmDisplay& display_;
    std::optional<platform::DrmBuffer> frame_;
};

// Color palette (XRGB8888)
struct Palette {
    uint32_t background = 0xFF181818;
    uint32_t panel = 0xFF202020;
    uint32_t raised = 0xFF282828;
    uint32_t divider = 0xFF383838;
    uint32_t text = 0xFFFFFFFF;
    uint32_t accent = 0xFF00D4AA;   // Teal accent
    uint32_t warning = 0xFFFFAA00;
    uint32_t error = 0xFFFF4444;
    uint32_t cue = 0xFFFF6600;
    uint32_t played = 0xFF00FF00;
    uint32_t unsupported = 0xFF888888;
};

// Screen modes
enum class ScreenMode { Deck, Browse };

// UI state
struct UIState {
    ScreenMode screen = ScreenMode::Deck;
    bool browse_show_info = false;
    library::FileBrowser browser;
    char jump_overlay_char = 0;
    int64_t jump_overlay_timer = 0;
    int jump_letter_index = 0;
    size_t jump_page = 0;
    std::string toast_message;
    int64_t toast_timer = 0;
    bool track_loading = false;
    std::string loading_track_path;
    int64_t last_a_press = 0;
    bool a_was_pressed = false;
};

// Render DECK screen
void renderDeck(SoftwareRenderer& renderer, const Palette& palette,
                const domain::DeckStateSnapshot& state, const analysis::WaveformPyramid& pyramid,
                const UIState& ui) {
    renderer.clear(palette.background);

    // Overview waveform (top portion)
    renderer.drawWaveformOverview(pyramid, 20, 120, palette.accent);

    // Track info area
    renderer.fillRect(10, 160, 700, 100, palette.panel);

    // Play state indicator
    uint32_t state_color = palette.accent;
    if (state.play_state == domain::PlayState::Playing) state_color = palette.cue;
    renderer.fillRect(10, 170, 40, 40, state_color);

    // Tempo
    renderer.fillRect(60, 170, 200, 40, palette.text);

    // Elapsed/Remaining time
    renderer.fillRect(280, 170, 180, 40, palette.text);

    // Waveform detail (enlarged view)
    renderer.drawWaveformOverview(pyramid, 280, 100, palette.accent);

    // Toast
    if (ui.toast_timer > 0 && !ui.toast_message.empty()) {
        renderer.fillRect(160, 400, 400, 60, palette.raised);
        renderer.fillRect(170, 410, 380, 40, palette.warning);
    }
}

// Render BROWSE screen
void renderBrowse(SoftwareRenderer& renderer, const Palette& palette, const UIState& ui) {
    renderer.clear(palette.background);

    // Header
    renderer.fillRect(0, 0, 720, 60, palette.panel);
    renderer.fillRect(10, 10, 60, 40, palette.accent);  // [SD]

    // List area
    const int list_y = 70;
    const int row_h = 44;
    const int visible_rows = 9;

    const auto& entries = ui.browser.entries();
    size_t cursor = ui.browser.cursorIndex();
    size_t start = (cursor >= visible_rows) ? cursor - visible_rows + 1 : 0;

    for (int row = 0; row < visible_rows; ++row) {
        size_t idx = start + row;
        int y = list_y + row * row_h;

        if (idx >= entries.size()) break;

        const auto& entry = entries[idx];
        bool selected = (idx == cursor);

        // Row background
        renderer.fillRect(0, y, 720, row_h, selected ? palette.accent : palette.raised);

        // Icon
        uint32_t icon_color = palette.text;
        if (entry.type == library::EntryType::AudioFile) icon_color = palette.cue;
        else if (entry.type == library::EntryType::UnsupportedFile) icon_color = palette.unsupported;
        renderer.fillRect(10, y + 12, 20, 20, icon_color);

        // Played marker
        if (entry.type == library::EntryType::AudioFile && entry.played) {
            renderer.fillRect(35, y + 12, 20, 20, palette.played);
        }

        // Name
        int name_x = entry.played ? 60 : 40;
        renderer.fillRect(name_x, y + 12, 400, 20, palette.text);

        // BPM/Key/Length (if audio file)
        if (entry.type == library::EntryType::AudioFile) {
            if (entry.analyzed && entry.bpm > 0) {
                renderer.fillRect(450, y + 12, 100, 20, palette.text);
            } else {
                renderer.fillRect(450, y + 12, 100, 20, palette.unsupported);
            }
        }
    }

    // Jump overlay
    if (ui.jump_overlay_timer > 0 && ui.jump_overlay_char) {
        renderer.fillRect(260, 180, 200, 200, palette.accent);
        renderer.fillRect(310, 230, 100, 100, palette.text);
    }

    // Hint bar
    renderer.fillRect(0, 430, 720, 50, palette.panel);
    // Hints: ↑↓ A B X Y L1 SELECT
    renderer.fillRect(10, 435, 150, 40, palette.text);
    renderer.fillRect(170, 435, 80, 40, palette.accent);
    renderer.fillRect(260, 435, 60, 40, palette.text);
    renderer.fillRect(330, 435, 60, 40, palette.text);
    renderer.fillRect(400, 435, 60, 40, palette.text);
    renderer.fillRect(470, 435, 100, 40, palette.text);
    renderer.fillRect(580, 435, 130, 40, palette.text);

    // Toast
    if (ui.toast_timer > 0 && !ui.toast_message.empty()) {
        renderer.fillRect(160, 380, 400, 60, palette.raised);
        renderer.fillRect(170, 390, 380, 40, palette.warning);
    }
}

#else
// Dummy types and stubs when DRM is disabled
struct Palette {
    uint32_t background = 0xFF181818;
    uint32_t panel = 0xFF202020;
    uint32_t raised = 0xFF282828;
    uint32_t divider = 0xFF383838;
    uint32_t text = 0xFFFFFFFF;
    uint32_t accent = 0xFF00D4AA;
    uint32_t warning = 0xFFFFAA00;
    uint32_t error = 0xFFFF4444;
    uint32_t cue = 0xFFFF6600;
    uint32_t played = 0xFF00FF00;
    uint32_t unsupported = 0xFF888888;
};

enum class ScreenMode { Deck, Browse };

struct UIState {
    ScreenMode screen = ScreenMode::Deck;
    bool browse_show_info = false;
    library::FileBrowser browser;
    char jump_overlay_char = 0;
    int64_t jump_overlay_timer = 0;
    int jump_letter_index = 0;
    size_t jump_page = 0;
    std::string toast_message;
    int64_t toast_timer = 0;
    bool track_loading = false;
    std::string loading_track_path;
    int64_t last_a_press = 0;
    bool a_was_pressed = false;
};

void renderDeck(...) {}
void renderBrowse(...) {}

#endif  // DJPLAYER_HAS_DRM

}  // namespace

int main(int argc, char* argv[]) {
    // Parse arguments
    std::string music_root = "/mnt/SDCARD/Music";
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--music-root") == 0 && i + 1 < argc) {
            music_root = argv[++i];
        }
    }

    // Enable line buffering for real-time log output
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IOLBF, 0);

    printf("=== DJPlayer Starting ===\n");
    printf("Version: 0.1.0\n");
    printf("Build: %s %s\n", __DATE__, __TIME__);
    printf("Music root: %s\n", music_root.c_str());
    
    // Print backend availability
    printf("Backends: DRM=%s ALSA=%s EVDEV=%s\n",
           DJPLAYER_HAS_DRM ? "YES" : "NO",
           DJPLAYER_HAS_ALSA ? "YES" : "NO",
           DJPLAYER_HAS_EVDEV ? "YES" : "NO");

    // Check DRM device if available
#if DJPLAYER_HAS_DRM
    printf("Checking DRM devices...\n");
    int ls_rc = system("ls -la /dev/dri/ 2>/dev/null || echo 'No /dev/dri/'");
    (void)ls_rc;
#endif

    // Platform backends (conditionally initialized)
#if DJPLAYER_HAS_DRM
    platform::DrmDisplay display;
    platform::DrmDisplayConfig disp_config;
    disp_config.width = 720;
    disp_config.height = 480;
    disp_config.format = 0x34325258;  // XR24

    printf("Initializing DRM display...\n");
    if (!display.initialize(disp_config)) {
        fprintf(stderr, "FATAL: Display init failed: %s\n", display.lastError());
        fprintf(stderr, "Check /dev/dri/card0 exists and permissions.\n");
        return 1;
    }
    printf("Display initialized: %ux%u (pitch: %u)\n", display.width(), display.height(), display.pitch());
#else
    fprintf(stderr, "WARNING: DRM backend disabled at compile time. Display will not work.\n");
    struct DummyDisplay {
        int width() const { return 720; }
        int height() const { return 480; }
    };
    DummyDisplay display;
#endif

#if DJPLAYER_HAS_ALSA
    platform::AlsaAudioOutput audio;
    audio::AudioConfig audio_config;
    audio_config.sample_rate = 48000;
    audio_config.channel_count = 2;

    printf("Initializing ALSA audio...\n");
    if (!audio.open(audio_config)) {
        fprintf(stderr, "FATAL: Audio init failed: %s\n", audio.lastError());
        fprintf(stderr, "Check ALSA devices with 'aplay -l'\n");
        return 1;
    }
    printf("Audio initialized: %uHz %uch\n", audio.info().sample_rate, audio.info().channel_count);
#else
    fprintf(stderr, "WARNING: ALSA backend disabled at compile time. Audio will not work.\n");
    struct DummyAudio {
        void setRenderCallback(audio::AudioRenderCallback, void*) {}
        void start() {}
        void stop() {}
        audio::AudioDeviceInfo info() const { return {"dummy", 48000, 2, 0, 0, true}; }
    };
    DummyAudio audio;
#endif

#if DJPLAYER_HAS_EVDEV
    platform::EvdevInput input;
    printf("Initializing evdev input...\n");
    if (!input.initialize()) {
        fprintf(stderr, "FATAL: Input init failed: %s\n", input.lastError());
        fprintf(stderr, "Check /dev/input/ devices and permissions.\n");
        return 1;
    }
    printf("Input initialized successfully\n");
#else
    fprintf(stderr, "WARNING: EVDEV backend disabled at compile time. Input will not work.\n");
    struct DummyInput {
        void setCallback(std::function<void(const input::InputEvent&)>) {}
        void shutdown() {}
        const char* lastError() const { return "evdev not available"; }
    };
    DummyInput input;
#endif

    // Initialize core systems
    audio::AudioEngine engine;

#if DJPLAYER_HAS_ALSA
    // Set up audio callback: AlsaAudioOutput calls AudioEngine::renderCallback with engine as user data
    audio.setRenderCallback(audio::AudioEngine::renderCallback, &engine);
    audio.start();
    printf("Audio engine started\n");
#else
    fprintf(stderr, "WARNING: Audio engine running without output backend\n");
#endif

    codec::DecoderWorker decoder(engine);
    decoder.start();

    domain::DeckController& deck = engine.deckController();

    // Load settings
    settings::Settings settings;
    std::string settings_error;
    if (!settings::SettingsStore::load("/mnt/SDCARD/.djplayer/settings.json", settings, settings_error)) {
        if (!settings_error.empty()) {
            fprintf(stderr, "Settings load warning: %s\n", settings_error.c_str());
        }
    }

    // Initialize file browser
    UIState ui;
    if (!ui.browser.setRoot(music_root)) {
        fprintf(stderr, "Failed to set music root: %s\n", music_root.c_str());
        // Try fallback
        ui.browser.setRoot("/mnt/SDCARD");
    }

    // Wire input callback
    input::InputProcessor processor;
    concurrency::SpscQueue<input::InputEvent, 512> raw_queue;
    concurrency::SpscQueue<input::ActionEvent, 2048> action_queue;
    std::atomic<bool> running{true};

#if DJPLAYER_HAS_EVDEV
    input.setCallback([&](const input::InputEvent& ev) {
        if (!raw_queue.tryPush(ev)) {
            // Drop event
        }
    });
#endif

    // Main loop
    int64_t frame_start = nowMicroseconds();
    int frame_count = 0;

    printf("Entering main loop...\n");
    int64_t last_status_log = 0;

    while (running) {
        // Periodic status log every 5 seconds
        int64_t now = nowMicroseconds();
        if (now - last_status_log > 5'000'000) {
            printf("[STATUS] Frame: %d, Deck: %s, Screen: %s, TrackLoading: %s, DecoderActive: %s\n",
                   frame_count,
                   domain::toString(deck.snapshot().play_state),
                   ui.screen == ScreenMode::Deck ? "DECK" : "BROWSE",
                   ui.track_loading ? "YES" : "NO",
                   decoder.isActive() ? "YES" : "NO");
            last_status_log = now;
        }
        frame_start = nowMicroseconds();

        // Process input events
        input::InputEvent raw;
        std::vector<input::ActionEvent> actions;
        while (raw_queue.tryPop(raw)) {
            processor.onEvent(raw, actions);
        }
        processor.tick(frame_start, actions);

        // Handle actions
        for (const auto& action : actions) {
            if (action.action == input::LogicalAction::Browse && action.type == input::ActionEventType::Press) {
                if (ui.screen == ScreenMode::Deck) {
                    ui.screen = ScreenMode::Browse;
                } else {
                    ui.screen = ScreenMode::Deck;
                }
            } else if (ui.screen == ScreenMode::Browse) {
                // BROWSE mode actions
                if (action.action == input::LogicalAction::Back) {
                    if (action.type == input::ActionEventType::Press) {
                        ui.browser.navigateUp();
                        ui.jump_letter_index = 0;
                        ui.jump_page = 0;
                        ui.jump_overlay_char = 0;
                    } else if (action.type == input::ActionEventType::Repeat) {
                        ui.browser.setRoot(ui.browser.rootPath());
                        ui.jump_letter_index = 0;
                        ui.jump_page = 0;
                        ui.jump_overlay_char = 0;
                    }
                } else if (action.action == input::LogicalAction::SelectorUp) {
                    if (action.type == input::ActionEventType::Press || action.type == input::ActionEventType::Repeat) {
                        ui.browser.moveCursor(-static_cast<int>(action.value));
                    }
                } else if (action.action == input::LogicalAction::SelectorDown) {
                    if (action.type == input::ActionEventType::Press || action.type == input::ActionEventType::Repeat) {
                        ui.browser.moveCursor(static_cast<int>(action.value));
                    }
                } else if (action.action == input::LogicalAction::SelectorPress) {
                    if (action.type == input::ActionEventType::Press) {
                        int64_t now = action.timestamp_us;
                        if (ui.a_was_pressed && (now - ui.last_a_press) < 500'000) {
                            // Double press = load
                            const auto* entry = ui.browser.selectedEntry();
                            if (entry && entry->isAudioFile()) {
                                std::string path = ui.browser.activateCurrent();
                                if (!path.empty()) {
                                    if (ui.track_loading && !engine.isReadyToPlay()) {
                                        ui.toast_message = "LOAD LOCK: Track not ready";
                                        ui.toast_timer = 2'000'000;
                                    } else {
                                        decoder.enqueueCommand(codec::DecoderCommand::loadTrack(path, 0));
                                        engine.enqueueCommand(domain::DeckCommand::loadTrack(48'000 * 300, 48'000, 0));
                                        ui.browser.markPlayed(path);
                                        ui.screen = ScreenMode::Deck;
                                        ui.track_loading = true;
                                        ui.loading_track_path = path;
                                    }
                                }
                            }
                            ui.a_was_pressed = false;
                        } else {
                            const auto* entry_before = ui.browser.selectedEntry();
                            ui.browser.activateCurrent();
                            if (entry_before && entry_before->isDirectory()) {
                                ui.jump_letter_index = 0;
                                ui.jump_page = 0;
                                ui.jump_overlay_char = 0;
                            }
                            ui.a_was_pressed = true;
                            ui.last_a_press = now;
                        }
                    }
                } else if (action.action == input::LogicalAction::SelectorLongPress) {
                    if (action.type == input::ActionEventType::Press) {
                        using JumpMode = library::FileBrowser::JumpMode;
                        if (ui.browser.jumpMode() == JumpMode::None) {
                            ui.browser.setJumpMode(JumpMode::Alphabet);
                            ui.jump_letter_index = 0;
                            ui.jump_overlay_char = 'A';
                            ui.browser.jumpToLetter('A');
                        } else if (ui.browser.jumpMode() == JumpMode::Alphabet) {
                            ui.browser.setJumpMode(JumpMode::Page);
                            ui.jump_page = 0;
                            ui.jump_overlay_char = '1';
                            ui.browser.jumpToPage(0);
                        } else {
                            ui.browser.setJumpMode(JumpMode::None);
                            ui.jump_letter_index = 0;
                            ui.jump_page = 0;
                            ui.jump_overlay_char = 0;
                        }
                        ui.jump_overlay_timer = 1'000'000;
                    }
                } else if (action.action == input::LogicalAction::SelectorLeft) {
                    using JumpMode = library::FileBrowser::JumpMode;
                    if (ui.browser.jumpMode() == JumpMode::Alphabet) {
                        if (ui.jump_letter_index > 0) --ui.jump_letter_index;
                        ui.jump_overlay_char = 'A' + ui.jump_letter_index;
                        ui.browser.jumpToLetter(ui.jump_overlay_char);
                        ui.jump_overlay_timer = 1'000'000;
                    } else if (ui.browser.jumpMode() == JumpMode::Page) {
                        if (ui.jump_page > 0) --ui.jump_page;
                        ui.browser.jumpToPage(ui.jump_page);
                        ui.jump_overlay_char = '1' + (ui.jump_page % 10);
                        ui.jump_overlay_timer = 1'000'000;
                    }
                } else if (action.action == input::LogicalAction::SelectorRight) {
                    using JumpMode = library::FileBrowser::JumpMode;
                    if (ui.browser.jumpMode() == JumpMode::Alphabet) {
                        if (ui.jump_letter_index < 25) ++ui.jump_letter_index;
                        ui.jump_overlay_char = 'A' + ui.jump_letter_index;
                        ui.browser.jumpToLetter(ui.jump_overlay_char);
                        ui.jump_overlay_timer = 1'000'000;
                    } else if (ui.browser.jumpMode() == JumpMode::Page) {
                        ++ui.jump_page;
                        ui.browser.jumpToPage(ui.jump_page);
                        ui.jump_overlay_char = '1' + (ui.jump_page % 10);
                        ui.jump_overlay_timer = 1'000'000;
                    }
                } else if (action.action == input::LogicalAction::Sort) {
                    if (action.type == input::ActionEventType::Press) {
                        ui.browser.cycleSortMode();
                        ui.jump_letter_index = 0;
                        ui.jump_page = 0;
                        ui.jump_overlay_char = 0;
                    }
                } else if (action.action == input::LogicalAction::Info) {
                    if (action.type == input::ActionEventType::Press) {
                        ui.browse_show_info = !ui.browse_show_info;
                    }
                } else if (action.action == input::LogicalAction::Filter) {
                    if (action.type == input::ActionEventType::Press) {
                        ui.browser.setFilterAudioOnly(!ui.browser.filterAudioOnly());
                        ui.jump_letter_index = 0;
                        ui.jump_page = 0;
                        ui.jump_overlay_char = 0;
                    }
                }
            } else {
                // DECK mode actions
                if (action.action == input::LogicalAction::PlayPause && action.type == input::ActionEventType::Press) {
                    engine.enqueueCommand(domain::DeckCommand::playPause(action.timestamp_us));
                } else if (action.action == input::LogicalAction::Cue) {
                    if (action.type == input::ActionEventType::Press) {
                        engine.enqueueCommand(domain::DeckCommand::cuePress(action.timestamp_us));
                    } else if (action.type == input::ActionEventType::Release) {
                        engine.enqueueCommand(domain::DeckCommand::cueRelease(action.timestamp_us));
                    }
                }
                // ... other deck actions
            }
        }

        // Update timers
        if (ui.jump_overlay_timer > 0) {
            ui.jump_overlay_timer -= FRAME_US;
            if (ui.jump_overlay_timer < 0) ui.jump_overlay_timer = 0;
        }
        if (ui.toast_timer > 0) {
            ui.toast_timer -= FRAME_US;
            if (ui.toast_timer < 0) ui.toast_timer = 0;
        }
        if (ui.track_loading && engine.isReadyToPlay()) {
            ui.track_loading = false;
            ui.loading_track_path.clear();
        }

        // Get deck state
        domain::DeckStateSnapshot deck_state = deck.snapshot();

        // Get waveform from decoder
        analysis::WaveformPyramid pyramid = decoder.hasWaveformData()
            ? decoder.getWaveformPyramid()
            : analysis::WaveformPyramid{};  // Empty

#if DJPLAYER_HAS_DRM
        SoftwareRenderer renderer(display);
        Palette palette;

        renderer.beginFrame();
        if (ui.screen == ScreenMode::Browse) {
            renderBrowse(renderer, palette, ui);
        } else {
            renderDeck(renderer, palette, deck_state, pyramid, ui);
        }
        renderer.endFrame();
#else
        // Fallback: print status
        if (++frame_count % 300 == 0) {
            printf("Frame %d, deck: %s, screen: %s\n", frame_count,
                   domain::toString(deck_state.play_state),
                   ui.screen == ScreenMode::Deck ? "DECK" : "BROWSE");
        }
#endif

        // Frame pacing
        int64_t frame_end = nowMicroseconds();
        int64_t elapsed = frame_end - frame_start;
        if (elapsed < FRAME_US) {
            std::this_thread::sleep_for(std::chrono::microseconds(FRAME_US - elapsed));
        }
    }

    // Cleanup
#if DJPLAYER_HAS_ALSA
    audio.stop();
#endif
#if DJPLAYER_HAS_EVDEV
    input.shutdown();
#endif
#if DJPLAYER_HAS_DRM
    display.shutdown();
#endif
    decoder.stop();

    printf("DJPlayer stopped.\n");
    return 0;
}