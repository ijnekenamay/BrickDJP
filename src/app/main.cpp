#include "core/analysis/WaveformPyramid.h"
#include "core/audio/AudioEngine.h"
#include "core/audio/AudioFormat.h"
#include "core/codec/DecoderWorker.h"
#include "core/concurrency/AtomicSnapshot.h"
#include "core/concurrency/SpscQueue.h"
#include "core/domain/DeckCommand.h"
#include "core/domain/DeckState.h"
#include "core/input/InputProcessor.h"
#include "core/input/InputTypes.h"
#include "core/library/FileBrowser.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(DJPLAYER_HAS_SDL2)
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "platform/sdl/SdlAudioOutput.h"
#include "platform/sdl/SdlInputBackend.h"
#endif

namespace {

using djplayer::input::ActionEvent;
using djplayer::input::ActionEventType;
using djplayer::input::InputEvent;
using djplayer::input::InputEventType;
using djplayer::input::InputLayer;
using djplayer::input::LogicalAction;
using djplayer::input::PhysicalControl;

std::int64_t nowMicroseconds() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

const char* actionTypeName(ActionEventType type) noexcept {
    switch (type) {
        case ActionEventType::Press:
            return "PRESS";
        case ActionEventType::Release:
            return "RELEASE";
        case ActionEventType::Repeat:
            return "REPEAT";
        case ActionEventType::Trigger:
            return "TRIGGER";
        case ActionEventType::Axis:
            return "AXIS";
    }
    return "?";
}

void printBuildInfo() {
    const djplayer::audio::AudioFormat format;
    std::printf("DJPlayer %s\n", DJPLAYER_VERSION);
    std::printf("engine sample rate: %u Hz\n", format.sample_rate);
    std::printf("engine PCM: float32 stereo\n");
#if defined(DJPLAYER_HAS_SDL2)
    std::printf("host simulator: SDL2 %d.%d.%d\n", SDL_MAJOR_VERSION,
                SDL_MINOR_VERSION, SDL_PATCHLEVEL);
#else
    std::printf("host simulator: disabled (SDL2 not found)\n");
#endif
}

void printInputHelp() {
    std::printf(
        "DJPlayer host simulator\n"
        "  PLAY/PAUSE    Z (Button A)\n"
        "  CUE           X (Button B)\n"
        "  Tempo +/-     Arrow Up / Arrow Down (D-pad Up/Down)\n"
        "  Tempo Range   Arrow Left (D-pad Left)\n"
        "  Tempo Reset   Arrow Right (D-pad Right)\n"
        "  Pitch Bend    , / . (Right stick X)\n"
        "  L1/R1/L2/R2   Q / E / 1 / 3\n"
        "  L3/R3         F / G\n"
        "  START/SELECT  Enter / Backspace\n"
        "  MENU          Tab\n"
        "  Quit          Esc or close the window\n"
        "  Hold CUE for Cue Point Sampler. Press PLAY while holding CUE for latch.\n");
}

#if defined(DJPLAYER_HAS_SDL2)

struct Palette {
    SDL_Color background{0, 0, 0, 255};
    SDL_Color panel{14, 15, 18, 255};
    SDL_Color raised{26, 28, 33, 255};
    SDL_Color divider{102, 108, 120, 255};
    SDL_Color text{230, 232, 236, 255};
    SDL_Color accent{25, 184, 240, 255};
    SDL_Color cue{43, 227, 122, 255};
    SDL_Color loop{255, 159, 26, 255};
    SDL_Color jump{185, 138, 255, 255};
    SDL_Color played{43, 227, 122, 255};    // Green for played tracks
    SDL_Color unsupported{102, 108, 120, 255}; // Grey for unsupported files
};

enum class ScreenMode {
    Deck,
    Browse,
};

// BROWSE screen constants (SPEC §9.5, UIUX §9.1)
constexpr int kBrowseHeaderHeight = 72;
constexpr int kBrowseRowHeight = 64;
constexpr int kBrowseVisibleRows = 9;
constexpr int kBrowseListTop = kBrowseHeaderHeight;
constexpr int kBrowseListHeight = kBrowseRowHeight * kBrowseVisibleRows;
constexpr int kBrowseHintHeight = 64;
constexpr int kBrowseInfoHeight = 56;
constexpr int kBrowseListLeft = 32;
constexpr int kBrowseListWidth = 960;
// Column widths (UIUX §9.1 DSN-201)
constexpr int kColNameLeft = 40;   // After icon
constexpr int kColBpmWidth = 120;
constexpr int kColKeyWidth = 80;
constexpr int kColLengthWidth = 120;
constexpr int kColBpmRight = kBrowseListLeft + kBrowseListWidth - kColLengthWidth - kColKeyWidth - kColBpmWidth;

constexpr std::array<PhysicalControl, 17> kDisplayControls{
    PhysicalControl::ButtonA,  PhysicalControl::ButtonB,
    PhysicalControl::ButtonX,  PhysicalControl::ButtonY,
    PhysicalControl::DpadUp,   PhysicalControl::DpadDown,
    PhysicalControl::DpadLeft, PhysicalControl::DpadRight,
    PhysicalControl::L1,       PhysicalControl::R1,
    PhysicalControl::L2,       PhysicalControl::R2,
    PhysicalControl::L3,       PhysicalControl::R3,
    PhysicalControl::Start,    PhysicalControl::Select,
    PhysicalControl::Menu,
};

void fillRect(SDL_Renderer* renderer,
              int x,
              int y,
              int width,
              int height,
              const SDL_Color& color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    const SDL_Rect rect{x, y, width, height};
    SDL_RenderFillRect(renderer, &rect);
}

void drawFrame(SDL_Renderer* renderer,
               int x,
               int y,
               int width,
               int height,
               const SDL_Color& color,
               int thickness) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    for (int offset = 0; offset < thickness; ++offset) {
        const SDL_Rect rect{x + offset, y + offset, width - 2 * offset,
                            height - 2 * offset};
        SDL_RenderDrawRect(renderer, &rect);
    }
}

void drawWaveformPeaks(SDL_Renderer* renderer,
                       int x_start,
                       int y_center,
                       int height,
                       const djplayer::analysis::WaveformPeak* peaks,
                       std::size_t count,
                       const SDL_Color& color_fill,
                       const SDL_Color& color_peak) {
    const float half_h = static_cast<float>(height) * 0.5f;
    for (std::size_t i = 0; i < count; ++i) {
        const int px = x_start + static_cast<int>(i);
        const float max_v = peaks[i].max_val;
        const float min_v = peaks[i].min_val;
        const int y_top = y_center - static_cast<int>(max_v * half_h);
        const int y_bot = y_center - static_cast<int>(min_v * half_h);

        SDL_SetRenderDrawColor(renderer, color_fill.r, color_fill.g,
                               color_fill.b, color_fill.a);
        SDL_RenderDrawLine(renderer, px, y_top, px, y_bot);

        SDL_SetRenderDrawColor(renderer, color_peak.r, color_peak.g,
                               color_peak.b, color_peak.a);
        SDL_RenderDrawPoint(renderer, px, y_top);
        SDL_RenderDrawPoint(renderer, px, y_bot);
    }
}

