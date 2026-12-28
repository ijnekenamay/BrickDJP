#pragma once
// Internal shared declarations between Renderer.cpp (deck + core drawing)
// and RendererScreens.cpp (browser / tuner / settings / overlays).
// Not a public API.

#include "core/AppState.h"
#include "ui/Renderer.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <array>
#include <cstdint>
#include <string>

namespace brickdjp {
namespace ui_internal {

struct Color {
    Uint8 r;
    Uint8 g;
    Uint8 b;
    Uint8 a = 255;
};

struct UiStyle {
    std::array<int, 18> fontSizes{{
        16, 20, 32, 78, 44, 190, 160, 145, 104, 90, 78, 88, 72, 32, 88, 64, 40, 16
    }};
    int shadowOffset = 4;
    int pressedOffset = 2;
    int ledRadius = 5;
    int iconSize = 40;
    int iconTextureSize = 96;
    Uint8 ledOuterAlpha = 54;
    Uint8 ledInnerAlpha = 128;
    int sideMargin = 16;
    int titleHeight = 104;
    int bpmPanelY = 110;
    int bpmPanelHeight = 196;
    int detailWaveY = 316;
    int detailWaveHeight = 210;
    int overviewY = 536;
    int overviewHeight = 92;
    int controlsY = 642;
    int controlsHeight = 116;
    int controlsGap = 8;
    int browserRowsY = 142;
    int browserRowHeight = 82;
    int browserRowGap = 8;
    Color background{0, 0, 0};
    Color hairline{43, 43, 43};
    Color label{154, 160, 166};
    Color text{255, 255, 255};
    Color orange{255, 154, 31};
    Color red{255, 59, 48};
    Color buttonTop{43, 43, 43};
    Color buttonBottom{12, 12, 12};
    Color buttonPressedTop{28, 28, 28};
    Color buttonPressedBottom{5, 5, 5};
    Color buttonBorder{76, 76, 76};
    Color buttonShadow{0, 0, 0};
    Color waveformCenter{34, 34, 34};
    Color ledOff{12, 12, 12};
    Color ledOffBorder{58, 58, 58};
    std::array<Color, 8> hotCueColors{{
        {255, 59, 48}, {255, 154, 31}, {255, 214, 10}, {52, 208, 88},
        {77, 217, 255}, {61, 123, 255}, {179, 107, 255}, {255, 46, 147}
    }};
};


enum class FontRole : std::size_t {
    Micro,
    Label,
    Button,
    HotCueButton,
    Track,
    BpmInteger,
    BpmIntegerCompact,
    BpmIntegerSmall,
    BpmDecimal,
    BpmDecimalCompact,
    BpmDecimalSmall,
    Tempo,
    TempoCompact,
    Percent,
    Time,
    TimeCompact,
    Milliseconds,
    Tab,
    Count
};

enum class IconKind {
    Play,
    Pause,
    Loop,
    BendLeft,
    BendRight,
    Folder,
    Track,
    Alert,
    Count
};

enum class TextAlign { Left, Center, Right };

struct FontChoice {
    TTF_Font* font = nullptr;
    TTF_Font* fallbackFont = nullptr;
    int cacheRole = 0;
    bool letterSpaced = false;
};

struct CachedText {
    SDL_Texture* texture = nullptr;
    int width = 0;
    int height = 0;
    uint64_t lastUsed = 0;
};

constexpr UiStyle kStyle{};
extern Color gAccent;
extern Color gWaveLow;
extern Color gWaveMid;
extern Color gWaveHigh;
constexpr std::array<const char*, 4> kTempoRangeLabels{
    "±6", "±10", "±16", "WIDE"
};

void setColor(SDL_Renderer* renderer, Color color);
void fillRect(SDL_Renderer* renderer, int x, int y, int width, int height, Color color);
void outlineRect(SDL_Renderer* renderer, int x, int y, int width, int height, Color color);
void line(SDL_Renderer* renderer, int x1, int y1, int x2, int y2, Color color);
void drawDisk(SDL_Renderer* renderer, int centerX, int centerY, int radius, Color color);
void drawLed(SDL_Renderer* renderer, int centerX, int centerY, Color color, bool on);
void drawIcon(SDL_Renderer* renderer, IconKind kind, int x, int y, int size, Color color);
FontChoice fontFor(AppState& app, FontRole role, const std::string& text);
CachedText* cachedText(AppState& app, const std::string& text, FontChoice font, Color color);
void drawTextBox(AppState& app, SDL_Rect box, const std::string& value, Color color,
                 FontRole role, TextAlign alignment = TextAlign::Left,
                 bool marquee = false);
int drawButtonBase(SDL_Renderer* renderer, int x, int y, int width, int height,
                   Color accent, bool active, bool pressed, bool filledActive = false);

// Implemented in RendererScreens.cpp
void drawBrowser(AppState& app);
void drawTuner(AppState& app);
void drawSettings(AppState& app);
void drawNoticeOverlay(AppState& app, const char* title, const std::string& body);
void drawThemeOverlay(AppState& app);
void drawListFooter(AppState& app, const std::string& text);

} // namespace ui_internal
} // namespace brickdjp
