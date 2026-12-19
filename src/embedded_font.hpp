#pragma once

#include <cstddef>
#include <cstdint>

namespace ttp {

const uint8_t* embedded_font_bytes();
size_t embedded_font_size();
const wchar_t* embedded_font_display_name();

const uint8_t* embedded_emoji_font_bytes();
size_t embedded_emoji_font_size();

} // namespace ttp
