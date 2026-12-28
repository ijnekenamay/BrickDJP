#include "ui/Renderer.h"
#include "ui/TextLayout.h"

#include "core/themes.h"
#include "decode/DetailAnalyzer.h"

#include "decode/AudioDecoder.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace brickdjp {
namespace {

namespace fs = std::filesystem;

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

constexpr UiStyle kStyle{};
// Theme-dependent colors; everything else comes from kStyle.
Color gAccent{255, 154, 31};
Color gWaveLow{30, 75, 255};
Color gWaveMid{255, 154, 31};
Color gWaveHigh{255, 255, 255};

void applyTheme(int index) {
    const Theme& theme = kThemes[wrapThemeIndex(index)];
    gAccent = {theme.accent.r, theme.accent.g, theme.accent.b};
    gWaveLow = {theme.low.r, theme.low.g, theme.low.b};
    gWaveMid = {theme.mid.r, theme.mid.g, theme.mid.b};
    gWaveHigh = {theme.high.r, theme.high.g, theme.high.b};
}
static_assert(kStyle.fontSizes.size() == static_cast<std::size_t>(FontRole::Count));
constexpr std::array<const char*, static_cast<std::size_t>(IconKind::Count)> kIconFiles{{
    "play.svg", "pause.svg", "loop.svg", "bend-left.svg", "bend-right.svg",
    "folder.svg", "track.svg", "alert.svg"
}};
constexpr std::array<const char*, 4> kTempoRangeLabels{{
    "±6", "±10", "±16", "WIDE"
}};
constexpr std::size_t kTextCacheLimit = 384;

struct TextKey {
    std::string text;
    int fontRole = 0;
    Uint32 color = 0;

    bool operator==(const TextKey& other) const noexcept {
        return fontRole == other.fontRole && color == other.color && text == other.text;
    }
};

struct TextKeyHash {
    std::size_t operator()(const TextKey& key) const noexcept {
        std::size_t hash = std::hash<std::string>{}(key.text);
        hash ^= static_cast<std::size_t>(key.fontRole) + 0x9e3779b9U + (hash << 6) + (hash >> 2);
        hash ^= static_cast<std::size_t>(key.color) + 0x9e3779b9U + (hash << 6) + (hash >> 2);
        return hash;
    }
};

struct CachedText {
    SDL_Texture* texture = nullptr;
    int width = 0;
    int height = 0;
    uint64_t lastUsed = 0;
};

std::unordered_map<TextKey, CachedText, TextKeyHash> gTextCache;
SDL_Renderer* gCacheRenderer = nullptr;
uint64_t gFrameNumber = 0;
bool gTextErrorLogged = false;
std::array<SDL_Texture*, static_cast<std::size_t>(IconKind::Count)> gIconTextures{};

Uint32 packedColor(Color color) {
    return (static_cast<Uint32>(color.r) << 24) |
           (static_cast<Uint32>(color.g) << 16) |
           (static_cast<Uint32>(color.b) << 8) | color.a;
}

void setColor(SDL_Renderer* renderer, Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
}

void fillRect(SDL_Renderer* renderer, int x, int y, int width, int height, Color color) {
    setColor(renderer, color);
    const SDL_Rect rect{x, y, width, height};
    SDL_RenderFillRect(renderer, &rect);
}

void outlineRect(SDL_Renderer* renderer, int x, int y, int width, int height, Color color) {
    setColor(renderer, color);
    const SDL_Rect rect{x, y, width, height};
    SDL_RenderDrawRect(renderer, &rect);
}

void line(SDL_Renderer* renderer, int x1, int y1, int x2, int y2, Color color) {
    setColor(renderer, color);
    SDL_RenderDrawLine(renderer, x1, y1, x2, y2);
}

Color mix(Color first, Color second, float amount) {
    const auto channel = [amount](Uint8 a, Uint8 b) {
        return static_cast<Uint8>(std::clamp(
            static_cast<int>(a + (static_cast<float>(b) - a) * amount), 0, 255));
    };
    return {channel(first.r, second.r), channel(first.g, second.g),
            channel(first.b, second.b), channel(first.a, second.a)};
}

void gradientRect(SDL_Renderer* renderer, int x, int y, int width, int height,
                  Color top, Color bottom) {
    if (height <= 0) return;
    for (int row = 0; row < height; ++row) {
        const float amount = height == 1 ? 0.0f :
            static_cast<float>(row) / static_cast<float>(height - 1);
        fillRect(renderer, x, y + row, width, 1, mix(top, bottom, amount));
    }
}

void drawDisk(SDL_Renderer* renderer, int centerX, int centerY, int radius, Color color) {
    setColor(renderer, color);
    for (int y = -radius; y <= radius; ++y) {
        const int halfWidth = static_cast<int>(std::sqrt(radius * radius - y * y));
        SDL_RenderDrawLine(renderer, centerX - halfWidth, centerY + y,
                           centerX + halfWidth, centerY + y);
    }
}

void drawLed(SDL_Renderer* renderer, int centerX, int centerY, Color color, bool on) {
    if (on) {
        drawDisk(renderer, centerX, centerY, kStyle.ledRadius + 3,
                 {color.r, color.g, color.b, kStyle.ledOuterAlpha});
        drawDisk(renderer, centerX, centerY, kStyle.ledRadius + 1,
                 {color.r, color.g, color.b, kStyle.ledInnerAlpha});
        drawDisk(renderer, centerX, centerY, kStyle.ledRadius, color);
        drawDisk(renderer, centerX, centerY, 2, kStyle.text);
    } else {
        drawDisk(renderer, centerX, centerY, kStyle.ledRadius, kStyle.ledOff);
        setColor(renderer, kStyle.ledOffBorder);
        SDL_RenderDrawPoint(renderer, centerX, centerY - kStyle.ledRadius);
    }
}

using Polygon = std::vector<SDL_FPoint>;

bool readSvgNumber(const std::unordered_map<std::string, std::string>& attributes,
                   const std::string& name, float& value) {
    const auto found = attributes.find(name);
    if (found == attributes.end()) return false;
    std::istringstream stream(found->second);
    return static_cast<bool>(stream >> value) && stream.eof();
}

bool parseSvgPath(const std::string& data, Polygon& polygon) {
    std::istringstream stream(data);
    char command = 0;
    while (stream >> command) {
        if (command == 'Z' || command == 'z') break;
        if (command != 'M' && command != 'm' && command != 'L' && command != 'l') {
            return false;
        }
        float x = 0.0f;
        float y = 0.0f;
        if (!(stream >> x >> y)) return false;
        polygon.push_back({x, y});
    }
    return polygon.size() >= 3;
}

bool parseSvgPolygons(const std::string& svg, std::vector<Polygon>& polygons) {
    if (svg.find("viewBox=\"0 0 24 24\"") == std::string::npos) return false;
    const std::regex elementPattern(R"svg(<(path|rect|circle|polygon)\b([^>]*)/?>)svg");
    const std::regex attributePattern(
        R"attr(([A-Za-z_][A-Za-z0-9_.:-]*)="([^"]*)")attr");

    for (std::sregex_iterator item(svg.begin(), svg.end(), elementPattern), end;
         item != end; ++item) {
        const std::string type = (*item)[1].str();
        const std::string body = (*item)[2].str();
        std::unordered_map<std::string, std::string> attributes;
        for (std::sregex_iterator attribute(body.begin(), body.end(), attributePattern);
             attribute != end; ++attribute) {
            attributes[(*attribute)[1].str()] = (*attribute)[2].str();
        }

        Polygon polygon;
        if (type == "path") {
            const auto data = attributes.find("d");
            if (data == attributes.end() || !parseSvgPath(data->second, polygon)) return false;
        } else if (type == "polygon") {
            const auto points = attributes.find("points");
            if (points == attributes.end()) return false;
            std::string values = points->second;
            std::replace(values.begin(), values.end(), ',', ' ');
            std::istringstream stream(values);
            float x = 0.0f;
            float y = 0.0f;
            while (stream >> x >> y) polygon.push_back({x, y});
            if (!stream.eof() || polygon.size() < 3) return false;
        } else if (type == "rect") {
            float x = 0.0f;
            float y = 0.0f;
            float width = 0.0f;
            float height = 0.0f;
            if (!readSvgNumber(attributes, "x", x) ||
                !readSvgNumber(attributes, "y", y) ||
                !readSvgNumber(attributes, "width", width) ||
                !readSvgNumber(attributes, "height", height) ||
                width <= 0.0f || height <= 0.0f) return false;
            polygon = {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}};
        } else {
            float centerX = 0.0f;
            float centerY = 0.0f;
            float radius = 0.0f;
            if (!readSvgNumber(attributes, "cx", centerX) ||
                !readSvgNumber(attributes, "cy", centerY) ||
                !readSvgNumber(attributes, "r", radius) || radius <= 0.0f) return false;
            for (int point = 0; point < 32; ++point) {
                const double angle = 2.0 * 3.14159265358979323846 * point / 32.0;
                polygon.push_back({
                    centerX + radius * static_cast<float>(std::cos(angle)),
                    centerY + radius * static_cast<float>(std::sin(angle))
                });
            }
        }
        polygons.push_back(std::move(polygon));
    }
    return !polygons.empty();
}

bool pointInPolygon(const Polygon& polygon, float x, float y) {
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const SDL_FPoint& a = polygon[i];
        const SDL_FPoint& b = polygon[j];
        if ((a.y > y) != (b.y > y) &&
            x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return inside;
}

bool createIconTexture(SDL_Renderer* renderer, const fs::path& path,
                       SDL_Texture*& texture, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "ICON SVG OPEN FAILED: " + path.string();
        return false;
    }
    const std::string svg{std::istreambuf_iterator<char>(file),
                          std::istreambuf_iterator<char>()};
    std::vector<Polygon> polygons;
    if (!parseSvgPolygons(svg, polygons)) {
        error = "ICON SVG PARSE FAILED: " + path.string();
        return false;
    }

    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(
        0, kStyle.iconTextureSize, kStyle.iconTextureSize, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        error = std::string("ICON SURFACE CREATE FAILED: ") + SDL_GetError();
        return false;
    }
    const Uint32 clear = SDL_MapRGBA(surface->format, 0, 0, 0, 0);
    const Uint32 white = SDL_MapRGBA(surface->format, 255, 255, 255, 255);
    if (SDL_FillRect(surface, nullptr, clear) != 0) {
        error = std::string("ICON SURFACE CLEAR FAILED: ") + SDL_GetError();
        SDL_FreeSurface(surface);
        return false;
    }

    const bool mustLock = SDL_MUSTLOCK(surface) != 0;
    if (mustLock && SDL_LockSurface(surface) != 0) {
        error = std::string("ICON SURFACE LOCK FAILED: ") + SDL_GetError();
        SDL_FreeSurface(surface);
        return false;
    }
    const float scale = static_cast<float>(kStyle.iconTextureSize) / 24.0f;
    for (const Polygon& polygon : polygons) {
        float minX = 24.0f;
        float minY = 24.0f;
        float maxX = 0.0f;
        float maxY = 0.0f;
        for (const SDL_FPoint& point : polygon) {
            minX = std::min(minX, point.x);
            minY = std::min(minY, point.y);
            maxX = std::max(maxX, point.x);
            maxY = std::max(maxY, point.y);
        }
        const int x0 = std::clamp(static_cast<int>(std::floor(minX * scale)),
                                  0, kStyle.iconTextureSize - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(minY * scale)),
                                  0, kStyle.iconTextureSize - 1);
        const int x1 = std::clamp(static_cast<int>(std::ceil(maxX * scale)),
                                  0, kStyle.iconTextureSize - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(maxY * scale)),
                                  0, kStyle.iconTextureSize - 1);
        for (int y = y0; y <= y1; ++y) {
            auto* row = reinterpret_cast<Uint32*>(
                static_cast<Uint8*>(surface->pixels) + y * surface->pitch);
            for (int x = x0; x <= x1; ++x) {
                if (pointInPolygon(polygon, (x + 0.5f) / scale, (y + 0.5f) / scale)) {
                    row[x] = white;
                }
            }
        }
    }
    if (mustLock) SDL_UnlockSurface(surface);

    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) {
        error = std::string("ICON TEXTURE CREATE FAILED: ") + SDL_GetError();
        return false;
    }
    if (SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND) != 0) {
        error = std::string("ICON TEXTURE BLEND MODE FAILED: ") + SDL_GetError();
        SDL_DestroyTexture(texture);
        texture = nullptr;
        return false;
    }
    return true;
}