// Render BROWSE screen (SPEC §9.5, UIUX §9.1)
void renderBrowse(SDL_Renderer* renderer,
                  const djplayer::library::FileBrowser& browser,
                  const Palette& palette,
                  bool show_info,
                  const char* jump_overlay_char) {
    SDL_SetRenderDrawColor(renderer, palette.background.r,
                           palette.background.g, palette.background.b, 255);
    SDL_RenderClear(renderer);

    // Header bar with path (72px)
    fillRect(renderer, 0, 0, 1024, kBrowseHeaderHeight, palette.panel);
    drawFrame(renderer, 0, 0, 1024, kBrowseHeaderHeight, palette.divider, 1);

    // Header: Device [SD] + Path + Sort Mode
    SDL_SetRenderDrawColor(renderer, palette.text.r, palette.text.g, palette.text.b, palette.text.a);
    fillRect(renderer, 16, 16, 60, 40, palette.accent);  // [SD] indicator
    fillRect(renderer, 80, 16, 500, 40, palette.raised); // Path area
    // Sort mode indicator (right side)
    fillRect(renderer, 700, 16, 200, 40, palette.raised);

    // Alphabet/Page Jump overlay (large character in center)
    if (jump_overlay_char && *jump_overlay_char) {
        SDL_SetRenderDrawColor(renderer, palette.accent.r, palette.accent.g, palette.accent.b, 200);
        SDL_Rect overlay_rect{412, 284, 200, 200};  // Center-ish
        SDL_RenderFillRect(renderer, &overlay_rect);
        // Draw character placeholder
        SDL_SetRenderDrawColor(renderer, palette.text.r, palette.text.g, palette.text.b, palette.text.a);
        fillRect(renderer, 462, 334, 100, 100, palette.text);
    }

    // List area background
    fillRect(renderer, kBrowseListLeft, kBrowseListTop, kBrowseListWidth, kBrowseListHeight, palette.raised);
    drawFrame(renderer, kBrowseListLeft, kBrowseListTop, kBrowseListWidth, kBrowseListHeight, palette.divider, 1);

    const auto& entries = browser.entries();
    std::size_t cursor = browser.cursorIndex();
    std::size_t start_idx = 0;
    if (cursor >= kBrowseVisibleRows) {
        start_idx = cursor - kBrowseVisibleRows + 1;
    }

    for (std::size_t row = 0; row < kBrowseVisibleRows; ++row) {
        std::size_t entry_idx = start_idx + row;
        int y = kBrowseListTop + static_cast<int>(row) * kBrowseRowHeight;

        if (entry_idx >= entries.size()) {
            // Empty row separator
            SDL_SetRenderDrawColor(renderer, palette.divider.r, palette.divider.g, palette.divider.b, palette.divider.a);
            SDL_RenderDrawLine(renderer, kBrowseListLeft + 8, y + kBrowseRowHeight - 1,
                               kBrowseListLeft + kBrowseListWidth - 8, y + kBrowseRowHeight - 1);
            continue;
        }

        const auto& entry = entries[entry_idx];
        bool is_selected = (entry_idx == cursor);

        // Row background
        if (is_selected) {
            fillRect(renderer, kBrowseListLeft, y, kBrowseListWidth, kBrowseRowHeight, palette.accent);
            // Left selection bar
            fillRect(renderer, kBrowseListLeft, y, 4, kBrowseRowHeight, palette.text);
        } else {
            fillRect(renderer, kBrowseListLeft, y, kBrowseListWidth, kBrowseRowHeight, palette.raised);
        }

        // Row separator
        if (row < kBrowseVisibleRows - 1 || entry_idx + 1 < entries.size()) {
            SDL_SetRenderDrawColor(renderer, palette.divider.r, palette.divider.g, palette.divider.b, palette.divider.a);
            SDL_RenderDrawLine(renderer, kBrowseListLeft + 8, y + kBrowseRowHeight - 1,
                               kBrowseListLeft + kBrowseListWidth - 8, y + kBrowseRowHeight - 1);
        }

        // Icon area (32px)
        int icon_x = kBrowseListLeft + 4;
        if (entry.type == djplayer::library::EntryType::Directory ||
            entry.type == djplayer::library::EntryType::ParentDir) {
            // Folder icon placeholder
            SDL_SetRenderDrawColor(renderer, palette.text.r, palette.text.g, palette.text.b, palette.text.a);
            SDL_Rect folder_rect{icon_x, y + 16, 20, 24};
            SDL_RenderDrawRect(renderer, &folder_rect);
        } else if (entry.type == djplayer::library::EntryType::AudioFile) {
            // Audio file icon
            SDL_SetRenderDrawColor(renderer, palette.cue.r, palette.cue.g, palette.cue.b, palette.cue.a);
            SDL_Rect note_rect{icon_x + 4, y + 16, 16, 24};
            SDL_RenderFillRect(renderer, &note_rect);
        } else {
            // Unsupported file - X mark
            SDL_SetRenderDrawColor(renderer, palette.unsupported.r, palette.unsupported.g, palette.unsupported.b, palette.unsupported.a);
            SDL_RenderDrawLine(renderer, icon_x + 4, y + 16, icon_x + 20, y + 40);
            SDL_RenderDrawLine(renderer, icon_x + 20, y + 16, icon_x + 4, y + 40);
        }

        // Played marker (green checkmark) - left of name for played audio files
        if (entry.type == djplayer::library::EntryType::AudioFile && entry.played) {
            SDL_SetRenderDrawColor(renderer, palette.played.r, palette.played.g, palette.played.b, palette.played.a);
            // Checkmark placeholder
            SDL_RenderDrawLine(renderer, icon_x + 28, y + 32, icon_x + 34, y + 38);
            SDL_RenderDrawLine(renderer, icon_x + 34, y + 38, icon_x + 42, y + 24);
        }

        // Name text area
        int name_x = kColNameLeft;
        if (entry.type == djplayer::library::EntryType::AudioFile && entry.played) {
            name_x += 16;  // Offset for checkmark
        }
        int name_width = kColBpmRight - name_x - 8;
        SDL_Color name_color = palette.text;
        if (entry.type == djplayer::library::EntryType::UnsupportedFile) {
            name_color = palette.unsupported;
        }
        fillRect(renderer, name_x, y + 12, name_width, 40, name_color);

        // BPM column (right-aligned, 120px) - show --- if not analyzed
        int bpm_x = kColBpmRight;
        if (entry.type == djplayer::library::EntryType::AudioFile) {
            if (entry.analyzed && entry.bpm > 0) {
                fillRect(renderer, bpm_x, y + 12, kColBpmWidth - 8, 40, palette.text);
            } else {
                // Show ---
                fillRect(renderer, bpm_x, y + 12, kColBpmWidth - 8, 40, palette.unsupported);
            }
        }

        // Key column (80px) - show --- if not analyzed
        int key_x = bpm_x + kColBpmWidth;
        if (entry.type == djplayer::library::EntryType::AudioFile) {
            if (entry.analyzed && !entry.key.empty()) {
                fillRect(renderer, key_x, y + 12, kColKeyWidth - 8, 40, palette.text);
            } else {
                fillRect(renderer, key_x, y + 12, kColKeyWidth - 8, 40, palette.unsupported);
            }
        }

        // Length column (120px)
        int len_x = key_x + kColKeyWidth;
        if (entry.type == djplayer::library::EntryType::AudioFile) {
            if (entry.length_seconds > 0) {
                fillRect(renderer, len_x, y + 12, kColLengthWidth - 8, 40, palette.text);
            } else {
                fillRect(renderer, len_x, y + 12, kColLengthWidth - 8, 40, palette.unsupported);
            }
        }
    }

    // Scrollbar (right edge, 8px wide)
    if (entries.size() > kBrowseVisibleRows) {
        int scrollbar_x = kBrowseListLeft + kBrowseListWidth - 8;
        int scrollbar_h = kBrowseListHeight;
        float thumb_ratio = static_cast<float>(kBrowseVisibleRows) / static_cast<float>(entries.size());
        int thumb_h = static_cast<int>(scrollbar_h * thumb_ratio);
        float scroll_ratio = static_cast<float>(start_idx) / static_cast<float>(entries.size() - kBrowseVisibleRows);
        int thumb_y = kBrowseListTop + static_cast<int>((scrollbar_h - thumb_h) * scroll_ratio);

        fillRect(renderer, scrollbar_x, kBrowseListTop, 8, scrollbar_h, palette.divider);
        fillRect(renderer, scrollbar_x, thumb_y, 8, thumb_h, palette.accent);
    }

    // Hint bar (64px)
    int hint_y = kBrowseListTop + kBrowseListHeight;
    fillRect(renderer, 0, hint_y, 1024, kBrowseHintHeight, palette.panel);
    drawFrame(renderer, 0, hint_y, 1024, kBrowseHintHeight, palette.divider, 1);
    // Hint text placeholders
    fillRect(renderer, 32, hint_y + 12, 200, 40, palette.text);  // ↑↓ 移動
    fillRect(renderer, 250, hint_y + 12, 120, 40, palette.accent); // A 決定
    fillRect(renderer, 390, hint_y + 12, 100, 40, palette.text);  // B 戻る
    fillRect(renderer, 510, hint_y + 12, 120, 40, palette.text);  // X INFO
    fillRect(renderer, 650, hint_y + 12, 100, 40, palette.text);  // Y フィルタ
    fillRect(renderer, 770, hint_y + 12, 150, 40, palette.text);  // L1 ソート
    fillRect(renderer, 940, hint_y + 12, 100, 40, palette.text);  // SELECT フォント

    // INFO panel (56px)
    int info_y = hint_y + kBrowseHintHeight;
    if (show_info && cursor < entries.size()) {
        fillRect(renderer, 0, info_y, 1024, kBrowseInfoHeight, palette.raised);
        drawFrame(renderer, 0, info_y, 1024, kBrowseInfoHeight, palette.divider, 1);
        // Selected file info placeholder
        fillRect(renderer, 32, info_y + 8, 960, 40, palette.text);
    }

    SDL_RenderPresent(renderer);
}

