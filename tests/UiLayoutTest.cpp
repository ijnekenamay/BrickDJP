#include "ui/TextLayout.h"

#include <array>
#include <iostream>

int main() {
    using brickdjp::ui::HorizontalAlignment;
    using brickdjp::ui::fitTextRect;
    using brickdjp::ui::isTextRectContained;

    constexpr std::array<SDL_Rect, 6> parents{{
        {0, 0, 1024, 768},
        {22, 8, 620, 84},
        {48, 120, 470, 170},
        {550, 210, 72, 34},
        {10, 642, 110, 116},
        {130, 140, 700, 92}
    }};
    constexpr std::array<SDL_Point, 6> textSizes{{
        {1920, 1080},
        {900, 44},
        {448, 172},
        {210, 40},
        {96, 32},
        {1800, 44}
    }};
    constexpr std::array<HorizontalAlignment, 3> alignments{{
        HorizontalAlignment::Left,
        HorizontalAlignment::Center,
        HorizontalAlignment::Right
    }};

    for (const SDL_Rect& parent : parents) {
        for (const SDL_Point& size : textSizes) {
            for (HorizontalAlignment alignment : alignments) {
                const auto fitted = fitTextRect(parent, size.x, size.y, alignment);
                if (!isTextRectContained(parent, fitted.rect) ||
                    fitted.rect.w <= 0 || fitted.rect.h <= 0 ||
                    fitted.scale <= 0.0f || fitted.scale > 1.0f) {
                    std::cerr << "Text rectangle escaped its parent bounds\n";
                    return 1;
                }
            }
        }
    }

    return 0;
}