bool loadIconTextures(SDL_Renderer* renderer, std::string& error) {
    fs::path iconDirectory;
    char* basePath = SDL_GetBasePath();
    if (basePath) {
        iconDirectory = fs::path(basePath) / "assets" / "icons";
        SDL_free(basePath);
    }
    std::error_code ec;
    if (!fs::is_directory(iconDirectory, ec)) {
        iconDirectory = fs::current_path() / "assets" / "icons";
    }
    for (std::size_t i = 0; i < kIconFiles.size(); ++i) {
        if (!createIconTexture(renderer, iconDirectory / kIconFiles[i],
                               gIconTextures[i], error)) {
            for (SDL_Texture*& loaded : gIconTextures) {
                if (loaded) SDL_DestroyTexture(loaded);
                loaded = nullptr;
            }
            return false;
        }
    }
    return true;
}

void drawIcon(SDL_Renderer* renderer, IconKind kind, int x, int y, int size, Color color) {
    SDL_Texture* texture = gIconTextures[static_cast<std::size_t>(kind)];
    if (!texture) return;
    if (SDL_SetTextureColorMod(texture, color.r, color.g, color.b) != 0) {
        SDL_Log("ICON COLOR SET FAILED: %s", SDL_GetError());
        return;
    }
    const SDL_Rect destination{x, y, size, size};
    if (SDL_RenderCopy(renderer, texture, nullptr, &destination) != 0) {
        SDL_Log("ICON RENDER FAILED: %s", SDL_GetError());
    }
}

struct FontChoice {
    TTF_Font* font = nullptr;
    TTF_Font* fallbackFont = nullptr;
    int cacheRole = 0;
    bool letterSpaced = false;
};

bool nextUtf8Character(const std::string& text, std::size_t offset,
                       std::size_t& length, uint32_t& codepoint) {
    if (offset >= text.size()) return false;
    const unsigned char first = static_cast<unsigned char>(text[offset]);
    if (first < 0x80U) {
        codepoint = first;
        length = 1;
    } else if ((first & 0xE0U) == 0xC0U && offset + 1 < text.size()) {
        codepoint = first & 0x1FU;
        length = 2;
    } else if ((first & 0xF0U) == 0xE0U && offset + 2 < text.size()) {
        codepoint = first & 0x0FU;
        length = 3;
    } else if ((first & 0xF8U) == 0xF0U && offset + 3 < text.size()) {
        codepoint = first & 0x07U;
        length = 4;
    } else {
        return false;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const unsigned char next = static_cast<unsigned char>(text[offset + i]);
        if ((next & 0xC0U) != 0x80U) return false;
        codepoint = (codepoint << 6) | (next & 0x3FU);
    }
    return true;
}

bool fontProvidesCharacter(TTF_Font* font, uint32_t codepoint) {
    return font && codepoint <= 0xFFFFU &&
           TTF_GlyphIsProvided(font, static_cast<Uint16>(codepoint)) != 0;
}

bool fontSupportsText(TTF_Font* font, const std::string& text) {
    if (!font) return false;
    for (std::size_t i = 0; i < text.size();) {
        std::size_t length = 0;
        uint32_t codepoint = 0;
        if (!nextUtf8Character(text, i, length, codepoint)) return false;
        if (!fontProvidesCharacter(font, codepoint)) {
            return false;
        }
        i += length;
    }
    return true;
}

bool isLightRole(FontRole role) {
    return role == FontRole::Micro || role == FontRole::Label ||
           role == FontRole::Percent || role == FontRole::Tab;
}

FontChoice fontFor(AppState& app, FontRole role, const std::string&) {
    const std::size_t index = static_cast<std::size_t>(role);
    const bool light = isLightRole(role);
    TTF_Font* primary = light ? app.lightFonts[index] : app.fonts[index];
    return {primary, app.fallbackFonts[index],
            static_cast<int>(index + (light ? app.fonts.size() : 0)), light};
}

bool textWidth(TTF_Font* font, const std::string& text, int& width) {
    int height = 0;
    return TTF_SizeUTF8(font, text.c_str(), &width, &height) == 0;
}

void evictTextCacheEntry() {
    if (gTextCache.empty()) return;
    auto oldest = gTextCache.begin();
    for (auto it = std::next(gTextCache.begin()); it != gTextCache.end(); ++it) {
        if (it->second.lastUsed < oldest->second.lastUsed) oldest = it;
    }
    SDL_DestroyTexture(oldest->second.texture);
    gTextCache.erase(oldest);
}

