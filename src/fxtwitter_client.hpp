#pragma once

#include "json.hpp"
#include "models.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ttp {

std::wstring utf8_to_utf16(const std::string& utf8);
std::string utf16_to_utf8(const std::wstring& utf16);

std::string normalize_tweet_url(const std::string& raw_input);
std::string clean_username(const std::string& raw_username, const std::string& fallback = "x");
BadgeType normalize_badge(bool verified, const std::string& verified_type);
std::string decode_tweet_text(const std::string& text, bool strip_trailing_tco);
std::vector<TextSegment> tokenize_tweet_text(const std::string& text);
std::string format_compact_number(int64_t value);
std::string format_compact_number_zh(int64_t value);
std::string format_grouped_int(int64_t value);
std::pair<std::string, std::string> format_timestamp(const std::string& iso_or_rfc, bool use_utc = false);
std::string format_timestamp_zh(const std::string& iso_or_rfc, bool use_utc = false);
std::string format_short_date(const std::string& iso_or_rfc, bool use_utc = false);
std::string format_short_date_zh(const std::string& iso_or_rfc, bool use_utc = false);
std::string slice_utf8_codepoints(const std::string& utf8, size_t start_cp, size_t end_cp = std::string::npos);
std::string compute_syndication_token(const std::string& tweet_id);
std::string rewrite_avatar_url(const std::string& url);
std::string rewrite_media_url(const std::string& url, bool prefer_large = true);
std::string default_output_filename(
    const std::string& username,
    const std::string& tweet_url,
    const std::string& tweet_id
);
bool should_fallback_to_fxtwitter(const TweetData& tweet);
std::string build_fxtwitter_status_url(
    const std::string& username,
    const std::string& tweet_url,
    const std::string& tweet_id,
    const std::string& translate_lang = ""
);
bool merge_fxtwitter_metrics(TweetMetrics& metrics, const JsonValue& fx_payload);

using FetchStatusCallback = std::function<void(const std::string& status_utf8)>;

std::string fetch_tweet_json_raw(
    const std::string& tweet_url_or_id,
    const std::string& translate_lang = ""
);
TweetData build_tweet_data(
    const JsonValue& payload,
    bool download_images = true,
    bool video_posters = true,
    bool prefer_large_media = true
);
TweetData fetch_tweet_data(
    const std::string& tweet_url_or_id,
    bool download_images = true,
    bool video_posters = true,
    bool prefer_large_media = true,
    bool include_reply_chain = true,
    const std::string& translate_lang = "",
    const FetchStatusCallback& status_cb = nullptr
);
std::optional<TweetTranslation> fetch_tweet_translation(
    const std::string& tweet_url_or_id,
    const std::string& translate_lang = "zh",
    bool strip_trailing_tco = false,
    const FetchStatusCallback& status_cb = nullptr
);

} // namespace ttp
