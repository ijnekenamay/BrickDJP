#include "ui/RendererInternal.h"

#include "core/themes.h"
#include "decode/AudioDecoder.h"
#include "input/input_map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace brickdjp {
namespace ui_internal {
namespace fs = std::filesystem;

void drawBrowserName(AppState& app, SDL_Rect box, const std::string& value,
                     Color color, bool selected) {
    if (value.empty()) return;
    CachedText* text = cachedText(app, value, fontFor(app, FontRole::Track, value), color);
    if (!text || text->width <= 0 || text->height <= 0) return;
    const double scale = std::min(1.0, static_cast<double>(box.h) / text->height);
    const int sourceWidth = std::min(text->width, std::max(1, static_cast<int>(box.w / scale)));
    const int maxOffset = text->width - sourceWidth;
    int offset = 0;
    if (selected && maxOffset > 0) {
        const uint32_t travel = static_cast<uint32_t>(maxOffset * 25);
        const uint32_t cycle = travel * 2 + 1600;
        const uint32_t phase = SDL_GetTicks() % cycle;
        if (phase > 800 && phase < 800 + travel) offset = static_cast<int>((phase - 800) / 25);
        else if (phase >= 800 + travel && phase < 1600 + travel) offset = maxOffset;
        else if (phase >= 1600 + travel) offset = maxOffset - static_cast<int>((phase - 1600 - travel) / 25);
    }
    const SDL_Rect source{offset, 0, sourceWidth, text->height};
    const int height = std::max(1, static_cast<int>(text->height * scale));
    const SDL_Rect dest{box.x, box.y + (box.h - height) / 2,
                        std::max(1, static_cast<int>(sourceWidth * scale)), height};
    if (SDL_RenderCopy(app.renderer, text->texture, &source, &dest) != 0)
        SDL_Log("TEXT RENDER COPY FAILED: %s", SDL_GetError());
}

void drawFilesBrowser(AppState& app) {
    SDL_Renderer* renderer = app.renderer;
    setColor(renderer, kStyle.background);
    SDL_RenderClear(renderer);
    std::string folder = app.directory.filename().u8string();
    if (folder.empty()) folder = app.directory.u8string();
    drawTextBox(app, SDL_Rect{16, 0, 780, kBrowserHeaderHeight},
                "FILES   " + folder, kStyle.text, FontRole::Label,
                TextAlign::Left, true);
    const std::string count = std::to_string(app.entries.empty() ? 0 : app.selected + 1) +
                              "/" + std::to_string(app.entries.size());
    drawTextBox(app, SDL_Rect{810, 0, 190, kBrowserHeaderHeight},
                count, kStyle.label, FontRole::Label, TextAlign::Right);
    line(renderer, 0, kBrowserHeaderHeight - 1, kWidth - 1, kBrowserHeaderHeight - 1,
         kStyle.hairline);

    const int visibleRows = browserVisibleRows();
    for (int row = 0; row < visibleRows; ++row) {
        const int index = app.browseOffset + row;
        if (index >= static_cast<int>(app.entries.size())) break;
        const auto& entry = app.entries[static_cast<std::size_t>(index)];
        const bool folderEntry = entry.directory;
        const int y = kBrowserHeaderHeight + kBrowserTabHeight +
                      row * kBrowserRowHeight;
        const bool selected = index == app.selected;
        if (selected) {
            drawButtonBase(renderer, 12, y, 988, 74,
                           gAccent, true, false);
            drawLed(renderer, 32, y + 37, gAccent, true);
        }
        const Color color = folderEntry ? gAccent :
            (selected ? kStyle.text : kStyle.label);
        drawIcon(renderer, folderEntry ? IconKind::Folder : IconKind::Track,
                 54, y + 17, 40, folderEntry ? gAccent : kStyle.label);
        drawBrowserName(app, SDL_Rect{108, y, 700, 74}, entry.name, color, selected);
        const fs::path entryPath = app.directory / fs::u8path(entry.name);
        const bool current = !folderEntry && entryPath == app.trackPath;
        const std::string type = current ? "PLAYING" :
            (folderEntry ? "FOLDER" :
             (entry.playlist ? "PLAYLIST" : audioFormatName(entryPath)));
        drawTextBox(app, SDL_Rect{822, y, 162, 74},
                    type, folderEntry || entry.playlist || current
                              ? gAccent : kStyle.label,
                    FontRole::Label, TextAlign::Right);
        line(renderer, 12, y + 78, 1000, y + 78, kStyle.hairline);
    }
    if (app.entries.empty()) {
        drawTextBox(app, SDL_Rect{48, 170, 920, 100},
                    app.browserLoading ? "LOADING" :
                    (app.error.empty() ? "NO AUDIO FILES OR PLAYLISTS" : app.error),
                    app.error.empty() ? kStyle.label : kStyle.red,
                    FontRole::Track, TextAlign::Center);
    }
    const int listHeight = visibleRows * kBrowserRowHeight;
    fillRect(renderer, 1010, kBrowserHeaderHeight + kBrowserTabHeight, 4, listHeight, kStyle.hairline);
    if (!app.entries.empty()) {
        const int thumbHeight = std::max(12, static_cast<int>(
            static_cast<int64_t>(listHeight) * std::min<int>(visibleRows, app.entries.size()) /
            app.entries.size()));
        const int maxOffset = std::max(1, static_cast<int>(app.entries.size()) - visibleRows);
        const int thumbY = kBrowserHeaderHeight + kBrowserTabHeight +
            (listHeight - thumbHeight) * app.browseOffset / maxOffset;
        fillRect(renderer, 1009, thumbY, 6, thumbHeight, gAccent);
    }
    static constexpr const char* labels[kBrowserGroupCount] = {
        "1","2","3","4","5","6","7","8","9",
        "A","B","C","D","E","F","G","H","I","J","K","L","M",
        "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
        "あ","か","さ","た","な","は","ま","や","ら","わ","他"
    };
    const int tabTop = kBrowserHeaderHeight;
    const int currentGroup = app.entries.empty() ? -1 :
        app.entries[static_cast<std::size_t>(app.selected)].group;
    std::array<int, kBrowserGroupCount> populatedGroups{};
    int populatedCount = 0;
    for (int i = 0; i < kBrowserGroupCount; ++i) {
        if (app.browserGroupFirst[i] >= 0)
            populatedGroups[static_cast<std::size_t>(populatedCount++)] = i;
    }
    const BrowserTabLayout tabLayout = browserTabLayout(populatedCount);
    if (tabLayout.rows > 0) {
        const int tabHeight = kBrowserTabHeight / tabLayout.rows;
        const FontRole tabFont = tabLayout.rows == 1 ? FontRole::Button
                                                     : FontRole::Label;
        for (int tab = 0; tab < populatedCount; ++tab) {
            const int group = populatedGroups[static_cast<std::size_t>(tab)];
            const int col = tab % tabLayout.columns;
            const int x = col * kWidth / tabLayout.columns;
            const int width = (col + 1) * kWidth / tabLayout.columns - x;
            const int y = tabTop + (tab / tabLayout.columns) * tabHeight;
            if (group == currentGroup)
                fillRect(renderer, x, y, width, tabHeight, gAccent);
            const Color color = group == currentGroup ? kStyle.background
                                                      : kStyle.text;
            drawTextBox(app, SDL_Rect{x, y, width, tabHeight}, labels[group],
                        color, tabFont, TextAlign::Center);
        }
    }
}


void drawListHeader(AppState& app, const std::string& title,
                    const std::string& count) {
    setColor(app.renderer, kStyle.background);
    SDL_RenderClear(app.renderer);
    drawTextBox(app, SDL_Rect{16, 0, 780, kBrowserHeaderHeight}, title,
                kStyle.text, FontRole::Label, TextAlign::Left, true);
    drawTextBox(app, SDL_Rect{810, 0, 190, kBrowserHeaderHeight}, count,
                kStyle.label, FontRole::Label, TextAlign::Right);
    line(app.renderer, 0, kBrowserHeaderHeight - 1, kWidth - 1,
         kBrowserHeaderHeight - 1, kStyle.hairline);
}


void drawListRow(AppState& app, int row, const std::string& name,
                 const std::string& type, bool selected, bool accentName,
                 bool danger = false) {
    const int y = kBrowserHeaderHeight + row * kBrowserRowHeight;
    if (selected) {
        drawButtonBase(app.renderer, 12, y, 988, 74, gAccent, true, false);
        drawLed(app.renderer, 32, y + 37, gAccent, true);
    }
    const Color color = danger ? kStyle.red :
        (accentName ? gAccent : (selected ? kStyle.text : kStyle.label));
    drawIcon(app.renderer, IconKind::Track, 54, y + 17, 40,
             danger ? kStyle.red : (accentName ? gAccent : kStyle.label));
    drawBrowserName(app, SDL_Rect{108, y, 700, 74}, name, color, selected);
    drawTextBox(app, SDL_Rect{822, y, 162, 74}, type,
                danger ? kStyle.red : (accentName ? gAccent : kStyle.label),
                FontRole::Label, TextAlign::Right);
    line(app.renderer, 12, y + 78, 1000, y + 78, kStyle.hairline);
}

void drawPlaylistList(AppState& app) {
    const std::string count = std::to_string(
        app.playlists.empty() ? 0 : app.playlistSelected + 1) + "/" +
        std::to_string(app.playlists.size());
    drawListHeader(app, "PLAYLISTS", count);
    const int rows = browserVisibleRows();
    for (int row = 0; row < rows; ++row) {
        const int index = app.playlistOffset + row;
        if (index >= static_cast<int>(app.playlists.size())) break;
        const Playlist& playlist = app.playlists[static_cast<std::size_t>(index)];
        drawListRow(app, row, playlist.name,
                    std::to_string(playlist.entries.size()) + " TRACKS",
                    index == app.playlistSelected, true);
    }
    if (app.playlists.empty()) {
        drawTextBox(app, SDL_Rect{48, 170, 920, 100},
                    app.error.empty() ? "NO PLAYLISTS - PRESS X TO CREATE"
                                      : app.error,
                    app.error.empty() ? kStyle.label : kStyle.red,
                    FontRole::Track, TextAlign::Center, true);
    }
}

void drawPlaylistTracks(AppState& app) {
    const auto& entries = app.currentPlaylist.entries;
    const std::string count = std::to_string(
        entries.empty() ? 0 : app.playlistTrackSelected + 1) + "/" +
        std::to_string(entries.size());
    drawListHeader(app, "PLAYLIST   " + app.currentPlaylist.name, count);
    const int rows = browserVisibleRows();
    for (int row = 0; row < rows; ++row) {
        const int index = app.playlistTrackOffset + row;
        if (index >= static_cast<int>(entries.size())) break;
        const PlaylistEntry& entry = entries[static_cast<std::size_t>(index)];
        std::error_code ec;
        const bool exists = fs::is_regular_file(entry.path, ec);
        const bool current = entry.path == app.trackPath;
        const std::string name = std::to_string(index + 1) + ".  " +
            (entry.title.empty() ? entry.path.stem().u8string() : entry.title);
        drawListRow(app, row, name,
                    current ? "PLAYING" :
                        (exists ? audioFormatName(entry.path) : "MISSING"),
                    index == app.playlistTrackSelected,
                    app.playlistMoveMode && index == app.playlistTrackSelected,
                    !exists);
    }
    if (entries.empty()) {
        drawTextBox(app, SDL_Rect{48, 170, 920, 100},
                    "EMPTY PLAYLIST - ADD TRACKS FROM FILES",
                    kStyle.label, FontRole::Track, TextAlign::Center, true);
    }
    if (!app.error.empty()) {
        drawTextBox(app, SDL_Rect{48, 620, 920, 36}, app.error,
                    kStyle.red, FontRole::Label, TextAlign::Center, true);
    }
}

void drawAddToPlaylist(AppState& app) {
    const int countValue = static_cast<int>(app.playlists.size()) + 1;
    drawListHeader(app, "ADD TO PLAYLIST",
                   std::to_string(app.addPlaylistSelected + 1) + "/" +
                       std::to_string(countValue));
    drawTextBox(app, SDL_Rect{48, 52, 920, 36},
                app.pendingAddTrack.stem().u8string(), gAccent,
                FontRole::Label, TextAlign::Center, true);
    const int rows = browserVisibleRows();
    for (int row = 0; row < rows; ++row) {
        const int index = app.addPlaylistOffset + row;
        if (index >= countValue) break;
        if (index == 0) {
            drawListRow(app, row, "+ NEW PLAYLIST", "CREATE",
                        index == app.addPlaylistSelected, true);
        } else {
            const Playlist& playlist =
                app.playlists[static_cast<std::size_t>(index - 1)];
            drawListRow(app, row, playlist.name,
                        std::to_string(playlist.entries.size()) + " TRACKS",
                        index == app.addPlaylistSelected, false);
        }
    }
}

void drawBrowser(AppState& app) {
    switch (app.browserMode) {
        case BrowserMode::Files: drawFilesBrowser(app); break;
        case BrowserMode::Playlists: drawPlaylistList(app); break;
        case BrowserMode::PlaylistTracks: drawPlaylistTracks(app); break;
        case BrowserMode::AddToPlaylist: drawAddToPlaylist(app); break;
    }
}


std::string formatFrequency(float frequency) {
    char buffer[32];
    if (frequency >= 1000.0f)
        std::snprintf(buffer, sizeof(buffer), "%.2f kHz", frequency / 1000.0f);
    else
        std::snprintf(buffer, sizeof(buffer), "%.0f Hz", frequency);
    return buffer;
}

std::string formatDb(float value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%+.1f dB", value);
    return buffer;
}

void drawTuner(AppState& app) {
    setColor(app.renderer, kStyle.background);
    SDL_RenderClear(app.renderer);
    const EqActiveSettings active = activeEqSettings(app.eqSettings);
    drawTextBox(app, SDL_Rect{16, 0, 560, 56}, "CLUB SOUND TUNER",
                kStyle.text, FontRole::Track, TextAlign::Left);
    drawTextBox(app, SDL_Rect{560, 0, 448, 56},
                std::string(eqPresetName(app.eqSettings.preset)) +
                    (app.eqSettings.bypass ? "  BYPASS" : "") +
                    "  OUT " + formatDb(active.overallGainDb),
                app.eqSettings.bypass ? kStyle.red : gAccent,
                FontRole::Button, TextAlign::Right);
    line(app.renderer, 0, 55, kWidth - 1, 55, kStyle.hairline);

    // EQ curve, log frequency 20 Hz..20 kHz, +/-15 dB.
    constexpr SDL_Rect plot{48, 68, 928, 226};
    outlineRect(app.renderer, plot.x, plot.y, plot.w, plot.h, kStyle.hairline);
    for (float db : {-12.0f, -6.0f, 0.0f, 6.0f, 12.0f}) {
        const int y = plot.y + plot.h / 2 -
            static_cast<int>(db / 15.0f * (plot.h / 2 - 6));
        line(app.renderer, plot.x, y, plot.x + plot.w, y,
             db == 0.0f ? kStyle.label : kStyle.hairline);
        drawTextBox(app, SDL_Rect{0, y - 12, 44, 24},
                    std::to_string(static_cast<int>(db)),
                    kStyle.label, FontRole::Micro, TextAlign::Right);
    }
    const std::array<float, 7> gridFreqs{
        20.0f, 50.0f, 100.0f, 250.0f, 1000.0f, 4000.0f, 20000.0f};
    for (float frequency : gridFreqs) {
        const float ratio = std::log(frequency / 20.0f) / std::log(1000.0f);
        const int x = plot.x + static_cast<int>(ratio * plot.w);
        line(app.renderer, x, plot.y, x, plot.y + plot.h, kStyle.hairline);
        drawTextBox(app, SDL_Rect{x - 40, plot.y + plot.h + 2, 80, 22},
                    frequency >= 1000.0f
                        ? std::to_string(static_cast<int>(frequency / 1000)) + "k"
                        : std::to_string(static_cast<int>(frequency)),
                    kStyle.label, FontRole::Micro, TextAlign::Center);
    }
    int previousX = plot.x;
    int previousY = plot.y + plot.h / 2;
    for (int i = 0; i <= 160; ++i) {
        const float ratio = i / 160.0f;
        const float frequency = 20.0f * std::pow(1000.0f, ratio);
        const float db = std::clamp(
            eqResponseDb(active, frequency, 48000.0f), -15.0f, 15.0f);
        const int x = plot.x + static_cast<int>(ratio * plot.w);
        const int y = plot.y + plot.h / 2 -
            static_cast<int>(db / 15.0f * (plot.h / 2 - 6));
        if (i > 0) {
            line(app.renderer, previousX, previousY, x, y, gAccent);
            line(app.renderer, previousX, previousY + 1, x, y + 1, gAccent);
        }
        previousX = x;
        previousY = y;
    }
    for (int i = 0; i < 5; ++i) {
        const EqBand& band = active.bands[static_cast<std::size_t>(i)];
        const float ratio =
            std::log(band.frequency / 20.0f) / std::log(1000.0f);
        const int x = plot.x + static_cast<int>(ratio * plot.w);
        const float db = std::clamp(
            eqResponseDb(active, band.frequency, 48000.0f), -15.0f, 15.0f);
        const int y = plot.y + plot.h / 2 -
            static_cast<int>(db / 15.0f * (plot.h / 2 - 6));
        drawDisk(app.renderer, x, y, i == app.tunerSelectedBand ? 9 : 6,
                 i == app.tunerSelectedBand ? kStyle.text : gAccent);
        drawTextBox(app, SDL_Rect{x - 20, y - 34, 40, 24},
                    std::to_string(i + 1), kStyle.text,
                    FontRole::Label, TextAlign::Center);
    }

    const std::array<const char*, 5> bandNames{
        "1 LOW SHELF", "2 PEAK", "3 PEAK", "4 PEAK", "5 HIGH SHELF"};
    for (int i = 0; i < 5; ++i) {
        const int x = 16 + i * 198;
        const bool selected = i == app.tunerSelectedBand;
        if (selected)
            drawButtonBase(app.renderer, x, 330, 190, 104, gAccent, true, false);
        else
            outlineRect(app.renderer, x, 330, 190, 104, kStyle.hairline);
        const EqBand& band = active.bands[static_cast<std::size_t>(i)];
        drawTextBox(app, SDL_Rect{x + 8, 334, 174, 28}, bandNames[i],
                    selected ? kStyle.text : kStyle.label,
                    FontRole::Label, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{x + 8, 362, 174, 34},
                    formatFrequency(band.frequency),
                    selected ? gAccent : kStyle.text,
                    FontRole::Button, TextAlign::Center);
        char detail[64];
        std::snprintf(detail, sizeof(detail), "%+.1f dB  Q %.2f",
                      band.gainDb, band.q);
        drawTextBox(app, SDL_Rect{x + 8, 398, 174, 30}, detail,
                    kStyle.label, FontRole::Label, TextAlign::Center);
    }

    const bool lowSine = app.testSignalUiActive &&
        (app.testSignal.type == TestSignalType::Sine ||
         app.testSignal.type == TestSignalType::Sweep) &&
        app.audio.testSignalFrequency() < 60.0f;
    std::string testLine = std::string("TEST  ") +
        testSignalTypeName(app.testSignal.type) + "  " +
        testSignalChannelName(app.testSignal.channel);
    char level[64];
    std::snprintf(level, sizeof(level), "  %.1f dBFS", app.testSignal.levelDb);
    testLine += level;
    if (app.testSignal.type == TestSignalType::Sine)
        testLine += "  " + formatFrequency(app.testSignal.sineFrequency);
    if (app.testSignal.type == TestSignalType::Sweep) {
        char sweep[64];
        std::snprintf(sweep, sizeof(sweep), "  %.0f SEC  NOW %s",
                      app.testSignal.sweepSeconds,
                      formatFrequency(app.audio.testSignalFrequency()).c_str());
        testLine += sweep;
    }
    if (app.testSignalUiActive) {
        char remain[48];
        std::snprintf(remain, sizeof(remain), "  %.0f SEC LEFT",
                      app.audio.testSignalRemainingSeconds());
        testLine += remain;
    }
    drawTextBox(app, SDL_Rect{16, 448, 992, 42}, testLine,
                app.testSignalUiActive ? gAccent : kStyle.text,
                FontRole::Button, TextAlign::Center, true);
    drawTextBox(app, SDL_Rect{16, 492, 992, 36},
                lowSine ? "CAUTION: LOW FREQUENCY - WATCH SPEAKER EXCURSION"
                        : app.tunerMessage,
                lowSine ? kStyle.red : kStyle.label,
                FontRole::Label, TextAlign::Center, true);

    // Output meter and limiter indication.
    drawTextBox(app, SDL_Rect{16, 536, 120, 32}, "OUTPUT",
                kStyle.label, FontRole::Label, TextAlign::Left);
    outlineRect(app.renderer, 140, 542, 620, 20, kStyle.hairline);
    const int meterWidth = static_cast<int>(
        618 * std::clamp(app.audio.outputPeak(), 0.0f, 1.0f));
    fillRect(app.renderer, 141, 543, meterWidth, 18,
             app.audio.outputPeak() > 0.89f ? kStyle.red : gAccent);
    char limiter[64];
    std::snprintf(limiter, sizeof(limiter), "LIMITER %.1f dB",
                  app.audio.limiterReductionDb());
    drawTextBox(app, SDL_Rect{776, 536, 232, 32}, limiter,
                app.audio.limiterReductionDb() > 0.1f ? kStyle.red
                                                       : kStyle.label,
                FontRole::Label, TextAlign::Right);

    drawTextBox(app, SDL_Rect{8, 584, 1008, 34},
                "L1/R1 BAND   UP/DOWN GAIN   LEFT/RIGHT FREQ   FN+LEFT/RIGHT Q   FN+UP/DOWN OUTPUT",
                kStyle.label, FontRole::Label, TextAlign::Center, true);
    drawTextBox(app, SDL_Rect{8, 620, 1008, 34},
                "A TEST START/STOP   X TYPE   Y CHANNEL   R-STICK LEVEL/FREQ   L2/R2 PRESET",
                kStyle.label, FontRole::Label, TextAlign::Center, true);
    drawTextBox(app, SDL_Rect{8, 656, 1008, 34},
                "SELECT BYPASS   FN+B HOLD RESET BAND   B BACK",
                kStyle.label, FontRole::Label, TextAlign::Center, true);
}

void drawSettings(AppState& app) {
    setColor(app.renderer, kStyle.background);
    SDL_RenderClear(app.renderer);
    drawTextBox(app, SDL_Rect{16, 0, 780, 64},
                app.settingsPage == SettingsPage::KeyMap ? "KEY MAP"
                                                         : "SETTINGS",
                kStyle.text, FontRole::Track, TextAlign::Left);
    drawTextBox(app, SDL_Rect{810, 0, 190, 64}, "B BACK",
                kStyle.label, FontRole::Label, TextAlign::Right);
    line(app.renderer, 0, 63, kWidth - 1, 63, kStyle.hairline);

    if (app.settingsPage == SettingsPage::KeyMap) {
        std::vector<const KeyBinding*> rows;
        for (const auto& binding : app.keyMap)
            if (keyActionRemappable(binding.action)) rows.push_back(&binding);
        const int rowCount = static_cast<int>(rows.size()) + 1;
        const int offset = std::clamp(app.keyMapOffset, 0,
                                      std::max(0, rowCount - 8));
        for (int visible = 0; visible < 8; ++visible) {
            const int row = offset + visible;
            if (row >= rowCount) break;
            const int y = 68 + visible * 78;
            const bool selected = row == app.keyMapSelected;
            const bool resetRow = row == rowCount - 1;
            if (selected) {
                drawButtonBase(app.renderer, 12, y, 988, 70, gAccent, true,
                               false);
                drawLed(app.renderer, 32, y + 35, gAccent, true);
            }
            const std::string name = resetRow
                ? "RESET DEFAULTS"
                : inputActionName(rows[static_cast<std::size_t>(row)]->action);
            std::string value = resetRow
                ? "A"
                : keyBindingLabel(*rows[static_cast<std::size_t>(row)]);
            if (selected && app.keyMapListening) value = "PRESS BUTTON...";
            drawTextBox(app, SDL_Rect{64, y, 560, 70}, name,
                        resetRow ? kStyle.red
                                 : (selected ? kStyle.text : kStyle.label),
                        FontRole::Button, TextAlign::Left, true);
            drawTextBox(app, SDL_Rect{640, y, 330, 70}, value,
                        selected ? gAccent : kStyle.label,
                        FontRole::Button, TextAlign::Right, true);
            line(app.renderer, 12, y + 74, 1000, y + 74, kStyle.hairline);
        }
        if (!app.keyMapMessage.empty()) {
            drawTextBox(app, SDL_Rect{16, 656, 992, 34}, app.keyMapMessage,
                        gAccent, FontRole::Label, TextAlign::Center, true);
        }
        return;
    }
    if (app.settingsPage == SettingsPage::Help) {
        const std::array<const char*, 9> lines{{
            "START: BROWSER",
            "FUNCTION + START: SETTINGS   FUNCTION + A: TUNER",
            "BROWSER SELECT: FILES / PLAYLISTS",
            "FILES X: ADD TRACK TO PLAYLIST",
            "PLAYLIST X: CREATE / REMOVE",
            "PLAYLIST Y: MOVE TRACK",
            "L2 + A/B/X/Y: HOT CUE A-H",
            "SETTINGS > KEY MAP: REMAP DECK CONTROLS",
            "START + SELECT HOLD: QUIT",
        }};
        for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
            drawTextBox(app, SDL_Rect{64, 92 + i * 62, 896, 54}, lines[i],
                        i % 2 ? kStyle.label : kStyle.text,
                        FontRole::Button, TextAlign::Left, true);
        }
        return;
    }
    if (app.settingsPage == SettingsPage::About) {
        drawTextBox(app, SDL_Rect{64, 100, 560, 90}, "BrickDJP",
                    gAccent, FontRole::Time, TextAlign::Center);
        drawTextBox(app, SDL_Rect{64, 200, 560, 54}, "VERSION 0.6.1",
                    kStyle.text, FontRole::Button, TextAlign::Center);
        drawTextBox(app, SDL_Rect{64, 270, 560, 54},
                    "SINGLE-DECK DJ PLAYER",
                    kStyle.label, FontRole::Button, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{64, 330, 560, 54},
                    "FOR TRIMUI BRICK PRO",
                    kStyle.label, FontRole::Button, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{64, 410, 560, 54},
                    "Found a bug? Please open an issue",
                    kStyle.text, FontRole::Button, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{64, 470, 560, 54},
                    "on GitHub. Scan the QR code.",
                    kStyle.text, FontRole::Button, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{64, 545, 560, 54},
                    "github.com/ijnekenamay/BrickDJP",
                    gAccent, FontRole::Button, TextAlign::Center, true);
    // QR code for https://github.com/ijnekenamay/BrickDJP
    static constexpr const char* kRepoQr[] = {
        "11111110100110011011101111111",
        "10000010100110001110101000001",
        "10111010001001011010101011101",
        "10111010101110100101001011101",
        "10111010010101111001001011101",
        "10000010010000000101001000001",
        "11111110101010101010101111111",
        "00000000100100110111100000000",
        "10110111011011101110001001011",
        "11111001000010101011101110001",
        "10101111111000101110010100110",
        "10110000000101001011011010001",
        "10101110010010000101000001100",
        "11011101101001111001001000111",
        "01101011000110101111101000111",
        "11011000000001000011111110010",
        "01110110111110001011100011010",
        "01010101111011010000000101110",
        "10010011001010010010101110100",
        "00000100100010010110001110100",
        "01011010001001001110111111100",
        "00000000101101111110100011111",
        "11111110110001001111101011010",
        "10000010110100010010100011010",
        "10111010010010100100111110100",
        "10111010101001110101010111001",
        "10111010101010000000100100101",
        "10000010000000110000110101010",
        "11111110100100111011111000010",
    };
        constexpr int kQrModules = 29;
        constexpr int kQrScale = 10;
        constexpr int kQrSize = kQrModules * kQrScale;
        const int qrX = 680;
        const int qrY = 170;
        fillRect(app.renderer, qrX - 20, qrY - 20, kQrSize + 40, kQrSize + 40,
                 kStyle.text);
        for (int row = 0; row < kQrModules; ++row) {
            for (int col = 0; col < kQrModules; ++col) {
                if (kRepoQr[row][col] == '1') {
                    fillRect(app.renderer, qrX + col * kQrScale,
                             qrY + row * kQrScale, kQrScale, kQrScale,
                             kStyle.background);
                }
            }
        }
        return;
    }