SDL_Surface* renderGlyphText(TTF_Font* font, TTF_Font* fallbackFont,
                             const std::string& text, SDL_Color color,
                             bool letterSpaced, int& width) {
    struct Glyph {
        TTF_Font* font;
        SDL_Surface* surface;
        int width;
    };
    std::vector<Glyph> glyphs;
    int totalWidth = 0;
    int ascent = TTF_FontAscent(font);
    int descent = -TTF_FontDescent(font);
    for (std::size_t offset = 0; offset < text.size();) {
        std::size_t length = 0;
        uint32_t codepoint = 0;
        if (!nextUtf8Character(text, offset, length, codepoint)) {
            for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
            return nullptr;
        }
        const std::string glyph = text.substr(offset, length);
        TTF_Font* glyphFont = fontProvidesCharacter(font, codepoint)
            ? font : fallbackFont;
        if (!fontProvidesCharacter(glyphFont, codepoint)) {
            for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
            return nullptr;
        }
        int glyphWidth = 0;
        int glyphHeight = 0;
        if (TTF_SizeUTF8(glyphFont, glyph.c_str(), &glyphWidth, &glyphHeight) != 0) {
            for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
            return nullptr;
        }
        SDL_Surface* rendered = TTF_RenderUTF8_Blended(glyphFont, glyph.c_str(), color);
        if (!rendered) {
            for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
            return nullptr;
        }
        glyphs.push_back({glyphFont, rendered, glyphWidth});
        ascent = std::max(ascent, TTF_FontAscent(glyphFont));
        descent = std::max(descent, -TTF_FontDescent(glyphFont));
        totalWidth += glyphWidth + (letterSpaced && glyphs.size() > 1 ? 1 : 0);
        offset += length;
    }
    if (glyphs.empty() || totalWidth <= 0) {
        for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
        return nullptr;
    }

    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(
        0, totalWidth, ascent + descent, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
        return nullptr;
    }
    const Uint32 clear = SDL_MapRGBA(surface->format, 0, 0, 0, 0);
    if (SDL_FillRect(surface, nullptr, clear) != 0) {
        SDL_FreeSurface(surface);
        for (Glyph& item : glyphs) SDL_FreeSurface(item.surface);
        return nullptr;
    }
    int x = 0;
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        Glyph& glyph = glyphs[i];
        SDL_Rect destination{x, ascent - TTF_FontAscent(glyph.font), 0, 0};
        const int blitResult = SDL_BlitSurface(glyph.surface, nullptr, surface, &destination);
        x += glyph.width + (letterSpaced && i + 1 < glyphs.size() ? 1 : 0);
        SDL_FreeSurface(glyph.surface);
        if (blitResult != 0) {
            SDL_FreeSurface(surface);
            for (std::size_t remaining = i + 1; remaining < glyphs.size(); ++remaining) {
                SDL_FreeSurface(glyphs[remaining].surface);
            }
            return nullptr;
        }
    }
    width = totalWidth;
    return surface;
}

CachedText* cachedText(AppState& app, const std::string& text, FontChoice font,
                       Color color) {
    TextKey key{text, font.cacheRole, packedColor(color)};
    const auto existing = gTextCache.find(key);
    if (existing != gTextCache.end()) {
        existing->second.lastUsed = gFrameNumber;
        return &existing->second;
    }

    const SDL_Color sdlColor{color.r, color.g, color.b, color.a};
    int width = 0;
    const bool needsFallback = !fontSupportsText(font.font, text);
    SDL_Surface* surface = font.letterSpaced || needsFallback
        ? renderGlyphText(font.font, font.fallbackFont, text, sdlColor,
                         font.letterSpaced, width)
        : TTF_RenderUTF8_Blended(font.font, text.c_str(), sdlColor);
    if (!surface) {
        if (!gTextErrorLogged) {
            SDL_Log("TEXT RENDER FAILED: %s", TTF_GetError());
            gTextErrorLogged = true;
        }
        return nullptr;
    }
    if (!font.letterSpaced) width = surface->w;
    SDL_Texture* texture = SDL_CreateTextureFromSurface(app.renderer, surface);
    const int height = surface->h;
    SDL_FreeSurface(surface);
    if (!texture) {
        if (!gTextErrorLogged) {
            SDL_Log("TEXT TEXTURE FAILED: %s", SDL_GetError());
            gTextErrorLogged = true;
        }
        return nullptr;
    }

    if (gTextCache.size() >= kTextCacheLimit) evictTextCacheEntry();
    const auto inserted = gTextCache.emplace(
        std::move(key), CachedText{texture, width, height, gFrameNumber});
    return &inserted.first->second;
}

enum class TextAlign { Left, Center, Right };

FontRole smallerFontRole(FontRole role) {
    switch (role) {
    case FontRole::HotCueButton: return FontRole::Button;
    case FontRole::Track: return FontRole::Button;
    case FontRole::Button: return FontRole::Label;
    case FontRole::Label: return FontRole::Micro;
    case FontRole::BpmInteger: return FontRole::BpmIntegerCompact;
    case FontRole::BpmIntegerCompact: return FontRole::BpmIntegerSmall;
    case FontRole::BpmIntegerSmall: return FontRole::Track;
    case FontRole::BpmDecimal: return FontRole::BpmDecimalCompact;
    case FontRole::BpmDecimalCompact: return FontRole::BpmDecimalSmall;
    case FontRole::BpmDecimalSmall: return FontRole::Percent;
    case FontRole::Tempo: return FontRole::TempoCompact;
    case FontRole::TempoCompact: return FontRole::Button;
    case FontRole::Percent: return FontRole::Micro;
    case FontRole::Time: return FontRole::TimeCompact;
    case FontRole::TimeCompact: return FontRole::Track;
    case FontRole::Milliseconds: return FontRole::Percent;
    default: return FontRole::Count;
    }
}

void drawTextBox(AppState& app, SDL_Rect box, const std::string& value, Color color,
                 FontRole role, TextAlign alignment = TextAlign::Left,
                 bool marquee = false) {
    if (value.empty() || box.w <= 0 || box.h <= 0) return;
    const auto toLayoutAlignment = [alignment] {
        if (alignment == TextAlign::Center) return ui::HorizontalAlignment::Center;
        if (alignment == TextAlign::Right) return ui::HorizontalAlignment::Right;
        return ui::HorizontalAlignment::Left;
    };
    FontRole fittedRole = role;
    FontChoice font = fontFor(app, fittedRole, value);
    CachedText* cached = cachedText(app, value, font, color);
    if (!cached) return;
    int lineHeight = cached->height;
    while ((lineHeight > box.h || (cached->width > box.w && !marquee))) {
        const FontRole smaller = smallerFontRole(fittedRole);
        if (smaller == FontRole::Count || smaller == fittedRole) break;
        fittedRole = smaller;
        font = fontFor(app, fittedRole, value);
        cached = cachedText(app, value, font, color);
        if (!cached) return;
        lineHeight = cached->height;
    }

    const SDL_Rect sizingParent = marquee && cached->width > box.w
        ? SDL_Rect{box.x, box.y, std::max(box.w, cached->width), box.h}
        : box;
    const ui::FittedTextRect fitted = ui::fitTextRect(
        sizingParent, cached->width, lineHeight, toLayoutAlignment());
    const int destinationHeight = std::max(
        1, static_cast<int>(std::floor(cached->height * fitted.scale)));
    const int destinationY = box.y + (box.h - destinationHeight) / 2;
    const int destinationWidth = marquee && cached->width > box.w
        ? box.w : std::max(1, static_cast<int>(std::floor(cached->width * fitted.scale)));
    const int destinationX = alignment == TextAlign::Right
        ? box.x + box.w - destinationWidth
        : (alignment == TextAlign::Center
            ? box.x + (box.w - destinationWidth) / 2 : box.x);
    SDL_Rect destination{destinationX, destinationY,
                         destinationWidth, destinationHeight};
    if (!ui::isTextRectContained(box, destination)) {
        SDL_Log("TEXT RECTANGLE OUTSIDE PARENT");
        return;
    }

    if (marquee && cached->width > box.w) {
        const int sourceWidth = std::max(1, static_cast<int>(
            std::floor(box.w / fitted.scale)));
        const int maximumOffset = std::max(0, cached->width - sourceWidth);
        const int cycle = maximumOffset * 2 + 120;
        const int phase = cycle > 0
            ? static_cast<int>((SDL_GetTicks() / 25U) % static_cast<Uint32>(cycle)) : 0;
        const int offset = phase <= maximumOffset
            ? phase : std::max(0, maximumOffset * 2 - phase);
        const SDL_Rect source{offset, 0, sourceWidth, cached->height};
        if (SDL_RenderCopy(app.renderer, cached->texture, &source, &destination) != 0) {
            SDL_Log("TEXT RENDER COPY FAILED: %s", SDL_GetError());
        }
        return;
    }

    destination.x = fitted.rect.x;
    destination.w = fitted.rect.w;
    if (!ui::isTextRectContained(box, destination)) {
        SDL_Log("TEXT RECTANGLE OUTSIDE PARENT");
        return;
    }
    if (SDL_RenderCopy(app.renderer, cached->texture, nullptr, &destination) != 0) {
        SDL_Log("TEXT RENDER COPY FAILED: %s", SDL_GetError());
    }
}

struct NumericMeasure {
    int width = 0;
    int digitCellWidth = 0;
};

NumericMeasure measureNumeric(TTF_Font* font, const std::string& value) {
    int maximumDigitWidth = 0;
    for (char digit = '0'; digit <= '9'; ++digit) {
        int width = 0;
        if (!textWidth(font, std::string(1, digit), width)) return {};
        maximumDigitWidth = std::max(maximumDigitWidth, width);
    }
    int totalWidth = 0;
    for (char character : value) {
        int width = maximumDigitWidth;
        if (character < '0' || character > '9') {
            if (!textWidth(font, std::string(1, character), width)) return {};
        }
        totalWidth += width;
    }
    return {totalWidth, maximumDigitWidth};
}

