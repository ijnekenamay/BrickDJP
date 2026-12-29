#pragma once

#include "audio/AudioEngine.h"
#include "core/BpmGrid.h"
#include "core/Browser.h"
#include "core/CueStore.h"
#include "core/Playlist.h"
#include "core/WavePoint.h"
#include "decode/DetailAnalyzer.h"
#include "decode/DecodeThread.h"
#include "input/DeckControl.h"
#include "input/input_map.h"
#include "input/InputRepeat.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <array>
#include <cstdint>
#include <functional>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace brickdjp {

enum class BrowserMode {
    Files,
    Playlists,
    PlaylistTracks,
    AddToPlaylist,
};

enum class SettingsPage {
    Main,
    KeyMap,
    Help,
    About,
};

struct PendingCueSave {
    std::filesystem::path track;
    std::filesystem::path cacheFile;
    CueRecord record;
};

struct AppState {
    AppState() : decoder(audio) {
        browserGroupFirst.fill(-1);
        activeDeckActions.fill(InputAction::None);
    }

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_GameController* controller = nullptr;
    // Set by main: pumps SDL input. The renderer calls it between
    // draw sections so a slow software frame (80 ms on device) does
    // not delay button handling.
    std::function<void()> inputPump;
    std::array<TTF_Font*, 18> fonts{};
    std::array<TTF_Font*, 18> lightFonts{};
    std::array<TTF_Font*, 18> fallbackFonts{};
    AudioEngine audio;
    DecodeThread decoder;
    std::vector<WavePoint> waveform;
    std::vector<BrowserEntry> entries;
    BrowserScanner browserScanner;
    BrowserHistory browserHistory;
    BrowserPosition browserRequestedPosition;
    std::array<int, kBrowserGroupCount> browserGroupFirst{};
    std::filesystem::path browserHistoryFile;
    bool browserLoading = false;
    uint64_t browserScanMicroseconds = 0;
    uint64_t browserSortMicroseconds = 0;
    bool browserHistoryDirty = false;
    uint32_t browserHistoryDirtyAtMs = 0;
    HoldRepeater browserPageHold;
    HoldRepeater browserTabHold;
    bool browserLeftTrigger = false;
    bool browserRightTrigger = false;
    std::filesystem::path directory;
    std::filesystem::path musicRoot;
    std::filesystem::path trackPath;
    std::filesystem::path pendingTrackPath;
    uint64_t pendingLoadRequestId = 0;
    std::string trackName;
    std::string error;
    // Reason code of the last failed load (e.g. "M4A: NO MOOV"), shown for 3 s.
    std::string loadFailure;
    uint32_t loadFailureUntilMs = 0;
    std::string status = "READY - LOAD A TRACK";
    double bpm = 0.0;
    double originalBpm = 0.0;
    double tempoPercent = 0.0;
    float bend = 0.0f;
    float stickBend = 0.0f;
    bool stickFaderPickedUp = false;
    double stickFaderLastTarget = 0.0;
    int tempoRangeIndex = 0;
    int waveformZoomIndex = 2; // 8/16/32/64 beats
    int themeIndex = 0;
    uint32_t themeOverlayUntilMs = 0;
    std::shared_ptr<const std::vector<DetailPoint>> detailWaveform;
    DetailAnalyzer detailAnalyzer;
    uint64_t cuePosition = 0;
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    LoopStage loopStage = LoopStage::None;
    std::array<int64_t, 8> hotCues{{-1, -1, -1, -1, -1, -1, -1, -1}};
    // BPM is unset (shown as "----") while bpmModel.set is false; bpm is then 0.
    BpmModel bpmModel;
    std::filesystem::path bpmCacheDirectory;
    std::filesystem::path cueCacheDirectory;
    bool cuesDirty = false;
    uint32_t cuesDirtyAtMs = 0;
    std::vector<PendingCueSave> pendingCueSaves;
    bool cueSaveFailed = false;
    bool cueRetryScheduled = false;
    uint32_t cueRetryAtMs = 0;
    uint32_t bpmDirtyAtMs = 0;
    uint32_t setBpmHintUntilMs = 0;
    uint32_t bpmClearHoldStartMs = 0;
    bool bpmClearHolding = false;
    int selected = 0;
    int browseOffset = 0;
    BrowserMode browserMode = BrowserMode::Files;
    std::vector<Playlist> playlists;
    int playlistSelected = 0;
    int playlistOffset = 0;
    Playlist currentPlaylist;
    int playlistTrackSelected = 0;
    int playlistTrackOffset = 0;
    bool playlistMoveMode = false;
    std::filesystem::path pendingAddTrack;
    int addPlaylistSelected = 0;
    int addPlaylistOffset = 0;
    std::filesystem::path lastPlaylistPath;
    EqSettings eqSettings;
    bool eqDirty = false;
    uint32_t eqDirtyAtMs = 0;
    bool tunerOpen = false;
    bool tunerReturnBrowsing = false;
    bool tunerReturnSettings = false;
    int tunerSelectedBand = 0;
    TestSignalSettings testSignal;
    bool testSignalUiActive = false;
    uint32_t testSignalStartedAtMs = 0;
    std::string tunerMessage;
    HoldRepeater tunerHold;
    int tunerHoldKind = 0;  // 0 gain, 1 frequency, 2 Q, 3 overall gain
    bool tunerResetHolding = false;
    uint32_t tunerResetHoldStartMs = 0;
    bool tunerLeftTrigger = false;
    bool tunerRightTrigger = false;
    uint32_t tunerStickLastMs = 0;
    bool settingsOpen = false;
    bool settingsReturnBrowsing = false;
    SettingsPage settingsPage = SettingsPage::Main;
    int settingsSelected = 0;
    KeyMap keyMap = defaultKeyMap();
    bool keyMapDirty = false;
    uint32_t keyMapDirtyAtMs = 0;
    int keyMapSelected = 0;
    int keyMapOffset = 0;
    bool keyMapListening = false;
    uint32_t keyMapListeningSinceMs = 0;
    bool keyMapL2Down = false;
    bool keyMapL2Used = false;
    std::string keyMapMessage;
    bool multiResStretch = false;
    int dacKeepAlive = 0;  // 0 off, 1 low, 2 high
    int latencyOffsetMs = 0;  // tap/hot-cue timing correction
    bool dacKeepAliveDirty = false;
    bool quitHolding = false;
    uint32_t quitHoldStartMs = 0;
    int hotCuePage = 0;
    int beatJumpIndex = 2;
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
    int rightStickLoopDirection = 0;
    int rightStickJumpDirection = 0;
    bool leftTriggerDown = false;
    bool leftTriggerUsed = false;
    bool rightTriggerDown = false;
    uint8_t rightTriggerModifiers = 0;
    std::array<InputAction, kInputButtonCount> activeDeckActions{};
    bool rightTriggerUsed = false;
    uint32_t rightTriggerDownAtMs = 0;
    HoldRepeater editHold;
    InputButton editHoldButton = InputButton::Left;
    bool editHoldIsBpm = false;
    brickdjp::HoldRepeater dpadHold;
    brickdjp::TempoState tempoState;
    uint32_t tempoDetentUntilMs = 0;
    bool dpadHoldIsTempo = false;
    bool dpadHoldFine = false;
    bool running = true;
};

} // namespace brickdjp
