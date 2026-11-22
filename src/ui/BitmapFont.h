#pragma once

#include <cstdint>

namespace djplayer::ui {

// Classic 5x7 ASCII font used by the target framebuffer renderer.
// Column-major glyph data: 5 columns, bit 0 is the top row, bit 6 the bottom.
constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;
constexpr int kGlyphAdvance = 6;  // 1 column of spacing

// Returns the 5 column bytes for an ASCII character. Characters outside
// 0x20..0x7E return the glyph for '?'.
[[nodiscard]] const std::uint8_t* glyphColumns(char c) noexcept;

}  // namespace djplayer::ui