// Helper to create a valid WAV file for testing
void createTestWavFile(const std::filesystem::path& path,
                       std::uint32_t sample_rate,
                       std::uint32_t duration_sec,
                       double frequency_hz) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return;

    const std::uint16_t channels = 2;
    const std::uint16_t bits_per_sample = 16;
    const std::uint32_t num_samples = sample_rate * duration_sec;
    const std::uint32_t byte_rate = sample_rate * channels * bits_per_sample / 8;
    const std::uint16_t block_align = channels * bits_per_sample / 8;
    const std::uint32_t data_size = num_samples * block_align;
    const std::uint32_t riff_size = 36 + data_size;

    // RIFF header
    ofs.write("RIFF", 4);
    std::uint32_t le32 = riff_size;
    ofs.write(reinterpret_cast<char*>(&le32), 4);
    ofs.write("WAVE", 4);

    // fmt chunk
    ofs.write("fmt ", 4);
    le32 = 16;  // chunk size
    ofs.write(reinterpret_cast<char*>(&le32), 4);
    std::uint16_t le16 = 1;  // PCM
    ofs.write(reinterpret_cast<char*>(&le16), 2);
    le16 = channels;
    ofs.write(reinterpret_cast<char*>(&le16), 2);
    le32 = sample_rate;
    ofs.write(reinterpret_cast<char*>(&le32), 4);
    le32 = byte_rate;
    ofs.write(reinterpret_cast<char*>(&le32), 4);
    le16 = block_align;
    ofs.write(reinterpret_cast<char*>(&le16), 2);
    le16 = bits_per_sample;
    ofs.write(reinterpret_cast<char*>(&le16), 2);

    // data chunk
    ofs.write("data", 4);
    le32 = data_size;
    ofs.write(reinterpret_cast<char*>(&le32), 4);

    // Generate sine wave data
    const double two_pi = 2.0 * 3.14159265358979323846;
    for (std::uint32_t i = 0; i < num_samples; ++i) {
        double phase = two_pi * frequency_hz * static_cast<double>(i) / static_cast<double>(sample_rate);
        std::int16_t sample = static_cast<std::int16_t>(std::sin(phase) * 32767.0 * 0.5);
        for (int ch = 0; ch < channels; ++ch) {
            ofs.write(reinterpret_cast<char*>(&sample), 2);
        }
    }
}

