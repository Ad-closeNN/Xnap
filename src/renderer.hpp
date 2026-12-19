#pragma once

#include "models.hpp"

#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ttp {

struct LoadedCustomFont {
    std::wstring family_name;
    std::shared_ptr<void> lifetime_guard; // Destroyed after collection releases
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> collection;
};

bool load_font_collection_from_file(
    IDWriteFactory* dw_factory,
    const std::wstring& file_path,
    LoadedCustomFont& out
);

struct RenderedBitmap {
    Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
    UINT pixel_width = 0;
    UINT pixel_height = 0;
    int logical_width = 0;
    int logical_height = 0;
};

// Persistent COM/Direct2D/WIC scene cache: decodes compressed avatars & photos once
// so changing fonts, themes, padding, or toggles in the GUI does not re-decode images.
class RenderSession {
public:
    RenderSession();
    ~RenderSession();
    RenderSession(const RenderSession&) = delete;
    RenderSession& operator=(const RenderSession&) = delete;

    void prepare(const TweetData& tweet);
    void set_translation(const std::optional<TweetTranslation>& translation);
    void clear();
    bool has_tweet() const;

    RenderedBitmap render(const RenderOptions& options = RenderOptions{}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::pair<int, int> compute_frame_dimensions(
    double content_width,
    double content_height,
    int padding_px,
    double aspect_ratio
);

// Caller thread must have COM initialized (e.g. CoInitializeEx).
RenderedBitmap render_tweet_to_wic_bitmap(
    const TweetData& tweet,
    const RenderOptions& options = RenderOptions{}
);

enum class ImageFormat {
    Png,
    Jpeg,
    Bmp,
    Tiff,
    Webp,
};

bool is_image_format_supported(ImageFormat format);

std::vector<uint8_t> encode_wic_bitmap(IWICBitmap* bitmap, ImageFormat format);
void save_wic_bitmap_to_file(
    IWICBitmap* bitmap,
    const std::string& output_path_utf8,
    ImageFormat format = ImageFormat::Png
);

std::vector<uint8_t> encode_wic_bitmap_to_png(IWICBitmap* bitmap);
void save_wic_bitmap_to_png_file(IWICBitmap* bitmap, const std::string& output_path_utf8);

std::vector<uint8_t> render_tweet_to_png(
    const TweetData& tweet,
    const RenderOptions& options = RenderOptions{}
);

void render_tweet_to_png_file(
    const TweetData& tweet,
    const std::string& output_path_utf8,
    const RenderOptions& options = RenderOptions{}
);

} // namespace ttp