void drawNumericRun(AppState& app, SDL_Rect parent, int baseline,
                    const std::string& value, FontRole role, Color color,
                    TextAlign alignment = TextAlign::Left) {
    if (value.empty()) return;
    const FontChoice font = fontFor(app, role, value);
    if (!font.font) return;
    const NumericMeasure measure = measureNumeric(font.font, value);
    if (measure.width <= 0 || measure.width > parent.w) return;
    int x = parent.x;
    if (alignment == TextAlign::Center) x += (parent.w - measure.width) / 2;
    else if (alignment == TextAlign::Right) x += parent.w - measure.width;
    const int fontHeight = TTF_FontAscent(font.font) - TTF_FontDescent(font.font);
    int cursor = x;
    for (char character : value) {
        const std::string glyph(1, character);
        CachedText* cached = cachedText(app, glyph, font, color);
        if (!cached) return;
        int advance = measure.digitCellWidth;
        if (character < '0' || character > '9') {
            if (!textWidth(font.font, glyph, advance)) return;
        }
        const SDL_Rect cell{cursor, parent.y, advance, parent.h};
        const ui::FittedTextRect fitted = ui::fitTextRect(
            cell, cached->width, cached->height, ui::HorizontalAlignment::Center);
        SDL_Rect destination = fitted.rect;
        destination.y = baseline - TTF_FontAscent(font.font) +
            (fontHeight - destination.h) / 2;
        if (!ui::isTextRectContained(parent, destination) ||
            !ui::isTextRectContained(cell, destination)) {
            SDL_Log("NUMERIC TEXT RECTANGLE OUTSIDE PARENT");
            return;
        }
        if (SDL_RenderCopy(app.renderer, cached->texture, nullptr, &destination) != 0) {
            SDL_Log("NUMERIC TEXT RENDER FAILED: %s", SDL_GetError());
            return;
        }
        cursor += advance;
    }
}

int numericLineHeight(TTF_Font* font) {
    return TTF_FontAscent(font) - TTF_FontDescent(font);
}

int numericBaseline(const SDL_Rect& box, TTF_Font* font) {
    const int ascent = TTF_FontAscent(font);
    const int lineHeight = numericLineHeight(font);
    return box.y + (box.h - lineHeight) / 2 + ascent;
}

void drawBpm(AppState& app, SDL_Rect box, double value) {
    const std::string formatted = formatBpmText(value);
    const std::size_t dot = formatted.find('.');
    const std::string integer = formatted.substr(0, dot);
    const std::string decimal = dot == std::string::npos ? "" : formatted.substr(dot);
    constexpr std::array<std::pair<FontRole, FontRole>, 3> sizes{{
        {FontRole::BpmInteger, FontRole::BpmDecimal},
        {FontRole::BpmIntegerCompact, FontRole::BpmDecimalCompact},
        {FontRole::BpmIntegerSmall, FontRole::BpmDecimalSmall}
    }};
    FontRole integerRole = sizes.back().first;
    FontRole decimalRole = sizes.back().second;
    int runWidth = 0;
    int lineHeight = 0;
    for (const auto& size : sizes) {
        const FontChoice integerFont = fontFor(app, size.first, integer);
        const FontChoice decimalFont = fontFor(app, size.second, decimal);
        const NumericMeasure integerMeasure = measureNumeric(integerFont.font, integer);
        const NumericMeasure decimalMeasure = measureNumeric(decimalFont.font, decimal);
        const int candidateWidth = integerMeasure.width + 3 + decimalMeasure.width;
        const int candidateHeight = std::max(numericLineHeight(integerFont.font),
                                             numericLineHeight(decimalFont.font));
        if (candidateWidth <= box.w && candidateHeight <= box.h) {
            integerRole = size.first;
            decimalRole = size.second;
            runWidth = candidateWidth;
            lineHeight = candidateHeight;
            break;
        }
    }
    if (runWidth == 0) {
        const FontChoice integerFont = fontFor(app, integerRole, integer);
        const FontChoice decimalFont = fontFor(app, decimalRole, decimal);
        runWidth = measureNumeric(integerFont.font, integer).width + 3 +
                   measureNumeric(decimalFont.font, decimal).width;
        lineHeight = std::max(numericLineHeight(integerFont.font),
                              numericLineHeight(decimalFont.font));
    }
    const int x = box.x + (box.w - runWidth) / 2;
    const FontChoice integerFont = fontFor(app, integerRole, integer);
    const int baseline = box.y + (box.h - lineHeight) / 2 +
                         TTF_FontAscent(integerFont.font);
    const NumericMeasure integerMeasure = measureNumeric(integerFont.font, integer);
    drawNumericRun(app, SDL_Rect{x, box.y, integerMeasure.width, box.h},
                   baseline, integer, integerRole, gAccent);
    const FontChoice decimalFont = fontFor(app, decimalRole, decimal);
    drawNumericRun(app, SDL_Rect{x + integerMeasure.width + 3, box.y,
                                 measureNumeric(decimalFont.font, decimal).width, box.h},
                   baseline, decimal, decimalRole, gAccent);
}

void drawTextAtBaseline(AppState& app, SDL_Rect parent, int x, int baseline,
                        const std::string& value, FontRole role, Color color) {
    const FontChoice font = fontFor(app, role, value);
    if (!font.font) return;
    CachedText* cached = cachedText(app, value, font, color);
    if (!cached) return;
    int width = 0;
    if (!textWidth(font.font, value, width)) return;
    const int lineHeight = numericLineHeight(font.font);
    const int y = baseline - TTF_FontAscent(font.font) +
                  (lineHeight - cached->height) / 2;
    SDL_Rect destination{x, y, width, cached->height};
    if (!ui::isTextRectContained(parent, destination)) {
        SDL_Log("BASELINE TEXT RECTANGLE OUTSIDE PARENT");
        return;
    }
    if (SDL_RenderCopy(app.renderer, cached->texture, nullptr, &destination) != 0) {
        SDL_Log("BASELINE TEXT RENDER FAILED: %s", SDL_GetError());
    }
}

void drawTempo(AppState& app, SDL_Rect box, double tempoPercent) {
    char buffer[24]{};
    std::snprintf(buffer, sizeof(buffer), "%+.2f", tempoPercent);
    const std::string value(buffer);
    const FontChoice unitFont = fontFor(app, FontRole::Percent, "%");
    int unitWidth = 0;
    if (!textWidth(unitFont.font, "%", unitWidth)) return;
    FontRole role = FontRole::Tempo;
    FontChoice font = fontFor(app, role, value);
    NumericMeasure measure = measureNumeric(font.font, value);
    for (FontRole candidate : {FontRole::Tempo, FontRole::TempoCompact, FontRole::Button}) {
        const FontChoice candidateFont = fontFor(app, candidate, value);
        const NumericMeasure candidateMeasure = measureNumeric(candidateFont.font, value);
        const int lineHeight = std::max(numericLineHeight(candidateFont.font),
                                        numericLineHeight(unitFont.font));
        if (candidateMeasure.width + 5 + unitWidth <= box.w && lineHeight <= box.h) {
            role = candidate;
            font = candidateFont;
            measure = candidateMeasure;
            break;
        }
    }
    const int groupWidth = measure.width + 5 + unitWidth;
    const int x = box.x + (box.w - groupWidth) / 2;
    const int baseline = numericBaseline(box, font.font);
    const Color color = tempoPercent == 0.0 ? kStyle.text : gAccent;
    drawNumericRun(app, SDL_Rect{x, box.y, measure.width, box.h},
                   baseline, value, role, color);
    drawTextAtBaseline(app, box, x + measure.width + 5, baseline, "%",
                       FontRole::Percent, kStyle.label);
}

std::string formatTime(uint64_t frames) {
    const uint64_t seconds = frames / 48000;
    const uint64_t minutes = seconds / 60;
    const uint64_t remainder = seconds % 60;
    char value[24]{};
    std::snprintf(value, sizeof(value), "%02llu:%02llu",
                  static_cast<unsigned long long>(minutes),
                  static_cast<unsigned long long>(remainder));
    return value;
}

std::string formatMilliseconds(uint64_t frames) {
    char value[8]{};
    const unsigned milliseconds = static_cast<unsigned>((frames % 48000) / 48);
    std::snprintf(value, sizeof(value), ".%03u", milliseconds);
    return value;
}

void drawTimeDisplay(AppState& app, SDL_Rect box, bool showRemaining) {
    const uint64_t position = app.audio.position();
    const uint64_t duration = app.audio.frames();
    const uint64_t value = showRemaining && duration > position
        ? duration - position : (showRemaining ? 0 : position);
    const std::string time = formatTime(value);
    const std::string milliseconds = formatMilliseconds(value);
    const Color color = showRemaining ? kStyle.red : gAccent;
    const FontChoice milliFont = fontFor(app, FontRole::Milliseconds, milliseconds);
    const NumericMeasure milliMeasure = measureNumeric(milliFont.font, milliseconds);
    constexpr std::array<FontRole, 3> sizes{{
        FontRole::Time, FontRole::TimeCompact, FontRole::Track
    }};
    FontRole role = sizes.back();
    FontChoice timeFont = fontFor(app, role, time);
    NumericMeasure timeMeasure = measureNumeric(timeFont.font, time);
    for (FontRole candidate : sizes) {
        const FontChoice candidateFont = fontFor(app, candidate, time);
        const NumericMeasure candidateMeasure = measureNumeric(candidateFont.font, time);
        const int lineHeight = std::max(numericLineHeight(candidateFont.font),
                                        numericLineHeight(milliFont.font));
        if (candidateMeasure.width + 4 + milliMeasure.width <= box.w &&
            lineHeight <= box.h) {
            role = candidate;
            timeFont = candidateFont;
            timeMeasure = candidateMeasure;
            break;
        }
    }
    const int groupWidth = timeMeasure.width + 4 + milliMeasure.width;
    const int x = box.x + (box.w - groupWidth) / 2;
    const int baseline = numericBaseline(box, timeFont.font);
    drawNumericRun(app, SDL_Rect{x, box.y, timeMeasure.width, box.h},
                   baseline, time, role, color);
    drawNumericRun(app, SDL_Rect{x + timeMeasure.width + 4, box.y,
                                 milliMeasure.width, box.h},
                   baseline, milliseconds, FontRole::Milliseconds, color);
}