void renderSimulator(SDL_Renderer* renderer,
                      const std::array<bool,
                                       static_cast<std::size_t>(
                                           PhysicalControl::Count)>& pressed,
                      InputLayer layer,
                      const djplayer::domain::DeckStateSnapshot& deck_state,
                      const djplayer::analysis::WaveformPyramid& pyramid,
                      const Palette& palette) {
    (void)layer;
    SDL_SetRenderDrawColor(renderer, palette.background.r,
                           palette.background.g, palette.background.b, 255);
    SDL_RenderClear(renderer);

    // Header bar (Y: 0..48)
    fillRect(renderer, 0, 0, 1024, 48, palette.panel);
    drawFrame(renderer, 0, 0, 1024, 48, palette.divider, 1);

    // 1. Enlarged Waveform area (Y: 56..240, height 184) - SPEC §8.4, §9.3
    fillRect(renderer, 32, 56, 960, 184, palette.panel);
    drawFrame(renderer, 32, 56, 960, 184, palette.divider, 1);

    constexpr std::size_t kWaveformWidth = 960;
    std::vector<djplayer::analysis::WaveformPeak> enlarged_peaks(kWaveformWidth);
    // Window: 4 seconds @ 48kHz
    constexpr std::size_t kWindowFrames = 48'000 * 4;
    pyramid.extractEnlarged(static_cast<std::int64_t>(deck_state.current_frame),
                            kWindowFrames,
                            enlarged_peaks.data(),
                            kWaveformWidth);

    // Beat grid lines (use actual BPM from beat grid)
    const auto center_f = static_cast<std::int64_t>(deck_state.current_frame);
    const auto half_win = static_cast<std::int64_t>(kWindowFrames / 2);
    const std::int64_t start_f = center_f - half_win;
    const std::int64_t end_f = center_f + half_win;

    // Calculate beat interval in frames from BPM
    std::int64_t kBeatInterval = 24'000;  // Default 120 BPM
    if (deck_state.beat_frames > 0) {
        kBeatInterval = static_cast<std::int64_t>(deck_state.beat_frames);
    }
    const std::int64_t first_beat = (start_f / kBeatInterval) * kBeatInterval;

    // Draw beat grid lines (every beat)
    SDL_SetRenderDrawColor(renderer, 40, 45, 55, 255);
    for (std::int64_t bf = first_beat; bf <= end_f; bf += kBeatInterval) {
        if (bf >= 0 && bf <= static_cast<std::int64_t>(deck_state.total_frames)) {
            const double norm =
                static_cast<double>(bf - start_f) / static_cast<double>(kWindowFrames);
            const int bx = 32 + static_cast<int>(norm * 960.0);
            if (bx >= 32 && bx < 992) {
                SDL_RenderDrawLine(renderer, bx, 56, bx, 240);
            }
        }
    }

    // Draw bar lines (every 4 beats) more prominently
    std::int64_t kBarInterval = kBeatInterval * 4;
    SDL_SetRenderDrawColor(renderer, 60, 70, 85, 255);
    const std::int64_t first_bar = (start_f / kBarInterval) * kBarInterval;
    for (std::int64_t bf = first_bar; bf <= end_f; bf += kBarInterval) {
        if (bf >= 0 && bf <= static_cast<std::int64_t>(deck_state.total_frames)) {
            const double norm =
                static_cast<double>(bf - start_f) / static_cast<double>(kWindowFrames);
            const int bx = 32 + static_cast<int>(norm * 960.0);
            if (bx >= 32 && bx < 992) {
                SDL_RenderDrawLine(renderer, bx, 56, bx, 240);
            }
        }
    }

    // Active CUE line in enlarged waveform
    const auto cue_f = static_cast<std::int64_t>(deck_state.cue_frame);
    if (cue_f >= start_f && cue_f <= end_f) {
        const double norm =
            static_cast<double>(cue_f - start_f) / static_cast<double>(kWindowFrames);
        const int cx = 32 + static_cast<int>(norm * 960.0);
        if (cx >= 32 && cx < 992) {
            SDL_SetRenderDrawColor(renderer, palette.cue.r, palette.cue.g, palette.cue.b, 255);
            SDL_RenderDrawLine(renderer, cx, 56, cx, 240);
        }
    }

    // Blue theme wave peaks
    drawWaveformPeaks(renderer, 32, 148, 160,
                      enlarged_peaks.data(), kWaveformWidth,
                      SDL_Color{25, 140, 220, 255},
                      SDL_Color{130, 225, 255, 255});

    // Hot Cue markers on enlarged waveform (top edge)
    const int y_top = 56;
    const int y_bot = 240;
    for (int i = 0; i < 8; ++i) {
        if (deck_state.hot_cues[i].valid) {
            const std::int64_t hc_f = static_cast<std::int64_t>(deck_state.hot_cues[i].frame);
            if (hc_f >= start_f && hc_f <= end_f) {
                const double norm =
                    static_cast<double>(hc_f - start_f) / static_cast<double>(kWindowFrames);
                const int hx = 32 + static_cast<int>(norm * 960.0);
                if (hx >= 32 && hx < 992) {
                    // Extract color components
                    const std::uint32_t color = deck_state.hot_cues[i].color;
                    const Uint8 r = (color >> 24) & 0xFF;
                    const Uint8 g = (color >> 16) & 0xFF;
                    const Uint8 b = (color >> 8) & 0xFF;
                    SDL_SetRenderDrawColor(renderer, r, g, b, 255);
                    // Draw triangular marker at top
                    SDL_RenderDrawLine(renderer, hx - 3, y_top, hx, y_top - 8);
                    SDL_RenderDrawLine(renderer, hx, y_top - 8, hx + 3, y_top);
                    SDL_RenderDrawLine(renderer, hx - 3, y_top, hx + 3, y_top);
                }
            }
        }
    }

    // Loop region indicator on enlarged waveform
    if (deck_state.loop.state == decltype(deck_state.loop)::State::Active &&
        deck_state.loop.in_valid && deck_state.loop.out_valid) {
        const std::int64_t loop_in = static_cast<std::int64_t>(deck_state.loop.in_frame);
        const std::int64_t loop_out = static_cast<std::int64_t>(deck_state.loop.out_frame);
        
        // Draw loop brace at bottom
        auto drawLoopBrace = [&](std::int64_t frame_f, bool is_start) {
            if (frame_f < start_f || frame_f > end_f) return;
            const double norm = static_cast<double>(frame_f - start_f) / static_cast<double>(kWindowFrames);
            const int lx = 32 + static_cast<int>(norm * 960.0);
            if (lx < 32 || lx >= 992) return;
            
            SDL_SetRenderDrawColor(renderer, palette.loop.r, palette.loop.g, palette.loop.b, 255);
            const int y_lo = y_bot;
            // Loop bracket: vertical line + horizontal
            SDL_RenderDrawLine(renderer, lx, y_lo - 12, lx, y_lo);
            if (is_start) {
                SDL_RenderDrawLine(renderer, lx, y_lo - 12, lx + 8, y_lo - 12);
            } else {
                SDL_RenderDrawLine(renderer, lx, y_lo - 12, lx - 8, y_lo - 12);
            }
        };
        
        drawLoopBrace(loop_in, true);
        drawLoopBrace(loop_out, false);
        
        // Fill loop region with semi-transparent overlay
        if (loop_in <= loop_out && loop_out > loop_in) {
            const double norm_in = static_cast<double>(loop_in - start_f) / static_cast<double>(kWindowFrames);
            const double norm_out = static_cast<double>(loop_out - start_f) / static_cast<double>(kWindowFrames);
            const int lx1 = 32 + static_cast<int>(norm_in * 960.0);
            const int lx2 = 32 + static_cast<int>(norm_out * 960.0);
            if (lx1 < 992 && lx2 > 32) {
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, palette.loop.r, palette.loop.g, palette.loop.b, 40);
                SDL_Rect loop_rect{std::max(32, lx1), y_top, std::max(1, std::min(992, lx2) - std::max(32, lx1)), y_bot - y_top};
                SDL_RenderFillRect(renderer, &loop_rect);
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
            }
        }
    }

    // Beat Jump size indicator (small text area)
    if (deck_state.beat_jump_size > 0) {
        char bj_text[8];
        std::snprintf(bj_text, sizeof(bj_text), "JUMP %d", deck_state.beat_jump_size);
        // Draw background
        SDL_SetRenderDrawColor(renderer, 20, 25, 35, 220);
        SDL_Rect bj_rect{32 + 4, y_top + 4, 60, 16};
        SDL_RenderFillRect(renderer, &bj_rect);
        // Text placeholder (colored rect)
        SDL_SetRenderDrawColor(renderer, palette.text.r, palette.text.g, palette.text.b, palette.text.a);
        SDL_Rect bj_text_rect{32 + 8, y_top + 6, 52, 12};
        SDL_RenderFillRect(renderer, &bj_text_rect);
    }

    // Key Shift indicator
    if (deck_state.key_shift_semitones != 0) {
        char ks_text[16];
        std::snprintf(ks_text, sizeof(ks_text), "KEY %+d", deck_state.key_shift_semitones);
        SDL_SetRenderDrawColor(renderer, 20, 25, 35, 220);
        SDL_Rect ks_rect{32 + 4, y_top + 24, 70, 16};
        SDL_RenderFillRect(renderer, &ks_rect);
        SDL_SetRenderDrawColor(renderer, palette.accent.r, palette.accent.g, palette.accent.b, 255);
        SDL_Rect ks_text_rect{32 + 8, y_top + 26, 62, 12};
        SDL_RenderFillRect(renderer, &ks_text_rect);
    }

    // Master Tempo indicator
    if (deck_state.master_tempo_enabled) {
        SDL_SetRenderDrawColor(renderer, 20, 25, 35, 220);
        SDL_Rect mt_rect{32 + 4, y_top + 44, 70, 16};
        SDL_RenderFillRect(renderer, &mt_rect);
        SDL_SetRenderDrawColor(renderer, palette.cue.r, palette.cue.g, palette.cue.b, 255);
        SDL_Rect mt_text_rect{32 + 8, y_top + 46, 62, 12};
        SDL_RenderFillRect(renderer, &mt_text_rect);
    }

    // Center playhead (White line at X = 512, CENTER playhead, WAV-006)
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderDrawLine(renderer, 512, 56, 512, 240);
    drawFrame(renderer, 510, 56, 5, 10, palette.text, 1);

    // 2. Physical Button status panel (Y: 250..440, height 190)
    constexpr int kCellWidth = 144;
    constexpr int kCellHeight = 85;
    constexpr int kGap = 16;
    for (std::size_t index = 0; index < kDisplayControls.size(); ++index) {
        const int column = static_cast<int>(index % 6);
        const int row = static_cast<int>(index / 6);
        const int x = 32 + column * (kCellWidth + kGap);
        const int y = 250 + row * (kCellHeight + 10);
        const auto control = kDisplayControls[index];
        const bool active =
            pressed[static_cast<std::size_t>(control)];

        SDL_Color fill_color = active ? palette.accent : palette.panel;
        if (control == PhysicalControl::ButtonA &&
            deck_state.play_state == djplayer::domain::PlayState::Playing) {
            fill_color = palette.cue;
        } else if (control == PhysicalControl::ButtonB && deck_state.is_at_cue) {
            fill_color = palette.loop;
        }

        fillRect(renderer, x, y, kCellWidth, kCellHeight, fill_color);
        drawFrame(renderer, x, y, kCellWidth, kCellHeight,
                  active ? palette.text : palette.divider, 2);
    }

    // 3. Overview Waveform area (Y: 450..530, height 80) - SPEC §8.4, §9.3
    fillRect(renderer, 32, 450, 960, 80, palette.panel);
    drawFrame(renderer, 32, 450, 960, 80, palette.divider, 1);

    std::vector<djplayer::analysis::WaveformPeak> overview_peaks(kWaveformWidth);
    pyramid.extractOverview(overview_peaks.data(), kWaveformWidth);

    drawWaveformPeaks(renderer, 32, 490, 68,
                      overview_peaks.data(), kWaveformWidth,
                      SDL_Color{20, 100, 180, 255},
                      SDL_Color{60, 180, 255, 255});

    // Hot Cue markers on overview waveform
    const int ov_y_top = 450;
    const int ov_y_bot = 530;
    for (int i = 0; i < 8; ++i) {
        if (deck_state.hot_cues[i].valid && deck_state.total_frames > 0) {
            const double hc_pos = static_cast<double>(deck_state.hot_cues[i].frame) / static_cast<double>(deck_state.total_frames);
            const int hx = 32 + static_cast<int>(std::clamp(hc_pos, 0.0, 1.0) * 960.0);
            if (hx >= 32 && hx < 992) {
                const std::uint32_t color = deck_state.hot_cues[i].color;
                const Uint8 r = (color >> 24) & 0xFF;
                const Uint8 g = (color >> 16) & 0xFF;
                const Uint8 b = (color >> 8) & 0xFF;
                SDL_SetRenderDrawColor(renderer, r, g, b, 255);
                // Small triangle at top
                SDL_RenderDrawLine(renderer, hx - 2, ov_y_top, hx, ov_y_top - 6);
                SDL_RenderDrawLine(renderer, hx, ov_y_top - 6, hx + 2, ov_y_top);
                SDL_RenderDrawLine(renderer, hx - 2, ov_y_top, hx + 2, ov_y_top);
            }
        }
    }

    // Loop region on overview
    if (deck_state.loop.state == decltype(deck_state.loop)::State::Active &&
        deck_state.loop.in_valid && deck_state.loop.out_valid &&
        deck_state.total_frames > 0) {
        const double in_pos = static_cast<double>(deck_state.loop.in_frame) / static_cast<double>(deck_state.total_frames);
        const double out_pos = static_cast<double>(deck_state.loop.out_frame) / static_cast<double>(deck_state.total_frames);
        const int lx1 = 32 + static_cast<int>(std::clamp(in_pos, 0.0, 1.0) * 960.0);
        const int lx2 = 32 + static_cast<int>(std::clamp(out_pos, 0.0, 1.0) * 960.0);
        
        // Loop brackets
        SDL_SetRenderDrawColor(renderer, palette.loop.r, palette.loop.g, palette.loop.b, 255);
        SDL_RenderDrawLine(renderer, lx1, ov_y_bot, lx1, ov_y_bot - 10);
        SDL_RenderDrawLine(renderer, lx1, ov_y_bot - 10, lx1 + 6, ov_y_bot - 10);
        SDL_RenderDrawLine(renderer, lx2, ov_y_bot, lx2, ov_y_bot - 10);
        SDL_RenderDrawLine(renderer, lx2, ov_y_bot - 10, lx2 - 6, ov_y_bot - 10);
        
        // Loop region fill
        if (lx1 < lx2) {
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, palette.loop.r, palette.loop.g, palette.loop.b, 50);
            SDL_Rect loop_rect{lx1, ov_y_top, lx2 - lx1, ov_y_bot - ov_y_top};
            SDL_RenderFillRect(renderer, &loop_rect);
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        }
    }

    if (deck_state.total_frames > 0) {
        // Viewport box showing the enlarged waveform window
        const double vp_start =
            static_cast<double>(start_f) / static_cast<double>(deck_state.total_frames);
        const double vp_end =
            static_cast<double>(end_f) / static_cast<double>(deck_state.total_frames);
        const int vx1 =
            32 + static_cast<int>(std::clamp(vp_start, 0.0, 1.0) * 960.0);
        const int vx2 =
            32 + static_cast<int>(std::clamp(vp_end, 0.0, 1.0) * 960.0);
        drawFrame(renderer, vx1, 450, std::max(4, vx2 - vx1), 80, palette.accent, 1);

        // Overview playhead (White vertical cursor)
        const double cur_pos =
            deck_state.current_frame / static_cast<double>(deck_state.total_frames);
        const int cx =
            32 + static_cast<int>(std::clamp(cur_pos, 0.0, 1.0) * 960.0);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_RenderDrawLine(renderer, cx, 450, cx, 530);

        // Overview CUE point (Green vertical line)
        const double cue_pos =
            static_cast<double>(deck_state.cue_frame) /
            static_cast<double>(deck_state.total_frames);
        const int cue_x =
            32 + static_cast<int>(std::clamp(cue_pos, 0.0, 1.0) * 960.0);
        SDL_SetRenderDrawColor(renderer, palette.cue.r, palette.cue.g, palette.cue.b, 255);
        SDL_RenderDrawLine(renderer, cue_x, 450, cue_x, 530);
    }

    // 4. Progress / Time Bar (Y: 540..548)
    fillRect(renderer, 32, 540, 960, 8, palette.raised);
    if (deck_state.total_frames > 0) {
        const double progress =
            deck_state.current_frame / static_cast<double>(deck_state.total_frames);
        const int progress_width =
            static_cast<int>(std::clamp(progress, 0.0, 1.0) * 960.0);
        fillRect(renderer, 32, 540, progress_width, 8,
                 deck_state.play_state == djplayer::domain::PlayState::Playing
                     ? palette.cue
                     : palette.accent);
    }

    // 5. Deck Info Panel (Y: 555..750)
    fillRect(renderer, 32, 555, 960, 195, palette.panel);
    drawFrame(renderer, 32, 555, 960, 195, palette.divider, 2);

    SDL_RenderPresent(renderer);
}

