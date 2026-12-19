#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ttp {

enum class Theme {
    Light,
    Dim,
    Dark,
};

enum class BackgroundKind {
    None,
    Solid,
    Gradient,
};

enum class BadgeType {
    None,
    Blue,
    Gold,
    Gray,
};

enum class SegmentKind {
    Text,
    Link,
    Mention,
    Hashtag,
    Cashtag,
};

struct ColorRgba {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

constexpr ColorRgba rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return ColorRgba{r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
}

struct BackgroundPreset {
    std::string id;
    std::string label;
    bool is_gradient = false;
    bool dark_tone = true;
    float angle_deg = 135.0f;
    ColorRgba start_color{};
    ColorRgba end_color{};
};

struct TextSegment {
    SegmentKind kind = SegmentKind::Text;
    std::string text;
};

struct TweetAuthor {
    std::string username = "x";
    std::string display_name = "X user";
    BadgeType badge = BadgeType::None;
    std::string avatar_url;
    std::vector<uint8_t> avatar_bytes;
};

struct TweetMedia {
    std::string id;
    std::string name;
    std::string source_url;
    std::vector<uint8_t> image_bytes;
    bool is_poster = false;
    int width = 0;
    int height = 0;
};

struct TweetMetrics {
    int64_t replies = 0;
    int64_t reposts = 0;
    int64_t quotes = 0;
    int64_t likes = 0;
    int64_t bookmarks = 0;
    int64_t views = 0;
};

struct TweetTranslation {
    std::string text;
    std::string source_lang;
    std::string target_lang;
    std::string provider;
};

struct QuotedTweet {
    std::string tweet_id;
    std::string tweet_url;
    std::string lang;
    TweetAuthor author;
    std::string text;
    std::string published_at_iso;
    std::optional<TweetTranslation> translation;
};

struct TweetData {
    std::string tweet_id = "post";
    std::string tweet_url;
    std::string text;
    std::string reply_text; // Text with leading @reply mentions stripped when parent chain is shown
    std::vector<std::string> reply_to_handles; // Extracted @handles this tweet replies to
    TweetAuthor author;
    std::string published_at_iso;
    std::string lang;
    TweetMetrics metrics;
    std::vector<TweetMedia> media;
    std::optional<QuotedTweet> quoted;
    std::optional<TweetTranslation> translation;
    std::vector<TweetData> parent_chain; // Ordered oldest ancestor -> direct parent
    int skipped_media_count = 0;
    int missing_image_count = 0;
};

struct RenderOptions {
    Theme theme = Theme::Light;
    BackgroundKind background = BackgroundKind::None;
    std::string solid_id = "graphite";
    std::string gradient_id = "violet";
    std::optional<ColorRgba> custom_solid_color;
    bool custom_dark_tone = true;
    int padding_px = 0; // none=0, small=32, medium=64, large=112
    bool padding_is_none = true;
    double aspect_ratio = 0.0; // <= 0 means auto
    int scale = 2;
    bool show_metrics = true;
    bool show_date = true;
    bool show_replies = true;
    bool show_author = true;
    bool chinese_ui = true;
    bool show_mark = false;
    std::string font_family; // Empty = embedded compressed HarmonyOS Sans SC; or installed family name / font file path
    std::string mark_prefix = "Made with ";
    std::string mark_text = "Xnap";
    bool use_utc = false;
};

inline const std::vector<BackgroundPreset>& solid_presets() {
    static const std::vector<BackgroundPreset> kSolids = {
        {"graphite", "Graphite", false, true, 0.0f, rgba(0x11, 0x11, 0x13), rgba(0x11, 0x11, 0x13)},
        {"paper", "Paper", false, false, 0.0f, rgba(0xf4, 0xf4, 0xf5), rgba(0xf4, 0xf4, 0xf5)},
        {"sky", "Sky", false, true, 0.0f, rgba(0x1d, 0x9b, 0xf0), rgba(0x1d, 0x9b, 0xf0)},
        {"plum", "Plum", false, true, 0.0f, rgba(0x2a, 0x12, 0x40), rgba(0x2a, 0x12, 0x40)},
    };
    return kSolids;
}

inline const std::vector<BackgroundPreset>& gradient_presets() {
    static const std::vector<BackgroundPreset> kGradients = {
        {"violet", "Violet", true, true, 135.0f, rgba(0x99, 0x29, 0xea), rgba(0xcc, 0x66, 0xda)},
        {"midnight", "Midnight", true, true, 135.0f, rgba(0x0f, 0x17, 0x2a), rgba(0x3b, 0x1d, 0x6e)},
        {"ocean", "Ocean", true, true, 135.0f, rgba(0x0e, 0xa5, 0xe9), rgba(0x63, 0x66, 0xf1)},
        {"sunset", "Sunset", true, true, 135.0f, rgba(0xf9, 0x73, 0x16), rgba(0xdb, 0x27, 0x77)},
        {"mist", "Mist", true, false, 135.0f, rgba(0xe0, 0xe7, 0xff), rgba(0xfc, 0xe7, 0xf3)},
    };
    return kGradients;
}

} // namespace ttp