Color hotCueColor(int slot) {
    return kStyle.hotCueColors[static_cast<std::size_t>(slot)];
}

Color dimColor(Color color, float factor) {
    return {static_cast<Uint8>(color.r * factor),
            static_cast<Uint8>(color.g * factor),
            static_cast<Uint8>(color.b * factor), color.a};
}

void drawTopTriangle(SDL_Renderer* renderer, int centerX, int y, int width,
                     int height, Color color) {
    for (int row = 0; row < height; ++row) {
        const int rowWidth = std::max(1, width - row * width / height);
        fillRect(renderer, centerX - rowWidth / 2, y + row, rowWidth, 1, color);
    }
}

int frameToWaveX(uint64_t frame, uint64_t position, uint64_t duration,
                 int x, int width, bool overview, double windowFrames) {
    if (overview) {
        if (duration == 0) return x;
        return x + static_cast<int>(
            static_cast<double>(frame) / static_cast<double>(duration) * width);
    }
    const double leftFrame = static_cast<double>(position) - windowFrames / 2.0;
    return x + static_cast<int>(
        (static_cast<double>(frame) - leftFrame) / windowFrames * width);
}

float peakInRange(const std::vector<WavePoint>& points, std::size_t first,
                  std::size_t last, float WavePoint::*band) {
    if (points.empty()) return 0.0f;
    first = std::min(first, points.size() - 1);
    last = std::min(std::max(first, last), points.size() - 1);
    float peak = 0.0f;
    for (std::size_t i = first; i <= last; ++i) {
        peak = std::max(peak, points[i].*band);
    }
    return peak;
}

void drawWaveBand(SDL_Renderer* renderer, const std::vector<WavePoint>& points,
                  int x, int y, int width, int plotHeight, bool overview,
                  uint64_t position, uint64_t duration, double windowFrames,
                  float WavePoint::*band, Color baseColor) {
    if (points.empty()) return;
    const int centerY = y + plotHeight / 2;
    std::vector<SDL_Rect> columns;
    columns.reserve(static_cast<std::size_t>(width));
    const auto drawColumns = [&](Color color) {
        if (columns.empty()) return;
        setColor(renderer, color);
        if (SDL_RenderFillRects(renderer, columns.data(),
                                static_cast<int>(columns.size())) != 0) {
            SDL_Log("WAVEFORM RENDER FAILED: %s", SDL_GetError());
        }
        columns.clear();
    };
    bool previousPlayed = false;
    for (int column = 0; column < width; ++column) {
        double leftProgress = 0.0;
        double rightProgress = 1.0;
        if (overview) {
            leftProgress = static_cast<double>(column) / width;
            rightProgress = static_cast<double>(column + 1) / width;
        } else if (duration > 0) {
            const double leftFrame = static_cast<double>(position) -
                                     windowFrames / 2.0 +
                                     windowFrames * column / width;
            const double rightFrame = leftFrame + windowFrames / width;
            leftProgress = std::clamp(leftFrame / duration, 0.0, 1.0);
            rightProgress = std::clamp(rightFrame / duration, 0.0, 1.0);
        }
        const std::size_t first = static_cast<std::size_t>(
            leftProgress * static_cast<double>(points.size() - 1));
        const std::size_t last = static_cast<std::size_t>(
            rightProgress * static_cast<double>(points.size() - 1));
        const float amplitude = peakInRange(points, first, last, band);
        const int halfHeight = std::clamp(
            static_cast<int>(amplitude * (plotHeight - 4) * 0.5f),
            1, std::max(1, plotHeight / 2 - 2));
        const bool played = overview && duration > 0 &&
            static_cast<double>(column) / width <=
                static_cast<double>(position) / duration;
        if (column > 0 && played != previousPlayed) {
            drawColumns(overview && !previousPlayed
                ? dimColor(baseColor, 0.45f) : baseColor);
        }
        columns.push_back({x + column, centerY - halfHeight, 2, 2 * halfHeight + 1});
        previousPlayed = played;
    }
    drawColumns(overview && !previousPlayed ? dimColor(baseColor, 0.45f) : baseColor);
}

void drawDetailBand(SDL_Renderer* renderer, const std::vector<DetailPoint>& points,
                    int x, int y, int width, int plotHeight, uint64_t position,
                    double windowFrames, uint8_t DetailPoint::*band, Color color) {
    const int centerY = y + plotHeight / 2;
    const double framesPerPoint = 48000.0 / kDetailPointsPerSecond;
    const double windowLeft = static_cast<double>(position) - windowFrames / 2.0;
    std::vector<SDL_Rect> columns;
    columns.reserve(static_cast<std::size_t>(width));
    for (int column = 0; column < width; column += 2) {
        const double leftFrame = windowLeft + windowFrames * column / width;
        const double rightFrame = leftFrame + windowFrames * 2 / width;
        if (rightFrame < 0.0) continue;
        const std::size_t first = static_cast<std::size_t>(
            std::max(0.0, leftFrame) / framesPerPoint);
        if (first >= points.size()) break;
        const std::size_t last = std::clamp<std::size_t>(
            static_cast<std::size_t>(rightFrame / framesPerPoint), first,
            points.size() - 1);
        uint8_t peak = 0;
        for (std::size_t i = first; i <= last; ++i) peak = std::max(peak, points[i].*band);
        const int halfHeight = std::clamp(
            static_cast<int>(peak * (plotHeight - 4) * 0.5f / 255.0f),
            1, std::max(1, plotHeight / 2 - 2));
        columns.push_back({x + column, centerY - halfHeight, 1, 2 * halfHeight + 1});
    }
    if (columns.empty()) return;
    setColor(renderer, color);
    if (SDL_RenderFillRects(renderer, columns.data(),
                            static_cast<int>(columns.size())) != 0) {
        SDL_Log("WAVEFORM RENDER FAILED: %s", SDL_GetError());
    }
}

void drawWaveTags(AppState& app, int x, int y, int width, int height,
                  bool overview, uint64_t position, uint64_t duration,
                  double windowFrames) {
    SDL_Renderer* renderer = app.renderer;
    const int tagY = y + 2;
    for (std::size_t i = 0; i < app.hotCues.size(); ++i) {
        const int64_t cue = app.hotCues[i];
        if (cue < 0 || duration == 0) continue;
        const int cueX = frameToWaveX(static_cast<uint64_t>(cue), position,
                                      duration, x, width, overview, windowFrames);
        if (cueX < x || cueX >= x + width) continue;
        fillRect(renderer, cueX, y, 1, height, hotCueColor(static_cast<int>(i)));
        constexpr int tagWidth = 30;
        constexpr int tagHeight = 28;
        const int tabX = std::clamp(cueX - tagWidth / 2, x, x + width - tagWidth);
        fillRect(renderer, tabX, tagY, tagWidth, tagHeight, hotCueColor(static_cast<int>(i)));
        drawTextBox(app, SDL_Rect{tabX, tagY, tagWidth, tagHeight},
                    std::string(1, static_cast<char>('A' + i)),
                    kStyle.background, FontRole::Label, TextAlign::Center);
    }

    if (duration > 0) {
        const int cueX = frameToWaveX(app.cuePosition, position, duration,
                                      x, width, overview, windowFrames);
        if (cueX >= x && cueX < x + width) {
            line(renderer, cueX, y, cueX, y + height - 1, kStyle.red);
            drawTopTriangle(renderer, cueX, y, 11, 8, kStyle.red);
        }
    }

    if (app.audio.loopActive() && app.audio.loopOut() > app.audio.loopIn() &&
        duration > 0) {
        const int loopStart = frameToWaveX(app.audio.loopIn(), position,
                                           duration, x, width, overview, windowFrames);
        const int loopEnd = frameToWaveX(app.audio.loopOut(), position,
                                         duration, x, width, overview, windowFrames);
        const int left = std::clamp(std::min(loopStart, loopEnd), x, x + width);
        const int right = std::clamp(std::max(loopStart, loopEnd), x, x + width);
        if (right > left) {
            fillRect(renderer, left, y, right - left, height,
                     {kStyle.orange.r, kStyle.orange.g, kStyle.orange.b, 77});
            line(renderer, left, y, left, y + height - 1, kStyle.orange);
            line(renderer, right - 1, y, right - 1, y + height - 1, kStyle.orange);
        }
    }

    const int playX = overview && duration > 0
        ? frameToWaveX(position, position, duration, x, width, true, windowFrames)
        : x + width / 2;
    line(renderer, playX, y, playX, y + height - 1, gAccent);
    line(renderer, playX + 1, y, playX + 1, y + height - 1, gAccent);
    drawTopTriangle(renderer, playX, y, 12, 8, gAccent);
}

