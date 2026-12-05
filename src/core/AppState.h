#pragma once

#include "audio/AudioEngine.h"
#include "core/WavePoint.h"
#include "decode/DetailAnalyzer.h"
#include "decode/DecodeThread.h"
#include "input/InputRepeat.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace brickdjp {

struct AppState {
    AppState() : decoder(audio) {}

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_GameController* controller = nullptr;
    std::array<TTF_Font*, 18> fonts{};
    std::array<TTF_Font*, 18> lightFonts{};
    std::array<TTF_Font*, 18> fallbackFonts{};
    AudioEngine audio;
    DecodeThread decoder;
    std::vector<WavePoint> waveform;
    std::vector<std::filesystem::directory_entry> entries;
    std::filesystem::path directory;
    std::filesystem::path musicRoot;
    std::filesystem::path trackPath;
    std::filesystem::path pendingTrackPath;
    uint64_t pendingLoadRequestId = 0;
    std::string trackName;
    std::string error;
    std::string status = "READY - LOAD A TRACK";
    double bpm = 124.0;
    double originalBpm = 124.0;
    double tempoPercent = 0.0;
    float bend = 0.0f;
    int tempoRangeIndex = 0;
    int themeIndex = 0;
    uint32_t themeOverlayUntilMs = 0;
    std::shared_ptr<const std::vector<DetailPoint>> detailWaveform;
    DetailAnalyzer detailAnalyzer;
    uint64_t cuePosition = 0;
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    std::array<int64_t, 8> hotCues{{-1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<uint32_t, 7> tapIntervals{};
    std::size_t tapIntervalCount = 0;
    std::size_t tapIntervalCursor = 0;
    uint32_t lastTap = 0;
    int selected = 0;
    int browseOffset = 0;
    int hotCuePage = 0;
    bool browsing = false;
    bool cuePreview = false;
    bool masterTempo = false;
    bool quantize = true;
    bool audioPriorityReported = false;
    bool bufferIncreaseHandled = false;
    bool shiftDown = false;
    bool functionDown = false;
    bool selectDown = false;
    bool selectCycles = false;
    bool startDown = false;
    brickdjp::HoldRepeater dpadHold;
    brickdjp::TempoState tempoState;
    uint32_t tempoDetentUntilMs = 0;
    bool dpadHoldIsTempo = false;
    bool running = true;
};

} // namespace brickdjp
