#include "embedded_font.hpp"

namespace ttp {

#if defined(__has_embed)
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wc++26-extensions"
#endif
static const uint8_t kEmbeddedHarmonySansTtf[] = {
#embed "../assets/HarmonyOS_Sans_SC_Regular.ttf"
};
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

const uint8_t* embedded_font_bytes() {
    return kEmbeddedHarmonySansTtf;
}

size_t embedded_font_size() {
    return sizeof(kEmbeddedHarmonySansTtf);
}
#else
#error "Compiler must support #embed for embedded_font.cpp"
#endif

const wchar_t* embedded_font_display_name() {
    return L"HarmonyOS (\x5185\x7F6E)";
}

} // namespace ttp