void drawBeatTicks(AppState& app, int x, int y, int width, int height,
                   uint64_t position, double windowFrames) {
    if (app.bpm <= 0.0 || !app.bpmModel.set) return;
    const double beatFrames = 48000.0 * 60.0 / app.bpm;
    const double phase = static_cast<double>(app.bpmModel.phase);
    const double leftFrame = static_cast<double>(position) - windowFrames / 2.0;
    const int64_t firstBeat = static_cast<int64_t>(std::floor((leftFrame - phase) / beatFrames));
    const int64_t lastBeat = static_cast<int64_t>(
        std::ceil((leftFrame + windowFrames - phase) / beatFrames));
    for (int64_t beat = firstBeat; beat <= lastBeat; ++beat) {
        const double frame = phase + beat * beatFrames;
        const int beatX = x + static_cast<int>(
            (frame - leftFrame) / windowFrames * width);
        if (beatX < x || beatX >= x + width) continue;
        const bool barStart = ((beat % 4) + 4) % 4 == 0;
        const int tickHeight = barStart ? 28 : 14;
        const Color color = barStart ? kStyle.text : kStyle.red;
        fillRect(app.renderer, beatX, y, 2, tickHeight, color);
        fillRect(app.renderer, beatX, y + height - tickHeight, 2, tickHeight, color);
        if (barStart && beat > 0 && beat % 32 == 0) {
            const std::string barNumber = std::to_string(beat / 4 + 1);
            drawTextBox(app, SDL_Rect{beatX - 16, y + tickHeight, 34, 20},
                        barNumber, kStyle.label, FontRole::Tab, TextAlign::Center);
        }
    }
}

void drawOverviewRuler(AppState& app, int x, int y, int width,
                       int height, uint64_t duration) {
    if (duration == 0) return;
    const uint64_t durationSeconds = std::min<uint64_t>(duration / 48000, 6ull * 3600);
    if (durationSeconds == 0) return;
    uint64_t tickStep = 30;
    while (durationSeconds / tickStep > 240) tickStep *= 2;
    const int rulerY = y + height - 20;
    line(app.renderer, x, rulerY, x + width - 1, rulerY, kStyle.hairline);
    for (uint64_t second = 0; second <= durationSeconds; second += tickStep) {
        const int tickX = x + static_cast<int>(
            static_cast<double>(second) / durationSeconds * width);
        const bool minuteMark = second % 60 == 0;
        const int tickHeight = minuteMark ? 10 : 5;
        line(app.renderer, tickX, rulerY, tickX, rulerY + tickHeight, kStyle.label);
        if (minuteMark) {
            const uint64_t remaining = durationSeconds > second
                ? durationSeconds - second : 0;
            const std::string label = "-" + formatTime(remaining * 48000).substr(0, 5);
            const SDL_Rect labelBox{std::max(x, tickX - 40), rulerY + 1, 80, 18};
            drawTextBox(app, labelBox, label, kStyle.label,
                        FontRole::Tab, TextAlign::Center);
        }
    }
}

void drawWaveform(AppState& app, int x, int y, int width, int height, bool overview) {
    const uint64_t position = app.audio.position();
    const uint64_t duration = app.audio.frames();
    const double beatFrames = app.bpm > 0.0 ? 48000.0 * 60.0 / app.bpm : 24000.0;
    const double windowFrames = beatFrames * 32.0;
    const int plotHeight = overview ? height - 20 : height;
    fillRect(app.renderer, x, y, width, height, kStyle.background);

    const bool detailReady = !overview && app.detailWaveform &&
                             !app.detailWaveform->empty();
    if (detailReady) {
        drawDetailBand(app.renderer, *app.detailWaveform, x, y, width, plotHeight,
                       position, windowFrames, &DetailPoint::low, gWaveLow);
        drawDetailBand(app.renderer, *app.detailWaveform, x, y, width, plotHeight,
                       position, windowFrames, &DetailPoint::mid, gWaveMid);
        drawDetailBand(app.renderer, *app.detailWaveform, x, y, width, plotHeight,
                       position, windowFrames, &DetailPoint::high, gWaveHigh);
    } else {
        drawWaveBand(app.renderer, app.waveform, x, y, width, plotHeight, overview,
                     position, duration, windowFrames, &WavePoint::low, gWaveLow);
        drawWaveBand(app.renderer, app.waveform, x, y, width, plotHeight, overview,
                     position, duration, windowFrames, &WavePoint::mid, gWaveMid);
        drawWaveBand(app.renderer, app.waveform, x, y, width, plotHeight, overview,
                     position, duration, windowFrames, &WavePoint::high, gWaveHigh);
    }
    line(app.renderer, x, y + plotHeight / 2, x + width - 1,
         y + plotHeight / 2, kStyle.waveformCenter);

    if (!overview) {
        drawBeatTicks(app, x, y, width, plotHeight, position, windowFrames);
    } else {
        drawOverviewRuler(app, x, y, width, height, duration);
    }
    if (duration > 0) {
        drawWaveTags(app, x, y, width, plotHeight, overview,
                     position, duration, windowFrames);
    }
}

int drawButtonBase(SDL_Renderer* renderer, int x, int y, int width, int height,
                   Color accent, bool active, bool pressed, bool filledActive = false) {
    const int faceY = y + (pressed ? kStyle.pressedOffset : 0);
    if (!pressed) {
        fillRect(renderer, x + kStyle.shadowOffset, faceY + kStyle.shadowOffset,
                 width, height, kStyle.buttonShadow);
    }
    Color top = pressed ? kStyle.buttonPressedTop : kStyle.buttonTop;
    Color bottom = pressed ? kStyle.buttonPressedBottom : kStyle.buttonBottom;
    if (filledActive && active) {
        top = accent;
        bottom = accent;
    }
    gradientRect(renderer, x, faceY, width, height, top, bottom);
    outlineRect(renderer, x, faceY, width, height,
                active ? accent : kStyle.buttonBorder);
    line(renderer, x + 2, faceY + 1, x + width - 3, faceY + 1,
         mix(kStyle.text, top, 0.55f));
    line(renderer, x + 2, faceY + height - 2, x + width - 3,
         faceY + height - 2, mix(kStyle.buttonShadow, bottom, 0.35f));
    return faceY;
}

void drawButton(AppState& app, int x, int y, int width, int height,
                IconKind icon, const std::string& label, Color accent,
                bool active, bool pressed, bool ledOn, bool filledActive = false,
                FontRole labelRole = FontRole::Button) {
    const int faceY = drawButtonBase(app.renderer, x, y, width, height,
                                     accent, active, pressed, filledActive);
    const bool hasIcon = icon != IconKind::Count;
    const int iconSize = hasIcon ? std::min(kStyle.iconSize, height - 28) : 0;
    const int iconGap = hasIcon ? 7 : 0;
    const FontChoice labelFont = fontFor(app, labelRole, label);
    int labelWidth = 0;
    if (!textWidth(labelFont.font, label, labelWidth)) return;
    const int groupWidth = iconSize + iconGap + labelWidth;
    const bool hotCue = labelRole == FontRole::HotCueButton;
    const int contentLeft = hotCue ? x + (width - groupWidth) / 2
                                   : x + std::max(8, (width - groupWidth - 16) / 2);
    const int labelX = contentLeft + iconSize + iconGap;
    if (hasIcon) {
        const int iconY = faceY + (height - iconSize) / 2;
        drawIcon(app.renderer, icon, contentLeft, iconY, iconSize,
                 active ? accent : kStyle.label);
    }
    const Color labelColor = filledActive && active
        ? kStyle.background
        : (hotCue && !active ? dimColor(kStyle.label, 0.55f)
                             : (active ? accent : kStyle.text));
    drawTextBox(app, SDL_Rect{labelX, faceY - (hotCue ? 5 : 0), labelWidth, height},
                label, labelColor, labelRole, TextAlign::Center);
    if (!hotCue) drawLed(app.renderer, x + width - 13, faceY + height / 2, accent, ledOn);
}

void drawBadge(AppState& app, SDL_Rect box, const std::string& label,
               Color accent, bool active, bool outlineOnly = false) {
    const Color offFace{18, 18, 18};
    const Color offBorder{58, 58, 58};
    const Color face = active && !outlineOnly ? accent : offFace;
    fillRect(app.renderer, box.x, box.y, box.w, box.h, face);
    outlineRect(app.renderer, box.x, box.y, box.w, box.h,
                active ? accent : offBorder);
    const Color text = outlineOnly || !active ? (active ? accent : kStyle.label)
                                               : kStyle.background;
    drawTextBox(app, SDL_Rect{box.x + 3, box.y, box.w - 6, box.h},
                label, text, FontRole::Button, TextAlign::Center);
}

void pumpInput(AppState& app) {
    if (app.inputPump) app.inputPump();
}

