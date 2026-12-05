#pragma once

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace brickdjp::ui {

enum class HorizontalAlignment {
    Left,
    Center,
    Right
};

struct FittedTextRect {
    SDL_Rect rect{};
    float scale = 1.0f;
};

inline FittedTextRect fitTextRect(const SDL_Rect& parent, int contentWidth,
                                  int contentHeight,
                                  HorizontalAlignment alignment) noexcept {
    if (parent.w <= 0 || parent.h <= 0 || contentWidth <= 0 || contentHeight <= 0) {
        return {};
    }

    const float scale = std::min(
        1.0f, std::min(static_cast<float>(parent.w) / contentWidth,
                       static_cast<float>(parent.h) / contentHeight));
    const int width = std::max(1, static_cast<int>(std::floor(contentWidth * scale)));
    const int height = std::max(1, static_cast<int>(std::floor(contentHeight * scale)));
    int x = parent.x;
    if (alignment == HorizontalAlignment::Center) x += (parent.w - width) / 2;
    else if (alignment == HorizontalAlignment::Right) x += parent.w - width;
    const int y = parent.y + (parent.h - height) / 2;
    return {{x, y, width, height}, scale};
}

inline bool isTextRectContained(const SDL_Rect& parent,
                                const SDL_Rect& text) noexcept {
    const int64_t parentRight = static_cast<int64_t>(parent.x) + parent.w;
    const int64_t parentBottom = static_cast<int64_t>(parent.y) + parent.h;
    const int64_t textRight = static_cast<int64_t>(text.x) + text.w;
    const int64_t textBottom = static_cast<int64_t>(text.y) + text.h;
    return parent.w >= 0 && parent.h >= 0 && text.w >= 0 && text.h >= 0 &&
           text.x >= parent.x && text.y >= parent.y &&
           textRight <= parentRight && textBottom <= parentBottom;
}

} // namespace brickdjp::ui