int runSimulator(int frame_limit) {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS |
                 SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window* window =
        SDL_CreateWindow("DJPlayer Host Simulator", SDL_WINDOWPOS_CENTERED,
                         SDL_WINDOWPOS_CENTERED, 1024, 768, SDL_WINDOW_SHOWN);
    if (window == nullptr) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer == nullptr) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (renderer == nullptr) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    djplayer::platform::SdlInputBackend backend;
    if (!backend.open()) {
        std::fprintf(stderr, "SDL input backend failed: %s\n",
                     SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    // Audio Engine & Output initialization
    djplayer::audio::AudioEngine engine;
    djplayer::platform::SdlAudioOutput audio_output;
    audio_output.setRenderCallback(&djplayer::audio::AudioEngine::renderCallback, &engine);

    djplayer::audio::AudioConfig audio_config;
    audio_config.sample_rate = 48000;
    audio_config.channel_count = 2;
    audio_config.buffer_frames = 256;
    if (audio_output.open(audio_config)) {
        audio_output.start();
        std::printf("audio device started: %s (%u Hz, %u ch)\n",
                    audio_output.info().name.c_str(),
                    audio_output.info().sample_rate,
                    audio_output.info().channel_count);
    } else {
        std::printf("audio output unavailable: %s (continuing in silent mode)\n",
                    audio_output.lastError());
    }

    // Initialize DecoderWorker for background audio decoding
    djplayer::codec::DecoderWorker decoder_worker(engine);
    decoder_worker.start();

    // Generate 30 seconds of rhythmic test beat (120 BPM, 48kHz stereo) for initial demo
    constexpr std::size_t kTestFrames = 48'000 * 30;
    std::vector<float> test_pcm(kTestFrames * 2, 0.0f);
    for (std::size_t f = 0; f < kTestFrames; ++f) {
        const std::size_t beat_frame = f % 24'000;
        float sample = 0.0f;
        if (beat_frame < 4'000) {
            const double decay = 1.0 - (static_cast<double>(beat_frame) / 4'000.0);
            const double phase = 2.0 * 3.1415926535 * 60.0 * (static_cast<double>(beat_frame) / 48'000.0);
            sample = static_cast<float>(std::sin(phase) * decay * 0.8);
        }
        const std::size_t hat_frame = (f + 12'000) % 24'000;
        if (hat_frame < 800) {
            const double decay = 1.0 - (static_cast<double>(hat_frame) / 800.0);
            const double phase = 2.0 * 3.1415926535 * 4000.0 * (static_cast<double>(hat_frame) / 48'000.0);
            sample += static_cast<float>(std::sin(phase) * decay * 0.3);
        }
        test_pcm[f * 2 + 0] = sample;
        test_pcm[f * 2 + 1] = sample;
    }
    engine.writePcm(test_pcm.data(), kTestFrames);
    engine.enqueueCommand(djplayer::domain::DeckCommand::loadTrack(kTestFrames, 48'000, 0));

    // Pre-calculate waveform peak pyramid for initial test track (WAV-001..WAV-003)
    djplayer::analysis::WaveformPyramid initial_pyramid;
    initial_pyramid.generate(test_pcm.data(), kTestFrames, 2, 48'000);

    // Initialize FileBrowser with a test directory (use temp for demo)
    std::filesystem::path browse_root = std::filesystem::temp_directory_path() / "djplayer_browse_demo";
    std::error_code ec;
    std::filesystem::create_directories(browse_root / "Music" / "Techno", ec);
    std::filesystem::create_directories(browse_root / "Music" / "House", ec);
    // Create proper WAV files for testing
    createTestWavFile(browse_root / "Music" / "Techno" / "track1.wav", 48000, 30, 60.0);   // 60 Hz tone
    createTestWavFile(browse_root / "Music" / "Techno" / "track2.wav", 44100, 30, 440.0);  // 440 Hz tone
    createTestWavFile(browse_root / "Music" / "House" / "track3.wav", 48000, 30, 880.0);   // 880 Hz tone
    createTestWavFile(browse_root / "Music" / "House" / "track4.wav", 96000, 30, 220.0);   // 220 Hz tone
    std::ofstream(browse_root / "README.txt").write("test", 4);  // Unsupported file

    djplayer::library::FileBrowser file_browser(browse_root.u8string());

    std::printf("controller: %s\n", backend.controllerName());
    printInputHelp();

    djplayer::concurrency::SpscQueue<InputEvent, 512> raw_queue;
    djplayer::concurrency::SpscQueue<ActionEvent, 2048> action_queue;
    djplayer::concurrency::AtomicSnapshot<InputLayer> layer_snapshot;
    std::atomic<bool> running{true};
    std::atomic<std::uint64_t> dropped_raw{0};
    std::atomic<std::uint64_t> dropped_actions{0};

    std::atomic<bool> browse_mode_flag{false};

    std::thread input_thread([&] {
        djplayer::input::InputProcessor processor;
        std::vector<ActionEvent> produced;
        while (running.load(std::memory_order_relaxed)) {
            // Sync browse mode flag
            processor.setBrowseMode(browse_mode_flag.load(std::memory_order_relaxed));
            
            InputEvent raw{};
            while (raw_queue.tryPop(raw)) {
                processor.onEvent(raw, produced);
            }
            processor.tick(nowMicroseconds(), produced);
            layer_snapshot.publish(processor.layer());
            for (const ActionEvent& event : produced) {
                if (!action_queue.tryPush(event)) {
                    dropped_actions.fetch_add(1,
                                              std::memory_order_relaxed);
                }
            }
            produced.clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    const Palette palette{};
    std::array<bool, static_cast<std::size_t>(PhysicalControl::Count)>
        pressed{};
    std::vector<InputEvent> raw_events;
    std::vector<ActionEvent> actions;
    InputLayer displayed_layer = InputLayer::Base;
    ScreenMode screen_mode = ScreenMode::Deck;
    bool browse_show_info = false;
    std::int64_t frame_count = 0;

    // Track loading state
    bool track_loading = false;
    std::string loading_track_path;

    // For double-press detection on A button in BROWSE mode
    std::int64_t last_a_press_time = 0;
    bool a_was_pressed = false;

    // BROWSE mode state
    char jump_overlay_char = 0;
    std::int64_t jump_overlay_timer = 0;
    // Jump mode state tracking
    int jump_letter_index = 0;  // 0-25 for A-Z
    std::size_t jump_page = 0;

    // Toast state (SPEC LOAD LOCK)
    std::string toast_message;
    std::int64_t toast_timer = 0;

    while (running.load(std::memory_order_relaxed)) {
        raw_events.clear();
        backend.poll(nowMicroseconds(), raw_events);
        for (const InputEvent& event : raw_events) {
            const auto index = static_cast<std::size_t>(event.control);
            if (event.type == InputEventType::ButtonDown &&
                index < pressed.size()) {
                pressed[index] = true;
            } else if (event.type == InputEventType::ButtonUp &&
                       index < pressed.size()) {
                pressed[index] = false;
            } else if (event.type == InputEventType::Reset) {
                pressed.fill(false);
            }
            if (!raw_queue.tryPush(event)) {
                dropped_raw.fetch_add(1, std::memory_order_relaxed);
            }
        }

        actions.clear();
        ActionEvent action{};
        while (action_queue.tryPop(action)) {
            const InputLayer layer = layer_snapshot.load();

            // Handle BROWSE screen actions
            if (screen_mode == ScreenMode::Browse) {
                if (action.action == LogicalAction::Browse && action.type == ActionEventType::Press) {
                    // START button in BROWSE -> return to DECK
                    screen_mode = ScreenMode::Deck;
                    browse_mode_flag.store(false, std::memory_order_relaxed);
                } else if (action.action == LogicalAction::Back) {
                    // B button - navigate up or long press for root
                    if (action.type == ActionEventType::Press) {
                        // Short press - go up one level
                        file_browser.navigateUp();
                        // Reset jump state on directory change
                        jump_letter_index = 0;
                        jump_page = 0;
                        jump_overlay_char = 0;
                    } else if (action.type == ActionEventType::Repeat) {
                        // Long press - go to root
                        file_browser.setRoot(file_browser.rootPath());
                        // Reset jump state on directory change
                        jump_letter_index = 0;
                        jump_page = 0;
                        jump_overlay_char = 0;
                    }
                } else if (action.action == LogicalAction::SelectorUp) {
                    // D-pad Up - move cursor up
                    if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                        file_browser.moveCursor(-static_cast<int>(action.value));
                    }
                } else if (action.action == LogicalAction::SelectorDown) {
                    // D-pad Down - move cursor down
                    if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                        file_browser.moveCursor(static_cast<int>(action.value));
                    }
                } else if (action.action == LogicalAction::SelectorPress) {
                    // A button - enter folder or select track
                    if (action.type == ActionEventType::Press) {
                        std::int64_t now = action.timestamp_us;
                        if (a_was_pressed && (now - last_a_press_time) < 500'000) {  // Double press within 500ms
                            // Double press = LOAD track
                            const auto* entry = file_browser.selectedEntry();
                            if (entry && entry->isAudioFile()) {
                                std::string track_path = file_browser.activateCurrent();  // Returns path for audio files
                                if (!track_path.empty()) {
                                    // LOAD LOCK check (SPEC A1): prevent loading if deck not ready
                                    if (track_loading && !engine.isReadyToPlay()) {
                                        toast_message = "LOAD LOCK: Track not ready";
                                        toast_timer = 2'000'000;  // 2 seconds
                                    } else {
                                        // Load the track via DecoderWorker (background decoding)
                                        decoder_worker.enqueueCommand(
                                            djplayer::codec::DecoderCommand::loadTrack(track_path, 0));
                                        // Notify deck controller of new track (total frames unknown until decoder opens)
                                        // For now, use a large placeholder; deck will update when decoder reports actual length
                                        engine.enqueueCommand(djplayer::domain::DeckCommand::loadTrack(48'000 * 300, 48'000, 0));  // 5 min placeholder
                                        // Mark track as played in browser (SPEC BRW-003)
                                        file_browser.markPlayed(track_path);
                                        screen_mode = ScreenMode::Deck;
                                        browse_mode_flag.store(false, std::memory_order_relaxed);
                                        track_loading = true;
                                        loading_track_path = track_path;
                                        std::printf("Loading track: %s\n", track_path.c_str());
                                    }
                                }
                            }
                            a_was_pressed = false;
                        } else {
                            // Single press - enter folder or select
                            const auto* entry_before = file_browser.selectedEntry();
                            file_browser.activateCurrent();
                            // Reset jump state if we entered a directory
                            if (entry_before && entry_before->isDirectory()) {
                                jump_letter_index = 0;
                                jump_page = 0;
                                jump_overlay_char = 0;
                            }
                            a_was_pressed = true;
                            last_a_press_time = now;
                        }
                    }
                } else if (action.action == LogicalAction::SelectorLongPress) {
                    // Long press on selector - enter jump mode (alphabet/page)
                    if (action.type == ActionEventType::Press) {
                        // Toggle between Alphabet and Page jump modes
                        if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::None) {
                            file_browser.setJumpMode(djplayer::library::FileBrowser::JumpMode::Alphabet);
                            jump_letter_index = 0;
                            jump_overlay_char = 'A';
                            file_browser.jumpToLetter('A');
                        } else if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::Alphabet) {
                            file_browser.setJumpMode(djplayer::library::FileBrowser::JumpMode::Page);
                            jump_page = 0;
                            jump_overlay_char = '1';
                            file_browser.jumpToPage(0);
                        } else {
                            file_browser.setJumpMode(djplayer::library::FileBrowser::JumpMode::None);
                            jump_letter_index = 0;
                            jump_page = 0;
                            jump_overlay_char = 0;
                        }
                        jump_overlay_timer = 1'000'000;
                    }
                } else if (action.action == LogicalAction::Sort) {
                    // L1 button - cycle sort mode
                    if (action.type == ActionEventType::Press) {
                        file_browser.cycleSortMode();
                        // Reset jump state on sort change
                        jump_letter_index = 0;
                        jump_page = 0;
                        jump_overlay_char = 0;
                    }
                } else if (action.action == LogicalAction::Info) {
                    // X button - toggle INFO panel
                    if (action.type == ActionEventType::Press) {
                        browse_show_info = !browse_show_info;
                    }
                } else if (action.action == LogicalAction::FontSize) {
                    // SELECT button - cycle font size (placeholder)
                    if (action.type == ActionEventType::Press) {
                        // Font size cycling would be implemented here
                    }
                } else if (action.action == LogicalAction::Filter) {
                    // Y button - toggle audio-only filter (SPEC BRW-009)
                    if (action.type == ActionEventType::Press) {
                        file_browser.setFilterAudioOnly(!file_browser.filterAudioOnly());
                        // Reset jump state on filter change
                        jump_letter_index = 0;
                        jump_page = 0;
                        jump_overlay_char = 0;
                    }
                } else if (action.action == LogicalAction::SelectorLeft) {
                    // In jump mode: navigate alphabet/pages left
                    if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::Alphabet) {
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            // Jump to previous letter
                            if (jump_letter_index > 0) {
                                --jump_letter_index;
                            }
                            jump_overlay_char = 'A' + jump_letter_index;
                            file_browser.jumpToLetter(jump_overlay_char);
                            jump_overlay_timer = 1'000'000;
                        }
                    } else if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::Page) {
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            // Jump to previous page
                            if (jump_page > 0) {
                                --jump_page;
                            }
                            file_browser.jumpToPage(jump_page);
                            jump_overlay_char = '1' + static_cast<char>(jump_page % 10);
                            jump_overlay_timer = 1'000'000;
                        }
                    } else {
                        // Normal: move cursor up (page up)
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            file_browser.moveCursor(-static_cast<int>(kBrowseVisibleRows));
                        }
                    }
                } else if (action.action == LogicalAction::SelectorRight) {
                    // In jump mode: navigate alphabet/pages right
                    if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::Alphabet) {
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            // Jump to next letter
                            if (jump_letter_index < 25) {
                                ++jump_letter_index;
                            }
                            jump_overlay_char = 'A' + jump_letter_index;
                            file_browser.jumpToLetter(jump_overlay_char);
                            jump_overlay_timer = 1'000'000;
                        }
                    } else if (file_browser.jumpMode() == djplayer::library::FileBrowser::JumpMode::Page) {
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            // Jump to next page
                            ++jump_page;
                            file_browser.jumpToPage(jump_page);
                            jump_overlay_char = '1' + static_cast<char>(jump_page % 10);
                            jump_overlay_timer = 1'000'000;
                        }
                    } else {
                        // Normal: move cursor down (page down)
                        if (action.type == ActionEventType::Press || action.type == ActionEventType::Repeat) {
                            file_browser.moveCursor(static_cast<int>(kBrowseVisibleRows));
                        }
                    }
                }
                // Ignore other actions in BROWSE mode (they go to DECK)
            } else {
                // DECK screen actions (original logic)
                if (action.action == LogicalAction::PlayPause &&
                    action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::playPause(action.timestamp_us));
                } else if (action.action == LogicalAction::Cue) {
                    if (action.type == ActionEventType::Press) {
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::cuePress(action.timestamp_us));
                    } else if (action.type == ActionEventType::Release) {
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::cueRelease(action.timestamp_us));
                    }
                } else if (action.action == LogicalAction::TempoUp) {
                    if (action.type == ActionEventType::Press ||
                        action.type == ActionEventType::Repeat) {
                        const int steps = action.value > 0.0F
                                              ? static_cast<int>(action.value)
                                              : 1;
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::tempoStep(
                                steps, action.timestamp_us));
                    }
                } else if (action.action == LogicalAction::TempoDown) {
                    if (action.type == ActionEventType::Press ||
                        action.type == ActionEventType::Repeat) {
                        const int steps = action.value > 0.0F
                                              ? static_cast<int>(action.value)
                                              : 1;
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::tempoStep(
                                -steps, action.timestamp_us));
                    }
                } else if (action.action == LogicalAction::TempoRange &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::tempoRangeCycle(action.timestamp_us));
                } else if (action.action == LogicalAction::TempoReset &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::tempoResetToggle(action.timestamp_us));
                } else if (action.action == LogicalAction::JogAxis &&
                           action.type == ActionEventType::Axis) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::pitchBend(
                            action.value, action.timestamp_us));
                } else if (action.action >= LogicalAction::HotCueA &&
                           action.action <= LogicalAction::HotCueH) {
                    // Hot cue direct press: set hot cue at current position
                    const std::uint8_t slot = static_cast<std::uint8_t>(action.action) - static_cast<std::uint8_t>(LogicalAction::HotCueA);
                    if (action.type == ActionEventType::Press) {
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::hotCueSet(slot, action.timestamp_us));
                    }
                } else if (static_cast<std::uint16_t>(action.action) >= static_cast<std::uint16_t>(LogicalAction::HotCueCall) &&
                           static_cast<std::uint16_t>(action.action) < static_cast<std::uint16_t>(LogicalAction::HotCueCall) + 8) {
                    // Hot cue call (SHIFT + hot cue button): jump to hot cue
                    const std::uint8_t slot = static_cast<std::uint8_t>(static_cast<std::uint16_t>(action.action) - static_cast<std::uint16_t>(LogicalAction::HotCueCall));
                    if (action.type == ActionEventType::Press) {
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::hotCueCall(slot, action.timestamp_us));
                    }
                } else if (static_cast<std::uint16_t>(action.action) >= static_cast<std::uint16_t>(LogicalAction::HotCueDelete) &&
                           static_cast<std::uint16_t>(action.action) < static_cast<std::uint16_t>(LogicalAction::HotCueDelete) + 8) {
                    // Hot cue delete (SELECT + hot cue button): delete hot cue
                    const std::uint8_t slot = static_cast<std::uint8_t>(static_cast<std::uint16_t>(action.action) - static_cast<std::uint16_t>(LogicalAction::HotCueDelete));
                    if (action.type == ActionEventType::Press) {
                        engine.enqueueCommand(
                            djplayer::domain::DeckCommand::hotCueDelete(slot, action.timestamp_us));
                    }
                } else if (action.action == LogicalAction::LoopIn &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopIn(action.timestamp_us));
                } else if (action.action == LogicalAction::LoopOut &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopOut(action.timestamp_us));
                } else if (action.action == LogicalAction::ReloopExit &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopExit(action.timestamp_us));
                } else if (action.action == LogicalAction::LoopHalf &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopHalf(action.timestamp_us));
                } else if (action.action == LogicalAction::LoopDouble &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopDouble(action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto1 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(1, action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto2 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(2, action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto4 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(4, action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto8 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(8, action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto16 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(16, action.timestamp_us));
                } else if (action.action == LogicalAction::LoopAuto32 &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::loopAuto(32, action.timestamp_us));
                } else if (action.action == LogicalAction::BeatJumpFwd &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::beatJumpFwd(action.timestamp_us));
                } else if (action.action == LogicalAction::BeatJumpRev &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::beatJumpRev(action.timestamp_us));
                } else if (action.action == LogicalAction::BeatJumpValueUp &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::beatJumpValueUp(action.timestamp_us));
                } else if (action.action == LogicalAction::BeatJumpValueDown &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::beatJumpValueDown(action.timestamp_us));
                } else if (action.action == LogicalAction::KeyShiftUp &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::keyShiftUp(action.timestamp_us));
                } else if (action.action == LogicalAction::KeyShiftDown &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::keyShiftDown(action.timestamp_us));
                } else if (action.action == LogicalAction::KeyShiftReset &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::keyShiftReset(action.timestamp_us));
                } else if (action.action == LogicalAction::MasterTempo &&
                           action.type == ActionEventType::Press) {
                    engine.enqueueCommand(
                        djplayer::domain::DeckCommand::masterTempoToggle(action.timestamp_us));
                } else if (action.action == LogicalAction::Browse &&
                           action.type == ActionEventType::Press) {
                    // START button in DECK -> open BROWSE
                    screen_mode = ScreenMode::Browse;
                    browse_mode_flag.store(true, std::memory_order_relaxed);
                }
            }

            // Log all actions
            if (action.type == ActionEventType::Axis) {
                std::printf("%10lld  %-8s %-24s %-7s %+0.3f\n",
                            static_cast<long long>(action.timestamp_us),
                            djplayer::input::toString(layer),
                            djplayer::input::toString(action.action),
                            actionTypeName(action.type), action.value);
            } else if (action.value != 0.0F) {
                std::printf("%10lld  %-8s %-24s %-7s %0.1f\n",
                            static_cast<long long>(action.timestamp_us),
                            djplayer::input::toString(layer),
                            djplayer::input::toString(action.action),
                            actionTypeName(action.type), action.value);
            } else {
                std::printf("%10lld  %-8s %-24s %s\n",
                            static_cast<long long>(action.timestamp_us),
                            djplayer::input::toString(layer),
                            djplayer::input::toString(action.action),
                            actionTypeName(action.type));
            }
            std::fflush(stdout);
        }

        const InputLayer layer = layer_snapshot.load();
        if (layer != displayed_layer) {
            displayed_layer = layer;
        }

        const auto deck_state = engine.readSnapshot();

        // Check if track loading is complete (head decode + prebuffer ready)
        if (track_loading) {
            if (decoder_worker.isHeadReady() && engine.isReadyToPlay()) {
                track_loading = false;
                const std::size_t prebuffer_frames = engine.isReadyToPlay() ? static_cast<std::size_t>(96000) : static_cast<std::size_t>(0);
                std::printf("Track ready to play: %s (head_ready=%d, prebuffer=%zu frames)\n",
                            loading_track_path.c_str(),
                            decoder_worker.isHeadReady(),
                            prebuffer_frames);
                loading_track_path.clear();
            }
        }

        char title_buf[256];
        std::snprintf(title_buf, sizeof(title_buf),
                      "DJPlayer Host - %s [%s] %02d:%05.2f | Rate: %+.2f%% (%s)%s",
                      djplayer::input::toString(displayed_layer),
                      djplayer::domain::toString(deck_state.play_state),
                      static_cast<int>(deck_state.elapsedSeconds()) / 60,
                      std::fmod(deck_state.elapsedSeconds(), 60.0),
                      deck_state.tempo_percent,
                      djplayer::domain::toString(deck_state.tempo_range),
                      track_loading ? " [LOADING...]" : "");
        SDL_SetWindowTitle(window, title_buf);

        // Render appropriate screen
        if (screen_mode == ScreenMode::Browse) {
            const char* overlay = (jump_overlay_timer > 0) ? &jump_overlay_char : nullptr;
            renderBrowse(renderer, file_browser, palette, browse_show_info, overlay);
        } else {
            // Get waveform pyramid from decoder worker (or use initial for test track)
            djplayer::analysis::WaveformPyramid current_pyramid = decoder_worker.hasWaveformData()
                ? decoder_worker.getWaveformPyramid()
                : initial_pyramid;
            renderSimulator(renderer, pressed, displayed_layer, deck_state, current_pyramid, palette);
        }

        // Render toast (LOAD LOCK, etc.)
        if (toast_timer > 0 && !toast_message.empty()) {
            // Toast background (centered, semi-transparent)
            int toast_width = 400;
            int toast_height = 60;
            int toast_x = (1024 - toast_width) / 2;
            int toast_y = 300;  // Center-ish vertically
            fillRect(renderer, toast_x, toast_y, toast_width, toast_height, palette.raised);
            drawFrame(renderer, toast_x, toast_y, toast_width, toast_height, palette.accent, 2);
            // Toast text placeholder
            fillRect(renderer, toast_x + 20, toast_y + 10, toast_width - 40, 40, palette.text);
        }

        // Clear track_loading when track is ready to play
        if (track_loading && engine.isReadyToPlay()) {
            track_loading = false;
            loading_track_path.clear();
        }

        // Check if beat grid analysis is complete and update FileBrowser
        if (!loading_track_path.empty()) {
            // We could check decoder_worker for beat grid ready here
            // For now, the DeckController already has beat_frames set
        }

        if (backend.quitRequested()) {
            running.store(false, std::memory_order_relaxed);
        }
        // Decrement jump overlay timer
        if (jump_overlay_timer > 0) {
            // Get frame time from backend or use fixed 16ms (60fps)
            jump_overlay_timer -= 16'667;  // ~16.7ms per frame at 60fps
            if (jump_overlay_timer < 0) jump_overlay_timer = 0;
        }
        // Decrement toast timer
        if (toast_timer > 0) {
            toast_timer -= 16'667;
            if (toast_timer < 0) toast_timer = 0;
        }
        if (frame_limit > 0 && ++frame_count >= frame_limit) {
            running.store(false, std::memory_order_relaxed);
        }
    }

    running.store(false, std::memory_order_relaxed);
    input_thread.join();

    std::printf("dropped raw=%llu action=%llu\n",
                static_cast<unsigned long long>(
                    dropped_raw.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(
                    dropped_actions.load(std::memory_order_relaxed)));

    decoder_worker.stop();
    audio_output.stop();
    backend.close();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

#endif  // DJPLAYER_HAS_SDL2

}  // namespace

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--build-info") {
        printBuildInfo();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        printBuildInfo();
        std::printf("\n");
        printInputHelp();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--smoke-test") {
#if defined(DJPLAYER_HAS_SDL2)
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
        const int result = runSimulator(30);
        std::printf("smoke test %s\n", result == 0 ? "passed" : "failed");
        return result;
#else
        std::printf("smoke test skipped: SDL2 is not available\n");
        return 0;
#endif
    }

#if defined(DJPLAYER_HAS_SDL2)
    return runSimulator(0);
#else
    printBuildInfo();
    std::printf(
        "\nSDL2 was not found at configure time, so the host simulator is "
        "disabled.\nInstall SDL2 2.32.x and reconfigure with "
        "-DSDL2_DIR=<path to SDL2Config.cmake>.\n");
    return 0;
#endif
}