void drawDeck(AppState& app) {
    SDL_Renderer* renderer = app.renderer;
    setColor(renderer, kStyle.background);
    SDL_RenderClear(renderer);

    const std::string title = app.trackName.empty() ? "NO TRACK LOADED" : app.trackName;
    drawTextBox(app, SDL_Rect{kStyle.sideMargin, 0, 580, kStyle.titleHeight},
                title, kStyle.text, FontRole::Track, TextAlign::Left, true);
    const bool showRemaining = ((SDL_GetTicks() / 5000U) % 2U) == 0U;
    drawTextBox(app, SDL_Rect{600, 0, 136, kStyle.titleHeight},
                showRemaining ? "REMAIN" : "ELAPSED",
                showRemaining ? kStyle.red : gAccent,
                FontRole::Track, TextAlign::Center);
    drawTimeDisplay(app, SDL_Rect{738, 0, 270, kStyle.titleHeight},
                    showRemaining);
    line(renderer, 0, kStyle.titleHeight - 1, kWidth - 1,
         kStyle.titleHeight - 1, kStyle.hairline);

    const uint64_t position = app.audio.position();
    const uint64_t duration = app.audio.frames();
    const double effectiveRate = std::clamp(
        (1.0 + app.tempoPercent / 100.0) * (1.0 + app.bend), 0.01, 2.0);
    drawTextBox(app, SDL_Rect{24, 106, 470, 26}, "BPM",
                kStyle.text, FontRole::Label);
    drawBpm(app, SDL_Rect{24, 130, 400, 176},
            app.bpmModel.set ? app.bpm * effectiveRate : 0.0);
    line(renderer, 432, kStyle.bpmPanelY, 432,
         kStyle.bpmPanelY + kStyle.bpmPanelHeight - 1, kStyle.hairline);
    drawTextBox(app, SDL_Rect{448, 106, 540, 26}, "TEMPO",
                kStyle.text, FontRole::Label);
    drawTempo(app, SDL_Rect{448, 126, 540, 90}, app.tempoPercent);
    const std::string range = std::string("RANGE ") + kTempoRangeLabels[static_cast<std::size_t>(
        std::clamp(app.tempoRangeIndex, 0, static_cast<int>(kTempoRangeLabels.size()) - 1))];
    constexpr int kChipY = 222;
    constexpr int kChipHeight = 54;
    drawBadge(app, SDL_Rect{440, kChipY, 150, kChipHeight}, range,
              gAccent, true);
    drawBadge(app, SDL_Rect{596, kChipY, 104, kChipHeight},
              app.masterTempo ? "MT ON" : "MT OFF", gAccent, app.masterTempo);
    const bool quantizeOn = app.quantize && app.bpmModel.set;
    drawBadge(app, SDL_Rect{706, kChipY, 176, kChipHeight},
              quantizeOn ? "QUANTIZE ON" : "QUANTIZE OFF",
              gAccent, quantizeOn);
    const std::string hotCueName = app.hotCuePage == 0 ? "HOT CUE A-D" : "HOT CUE E-H";
    drawBadge(app, SDL_Rect{888, kChipY, 122, kChipHeight}, hotCueName,
              kStyle.red, true, true);
    if (app.keyShiftSemitones != 0) {
        drawBadge(app, SDL_Rect{440, kChipY + kChipHeight + 4, 150, 30},
                  "KEY " + std::string(app.keyShiftSemitones > 0 ? "+" : "") +
                      std::to_string(app.keyShiftSemitones) + " ST",
                  gAccent, true);
    }
    const bool loadFailureShown = !app.loadFailure.empty() &&
        static_cast<int32_t>(app.loadFailureUntilMs - SDL_GetTicks()) > 0;
    if (loadFailureShown) {
        drawTextBox(app, SDL_Rect{448, 282, 562, 24}, app.loadFailure,
                    kStyle.red, FontRole::Button);
    } else if (app.pendingLoadRequestId != 0) {
        const std::string pending = app.pendingTrackPath.stem().u8string();
        drawTextBox(app, SDL_Rect{448, 282, 562, 24},
                    "LOADING  " + (pending.empty() ? std::string("TRACK") : pending),
                    kStyle.label, FontRole::Button, TextAlign::Left, true);
    } else if (!app.error.empty()) {
        drawTextBox(app, SDL_Rect{448, 282, 562, 24}, app.error,
                    kStyle.red, FontRole::Micro);
    } else {
        drawTextBox(app, SDL_Rect{448, 282, 562, 24},
                    "BEAT JUMP " + std::to_string(1 << std::clamp(app.beatJumpIndex, 0, 5)),
                    kStyle.label, FontRole::Micro);
    }
    line(renderer, 0, kStyle.bpmPanelY + kStyle.bpmPanelHeight + 3,
         kWidth - 1, kStyle.bpmPanelY + kStyle.bpmPanelHeight + 3,
         kStyle.hairline);

    pumpInput(app);
    drawWaveform(app, 0, kStyle.detailWaveY, kWidth, kStyle.detailWaveHeight, false);
    pumpInput(app);
    line(renderer, 0, 530, kWidth - 1, 530, kStyle.hairline);
    drawWaveform(app, 0, kStyle.overviewY, kWidth, kStyle.overviewHeight, true);
    pumpInput(app);
    line(renderer, 0, 632, kWidth - 1, 632, kStyle.hairline);

    const bool loopActive = app.audio.loopActive();
    const bool loopInSet = app.loopStage != LoopStage::None;
    const bool playing = app.audio.playing();
    const uint64_t cueDistance = position > app.cuePosition
        ? position - app.cuePosition : app.cuePosition - position;
    const bool cueAtPoint = duration > 0 && cueDistance <= 480;
    const bool cueLedOn = app.cuePreview ||
        (cueAtPoint && ((SDL_GetTicks() / 450U) % 2U == 0U));
    const int buttonY = kStyle.controlsY;
    const int buttonHeight = kStyle.controlsHeight;
    int buttonX = 10;
    drawButton(app, buttonX, buttonY, 145, buttonHeight, IconKind::Count,
               "CUE", kStyle.red, cueAtPoint || app.cuePreview,
               app.cuePreview, cueLedOn, false, FontRole::Button);
    buttonX += 145 + kStyle.controlsGap;
    drawButton(app, buttonX, buttonY, 185, buttonHeight,
               playing ? IconKind::Pause : IconKind::Play,
               "PLAY", gAccent, playing, playing, playing,
               false, FontRole::Button);
    buttonX += 185 + kStyle.controlsGap;
    drawButton(app, buttonX, buttonY, 150, buttonHeight, IconKind::Loop,
               "LOOP", gAccent, loopActive, loopActive, loopInSet,
               false, FontRole::Button);
    buttonX += 150 + kStyle.controlsGap;
    for (int i = 0; i < 4; ++i) {
        const int slot = app.hotCuePage * 4 + i;
        const bool set = app.hotCues[static_cast<std::size_t>(slot)] >= 0;
        drawButton(app, buttonX, buttonY, 119, buttonHeight, IconKind::Count,
                   std::string(1, static_cast<char>('A' + slot)),
                   set ? hotCueColor(slot)
                       : dimColor(hotCueColor(slot), 0.22f),
                   set, false, set, set, FontRole::HotCueButton);
        buttonX += 119 + kStyle.controlsGap;
    }
    const uint64_t underruns = app.audio.underrunCount();
    if (underruns > 0) {
        drawIcon(renderer, IconKind::Alert, 930, 614, 20, kStyle.red);
        drawTextBox(app, SDL_Rect{800, 614, 124, 20},
                    "UNDERRUNS " + std::to_string(underruns),
                    kStyle.red, FontRole::Micro, TextAlign::Right);
    }
}

void drawControlLegend(AppState& app) {
    SDL_Renderer* renderer = app.renderer;
    if (app.functionDown || (!app.browsing && app.leftTriggerDown)) {
        const SDL_Rect legend{8, 740, 1008, 24};
        fillRect(renderer, legend.x, legend.y, legend.w, legend.h, kStyle.background);
        std::string text;
        if (app.functionDown && !app.leftTriggerDown) {
            const KeyBinding* tuner =
                findActionBinding(app.keyMap, InputAction::Tuner);
            const KeyBinding* settings =
                findActionBinding(app.keyMap, InputAction::Settings);
            const KeyBinding* browse =
                findActionBinding(app.keyMap, InputAction::Browse);
            text = "TUNER " + (tuner ? keyBindingLabel(*tuner) : "?") +
                   "   SETTINGS " +
                   (settings ? keyBindingLabel(*settings) : "?") +
                   "   BROWSER " + (browse ? keyBindingLabel(*browse) : "?");
        } else {
            const char first = app.hotCuePage == 0 ? 'A' : 'E';
            text = app.functionDown ? "FN+L2 DELETE: " : "L2 HOT CUE: ";
            text += "A=" + std::string(1, first) + "  B=" + std::string(1, first + 1) +
                    "  X=" + std::string(1, first + 2) + "  Y=" + std::string(1, first + 3);
        }
        drawTextBox(app, legend, text, kStyle.text, FontRole::Label, TextAlign::Center);
    }
}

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