    const std::array<std::string, 13> names{{
        "Playlists", "Club Sound Tuner", "Key Map", "Theme", "Tempo Range",
        "Quantize", "Master Tempo", "Controls / Help", "About",
        "Multi-Res Stretch", "DAC Keep Alive", "Latency Offset", "Quit",
    }};
    const std::array<std::string, 13> values{{
        "OPEN",
        eqPresetName(app.eqSettings.preset),
        "OPEN",
        kThemes[wrapThemeIndex(app.themeIndex)].name,
        kTempoRangeLabels[static_cast<std::size_t>(std::clamp(
            app.tempoRangeIndex, 0,
            static_cast<int>(kTempoRangeLabels.size()) - 1))],
        app.quantize ? "ON" : "OFF",
        app.masterTempo ? "ON" : "OFF",
        "OPEN", "OPEN", app.multiResStretch ? "ON" : "OFF",
        app.dacKeepAlive == 0 ? "OFF" : app.dacKeepAlive == 1 ? "LOW" : "HIGH",
        std::to_string(app.latencyOffsetMs) + " MS", "HOLD A",
    }};
    constexpr int kVisibleSettings = 8;
    constexpr int kSettingsRowHeight = 78;
    const int settingsOffset = std::clamp(
        app.settingsSelected - kVisibleSettings / 2, 0,
        std::max(0, static_cast<int>(names.size()) - kVisibleSettings));
    for (int visible = 0; visible < kVisibleSettings; ++visible) {
        const int i = settingsOffset + visible;
        if (i >= static_cast<int>(names.size())) break;
        const int y = 68 + visible * kSettingsRowHeight;
        const bool selected = i == app.settingsSelected;
        if (selected) {
            drawButtonBase(app.renderer, 12, y, 988, 70, gAccent, true, false);
            drawLed(app.renderer, 32, y + 35, gAccent, true);
        }
        const Color nameColor = i == 12 ? kStyle.red :
            (selected ? kStyle.text : kStyle.label);
        drawTextBox(app, SDL_Rect{64, y, 560, 70}, names[i], nameColor,
                    FontRole::Track, TextAlign::Left, true);
        drawTextBox(app, SDL_Rect{640, y, 330, 70}, values[i],
                    selected ? gAccent : kStyle.label,
                    FontRole::Track, TextAlign::Right, true);
        line(app.renderer, 12, y + 74, 1000, y + 74, kStyle.hairline);
        if (i == 12 && app.quitHolding) {
            const uint32_t elapsed = SDL_GetTicks() - app.quitHoldStartMs;
            const int width = static_cast<int>(
                988 * std::min<uint32_t>(elapsed, 1000U) / 1000U);
            fillRect(app.renderer, 12, y + 62, width, 6, kStyle.red);
        }
    }
    if (settingsOffset > 0)
        drawTextBox(app, SDL_Rect{960, 64, 48, 36}, "^", gAccent,
                    FontRole::Track, TextAlign::Center);
    if (settingsOffset + kVisibleSettings <
        static_cast<int>(names.size()))
        drawTextBox(app, SDL_Rect{960, 660, 48, 36}, "v", gAccent,
                    FontRole::Track, TextAlign::Center);
}

void drawNoticeOverlay(AppState& app, const char* title, const std::string& body) {
    constexpr SDL_Rect kPanel{32, 300, 960, 168};
    fillRect(app.renderer, kPanel.x, kPanel.y, kPanel.w, kPanel.h, kStyle.background);
    outlineRect(app.renderer, kPanel.x, kPanel.y, kPanel.w, kPanel.h, gAccent);
    drawTextBox(app, SDL_Rect{kPanel.x + 16, kPanel.y + 8, kPanel.w - 32, 28},
                title, kStyle.label, FontRole::Label, TextAlign::Center);
    drawTextBox(app, SDL_Rect{kPanel.x + 16, kPanel.y + 40, kPanel.w - 32, kPanel.h - 56},
                body, gAccent, FontRole::Time, TextAlign::Center);
}

void drawThemeOverlay(AppState& app) {
    constexpr SDL_Rect kPanel{32, 300, 960, 168};
    fillRect(app.renderer, kPanel.x, kPanel.y, kPanel.w, kPanel.h, kStyle.background);
    outlineRect(app.renderer, kPanel.x, kPanel.y, kPanel.w, kPanel.h, gAccent);
    drawTextBox(app, SDL_Rect{kPanel.x + 16, kPanel.y + 8, kPanel.w - 32, 28},
                "THEME", kStyle.label, FontRole::Label, TextAlign::Center);
    drawTextBox(app, SDL_Rect{kPanel.x + 16, kPanel.y + 40, kPanel.w - 32, kPanel.h - 56},
                kThemes[wrapThemeIndex(app.themeIndex)].name, gAccent,
                FontRole::Time, TextAlign::Center);
}


} // namespace ui_internal
} // namespace brickdjp