void drawListFooter(AppState& app, const std::string& text) {
    const int y = kHeight - kBrowserTabHeight;
    fillRect(app.renderer, 0, y, kWidth, kBrowserTabHeight, kStyle.background);
    line(app.renderer, 0, y, kWidth - 1, y, kStyle.hairline);
    drawTextBox(app, SDL_Rect{16, y, 992, kBrowserTabHeight}, text,
                kStyle.label, FontRole::Label, TextAlign::Center, true);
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
    drawListFooter(app, "A OPEN   X NEW   SELECT FILES   B BACK   START CLOSE");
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
    drawListFooter(app, app.playlistMoveMode
        ? "MOVE MODE: UP/DOWN REORDER   Y DONE   B BACK"
        : "A LOAD   X REMOVE   Y MOVE   SELECT FILES   B PLAYLISTS");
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
    drawListFooter(app, "A ADD   B CANCEL");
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
        drawListFooter(app, app.keyMapListening
            ? "PRESS BUTTON / R-STICK / L2 / R2   FN+START CANCEL"
            : "A REMAP   Y RESET ONE   L1/R1 PAGE   B BACK");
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
        drawListFooter(app, "B BACK TO SETTINGS");
        return;
    }
    if (app.settingsPage == SettingsPage::About) {
        drawTextBox(app, SDL_Rect{64, 120, 896, 90}, "BrickDJP",
                    gAccent, FontRole::Time, TextAlign::Center);
        drawTextBox(app, SDL_Rect{64, 230, 896, 54}, "VERSION 0.1.0",
                    kStyle.text, FontRole::Button, TextAlign::Center);
        drawTextBox(app, SDL_Rect{64, 310, 896, 54},
                    "SINGLE-DECK DJ PLAYER FOR TRIMUI BRICK PRO",
                    kStyle.label, FontRole::Button, TextAlign::Center, true);
        drawTextBox(app, SDL_Rect{64, 390, 896, 54},
                    "WAV / AIFF / MP3 / FLAC / M4A / AAC",
                    kStyle.label, FontRole::Button, TextAlign::Center);
        drawTextBox(app, SDL_Rect{64, 470, 896, 54},
                    "PLAYLISTS: music/playlists/*.m3u8",
                    kStyle.label, FontRole::Button, TextAlign::Center, true);
        drawListFooter(app, "B BACK TO SETTINGS");
        return;
    }

    const std::array<std::string, 12> names{{
        "Playlists", "Club Sound Tuner", "Key Map", "Theme", "Tempo Range",
        "Quantize", "Master Tempo", "Controls / Help", "About",
        "Multi-Res Stretch", "DAC Keep Alive", "Quit",
    }};
    const std::array<std::string, 12> values{{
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
        app.dacKeepAlive == 0 ? "OFF" : app.dacKeepAlive == 1 ? "LOW" : "HIGH", "HOLD A",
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
        const Color nameColor = i == 11 ? kStyle.red :
            (selected ? kStyle.text : kStyle.label);
        drawTextBox(app, SDL_Rect{64, y, 560, 70}, names[i], nameColor,
                    FontRole::Track, TextAlign::Left, true);
        drawTextBox(app, SDL_Rect{640, y, 330, 70}, values[i],
                    selected ? gAccent : kStyle.label,
                    FontRole::Track, TextAlign::Right, true);
        line(app.renderer, 12, y + 74, 1000, y + 74, kStyle.hairline);
        if (i == 11 && app.quitHolding) {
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
    drawListFooter(app, "UP/DOWN SELECT   LEFT/RIGHT CHANGE   A OPEN   B BACK");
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

std::vector<fs::path> fontCandidates(const std::string& filename,
                                     bool includeOverride = false) {
    std::vector<fs::path> candidates;
    if (includeOverride) {
        if (const char* overridePath = std::getenv("BRICKDJP_FONT")) {
            if (*overridePath) candidates.emplace_back(overridePath);
        }
    }
    char* basePath = SDL_GetBasePath();
    if (basePath) {
        const fs::path executableDirectory(basePath);
        SDL_free(basePath);
        candidates.push_back(executableDirectory / "assets" / "fonts" / filename);
    }
    candidates.emplace_back(fs::current_path() / "assets" / "fonts" / filename);
    if (filename == "NotoSansJP-VF.ttf") {
        candidates.emplace_back("/userdata/roms/ports/BrickDJP/assets/fonts/NotoSansJP-VF.ttf");
        candidates.emplace_back("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc");
        candidates.emplace_back("/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc");
        candidates.emplace_back("/usr/share/fonts/truetype/fonts-japanese-gothic.ttf");
    }
    return candidates;
}

bool openFonts(AppState& app, std::string& error) {
    const auto findFont = [&error](const std::vector<fs::path>& candidates,
                                   const std::string& description,
                                   fs::path& result) {
        for (const fs::path& candidate : candidates) {
            std::error_code ec;
            if (fs::is_regular_file(candidate, ec)) {
                result = candidate;
                return true;
            }
        }
        error = description;
        return false;
    };
    fs::path lightPath;
    fs::path fallbackPath;
    if (!findFont(fontCandidates("BarlowCondensed-Light.ttf"),
                  "BARLOW CONDENSED LIGHT FONT NOT FOUND", lightPath) ||
        !findFont(fontCandidates("NotoSansJP-VF.ttf", true),
                  "JAPANESE FONT NOT FOUND (SET BRICKDJP_FONT)", fallbackPath)) {
        return false;
    }
    for (std::size_t i = 0; i < app.fonts.size(); ++i) {
        const int size = kStyle.fontSizes[i];
        const std::string lightUtf8 = lightPath.u8string();
        const std::string fallbackUtf8 = fallbackPath.u8string();
        app.fonts[i] = TTF_OpenFont(lightUtf8.c_str(), size);
        app.lightFonts[i] = TTF_OpenFont(lightUtf8.c_str(), size);
        app.fallbackFonts[i] = TTF_OpenFont(fallbackUtf8.c_str(), size);
        if (!app.fonts[i] || !app.lightFonts[i] || !app.fallbackFonts[i]) {
            error = std::string("FONT LOAD FAILED: ") + TTF_GetError();
            for (TTF_Font*& font : app.fonts) {
                if (font) TTF_CloseFont(font);
                font = nullptr;
            }
            for (TTF_Font*& font : app.lightFonts) {
                if (font) TTF_CloseFont(font);
                font = nullptr;
            }
            for (TTF_Font*& font : app.fallbackFonts) {
                if (font) TTF_CloseFont(font);
                font = nullptr;
            }
            return false;
        }
        TTF_SetFontHinting(app.fonts[i], TTF_HINTING_LIGHT);
        TTF_SetFontHinting(app.lightFonts[i], TTF_HINTING_LIGHT);
        TTF_SetFontHinting(app.fallbackFonts[i], TTF_HINTING_LIGHT);
        TTF_SetFontStyle(app.fallbackFonts[i], TTF_STYLE_BOLD);
    }
    return true;
}

} // namespace

bool initializeUi(AppState& app, std::string& error) {
    if (!openFonts(app, error)) return false;
    if (SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND) != 0) {
        error = std::string("RENDER BLEND MODE FAILED: ") + SDL_GetError();
        shutdownUi(app);
        return false;
    }
    if (!loadIconTextures(app.renderer, error)) {
        shutdownUi(app);
        return false;
    }
    gCacheRenderer = app.renderer;
    return true;
}

void shutdownUi(AppState& app) {
    for (auto& item : gTextCache) SDL_DestroyTexture(item.second.texture);
    gTextCache.clear();
    gCacheRenderer = nullptr;
    for (SDL_Texture*& texture : gIconTextures) {
        if (texture) SDL_DestroyTexture(texture);
        texture = nullptr;
    }
    for (TTF_Font*& font : app.fonts) {
        if (font) TTF_CloseFont(font);
        font = nullptr;
    }
    for (TTF_Font*& font : app.lightFonts) {
        if (font) TTF_CloseFont(font);
        font = nullptr;
    }
    for (TTF_Font*& font : app.fallbackFonts) {
        if (font) TTF_CloseFont(font);
        font = nullptr;
    }
}

void renderFrame(AppState& app, bool present) {
    if (gCacheRenderer != app.renderer) {
        for (auto& item : gTextCache) SDL_DestroyTexture(item.second.texture);
        gTextCache.clear();
        gCacheRenderer = app.renderer;
    }
    ++gFrameNumber;
    applyTheme(app.themeIndex);
    if (app.tunerOpen) drawTuner(app);
    else if (app.settingsOpen) drawSettings(app);
    else if (app.browsing) drawBrowser(app);
    else drawDeck(app);
    if (!app.browsing && !app.settingsOpen && !app.tunerOpen)
        drawControlLegend(app);
    if (static_cast<int32_t>(app.themeOverlayUntilMs - SDL_GetTicks()) > 0) {
        drawThemeOverlay(app);
    } else if (!app.browsing && !app.settingsOpen && !app.tunerOpen &&
               app.bpmClearHolding) {
        drawNoticeOverlay(app, "CLEAR BPM?  KEEP HOLDING 1 SEC", "CLEARING...");
    } else if (static_cast<int32_t>(app.setBpmHintUntilMs - SDL_GetTicks()) > 0) {
        drawNoticeOverlay(app, "BPM NOT SET - TAP TO SET", "SET BPM");
    }
    if (app.cueSaveFailed) {
        fillRect(app.renderer, 8, 710, 1008, 28, kStyle.background);
        drawTextBox(app, SDL_Rect{8, 710, 1008, 28},
                    "SAVE FAILED - SD CARD ERROR", kStyle.red,
                    FontRole::Label, TextAlign::Center);
    }
    if (present) SDL_RenderPresent(app.renderer);
}

} // namespace brickdjp
