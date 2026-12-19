#include "renderer.hpp"

#include "embedded_font.hpp"
#include "svg_path.hpp"
#include "fxtwitter_client.hpp"

#include <windows.h>
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace ttp {
namespace {

constexpr float kCardWidth = 744.0f;       // 46.5rem
constexpr float kCardPadH = 21.6f;         // 1.35rem
constexpr float kCardPadTop = 21.6f;       // 1.35rem
constexpr float kCardPadBottom = 14.4f;    // 0.9rem
constexpr float kCardRadius = 11.2f;       // 0.7rem
constexpr float kContentWidth = kCardWidth - kCardPadH * 2.0f; // 700.8px

constexpr float kAvatarSize = 65.6f;       // 4.1rem
constexpr float kHeaderGap = 15.2f;        // 0.95rem
constexpr float kAuthorPadTop = 1.92f;     // 0.12rem
constexpr float kIdentityGap = 5.76f;      // 0.36rem
constexpr float kAuthorRowGap = 2.56f;     // 0.16rem
constexpr float kBadgeSize = 25.0f;

constexpr float kBodyTopMargin = 16.0f;    // 1.0rem
constexpr float kBodyGap = 18.4f;          // 1.15rem

constexpr float kMediaRadius = 11.2f;      // 0.7rem
constexpr float kMediaGap = 2.4f;          // 0.15rem
constexpr float kPlayBtnSize = 56.0f;      // 3.5rem

constexpr float kQuoteRadius = 16.0f;      // 1rem
constexpr float kQuotePadV = 13.6f;        // 0.85rem
constexpr float kQuotePadH = 16.0f;        // 1rem
constexpr float kQuoteGap = 5.6f;          // 0.35rem
constexpr float kQuoteAvatarSize = 24.0f;  // 1.5rem
constexpr float kQuoteBadgeSize = 16.0f;

constexpr float kMarkGap = 12.0f;          // 0.75rem

const char* kBlueGrayBadgePath =
    "M20.396 11c-.018-.646-.215-1.275-.57-1.816-.354-.54-.852-.972-1.438-1.246."
    "223-.607.27-1.264.14-1.897-.131-.634-.437-1.218-.882-1.687-.47-.445-1.053-.75-"
    "1.687-.882-.633-.13-1.29-.083-1.897.14-.273-.587-.704-1.086-1.245-1.44S11.647 "
    "1.62 11 1.604c-.646.017-1.273.213-1.813.568s-.969.854-1.24 1.44c-.608-.223-"
    "1.267-.272-1.902-.14-.635.13-1.22.436-1.69.882-.445.47-.749 1.055-.878 1.688-"
    ".13.633-.08 1.29.144 1.896-.587.274-1.087.705-1.443 1.245-.356.54-.555 1.17-"
    ".574 1.817.02.647.218 1.276.574 1.817.356.54.856.972 1.443 1.245-.224.606-"
    ".274 1.263-.144 1.896.13.634.433 1.218.877 1.688.47.443 1.054.747 1.687.878."
    "633.132 1.29.084 1.897-.136.274.586.705 1.084 1.246 1.439.54.354 1.17.551 "
    "1.816.569.647-.016 1.276-.213 1.817-.567s.972-.854 1.245-1.44c.604.239 1.266.296 "
    "1.903.164.636-.132 1.22-.447 1.68-.907.46-.46.776-1.044.908-1.681s.075-1.299-"
    ".165-1.903c.586-.274 1.084-.705 1.439-1.246.354-.54.551-1.17.569-1.816z"
    "M9.662 14.85 6.233 11.422 7.526 10.12l2.072 2.072 4.4-4.794 1.347 1.246z";

const char* kGoldOuterPath =
    "M13.596 3.011 11 .5 8.404 3.011l-3.576-.506-.624 3.558-3.19 1.692L2.6 11l-1.586 "
    "3.245 3.19 1.692.624 3.558 3.576-.506L11 21.5l2.596-2.511 3.576.506.624-3.558 "
    "3.19-1.692L19.4 11l1.586-3.245-3.19-1.692-.624-3.558-3.576.506zM6 11.39l3.74 "
    "3.74 6.2-6.77L14.47 7l-4.8 5.23-2.26-2.26L6 11.39z";

const char* kGoldInnerPath =
    "M13.348 3.772 11 1.5 8.651 3.772l-3.235-.458-.565 3.219-2.886 1.531L3.4 "
    "11l-1.435 2.936 2.886 1.531.565 3.219 3.235-.458L11 20.5l2.348-2.272 "
    "3.236.458.564-3.219 2.887-1.531L18.6 11l1.435-2.936-2.887-1.531-.564-3.219-"
    "3.236.458zM6 11.39l3.74 3.74 6.2-6.77L14.47 7l-4.8 5.23-2.26-2.26L6 11.39z";

const char* kGoldCheckPath = "M6 11.39l3.74 3.74 6.197-6.767h.003V9.76l-6.2 6.77L6 12.79v-1.4z";
const char* kQuoteCheckPath = "M9.662 14.85 6.233 11.422 7.526 10.12l2.072 2.072 4.4-4.794 1.347 1.246z";
const char* kPlayPath = "M8 5.14v13.72L19 12z";

const char* kReplyIconPath =
    "M2.992 16.342a2 2 0 0 1 .094 1.167l-1.065 3.29a1 1 0 0 0 1.236 1.168l3.413-.998"
    "a2 2 0 0 1 1.099.092 10 10 0 1 0-4.777-4.719";
const char* kRepostIconPath =
    "m2 9 3-3 3 3M13 18H7a2 2 0 0 1-2-2V6m17 9-3 3-3-3M11 6h6a2 2 0 0 1 2 2v10";
const char* kLikeIconPath =
    "M2 9.5a5.5 5.5 0 0 1 9.591-3.676.56.56 0 0 0 .818 0A5.49 5.49 0 0 1 22 9.5"
    "c0 2.29-1.5 4-3 5.5l-5.492 5.313a2 2 0 0 1-3 .019L5 15c-1.5-1.5-3-3.2-3-5.5";
const char* kBookmarkIconPath = "m19 21-7-4-7 4V5a2 2 0 0 1 2-2h10a2 2 0 0 1 2 2v16z";
const char* kShareIconPath = "M12 2v13m4-9-4-4-4 4M4 12v8a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-8";
const char* kViewsIconPath = "M4 20V12M9.33 20V4M14.67 20V14M20 20V9";

D2D1_COLOR_F to_d2d(const ColorRgba& c) {
    return D2D1::ColorF(c.r, c.g, c.b, c.a);
}

struct ThemePalette {
    ColorRgba bg;
    ColorRgba border;
    bool has_border = false;
    ColorRgba text;
    ColorRgba muted;
    ColorRgba card_border;
    ColorRgba rule;
    ColorRgba action;
    ColorRgba soft_bg;
};

ThemePalette get_palette(Theme theme) {
    switch (theme) {
        case Theme::Dark:
            return {
                rgba(0x00, 0x00, 0x00),
                rgba(0x2f, 0x33, 0x36),
                true,
                rgba(0xe7, 0xe9, 0xea),
                rgba(0x71, 0x76, 0x7b),
                rgba(0x2f, 0x33, 0x36),
                rgba(0x2f, 0x33, 0x36),
                rgba(0x71, 0x76, 0x7b),
                rgba(0x15, 0x1a, 0x1f),
            };
        case Theme::Dim:
            return {
                rgba(0x15, 0x20, 0x2b),
                rgba(0x3c, 0x4a, 0x56),
                true,
                rgba(0xf7, 0xf9, 0xf9),
                rgba(0x8b, 0x98, 0xa5),
                rgba(0x38, 0x44, 0x4d),
                rgba(0x38, 0x44, 0x4d),
                rgba(0x8b, 0x98, 0xa5),
                rgba(0x1b, 0x2b, 0x38),
            };
        case Theme::Light:
        default:
            return {
                rgba(0xff, 0xff, 0xff),
                rgba(0x00, 0x00, 0x00, 0x00),
                false,
                rgba(0x0f, 0x14, 0x19),
                rgba(0x53, 0x64, 0x71),
                rgba(0xcf, 0xd9, 0xde),
                rgba(0xef, 0xf3, 0xf4),
                rgba(0x70, 0x81, 0x99),
                rgba(0xee, 0xf4, 0xfb),
            };
    }
}

struct ResolvedBackground {
    bool transparent = false;
    bool is_gradient = false;
    bool dark_tone = true;
    float angle_deg = 135.0f;
    ColorRgba start_color{};
    ColorRgba end_color{};
};

ResolvedBackground resolve_background(const RenderOptions& opts) {
    if (opts.custom_solid_color.has_value()) {
        return {false, false, opts.custom_dark_tone, 0.0f, *opts.custom_solid_color, *opts.custom_solid_color};
    }
    if (opts.background == BackgroundKind::None) {
        return {true, false, opts.theme != Theme::Light, 0.0f, {}, {}};
    }
    if (opts.background == BackgroundKind::Solid) {
        for (const auto& p : solid_presets()) {
            if (p.id == opts.solid_id) {
                return {false, false, p.dark_tone, 0.0f, p.start_color, p.end_color};
            }
        }
        const auto& fallback = solid_presets().front();
        return {false, false, fallback.dark_tone, 0.0f, fallback.start_color, fallback.end_color};
    }
    for (const auto& p : gradient_presets()) {
        if (p.id == opts.gradient_id) {
            return {false, true, p.dark_tone, p.angle_deg, p.start_color, p.end_color};
        }
    }
    const auto& fallback = gradient_presets().front();
    return {false, true, fallback.dark_tone, fallback.angle_deg, fallback.start_color, fallback.end_color};
}

struct DecodedImage {
    ComPtr<IWICBitmapSource> wic_source;
    UINT width = 0;
    UINT height = 0;
};

DecodedImage decode_image_from_bytes(IWICImagingFactory* wic, const std::vector<uint8_t>& bytes) {
    DecodedImage result;
    if (bytes.empty()) return result;

    ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(&stream))) return result;
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(reinterpret_cast<const BYTE*>(bytes.data())),
            static_cast<DWORD>(bytes.size())))) {
        return result;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder))) {
        return result;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return result;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(&converter))) return result;

    if (FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return result;
    }

    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) return result;

    // Materialize decoded PBGRA pixels once in RAM so subsequent renders never re-run decoders
    ComPtr<IWICBitmap> cached_bmp;
    if (SUCCEEDED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &cached_bmp)) && cached_bmp) {
        result.wic_source = cached_bmp;
    } else {
        result.wic_source = converter;
    }
    result.width = w;
    result.height = h;
    return result;
}

struct PreparedPostAssets {
    DecodedImage avatar;
    std::vector<DecodedImage> media;
    DecodedImage quote_avatar;
};

struct PreparedTweetAssets {
    PreparedPostAssets main;
    std::vector<PreparedPostAssets> parents;
};

PreparedPostAssets decode_post_assets(IWICImagingFactory* wic, const TweetData& post) {
    PreparedPostAssets out;
    out.avatar = decode_image_from_bytes(wic, post.author.avatar_bytes);
    for (size_t i = 0; i < post.media.size() && i < 4; ++i) {
        DecodedImage d = decode_image_from_bytes(wic, post.media[i].image_bytes);
        if (d.wic_source) out.media.push_back(std::move(d));
    }
    if (post.quoted.has_value()) {
        out.quote_avatar = decode_image_from_bytes(wic, post.quoted->author.avatar_bytes);
    }
    return out;
}

PreparedTweetAssets decode_tweet_assets(IWICImagingFactory* wic, const TweetData& tweet) {
    PreparedTweetAssets out;
    out.main = decode_post_assets(wic, tweet);
    out.parents.reserve(tweet.parent_chain.size());
    for (const auto& p : tweet.parent_chain) {
        out.parents.push_back(decode_post_assets(wic, p));
    }
    return out;
}

struct InMemoryLoaderGuard {
    std::shared_ptr<std::vector<uint8_t>> owned_bytes; // Destroyed AFTER dw5/loader unregister
    ComPtr<IDWriteFactory5> dw5;
    ComPtr<IDWriteInMemoryFontFileLoader> loader;
    ~InMemoryLoaderGuard() {
        if (dw5 && loader) {
            dw5->UnregisterFontFileLoader(loader.Get());
        }
    }
};

struct FontConfig {
    std::shared_ptr<void> mem_loader; // Destroyed last after collection releases
    std::vector<std::shared_ptr<void>> extra_loaders;
    ComPtr<IDWriteFontCollection> collection;
    ComPtr<IDWriteFontFallback> fallback;
    std::wstring family = L"Segoe UI";
    std::wstring locale = L"zh-CN";
};

std::string format_card_count(int64_t value, bool chinese_ui) {
    return chinese_ui ? format_compact_number_zh(value) : format_compact_number(value);
}

std::wstring pick_localized_font_name(IDWriteLocalizedStrings* names) {
    if (!names) return L"";
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"zh-cn", &idx, &exists)) || !exists) {
        if (FAILED(names->FindLocaleName(L"en-us", &idx, &exists)) || !exists) {
            idx = 0;
            exists = (names->GetCount() > 0);
        }
    }
    if (!exists) return L"";
    UINT32 len = 0;
    if (FAILED(names->GetStringLength(idx, &len)) || len == 0) return L"";
    std::wstring buf(len + 1, L'\0');
    if (FAILED(names->GetString(idx, buf.data(), len + 1))) return L"";
    buf.resize(len);
    return buf;
}

bool build_collection_from_font_file(
    IDWriteFactory5* dw5,
    IDWriteFontFile* font_file,
    std::wstring& out_family,
    ComPtr<IDWriteFontCollection1>& out_col
) {
    ComPtr<IDWriteFontSetBuilder1> builder;
    if (FAILED(dw5->CreateFontSetBuilder(&builder))) return false;
    if (FAILED(builder->AddFontFile(font_file))) return false;
    ComPtr<IDWriteFontSet> font_set;
    if (FAILED(builder->CreateFontSet(&font_set))) return false;
    ComPtr<IDWriteFontCollection1> custom_col;
    if (FAILED(dw5->CreateFontCollectionFromFontSet(font_set.Get(), &custom_col)) ||
        custom_col->GetFontFamilyCount() == 0) {
        return false;
    }
    ComPtr<IDWriteFontFamily1> fam;
    ComPtr<IDWriteLocalizedStrings> names;
    if (SUCCEEDED(custom_col->GetFontFamily(0, &fam)) && SUCCEEDED(fam->GetFamilyNames(&names))) {
        std::wstring resolved = pick_localized_font_name(names.Get());
        if (!resolved.empty()) out_family = resolved;
    }
    out_col = custom_col;
    return true;
}

bool load_font_from_memory_bytes(
    IDWriteFactory* dw,
    const uint8_t* data,
    size_t size,
    bool take_ownership_if_raw,
    LoadedCustomFont& out
) {
    if (!dw || !data || size == 0 || size > 64ull * 1024 * 1024) return false;
    ComPtr<IDWriteFactory5> dw5;
    if (FAILED(dw->QueryInterface(IID_PPV_ARGS(&dw5))) || !dw5) return false;

    const void* sfnt_ptr = data;
    UINT32 sfnt_size = static_cast<UINT32>(size);
    std::shared_ptr<std::vector<uint8_t>> owned_buf;

    DWRITE_CONTAINER_TYPE ctype = dw5->AnalyzeContainerType(data, sfnt_size);
    if (ctype == DWRITE_CONTAINER_TYPE_WOFF || ctype == DWRITE_CONTAINER_TYPE_WOFF2) {
        ComPtr<IDWriteFontFileStream> stream;
        if (FAILED(dw5->UnpackFontFile(ctype, data, sfnt_size, &stream)) || !stream) {
            return false;
        }
        UINT64 unpacked_size64 = 0;
        if (FAILED(stream->GetFileSize(&unpacked_size64)) || unpacked_size64 == 0 ||
            unpacked_size64 > 64ull * 1024 * 1024) {
            return false;
        }
        owned_buf = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(unpacked_size64));
        const void* frag_start = nullptr;
        void* frag_ctx = nullptr;
        if (FAILED(stream->ReadFileFragment(&frag_start, 0, unpacked_size64, &frag_ctx)) || !frag_start) {
            if (frag_ctx) stream->ReleaseFileFragment(frag_ctx);
            return false;
        }
        std::memcpy(owned_buf->data(), frag_start, owned_buf->size());
        stream->ReleaseFileFragment(frag_ctx);
        sfnt_ptr = owned_buf->data();
        sfnt_size = static_cast<UINT32>(owned_buf->size());
    } else if (take_ownership_if_raw) {
        owned_buf = std::make_shared<std::vector<uint8_t>>(data, data + size);
        sfnt_ptr = owned_buf->data();
        sfnt_size = static_cast<UINT32>(owned_buf->size());
    }

    auto guard = std::make_shared<InMemoryLoaderGuard>();
    guard->owned_bytes = std::move(owned_buf);
    guard->dw5 = dw5;
    if (FAILED(dw5->CreateInMemoryFontFileLoader(&guard->loader)) || !guard->loader ||
        FAILED(dw5->RegisterFontFileLoader(guard->loader.Get()))) {
        return false;
    }

    ComPtr<IDWriteFontFile> font_file;
    if (FAILED(guard->loader->CreateInMemoryFontFileReference(dw, sfnt_ptr, sfnt_size, nullptr, &font_file)) ||
        !font_file) {
        return false;
    }

    std::wstring fam;
    ComPtr<IDWriteFontCollection1> col;
    if (!build_collection_from_font_file(dw5.Get(), font_file.Get(), fam, col)) {
        return false;
    }

    out.family_name = fam;
    out.lifetime_guard = std::move(guard);
    out.collection = std::move(col);
    return true;
}

bool read_file_bytes_limited(const std::wstring& path, std::vector<uint8_t>& out_bytes, size_t max_bytes) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(hFile, &li) || li.QuadPart <= 0 || static_cast<uint64_t>(li.QuadPart) > max_bytes) {
        CloseHandle(hFile);
        return false;
    }
    out_bytes.resize(static_cast<size_t>(li.QuadPart));
    DWORD total_read = 0;
    while (total_read < out_bytes.size()) {
        DWORD chunk = 0;
        if (!ReadFile(hFile, out_bytes.data() + total_read,
                      static_cast<DWORD>(out_bytes.size() - total_read), &chunk, nullptr) || chunk == 0) {
            CloseHandle(hFile);
            return false;
        }
        total_read += chunk;
    }
    CloseHandle(hFile);
    return true;
}

bool has_woff_extension_or_magic(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = path.substr(dot);
        if (_wcsicmp(ext.c_str(), L".woff") == 0 || _wcsicmp(ext.c_str(), L".woff2") == 0) {
            return true;
        }
    }
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    uint8_t hdr[4]{};
    DWORD read_bytes = 0;
    BOOL ok = ReadFile(hFile, hdr, 4, &read_bytes, nullptr);
    CloseHandle(hFile);
    if (!ok || read_bytes < 4) return false;
    return (hdr[0] == 'w' && hdr[1] == 'O' && hdr[2] == 'F' && (hdr[3] == 'F' || hdr[3] == '2'));
}

std::string trim_ascii(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

void resolve_single_font(IDWriteFactory* dw, const std::string& token, const std::wstring& locale, FontConfig& cfg) {
    cfg.locale = locale;
    std::string raw = trim_ascii(token);

    if (raw.empty() || _stricmp(raw.c_str(), "builtin") == 0 ||
        _stricmp(raw.c_str(), "builtin:harmony") == 0 ||
        raw == "HarmonyOS (内置)") {
        if (embedded_font_bytes() && embedded_font_size() > 0) {
            LoadedCustomFont loaded;
            if (load_font_from_memory_bytes(dw, embedded_font_bytes(), embedded_font_size(), false, loaded)) {
                if (!loaded.family_name.empty()) cfg.family = loaded.family_name;
                cfg.collection = loaded.collection;
                cfg.mem_loader = std::move(loaded.lifetime_guard);
                return;
            }
        }
        cfg.family = L"Segoe UI";
        return;
    }

    std::wstring wfont = utf8_to_utf16(raw);
    DWORD attr = GetFileAttributesW(wfont.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        ComPtr<IDWriteFactory5> dw5;
        if (FAILED(dw->QueryInterface(IID_PPV_ARGS(&dw5)))) {
            throw std::runtime_error("当前系统不支持 IDWriteFactory5，无法加载自定义字体文件");
        }
        LoadedCustomFont loaded;
        if (!load_font_collection_from_file(dw, wfont, loaded)) {
            throw std::runtime_error("不支持或已损坏的字体文件：" + raw);
        }
        if (!loaded.family_name.empty()) cfg.family = loaded.family_name;
        cfg.collection = loaded.collection;
        cfg.mem_loader = std::move(loaded.lifetime_guard);
        return;
    }

    cfg.family = wfont;
}

FontConfig resolve_font_config(IDWriteFactory* dw, const RenderOptions& opts) {
    FontConfig cfg;
    cfg.locale = opts.chinese_ui ? L"zh-CN" : L"en-US";

    std::vector<std::string> tokens;
    std::string cur;
    for (char ch : opts.font_family) {
        if (ch == ',') {
            std::string t = trim_ascii(cur);
            if (!t.empty()) tokens.push_back(std::move(t));
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (std::string t = trim_ascii(cur); !t.empty()) {
        tokens.push_back(std::move(t));
    }

    if (tokens.empty()) {
        resolve_single_font(dw, "", cfg.locale, cfg);
    } else {
        resolve_single_font(dw, tokens[0], cfg.locale, cfg);
    }

    bool has_builtin_emoji = (embedded_emoji_font_bytes() != nullptr && embedded_emoji_font_size() > 0);
    if (tokens.size() > 1 || has_builtin_emoji) {
        ComPtr<IDWriteFactory2> dw2;
        ComPtr<IDWriteFontFallbackBuilder> fb_builder;
        if (SUCCEEDED(dw->QueryInterface(IID_PPV_ARGS(&dw2))) &&
            SUCCEEDED(dw2->CreateFontFallbackBuilder(&fb_builder))) {
            const DWRITE_UNICODE_RANGE all_range{0x00000000u, 0x0010FFFFu};
            for (size_t i = 1; i < tokens.size(); ++i) {
                FontConfig sub;
                resolve_single_font(dw, tokens[i], cfg.locale, sub);
                if (sub.mem_loader) cfg.extra_loaders.push_back(std::move(sub.mem_loader));
                const wchar_t* fam_ptr = sub.family.c_str();
                fb_builder->AddMapping(&all_range, 1, &fam_ptr, 1, sub.collection.Get(), nullptr, nullptr, 1.0f);
            }
            if (has_builtin_emoji) {
                LoadedCustomFont emoji_loaded;
                if (load_font_from_memory_bytes(
                        dw, embedded_emoji_font_bytes(), embedded_emoji_font_size(), false, emoji_loaded) &&
                    !emoji_loaded.family_name.empty()) {
                    if (emoji_loaded.lifetime_guard) {
                        cfg.extra_loaders.push_back(std::move(emoji_loaded.lifetime_guard));
                    }
                    const wchar_t* emoji_fam = emoji_loaded.family_name.c_str();
                    fb_builder->AddMapping(&all_range, 1, &emoji_fam, 1,
                                           emoji_loaded.collection.Get(), nullptr, nullptr, 1.0f);
                }
            }
            ComPtr<IDWriteFontFallback> sys_fb;
            if (SUCCEEDED(dw2->GetSystemFontFallback(&sys_fb)) && sys_fb) {
                fb_builder->AddMappings(sys_fb.Get());
            }
            fb_builder->CreateFontFallback(&cfg.fallback);
        }
    }
    return cfg;
}

ComPtr<IDWriteTextFormat> make_text_format(
    IDWriteFactory* dw,
    const FontConfig& fc,
    float size_px,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_WORD_WRAPPING wrap = DWRITE_WORD_WRAPPING_WRAP
) {
    ComPtr<IDWriteTextFormat> fmt;
    HRESULT hr = dw->CreateTextFormat(
        fc.family.c_str(),
        fc.collection.Get(),
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        size_px,
        fc.locale.c_str(),
        &fmt
    );
    if (FAILED(hr) && fc.collection) {
        // Fallback to system collection if localized lookup fails
        hr = dw->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, size_px, fc.locale.c_str(), &fmt);
    }
    if (FAILED(hr)) throw std::runtime_error("创建文本格式失败 (CreateTextFormat)");
    fmt->SetWordWrapping(wrap);
    if (fc.fallback) {
        ComPtr<IDWriteTextFormat1> fmt1;
        if (SUCCEEDED(fmt.As(&fmt1)) && fmt1) {
            fmt1->SetFontFallback(fc.fallback.Get());
        }
    }
    return fmt;
}

struct MeasuredLayout {
    ComPtr<IDWriteTextLayout> layout;
    float width = 0.0f;
    float height = 0.0f;
};

MeasuredLayout make_layout(
    IDWriteFactory* dw,
    const std::wstring& text,
    IDWriteTextFormat* fmt,
    float max_width,
    float max_height = 100000.0f
) {
    MeasuredLayout res;
    if (FAILED(dw->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt,
                                    max_width, max_height, &res.layout))) {
        throw std::runtime_error("创建文本布局失败 (CreateTextLayout)");
    }
    DWRITE_TEXT_METRICS tm{};
    if (SUCCEEDED(res.layout->GetMetrics(&tm))) {
        res.width = tm.widthIncludingTrailingWhitespace;
        res.height = tm.height;
    }
    return res;
}

struct RichTextResult {
    std::wstring wide_text;
    std::vector<DWRITE_TEXT_RANGE> entity_ranges;
};

RichTextResult build_rich_utf16(const std::string& utf8_text) {
    RichTextResult res;
    auto segs = tokenize_tweet_text(utf8_text);
    for (const auto& seg : segs) {
        std::wstring piece = utf8_to_utf16(seg.text);
        UINT32 start = static_cast<UINT32>(res.wide_text.size());
        res.wide_text += piece;
        UINT32 len = static_cast<UINT32>(res.wide_text.size()) - start;
        if (seg.kind != SegmentKind::Text && len > 0) {
            res.entity_ranges.push_back(DWRITE_TEXT_RANGE{start, len});
        }
    }
    return res;
}

void draw_bitmap_cover(
    ID2D1DeviceContext* dc,
    ID2D1Bitmap* bmp,
    UINT src_w,
    UINT src_h,
    const D2D1_RECT_F& dst
) {
    float dw = dst.right - dst.left;
    float dh = dst.bottom - dst.top;
    if (dw <= 0 || dh <= 0 || src_w == 0 || src_h == 0) return;
    float sw = static_cast<float>(src_w);
    float sh = static_cast<float>(src_h);
    float scale = std::max(dw / sw, dh / sh);
    float cw = dw / scale;
    float ch = dh / scale;
    float sx = (sw - cw) * 0.5f;
    float sy = (sh - ch) * 0.5f;
    D2D1_RECT_F src_rect = D2D1::RectF(sx, sy, sx + cw, sy + ch);
    dc->DrawBitmap(bmp, &dst, 1.0f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &src_rect);
}

void draw_badge_main(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* factory,
    BadgeType badge,
    float x,
    float y,
    float size
) {
    if (badge == BadgeType::None) return;
    D2D1_MATRIX_3X2_F old_tx;
    dc->GetTransform(&old_tx);
    float s = size / 22.0f;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(x, y) * old_tx);

    if (badge == BadgeType::Gold) {
        auto outer = parse_svg_path(factory, kGoldOuterPath, D2D1_FILL_MODE_ALTERNATE);
        auto inner = parse_svg_path(factory, kGoldInnerPath, D2D1_FILL_MODE_ALTERNATE);
        auto check = parse_svg_path(factory, kGoldCheckPath, D2D1_FILL_MODE_ALTERNATE);

        D2D1_GRADIENT_STOP stops1[] = {
            {0.0f, to_d2d(rgba(0xf4, 0xe7, 0x2a))},
            {0.539f, to_d2d(rgba(0xcd, 0x81, 0x05))},
            {0.68f, to_d2d(rgba(0xcb, 0x7b, 0x00))},
            {1.0f, to_d2d(rgba(0xf4, 0xe7, 0x2a))},
        };
        ComPtr<ID2D1GradientStopCollection> sc1;
        dc->CreateGradientStopCollection(stops1, 4, &sc1);
        ComPtr<ID2D1LinearGradientBrush> br1;
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({4.f, 1.5f}, {19.5f, 22.f}), sc1.Get(), &br1);

        D2D1_GRADIENT_STOP stops2[] = {
            {0.0f, to_d2d(rgba(0xf9, 0xe8, 0x7f))},
            {0.406f, to_d2d(rgba(0xe2, 0xb7, 0x19))},
            {0.989f, to_d2d(rgba(0xe2, 0xb7, 0x19))},
        };
        ComPtr<ID2D1GradientStopCollection> sc2;
        dc->CreateGradientStopCollection(stops2, 3, &sc2);
        ComPtr<ID2D1LinearGradientBrush> br2;
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({5.f, 2.5f}, {17.5f, 19.5f}), sc2.Get(), &br2);

        ComPtr<ID2D1SolidColorBrush> br_check;
        dc->CreateSolidColorBrush(to_d2d(rgba(0xd1, 0x88, 0x00)), &br_check);

        dc->FillGeometry(outer.Get(), br1.Get());
        dc->FillGeometry(inner.Get(), br2.Get());
        dc->FillGeometry(check.Get(), br_check.Get());
    } else {
        auto geom = parse_svg_path(factory, kBlueGrayBadgePath, D2D1_FILL_MODE_ALTERNATE);
        ColorRgba col = (badge == BadgeType::Blue)
            ? rgba(0x4a, 0x99, 0xea)
            : rgba(0x82, 0x9a, 0xab);
        ComPtr<ID2D1SolidColorBrush> br;
        dc->CreateSolidColorBrush(to_d2d(col), &br);
        dc->FillGeometry(geom.Get(), br.Get());
    }

    dc->SetTransform(old_tx);
}

void draw_badge_quote(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* factory,
    BadgeType badge,
    float x,
    float y,
    float size
) {
    if (badge == BadgeType::None) return;
    D2D1_MATRIX_3X2_F old_tx;
    dc->GetTransform(&old_tx);
    float s = size / 22.0f;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(x, y) * old_tx);

    ColorRgba col = rgba(0x1d, 0x9b, 0xf0);
    if (badge == BadgeType::Gold) col = rgba(0xe2, 0xb7, 0x19);
    else if (badge == BadgeType::Gray) col = rgba(0x82, 0x9a, 0xab);

    ComPtr<ID2D1SolidColorBrush> br_circle;
    ComPtr<ID2D1SolidColorBrush> br_white;
    dc->CreateSolidColorBrush(to_d2d(col), &br_circle);
    dc->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &br_white);
    dc->FillEllipse(D2D1::Ellipse({11.0f, 11.0f}, 10.0f, 10.0f), br_circle.Get());
    auto check = parse_svg_path(factory, kQuoteCheckPath, D2D1_FILL_MODE_WINDING);
    dc->FillGeometry(check.Get(), br_white.Get());
    dc->SetTransform(old_tx);
}

std::string lang_display_name(const std::string& raw_code, bool chinese_ui) {
    std::string code;
    for (char c : raw_code) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            code.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (code.empty() || code == "und" || code == "auto") return "";
    if (code == "en") return chinese_ui ? "\xE8\x8B\xB1\xE8\xAF\xAD" : "English";
    if (code == "ja" || code == "jp") return chinese_ui ? "\xE6\x97\xA5\xE8\xAF\xAD" : "Japanese";
    if (code == "ko" || code == "kr") return chinese_ui ? "\xE9\x9F\xA9\xE8\xAF\xAD" : "Korean";
    if (code == "zh" || code == "zh-cn") return chinese_ui ? "\xE4\xB8\xAD\xE6\x96\x87" : "Chinese";
    if (code == "zh-tw" || code == "zh-hant") return chinese_ui ? "\xE7\xB9\x81\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87" : "Traditional Chinese";
    if (code == "es") return chinese_ui ? "\xE8\xA5\xBF\xE7\x8F\xAD\xE7\x89\x99\xE8\xAF\xAD" : "Spanish";
    if (code == "fr") return chinese_ui ? "\xE6\xB3\x95\xE8\xAF\xAD" : "French";
    if (code == "de") return chinese_ui ? "\xE5\xBE\xB7\xE8\xAF\xAD" : "German";
    if (code == "ru") return chinese_ui ? "\xE4\xBF\x84\xE8\xAF\xAD" : "Russian";
    if (code == "pt") return chinese_ui ? "\xE8\x91\xA1\xE8\x90\x84\xE7\x89\x99\xE8\xAF\xAD" : "Portuguese";
    if (code == "it") return chinese_ui ? "\xE6\x84\x8F\xE5\xA4\xA7\xE5\x88\xA9\xE8\xAF\xAD" : "Italian";
    if (code == "ar") return chinese_ui ? "\xE9\x98\xBF\xE6\x8B\x89\xE4\xBC\xAF\xE8\xAF\xAD" : "Arabic";
    if (code == "th") return chinese_ui ? "\xE6\xB3\xB0\xE8\xAF\xAD" : "Thai";
    if (code == "vi") return chinese_ui ? "\xE8\xB6\x8A\xE5\x8D\x97\xE8\xAF\xAD" : "Vietnamese";
    if (code == "id" || code == "in") return chinese_ui ? "\xE5\x8D\xB0\xE5\xBA\xA6\xE5\xB0\xBC\xE8\xA5\xBF\xE4\xBA\x9A\xE8\xAF\xAD" : "Indonesian";
    if (code == "tr") return chinese_ui ? "\xE5\x9C\x9F\xE8\x80\xB3\xE5\x85\xB6\xE8\xAF\xAD" : "Turkish";
    if (code == "nl") return chinese_ui ? "\xE8\x8D\xB7\xE5\x85\xB0\xE8\xAF\xAD" : "Dutch";
    if (code == "pl") return chinese_ui ? "\xE6\xB3\xA2\xE5\x85\xB0\xE8\xAF\xAD" : "Polish";
    if (code == "uk") return chinese_ui ? "\xE4\xB9\x8C\xE5\x85\x8B\xE5\x85\xB0\xE8\xAF\xAD" : "Ukrainian";
    for (char& c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return code;
}

constexpr const char* kGrokIconPath =
    "M12.745 20.54l10.97-8.19c.539-.4 1.307-.244 1.564.38 1.349 3.288.746 7.241-1.938 9.955"
    "-2.683 2.714-6.417 3.31-9.83 1.954l-3.728 1.745c5.347 3.697 11.84 2.782 15.898-1.324 "
    "3.219-3.255 4.216-7.692 3.284-11.693l.008.009c-1.351-5.878.332-8.227 3.782-13.031L33 0"
    "l-4.54 4.59v-.014L12.743 20.544z"
    "m-2.263 1.987c-3.837-3.707-3.175-9.446.1-12.755 2.42-2.449 6.388-3.448 9.852-1.979"
    "l3.72-1.737c-.67-.49-1.53-1.017-2.515-1.387-4.455-1.854-9.789-.931-13.41 2.728"
    "-3.483 3.523-4.579 8.94-2.697 13.561 1.405 3.454-.899 5.898-3.22 8.364"
    "C1.49 30.2.666 31.074 0 32l10.478-9.466z";

void draw_grok_icon(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* factory,
    ID2D1SolidColorBrush* br,
    float x,
    float y,
    float size
) {
    if (!dc || !factory || !br) return;
    D2D1_MATRIX_3X2_F old_tx;
    dc->GetTransform(&old_tx);
    float s = size / 32.0f;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(x, y) * old_tx);
    auto geom = parse_svg_path(factory, kGrokIconPath, D2D1_FILL_MODE_WINDING);
    if (geom) dc->FillGeometry(geom.Get(), br);
    dc->SetTransform(old_tx);
}

void draw_avatar_circle(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* factory,
    IDWriteFactory* dw,
    const FontConfig& fc,
    ID2D1Bitmap* bmp,
    UINT bmp_w,
    UINT bmp_h,
    const std::string& display_name,
    float x,
    float y,
    float size,
    bool quote_style
) {
    ComPtr<ID2D1EllipseGeometry> clip;
    float r = size * 0.5f;
    factory->CreateEllipseGeometry(D2D1::Ellipse({x + r, y + r}, r, r), &clip);

    dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip.Get()), nullptr);

    if (bmp) {
        draw_bitmap_cover(dc, bmp, bmp_w, bmp_h, D2D1::RectF(x, y, x + size, y + size));
    } else if (quote_style) {
        ComPtr<ID2D1SolidColorBrush> bg, fg;
        dc->CreateSolidColorBrush(to_d2d(rgba(0x53, 0x64, 0x71)), &bg);
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &fg);
        dc->FillRectangle(D2D1::RectF(x, y, x + size, y + size), bg.Get());
        std::wstring initial = L"X";
        if (!display_name.empty()) {
            std::wstring w = utf8_to_utf16(display_name);
            if (!w.empty()) {
                initial = std::wstring(1, static_cast<wchar_t>(towupper(w[0])));
            }
        }
        auto fmt = make_text_format(dw, fc, size * 0.5f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        dc->DrawText(initial.c_str(), static_cast<UINT32>(initial.size()), fmt.Get(),
                     D2D1::RectF(x, y, x + size, y + size), fg.Get());
    } else {
        ComPtr<ID2D1SolidColorBrush> bg, fg;
        dc->CreateSolidColorBrush(to_d2d(rgba(0xc9, 0xd5, 0xdf)), &bg);
        dc->CreateSolidColorBrush(to_d2d(rgba(0x60, 0x71, 0x81)), &fg);
        dc->FillRectangle(D2D1::RectF(x, y, x + size, y + size), bg.Get());
        // Head (36% width, 40% height, top 21%)
        dc->FillEllipse(
            D2D1::Ellipse({x + r, y + size * (0.21f + 0.20f)}, size * 0.18f, size * 0.20f),
            fg.Get()
        );
        // Shoulders (76% width, 46% height, bottom -12%)
        float sh_bottom = y + size * 1.12f;
        float sh_top = sh_bottom - size * 0.46f;
        dc->FillEllipse(
            D2D1::Ellipse({x + r, (sh_top + sh_bottom) * 0.5f}, size * 0.38f, size * 0.28f),
            fg.Get()
        );
    }

    dc->PopLayer();
}

float measure_media_grid_height(const std::vector<DecodedImage>& media_decs, float grid_width) {
    size_t count = media_decs.size();
    if (count == 0) return 0.0f;
    float cell_w = (grid_width - kMediaGap) * 0.5f;
    float cell_h = cell_w * 10.0f / 16.0f;
    if (count == 1) {
        float w = static_cast<float>(media_decs[0].width);
        float h = static_cast<float>(media_decs[0].height);
        return grid_width * (h / w);
    }
    if (count == 2) return cell_h;
    return cell_h * 2.0f + kMediaGap;
}

void draw_media_grid(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* d2d_factory,
    const std::vector<DecodedImage>& media_decs,
    const std::vector<ComPtr<ID2D1Bitmap>>& media_bmps,
    const std::vector<TweetMedia>& media_meta,
    ID2D1SolidColorBrush* br_soft,
    ID2D1SolidColorBrush* br_line_border,
    ID2D1SolidColorBrush* br_blue,
    float x,
    float y,
    float grid_width,
    float total_h
) {
    size_t count = media_decs.size();
    if (count == 0) return;

    float cell_w = (grid_width - kMediaGap) * 0.5f;
    float cell_h = cell_w * 10.0f / 16.0f;

    D2D1_RECT_F media_rect = D2D1::RectF(x, y, x + grid_width, y + total_h);
    ComPtr<ID2D1RoundedRectangleGeometry> media_clip;
    d2d_factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(media_rect, kMediaRadius, kMediaRadius),
                                                &media_clip);
    dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), media_clip.Get()), nullptr);

    auto draw_cell = [&](size_t idx, const D2D1_RECT_F& cell_rect) {
        dc->FillRectangle(cell_rect, br_soft);
        if (idx < media_bmps.size() && media_bmps[idx]) {
            draw_bitmap_cover(dc, media_bmps[idx].Get(),
                              media_decs[idx].width, media_decs[idx].height, cell_rect);
        }
        if (idx < media_meta.size() && media_meta[idx].is_poster) {
            float cx = (cell_rect.left + cell_rect.right) * 0.5f;
            float cy = (cell_rect.top + cell_rect.bottom) * 0.5f;
            float pr = kPlayBtnSize * 0.5f;
            ComPtr<ID2D1SolidColorBrush> br_white;
            dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &br_white);
            dc->FillEllipse(D2D1::Ellipse({cx, cy}, pr, pr), br_blue);
            dc->DrawEllipse(D2D1::Ellipse({cx, cy}, pr, pr), br_white.Get(), 3.0f);

            D2D1_MATRIX_3X2_F old_tx;
            dc->GetTransform(&old_tx);
            float ps = 28.0f / 24.0f;
            dc->SetTransform(D2D1::Matrix3x2F::Scale(ps, ps) *
                             D2D1::Matrix3x2F::Translation(cx - 14.0f, cy - 14.0f) * old_tx);
            auto play_geom = parse_svg_path(d2d_factory, kPlayPath, D2D1_FILL_MODE_WINDING);
            dc->FillGeometry(play_geom.Get(), br_white.Get());
            dc->SetTransform(old_tx);
        }
    };

    if (count == 1) {
        draw_cell(0, media_rect);
    } else if (count == 2) {
        draw_cell(0, D2D1::RectF(x, y, x + cell_w, y + cell_h));
        draw_cell(1, D2D1::RectF(x + cell_w + kMediaGap, y, x + grid_width, y + cell_h));
    } else if (count == 3) {
        draw_cell(0, D2D1::RectF(x, y, x + cell_w, y + total_h));
        draw_cell(1, D2D1::RectF(x + cell_w + kMediaGap, y, x + grid_width, y + cell_h));
        draw_cell(2, D2D1::RectF(x + cell_w + kMediaGap, y + cell_h + kMediaGap, x + grid_width, y + total_h));
    } else {
        for (size_t i = 0; i < 4; ++i) {
            float col = static_cast<float>(i % 2);
            float row = static_cast<float>(i / 2);
            float cx = x + col * (cell_w + kMediaGap);
            float cy = y + row * (cell_h + kMediaGap);
            draw_cell(i, D2D1::RectF(cx, cy, cx + cell_w, cy + cell_h));
        }
    }

    dc->PopLayer();
    dc->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(media_rect.left + 0.5f, media_rect.top + 0.5f,
                                      media_rect.right - 0.5f, media_rect.bottom - 0.5f),
                          kMediaRadius, kMediaRadius),
        br_line_border, 1.0f
    );
}

struct MeasuredTranslationAttr {
    bool present = false;
    bool is_google = false;
    float icon_size = 20.0f;
    float icon_gap = 5.0f;
    float height = 0.0f;
    std::wstring wide_text;
    MeasuredLayout layout;
};

MeasuredTranslationAttr measure_translation_attr(
    IDWriteFactory* dw_factory,
    IDWriteTextFormat* fmt,
    const std::optional<TweetTranslation>& translation,
    float max_width,
    float icon_size,
    float icon_gap,
    const RenderOptions& options
) {
    MeasuredTranslationAttr out;
    if (!translation.has_value() || translation->text.empty() || !dw_factory || !fmt) return out;
    out.present = true;
    out.icon_size = icon_size;
    out.icon_gap = icon_gap;

    const auto& tr = *translation;
    std::string prov;
    for (char c : tr.provider) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            prov.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    out.is_google = (prov == "google");
    std::string src_name = lang_display_name(tr.source_lang, options.chinese_ui);
    std::string hdr;
    if (out.is_google) {
        if (options.chinese_ui) {
            hdr = src_name.empty()
                ? "\xE7\x94\xB1 Google \xE7\xBF\xBB\xE8\xAF\x91"
                : ("\xE7\x94\xB1 Google \xE7\xBF\xBB\xE8\xAF\x91\xE8\x87\xAA " + src_name);
        } else {
            hdr = src_name.empty()
                ? "Translated by Google"
                : ("Translated from " + src_name + " by Google");
        }
    } else {
        if (options.chinese_ui) {
            hdr = src_name.empty()
                ? "\xE7\x94\xB1 Grok \xE7\xBF\xBB\xE8\xAF\x91"
                : ("\xE7\xBF\xBB\xE8\xAF\x91\xE8\x87\xAA " + src_name);
        } else {
            hdr = src_name.empty()
                ? "Translated by Grok"
                : ("Translated from " + src_name + " by Grok");
        }
    }
    out.wide_text = utf8_to_utf16(hdr);
    float attr_max_w = out.is_google ? max_width : std::max(40.0f, max_width - icon_size - icon_gap);
    out.layout = make_layout(dw_factory, out.wide_text, fmt, attr_max_w);
    out.height = std::max(out.layout.height, out.is_google ? 0.0f : icon_size);
    return out;
}

void draw_translation_attr(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* d2d_factory,
    const MeasuredTranslationAttr& attr,
    ID2D1SolidColorBrush* br_muted,
    ID2D1SolidColorBrush* br_blue,
    float x,
    float y
) {
    if (!attr.present || !attr.layout.layout || !dc) return;
    if (attr.is_google) {
        size_t g_pos = attr.wide_text.find(L"Google");
        if (g_pos != std::wstring::npos) {
            ComPtr<ID2D1SolidColorBrush> br_gb, br_gr, br_gy, br_gg;
            dc->CreateSolidColorBrush(to_d2d(rgba(0x42, 0x85, 0xF4)), &br_gb);
            dc->CreateSolidColorBrush(to_d2d(rgba(0xEA, 0x43, 0x35)), &br_gr);
            dc->CreateSolidColorBrush(to_d2d(rgba(0xFB, 0xBC, 0x05)), &br_gy);
            dc->CreateSolidColorBrush(to_d2d(rgba(0x34, 0xA8, 0x53)), &br_gg);
            attr.layout.layout->SetDrawingEffect(br_gb.Get(), {static_cast<UINT32>(g_pos + 0), 1});
            attr.layout.layout->SetDrawingEffect(br_gr.Get(), {static_cast<UINT32>(g_pos + 1), 1});
            attr.layout.layout->SetDrawingEffect(br_gy.Get(), {static_cast<UINT32>(g_pos + 2), 1});
            attr.layout.layout->SetDrawingEffect(br_gb.Get(), {static_cast<UINT32>(g_pos + 3), 1});
            attr.layout.layout->SetDrawingEffect(br_gg.Get(), {static_cast<UINT32>(g_pos + 4), 1});
            attr.layout.layout->SetDrawingEffect(br_gr.Get(), {static_cast<UINT32>(g_pos + 5), 1});
            attr.layout.layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, {static_cast<UINT32>(g_pos), 6});
        }
        dc->DrawTextLayout({x, y + (attr.height - attr.layout.height) * 0.5f},
                           attr.layout.layout.Get(), br_blue,
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    } else {
        draw_grok_icon(dc, d2d_factory, br_muted,
                       x, y + (attr.height - attr.icon_size) * 0.5f, attr.icon_size);
        dc->DrawTextLayout({x + attr.icon_size + attr.icon_gap,
                            y + (attr.height - attr.layout.height) * 0.5f},
                           attr.layout.layout.Get(), br_muted,
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
}

struct MeasuredQuote {
    bool present = false;
    float total_h = 0.0f;
    float byline_h = kQuoteAvatarSize;
    MeasuredLayout lay_name;
    MeasuredLayout lay_handle;
    MeasuredTranslationAttr trans_attr;
    MeasuredLayout lay_text;
    DecodedImage avatar_dec;
};

MeasuredQuote measure_quote_block(
    IDWriteFactory* dw_factory,
    const FontConfig& fc,
    const std::optional<QuotedTweet>& quoted,
    const DecodedImage& predecoded_avatar,
    float box_width,
    const RenderOptions& options
) {
    MeasuredQuote mq;
    if (!quoted.has_value()) return mq;
    mq.present = true;
    const auto& q = *quoted;
    mq.avatar_dec = predecoded_avatar;

    float q_inner_w = box_width - kQuotePadH * 2.0f;
    auto fmt_qname = make_text_format(dw_factory, fc, 16.8f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
    auto fmt_qhandle = make_text_format(dw_factory, fc, 16.8f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_WORD_WRAPPING_NO_WRAP);
    auto fmt_qtext = make_text_format(dw_factory, fc, 17.92f, DWRITE_FONT_WEIGHT_NORMAL);

    float qbadge_res = (q.author.badge != BadgeType::None) ? (kQuoteBadgeSize + 5.6f) : 0.0f;
    mq.lay_name = make_layout(dw_factory, utf8_to_utf16(q.author.display_name), fmt_qname.Get(), q_inner_w * 0.55f);

    std::string q_meta = "@" + q.author.username;
    if (options.show_date && !q.published_at_iso.empty()) {
        std::string qsd = options.chinese_ui
            ? format_short_date_zh(q.published_at_iso, options.use_utc)
            : format_short_date(q.published_at_iso, options.use_utc);
        if (!qsd.empty()) q_meta += " · " + qsd;
    }
    float q_meta_avail = std::max(40.0f, q_inner_w - kQuoteAvatarSize - 5.6f - mq.lay_name.width - 5.6f - qbadge_res);
    mq.lay_handle = make_layout(dw_factory, utf8_to_utf16(q_meta), fmt_qhandle.Get(), q_meta_avail);
    if (mq.lay_handle.layout) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        dw_factory->CreateEllipsisTrimmingSign(fmt_qhandle.Get(), &ellipsis);
        mq.lay_handle.layout->SetTrimming(&trim, ellipsis.Get());
    }
    mq.byline_h = std::max({kQuoteAvatarSize, mq.lay_name.height, mq.lay_handle.height});

    mq.trans_attr = measure_translation_attr(dw_factory, fmt_qhandle.Get(), q.translation, q_inner_w, 18.0f, 4.5f, options);
    float q_body_h = 0.0f;
    if (mq.trans_attr.present) {
        q_body_h += kQuoteGap + mq.trans_attr.height;
    }
    const std::string& q_body_txt = (q.translation.has_value() && !q.translation->text.empty())
        ? q.translation->text
        : q.text;
    if (!q_body_txt.empty()) {
        mq.lay_text = make_layout(dw_factory, utf8_to_utf16(q_body_txt), fmt_qtext.Get(), q_inner_w);
        q_body_h += (mq.trans_attr.present ? 4.0f : kQuoteGap) + mq.lay_text.height;
    }
    mq.total_h = kQuotePadV * 2.0f + mq.byline_h + q_body_h;
    return mq;
}

void draw_quote_block(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* d2d_factory,
    IDWriteFactory* dw_factory,
    const FontConfig& fc,
    const QuotedTweet& q,
    const MeasuredQuote& mq,
    ID2D1Bitmap* quote_avatar_bmp,
    ID2D1SolidColorBrush* br_line_border,
    ID2D1SolidColorBrush* br_text,
    ID2D1SolidColorBrush* br_muted,
    ID2D1SolidColorBrush* br_blue,
    float x,
    float y,
    float box_width
) {
    D2D1_ROUNDED_RECT q_rr = D2D1::RoundedRect(
        D2D1::RectF(x + 0.5f, y + 0.5f, x + box_width - 0.5f, y + mq.total_h - 0.5f),
        kQuoteRadius, kQuoteRadius
    );
    dc->DrawRoundedRectangle(q_rr, br_line_border, 1.0f);

    float qx = x + kQuotePadH;
    float qy = y + kQuotePadV;
    draw_avatar_circle(dc, d2d_factory, dw_factory, fc,
                       quote_avatar_bmp, mq.avatar_dec.width, mq.avatar_dec.height,
                       q.author.display_name, qx, qy + (mq.byline_h - kQuoteAvatarSize) * 0.5f,
                       kQuoteAvatarSize, true);

    float q_cursor_x = qx + kQuoteAvatarSize + 5.6f;
    dc->DrawTextLayout({q_cursor_x, qy + (mq.byline_h - mq.lay_name.height) * 0.5f},
                       mq.lay_name.layout.Get(), br_text,
                       D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    q_cursor_x += mq.lay_name.width + 5.6f;

    if (q.author.badge != BadgeType::None) {
        draw_badge_quote(dc, d2d_factory, q.author.badge,
                         q_cursor_x, qy + (mq.byline_h - kQuoteBadgeSize) * 0.5f, kQuoteBadgeSize);
        q_cursor_x += kQuoteBadgeSize + 5.6f;
    }
    dc->DrawTextLayout({q_cursor_x, qy + (mq.byline_h - mq.lay_handle.height) * 0.5f},
                       mq.lay_handle.layout.Get(), br_muted,
                       D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);

    float q_cur_y = qy + mq.byline_h;
    if (mq.trans_attr.present) {
        q_cur_y += kQuoteGap;
        draw_translation_attr(dc, d2d_factory, mq.trans_attr, br_muted, br_blue, qx, q_cur_y);
        q_cur_y += mq.trans_attr.height;
    }
    if (mq.lay_text.layout) {
        q_cur_y += (mq.trans_attr.present ? 4.0f : kQuoteGap);
        dc->DrawTextLayout({qx, q_cur_y},
                           mq.lay_text.layout.Get(), br_text,
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
}

struct MeasuredParentPost {
    const TweetData* src = nullptr;
    const DecodedImage* avatar_dec = nullptr;
    const std::vector<DecodedImage>* media_decs = nullptr;
    MeasuredQuote quote;
    MeasuredLayout lay_name;
    MeasuredLayout lay_meta;
    MeasuredTranslationAttr trans_attr;
    MeasuredLayout lay_body;
    RichTextResult body_rich;
    bool has_body = false;
    float media_h = 0.0f;
    float byline_h = 0.0f;
    float right_col_h = 0.0f;
    float block_h = 0.0f;
};

void ensure_render_factories(
    ComPtr<ID2D1Factory1>& d2d_factory,
    ComPtr<IDWriteFactory>& dw_factory,
    ComPtr<IWICImagingFactory>& wic_factory
) {
    if (!d2d_factory) {
        D2D1_FACTORY_OPTIONS fopts{D2D1_DEBUG_LEVEL_NONE};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                     &fopts, &d2d_factory))) {
            throw std::runtime_error("初始化 Direct2D 工厂失败 (D2D1CreateFactory)");
        }
    }
    if (!dw_factory) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(dw_factory.GetAddressOf())))) {
            throw std::runtime_error("初始化 DirectWrite 工厂失败 (DWriteCreateFactory)");
        }
    }
    if (!wic_factory) {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&wic_factory)))) {
            throw std::runtime_error("初始化 WIC 图像工厂失败 (CoCreateInstance)");
        }
    }
}

RenderedBitmap render_prepared(
    ID2D1Factory1* d2d_factory,
    IDWriteFactory* dw_factory,
    IWICImagingFactory* wic_factory,
    const TweetData& tweet,
    const PreparedTweetAssets& assets,
    const FontConfig& fc,
    const RenderOptions& options
) {
    int scale = std::clamp(options.scale, 1, 4);
    ThemePalette pal = get_palette(options.theme);
    ResolvedBackground bg = resolve_background(options);
    int padding_px = std::max(0, options.padding_px);
    bool show_shadow = !(options.padding_is_none || padding_px == 0);

    const DecodedImage& main_avatar_dec = assets.main.avatar;
    const std::vector<DecodedImage>& media_decs = assets.main.media;

    // ---- PASS 1: Measure parent reply chain (if enabled) + focal tweet ----
    bool show_chain = options.show_replies && !tweet.parent_chain.empty();
    bool show_author = options.show_author;
    float parent_av_size = show_author ? 54.0f : 0.0f;
    float focal_av_size = show_author ? (show_chain ? 54.0f : kAvatarSize) : 0.0f;
    float parent_col_w = show_author ? (kContentWidth - parent_av_size - kHeaderGap) : kContentWidth;
    float author_col_w = show_author ? (kContentWidth - focal_av_size - kHeaderGap) : kContentWidth;

    constexpr float kParentBodyGap = 10.0f;
    constexpr float kParentSpacingBottom = 18.0f;
    constexpr float kParentActionIconSize = 19.5f;

    std::vector<MeasuredParentPost> measured_parents;
    float parents_total_h = 0.0f;
    if (show_chain) {
        auto fmt_pname = make_text_format(dw_factory, fc, 17.6f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
        auto fmt_pmeta = make_text_format(dw_factory, fc, 16.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_WORD_WRAPPING_NO_WRAP);
        auto fmt_pbody = make_text_format(dw_factory, fc, 19.0f, DWRITE_FONT_WEIGHT_NORMAL);

        for (size_t idx = 0; idx < tweet.parent_chain.size(); ++idx) {
            const auto& p = tweet.parent_chain[idx];
            const auto& pa = assets.parents[idx];
            MeasuredParentPost mp;
            mp.src = &p;
            mp.avatar_dec = &pa.avatar;
            mp.media_decs = &pa.media;

            if (show_author) {
                float pbadge_res = (p.author.badge != BadgeType::None) ? (4.0f + 18.0f) : 0.0f;
                mp.lay_name = make_layout(dw_factory, utf8_to_utf16(p.author.display_name),
                                          fmt_pname.Get(), parent_col_w * 0.55f);

                std::string meta_str = "@" + p.author.username;
                if (options.show_date) {
                    std::string sd = options.chinese_ui
                        ? format_short_date_zh(p.published_at_iso, options.use_utc)
                        : format_short_date(p.published_at_iso, options.use_utc);
                    if (!sd.empty()) meta_str += " · " + sd;
                }
                float meta_avail = std::max(40.0f, parent_col_w - mp.lay_name.width - pbadge_res - 6.0f);
                mp.lay_meta = make_layout(dw_factory, utf8_to_utf16(meta_str), fmt_pmeta.Get(), meta_avail);
                mp.lay_meta.layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                ComPtr<IDWriteInlineObject> ellipsis;
                dw_factory->CreateEllipsisTrimmingSign(fmt_pmeta.Get(), &ellipsis);
                mp.lay_meta.layout->SetTrimming(&trim, ellipsis.Get());

                mp.byline_h = std::max({24.0f, mp.lay_name.height, mp.lay_meta.height});
            } else if (options.show_date) {
                std::string sd = options.chinese_ui
                    ? format_short_date_zh(p.published_at_iso, options.use_utc)
                    : format_short_date(p.published_at_iso, options.use_utc);
                if (!sd.empty()) {
                    mp.lay_meta = make_layout(dw_factory, utf8_to_utf16(sd), fmt_pmeta.Get(), parent_col_w);
                    mp.byline_h = mp.lay_meta.height;
                }
            }
            float right_h = mp.byline_h;

            bool p_has_tr = p.translation.has_value() && !p.translation->text.empty();
            if (p_has_tr) {
                mp.trans_attr = measure_translation_attr(
                    dw_factory, fmt_pmeta.Get(), p.translation, parent_col_w, 18.0f, 4.5f, options
                );
                if (mp.trans_attr.present) {
                    right_h += (right_h > 0.0f ? 4.0f : 0.0f) + mp.trans_attr.height;
                }
            }

            const std::string& p_body_txt = p_has_tr
                ? p.translation->text
                : (!p.reply_text.empty() ? p.reply_text : p.text);
            mp.body_rich = build_rich_utf16(p_body_txt);
            mp.has_body = !mp.body_rich.wide_text.empty();
            if (mp.has_body) {
                mp.lay_body = make_layout(dw_factory, mp.body_rich.wide_text, fmt_pbody.Get(), parent_col_w);
                right_h += (right_h > 0.0f ? 4.0f : 0.0f) + mp.lay_body.height;
            }
            if (!pa.media.empty()) {
                mp.media_h = measure_media_grid_height(pa.media, parent_col_w);
                right_h += (right_h > 0.0f ? kParentBodyGap : 0.0f) + mp.media_h;
            }
            mp.quote = measure_quote_block(dw_factory, fc, p.quoted, pa.quote_avatar, parent_col_w, options);
            if (mp.quote.present) {
                right_h += (right_h > 0.0f ? kParentBodyGap : 0.0f) + mp.quote.total_h;
            }
            if (options.show_metrics) {
                right_h += (right_h > 0.0f ? kParentBodyGap : 0.0f) + 24.0f;
            }

            mp.right_col_h = right_h;
            mp.block_h = std::max(parent_av_size, right_h) + kParentSpacingBottom;
            parents_total_h += mp.block_h;
            measured_parents.push_back(std::move(mp));
        }
    }

    float focal_badge_sz = show_chain ? 21.0f : kBadgeSize;
    float badge_reserve = (tweet.author.badge != BadgeType::None) ? (kIdentityGap + focal_badge_sz) : 0.0f;

    float name_pt = show_chain ? 20.5f : 23.2f;
    float handle_pt = show_chain ? 16.5f : 17.92f;
    float body_pt = show_chain ? 21.6f : 23.2f;

    auto fmt_name = make_text_format(dw_factory, fc, name_pt, DWRITE_FONT_WEIGHT_EXTRA_BOLD);
    auto fmt_handle = make_text_format(dw_factory, fc, handle_pt, DWRITE_FONT_WEIGHT_NORMAL);
    auto fmt_reply_to = make_text_format(dw_factory, fc, 17.0f, DWRITE_FONT_WEIGHT_NORMAL);
    auto fmt_body = make_text_format(dw_factory, fc, body_pt, DWRITE_FONT_WEIGHT_NORMAL);
    auto fmt_ts = make_text_format(dw_factory, fc, 19.0f, DWRITE_FONT_WEIGHT_NORMAL);
    auto fmt_views_num = make_text_format(dw_factory, fc, 19.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
    auto fmt_sum_num = make_text_format(dw_factory, fc, 19.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
    auto fmt_sum_lbl = make_text_format(dw_factory, fc, 19.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_WORD_WRAPPING_NO_WRAP);
    auto fmt_action = make_text_format(dw_factory, fc, 17.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_WORD_WRAPPING_NO_WRAP);

    MeasuredLayout lay_name;
    MeasuredLayout lay_handle;
    float author_block_h = 0.0f;
    float header_h = 0.0f;
    if (show_author) {
        lay_name = make_layout(dw_factory, utf8_to_utf16(tweet.author.display_name),
                               fmt_name.Get(), std::max(40.0f, author_col_w - badge_reserve));
        lay_handle = make_layout(dw_factory, utf8_to_utf16("@" + tweet.author.username),
                                 fmt_handle.Get(), author_col_w);
        author_block_h = kAuthorPadTop + lay_name.height + kAuthorRowGap + lay_handle.height;
        header_h = std::max(focal_av_size, author_block_h);
    }

    // Optional "回复给 @..." / "Replying to @..." line below focal header
    RichTextResult reply_to_rich;
    MeasuredLayout lay_reply_to;
    bool has_reply_to = false;
    if (show_chain && show_author) {
        std::vector<std::string> targets = tweet.reply_to_handles;
        if (targets.empty() && !tweet.parent_chain.empty()) {
            targets.push_back("@" + tweet.parent_chain.back().author.username);
        }
        if (!targets.empty()) {
            std::string rt_str = options.chinese_ui ? "\xE5\x9B\x9E\xE5\xA4\x8D\xE7\xBB\x99 " : "Replying to ";
            for (size_t i = 0; i < targets.size(); ++i) {
                if (i > 0) rt_str += " ";
                rt_str += targets[i];
            }
            reply_to_rich = build_rich_utf16(rt_str);
            lay_reply_to = make_layout(dw_factory, reply_to_rich.wide_text, fmt_reply_to.Get(), kContentWidth);
            has_reply_to = true;
        }
    }

    MeasuredTranslationAttr focal_trans_attr = measure_translation_attr(
        dw_factory, fmt_reply_to.Get(), tweet.translation, kContentWidth, 20.0f, 5.0f, options
    );
    bool has_translation = focal_trans_attr.present;

    const std::string& focal_text = has_translation
        ? tweet.translation->text
        : ((show_chain && !tweet.reply_text.empty()) ? tweet.reply_text : tweet.text);
    RichTextResult body_rich = build_rich_utf16(focal_text);
    bool has_body_text = !body_rich.wide_text.empty();
    MeasuredLayout lay_body;
    if (has_body_text) {
        lay_body = make_layout(dw_factory, body_rich.wide_text, fmt_body.Get(), kContentWidth);
    }

    // Media grid height
    size_t media_count = media_decs.size();
    float media_total_h = measure_media_grid_height(media_decs, kContentWidth);

    // Quoted tweet layout
    MeasuredQuote main_quote = measure_quote_block(dw_factory, fc, tweet.quoted, assets.main.quote_avatar, kContentWidth, options);
    bool has_quote = main_quote.present;
    float quote_total_h = main_quote.total_h;

    // Timestamp + Views line
    std::string ts_str_zh = options.chinese_ui ? format_timestamp_zh(tweet.published_at_iso, options.use_utc) : "";
    auto [time_label, date_label] = options.chinese_ui
        ? std::pair<std::string, std::string>{}
        : format_timestamp(tweet.published_at_iso, options.use_utc);
    bool show_timestamp = options.show_date && (options.chinese_ui ? !ts_str_zh.empty() : (!time_label.empty() && !date_label.empty()));
    bool show_views = options.show_metrics;
    bool has_meta_row = show_timestamp || show_views;
    float meta_row_h = 0.0f;
    MeasuredLayout lay_ts_prefix, lay_views_num, lay_views_suffix;
    if (has_meta_row) {
        std::wstring ts_prefix;
        if (show_timestamp) {
            ts_prefix = utf8_to_utf16(options.chinese_ui ? ts_str_zh : (time_label + " · " + date_label));
            if (show_views) ts_prefix += L" · ";
        }
        if (!ts_prefix.empty()) {
            lay_ts_prefix = make_layout(dw_factory, ts_prefix, fmt_ts.Get(), kContentWidth);
        }
        if (show_views) {
            std::string views_txt = format_card_count(tweet.metrics.views, options.chinese_ui);
            std::wstring suffix = options.chinese_ui ? L" \x67E5\x770B" : L" Views";
            lay_views_num = make_layout(dw_factory, utf8_to_utf16(views_txt), fmt_views_num.Get(), kContentWidth);
            lay_views_suffix = make_layout(dw_factory, suffix, fmt_ts.Get(), kContentWidth);
        }
        meta_row_h = std::max({28.8f, lay_ts_prefix.height, lay_views_num.height});
    }

    // X detail-style summary metrics row (1 转帖  367 喜欢  2 书签) when chinese_ui is enabled
    struct SummaryMetricLayout {
        MeasuredLayout num;
        MeasuredLayout lbl;
    };
    std::vector<SummaryMetricLayout> summary_items;
    float summary_row_h = 0.0f;
    if (options.show_metrics && options.chinese_ui) {
        auto add_summary = [&](int64_t val, const wchar_t* label) {
            if (val <= 0) return;
            SummaryMetricLayout item;
            item.num = make_layout(dw_factory, utf8_to_utf16(format_compact_number_zh(val)), fmt_sum_num.Get(), kContentWidth);
            item.lbl = make_layout(dw_factory, std::wstring(L" ") + label, fmt_sum_lbl.Get(), kContentWidth);
            summary_row_h = std::max({summary_row_h, item.num.height, item.lbl.height});
            summary_items.push_back(std::move(item));
        };
        add_summary(tweet.metrics.reposts, L"\x8F6C\x5E16");    // 转帖
        add_summary(tweet.metrics.quotes, L"\x5F15\x7528");     // 引用
        add_summary(tweet.metrics.likes, L"\x559C\x6B22");      // 喜欢
        add_summary(tweet.metrics.bookmarks, L"\x4E66\x7B7E");  // 书签
    }

    // Actions row
    constexpr float kActionIconSize = 25.0f;
    bool has_actions = options.show_metrics;
    float summary_block_h = (!summary_items.empty()) ? (1.0f + 11.0f + summary_row_h + 11.0f) : 0.0f;
    float actions_row_h = has_actions ? (summary_block_h + 1.0f + 10.4f + kActionIconSize + 2.4f) : 0.0f;

    // Accumulate body height
    std::vector<float> body_item_heights;
    std::vector<float> body_item_gaps;
    auto push_body_item = [&](float h, float gap_after) {
        body_item_heights.push_back(h);
        body_item_gaps.push_back(gap_after);
    };
    if (has_reply_to) push_body_item(lay_reply_to.height, 8.0f);
    if (has_translation) {
        push_body_item(focal_trans_attr.height, 6.0f);
    }
    if (has_body_text) push_body_item(lay_body.height, kBodyGap);
    if (media_count > 0) push_body_item(media_total_h, kBodyGap);
    if (has_quote) push_body_item(quote_total_h, kBodyGap);
    if (has_meta_row) push_body_item(meta_row_h, kBodyGap);
    if (has_actions) push_body_item(actions_row_h, 0.0f);

    float body_total_h = 0.0f;
    for (size_t i = 0; i < body_item_heights.size(); ++i) {
        if (i > 0) {
            body_total_h += body_item_gaps[i - 1];
        }
        body_total_h += body_item_heights[i];
    }

    float body_top_gap = (show_author && !body_item_heights.empty()) ? kBodyTopMargin : 0.0f;
    float card_height = kCardPadTop + parents_total_h + header_h +
                        body_top_gap + body_total_h +
                        kCardPadBottom;

    // Watermark
    bool has_mark = options.show_mark && !options.mark_text.empty();
    MeasuredLayout lay_mark_prefix, lay_mark_brand;
    float total_content_h = card_height;
    if (has_mark) {
        auto fmt_mp = make_text_format(dw_factory, fc, 14.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_WORD_WRAPPING_NO_WRAP);
        auto fmt_mb = make_text_format(dw_factory, fc, 14.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_WORD_WRAPPING_NO_WRAP);
        lay_mark_prefix = make_layout(dw_factory, utf8_to_utf16(options.mark_prefix), fmt_mp.Get(), kCardWidth);
        lay_mark_brand = make_layout(dw_factory, utf8_to_utf16(options.mark_text), fmt_mb.Get(), kCardWidth);
        total_content_h += kMarkGap + std::max(lay_mark_prefix.height, lay_mark_brand.height);
    }

    auto [frame_w, frame_h] = compute_frame_dimensions(kCardWidth, total_content_h, padding_px, options.aspect_ratio);
    UINT px_w = static_cast<UINT>(frame_w * scale);
    UINT px_h = static_cast<UINT>(frame_h * scale);

    // ---- PASS 2: Draw into WIC Bitmap via ID2D1DeviceContext ----
    ComPtr<IWICBitmap> wic_bmp;
    if (FAILED(wic_factory->CreateBitmap(px_w, px_h, GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapCacheOnLoad, &wic_bmp))) {
        throw std::runtime_error("创建 WIC 位图失败 (CreateBitmap)");
    }

    ComPtr<ID2D1RenderTarget> rt;
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * static_cast<float>(scale),
        96.0f * static_cast<float>(scale)
    );
    if (FAILED(d2d_factory->CreateWicBitmapRenderTarget(wic_bmp.Get(), &rtp, &rt))) {
        throw std::runtime_error("创建 WIC 渲染目标失败 (CreateWicBitmapRenderTarget)");
    }

    ComPtr<ID2D1DeviceContext> dc;
    if (FAILED(rt.As(&dc))) {
        throw std::runtime_error("获取 ID2D1DeviceContext 接口失败");
    }

    // Use 2D Y-symmetric grayscale antialiasing so unhinted CJK fonts stay smooth on transparent/solid exports
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    ComPtr<IDWriteRenderingParams> base_params, card_params;
    if (dw_factory &&
        SUCCEEDED(dw_factory->CreateRenderingParams(&base_params)) &&
        SUCCEEDED(dw_factory->CreateCustomRenderingParams(
            base_params->GetGamma(),
            std::max(0.35f, base_params->GetEnhancedContrast()),
            base_params->GetClearTypeLevel(),
            base_params->GetPixelGeometry(),
            DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
            &card_params))) {
        dc->SetTextRenderingParams(card_params.Get());
    }

    // Convert pre-decoded WIC sources to D2D bitmaps on this render target
    auto to_d2d_bitmap = [&](const DecodedImage& dec) -> ComPtr<ID2D1Bitmap> {
        if (!dec.wic_source) return nullptr;
        ComPtr<ID2D1Bitmap> bmp;
        dc->CreateBitmapFromWicBitmap(dec.wic_source.Get(), nullptr, &bmp);
        return bmp;
    };

    ComPtr<ID2D1Bitmap> main_avatar_bmp = to_d2d_bitmap(main_avatar_dec);
    ComPtr<ID2D1Bitmap> quote_avatar_bmp = to_d2d_bitmap(main_quote.avatar_dec);
    std::vector<ComPtr<ID2D1Bitmap>> media_bmps;
    media_bmps.reserve(media_decs.size());
    for (const auto& dec : media_decs) {
        media_bmps.push_back(to_d2d_bitmap(dec));
    }

    struct ParentBitmaps {
        ComPtr<ID2D1Bitmap> avatar;
        ComPtr<ID2D1Bitmap> quote_avatar;
        std::vector<ComPtr<ID2D1Bitmap>> media;
    };
    std::vector<ParentBitmaps> parent_bmps(measured_parents.size());
    for (size_t i = 0; i < measured_parents.size(); ++i) {
        parent_bmps[i].avatar = to_d2d_bitmap(*measured_parents[i].avatar_dec);
        parent_bmps[i].quote_avatar = to_d2d_bitmap(measured_parents[i].quote.avatar_dec);
        for (const auto& md : *measured_parents[i].media_decs) {
            parent_bmps[i].media.push_back(to_d2d_bitmap(md));
        }
    }

    // Center card+watermark inside frame
    float card_x = (static_cast<float>(frame_w) - kCardWidth) * 0.5f;
    float card_y = (static_cast<float>(frame_h) - total_content_h) * 0.5f;

    // Prepare shadow mask bitmap before BeginDraw on main dc
    ComPtr<ID2D1Bitmap> shadow_mask_bmp;
    if (show_shadow) {
        ComPtr<ID2D1BitmapRenderTarget> compat;
        if (SUCCEEDED(dc->CreateCompatibleRenderTarget(D2D1::SizeF(kCardWidth + 80.0f, card_height + 80.0f), &compat))) {
            compat->BeginDraw();
            compat->Clear(D2D1::ColorF(0, 0, 0, 0));
            ComPtr<ID2D1SolidColorBrush> br_black;
            compat->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &br_black);
            compat->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(40.0f, 40.0f, 40.0f + kCardWidth, 40.0f + card_height),
                                  kCardRadius, kCardRadius),
                br_black.Get()
            );
            compat->EndDraw();
            compat->GetBitmap(&shadow_mask_bmp);
        }
    }

    dc->BeginDraw();
    if (bg.transparent) {
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    } else if (bg.is_gradient) {
        float fw = static_cast<float>(frame_w);
        float fh = static_cast<float>(frame_h);
        float rad = bg.angle_deg * (std::numbers::pi_v<float> / 180.0f);
        float dx = std::sin(rad);
        float dy = -std::cos(rad);
        float line_len = std::abs(fw * std::sin(rad)) + std::abs(fh * std::cos(rad));
        float cx = fw * 0.5f;
        float cy = fh * 0.5f;
        D2D1_POINT_2F p0{cx - dx * line_len * 0.5f, cy - dy * line_len * 0.5f};
        D2D1_POINT_2F p1{cx + dx * line_len * 0.5f, cy + dy * line_len * 0.5f};

        D2D1_GRADIENT_STOP stops[] = {
            {0.0f, to_d2d(bg.start_color)},
            {1.0f, to_d2d(bg.end_color)},
        };
        ComPtr<ID2D1GradientStopCollection> sc;
        dc->CreateGradientStopCollection(stops, 2, &sc);
        ComPtr<ID2D1LinearGradientBrush> grad_br;
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), sc.Get(), &grad_br);
        dc->FillRectangle(D2D1::RectF(0.0f, 0.0f, fw, fh), grad_br.Get());
    } else {
        dc->Clear(to_d2d(bg.start_color));
    }

    // Soft drop shadow (0 1.1rem 1.75rem #1f314829)
    if (show_shadow && shadow_mask_bmp) {
        ComPtr<ID2D1Effect> shadow_fx;
        if (SUCCEEDED(dc->CreateEffect(CLSID_D2D1Shadow, &shadow_fx))) {
            shadow_fx->SetInput(0, shadow_mask_bmp.Get());
            shadow_fx->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, 13.0f);
            shadow_fx->SetValue(D2D1_SHADOW_PROP_COLOR,
                                D2D1::Vector4F(0x1f / 255.0f, 0x31 / 255.0f, 0x48 / 255.0f, 0x29 / 255.0f));
            dc->DrawImage(shadow_fx.Get(), D2D1::Point2F(card_x - 40.0f, card_y - 40.0f + 17.6f));
        }
    }

    // Brushes
    ComPtr<ID2D1SolidColorBrush> br_card_bg, br_card_border, br_text, br_muted, br_line_border, br_rule, br_action, br_soft, br_blue;
    dc->CreateSolidColorBrush(to_d2d(pal.bg), &br_card_bg);
    dc->CreateSolidColorBrush(to_d2d(pal.border), &br_card_border);
    dc->CreateSolidColorBrush(to_d2d(pal.text), &br_text);
    dc->CreateSolidColorBrush(to_d2d(pal.muted), &br_muted);
    dc->CreateSolidColorBrush(to_d2d(pal.card_border), &br_line_border);
    dc->CreateSolidColorBrush(to_d2d(pal.rule), &br_rule);
    dc->CreateSolidColorBrush(to_d2d(pal.action), &br_action);
    dc->CreateSolidColorBrush(to_d2d(pal.soft_bg), &br_soft);
    dc->CreateSolidColorBrush(to_d2d(rgba(0x1d, 0x9b, 0xf0)), &br_blue);

    // Card background & border
    D2D1_ROUNDED_RECT card_rr = D2D1::RoundedRect(
        D2D1::RectF(card_x, card_y, card_x + kCardWidth, card_y + card_height),
        kCardRadius, kCardRadius
    );
    dc->FillRoundedRectangle(card_rr, br_card_bg.Get());
    if (pal.has_border) {
        D2D1_ROUNDED_RECT border_rr = D2D1::RoundedRect(
            D2D1::RectF(card_x + 0.5f, card_y + 0.5f, card_x + kCardWidth - 0.5f, card_y + card_height - 0.5f),
            kCardRadius, kCardRadius
        );
        dc->DrawRoundedRectangle(border_rr, br_card_border.Get(), 1.0f);
    }

    float content_x = card_x + kCardPadH;
    float p_cur_y = card_y + kCardPadTop;
    float focal_header_y = card_y + kCardPadTop + parents_total_h;
    float focal_avatar_y = focal_header_y + (header_h - focal_av_size) * 0.5f;

    // Draw parent reply chain above focal tweet
    if (!measured_parents.empty()) {
        ComPtr<ID2D1StrokeStyle> round_stroke;
        D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f
        );
        d2d_factory->CreateStrokeStyle(&ssp, nullptr, 0, &round_stroke);
        auto fmt_paction = make_text_format(dw_factory, fc, 14.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_WORD_WRAPPING_NO_WRAP);

        // Align parent avatar and focal avatar on exact same left X & diameter (per reference X detail screenshot)
        float line_x = content_x + parent_av_size * 0.5f;
        float pav_x = content_x;
        float right_x = show_author ? (content_x + parent_av_size + kHeaderGap) : content_x;

        for (size_t i = 0; i < measured_parents.size(); ++i) {
            const auto& mp = measured_parents[i];
            const auto& pb = parent_bmps[i];
            const auto& pt = *mp.src;

            if (show_author) {
                float pav_y = p_cur_y;
                float next_av_y = (i + 1 < measured_parents.size())
                    ? (p_cur_y + mp.block_h)
                    : focal_avatar_y;

                // Thread connector line
                float line_top = pav_y + parent_av_size + 4.0f;
                float line_bot = next_av_y - 4.0f;
                if (line_bot > line_top) {
                    dc->DrawLine({line_x, line_top}, {line_x, line_bot}, br_line_border.Get(), 2.0f);
                }

                // Parent avatar
                draw_avatar_circle(dc.Get(), d2d_factory, dw_factory, fc,
                                   pb.avatar.Get(), mp.avatar_dec->width, mp.avatar_dec->height,
                                   pt.author.display_name, pav_x, pav_y, parent_av_size, false);

                // Parent byline: Name [Badge] @handle · Date
                float bx = right_x;
                dc->DrawTextLayout({bx, p_cur_y + (mp.byline_h - mp.lay_name.height) * 0.5f},
                                   mp.lay_name.layout.Get(), br_text.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                bx += mp.lay_name.width + 4.0f;
                if (pt.author.badge != BadgeType::None) {
                    draw_badge_main(dc.Get(), d2d_factory, pt.author.badge,
                                    bx, p_cur_y + (mp.byline_h - 18.0f) * 0.5f, 18.0f);
                    bx += 18.0f + 5.0f;
                }
                dc->DrawTextLayout({bx, p_cur_y + (mp.byline_h - mp.lay_meta.height) * 0.5f},
                                   mp.lay_meta.layout.Get(), br_muted.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            } else if (mp.lay_meta.layout) {
                dc->DrawTextLayout({right_x, p_cur_y},
                                   mp.lay_meta.layout.Get(), br_muted.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            }

            float ry = p_cur_y + mp.byline_h;
            if (mp.trans_attr.present) {
                if (ry > p_cur_y) ry += 4.0f;
                draw_translation_attr(dc.Get(), d2d_factory, mp.trans_attr, br_muted.Get(), br_blue.Get(),
                                      right_x, ry);
                ry += mp.trans_attr.height;
            }
            if (mp.has_body) {
                if (ry > p_cur_y) ry += 4.0f;
                for (const auto& r : mp.body_rich.entity_ranges) {
                    mp.lay_body.layout->SetDrawingEffect(br_blue.Get(), r);
                }
                dc->DrawTextLayout({right_x, ry}, mp.lay_body.layout.Get(), br_text.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                ry += mp.lay_body.height;
            }

            if (!mp.media_decs->empty()) {
                if (ry > p_cur_y) ry += kParentBodyGap;
                draw_media_grid(dc.Get(), d2d_factory, *mp.media_decs, pb.media, pt.media,
                                br_soft.Get(), br_line_border.Get(), br_blue.Get(),
                                right_x, ry, parent_col_w, mp.media_h);
                ry += mp.media_h;
            }

            if (mp.quote.present && pt.quoted.has_value()) {
                if (ry > p_cur_y) ry += kParentBodyGap;
                draw_quote_block(dc.Get(), d2d_factory, dw_factory, fc, *pt.quoted, mp.quote,
                                 pb.quote_avatar.Get(), br_line_border.Get(), br_text.Get(), br_muted.Get(),
                                 br_blue.Get(), right_x, ry, parent_col_w);
                ry += mp.quote.total_h;
            }

            if (options.show_metrics) {
                if (ry > p_cur_y) ry += kParentBodyGap;
                const char* p_icons[6] = {
                    kReplyIconPath, kRepostIconPath, kLikeIconPath,
                    kViewsIconPath, kBookmarkIconPath, kShareIconPath
                };
                const std::string p_counts[5] = {
                    format_card_count(pt.metrics.replies, options.chinese_ui),
                    format_card_count(pt.metrics.reposts, options.chinese_ui),
                    format_card_count(pt.metrics.likes, options.chinese_ui),
                    (pt.metrics.views > 0) ? format_card_count(pt.metrics.views, options.chinese_ui) : "",
                    (pt.metrics.bookmarks > 0) ? format_card_count(pt.metrics.bookmarks, options.chinese_ui) : "",
                };
                const float p_offsets[6] = {
                    0.0f,
                    parent_col_w * 0.19f,
                    parent_col_w * 0.38f,
                    parent_col_w * 0.59f,
                    parent_col_w * 0.80f,
                    parent_col_w - kParentActionIconSize,
                };
                for (int k = 0; k < 6; ++k) {
                    float ax = right_x + p_offsets[k];
                    D2D1_MATRIX_3X2_F old_tx;
                    dc->GetTransform(&old_tx);
                    float is = kParentActionIconSize / 24.0f;
                    dc->SetTransform(D2D1::Matrix3x2F::Scale(is, is) *
                                     D2D1::Matrix3x2F::Translation(ax, ry + (24.0f - kParentActionIconSize) * 0.5f) * old_tx);
                    auto ig = parse_svg_path(d2d_factory, p_icons[k], D2D1_FILL_MODE_WINDING);
                    dc->DrawGeometry(ig.Get(), br_action.Get(), 1.9f, round_stroke.Get());
                    dc->SetTransform(old_tx);

                    if (k < 5 && !p_counts[k].empty()) {
                        auto cl = make_layout(dw_factory, utf8_to_utf16(p_counts[k]), fmt_paction.Get(), 110.0f);
                        dc->DrawTextLayout({ax + kParentActionIconSize + 4.5f, ry + (24.0f - cl.height) * 0.5f},
                                           cl.layout.Get(), br_action.Get(),
                                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                    }
                }
            }

            if (!show_author) {
                float sep_y = p_cur_y + mp.block_h - kParentSpacingBottom * 0.5f;
                dc->DrawLine({content_x, sep_y}, {content_x + kContentWidth, sep_y}, br_rule.Get(), 1.0f);
            }
            p_cur_y += mp.block_h;
        }
    }

    float header_y = focal_header_y;

    // Header: avatar + name + badge + @handle
    if (show_author) {
        float avatar_y = focal_avatar_y;
        draw_avatar_circle(dc.Get(), d2d_factory, dw_factory, fc,
                           main_avatar_bmp.Get(), main_avatar_dec.width, main_avatar_dec.height,
                           tweet.author.display_name, content_x, avatar_y, focal_av_size, false);

        float author_x = content_x + focal_av_size + kHeaderGap;
        float author_y = header_y + (header_h - author_block_h) * 0.5f + kAuthorPadTop;

        dc->DrawTextLayout({author_x, author_y}, lay_name.layout.Get(), br_text.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);

        if (tweet.author.badge != BadgeType::None) {
            float bx = author_x + std::min(lay_name.width, author_col_w - badge_reserve) + kIdentityGap;
            float by = author_y + (lay_name.height - focal_badge_sz) * 0.5f;
            draw_badge_main(dc.Get(), d2d_factory, tweet.author.badge, bx, by, focal_badge_sz);
        }

        dc->DrawTextLayout({author_x, author_y + lay_name.height + kAuthorRowGap},
                           lay_handle.layout.Get(), br_muted.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }

    // Body items
    float cur_y = header_y + header_h + body_top_gap;

    if (has_reply_to) {
        for (const auto& range : reply_to_rich.entity_ranges) {
            lay_reply_to.layout->SetDrawingEffect(br_blue.Get(), range);
        }
        dc->DrawTextLayout({content_x, cur_y}, lay_reply_to.layout.Get(), br_muted.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        cur_y += lay_reply_to.height + 8.0f;
    }

    if (has_translation) {
        draw_translation_attr(dc.Get(), d2d_factory, focal_trans_attr, br_muted.Get(), br_blue.Get(),
                              content_x, cur_y);
        cur_y += focal_trans_attr.height + 6.0f;
    }

    if (has_body_text) {
        for (const auto& range : body_rich.entity_ranges) {
            lay_body.layout->SetDrawingEffect(br_blue.Get(), range);
        }
        dc->DrawTextLayout({content_x, cur_y}, lay_body.layout.Get(), br_text.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        cur_y += lay_body.height + kBodyGap;
    }

    if (media_count > 0) {
        draw_media_grid(dc.Get(), d2d_factory, media_decs, media_bmps, tweet.media,
                        br_soft.Get(), br_line_border.Get(), br_blue.Get(),
                        content_x, cur_y, kContentWidth, media_total_h);
        cur_y += media_total_h + kBodyGap;
    }

    if (has_quote && tweet.quoted.has_value()) {
        draw_quote_block(dc.Get(), d2d_factory, dw_factory, fc, *tweet.quoted, main_quote,
                         quote_avatar_bmp.Get(), br_line_border.Get(), br_text.Get(), br_muted.Get(),
                         br_blue.Get(), content_x, cur_y, kContentWidth);
        cur_y += quote_total_h + kBodyGap;
    }

    if (has_meta_row) {
        float mx = content_x;
        if (lay_ts_prefix.layout) {
            float ty = cur_y + (meta_row_h - lay_ts_prefix.height) * 0.5f;
            dc->DrawTextLayout({mx, ty}, lay_ts_prefix.layout.Get(), br_muted.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            mx += lay_ts_prefix.width;
        }
        if (show_views) {
            float vy = cur_y + (meta_row_h - lay_views_num.height) * 0.5f;
            dc->DrawTextLayout({mx, vy}, lay_views_num.layout.Get(), br_text.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            mx += lay_views_num.width;
            dc->DrawTextLayout({mx, vy}, lay_views_suffix.layout.Get(), br_muted.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
        cur_y += meta_row_h + kBodyGap;
    }

    if (has_actions) {
        float action_top_y = cur_y;
        if (!summary_items.empty()) {
            dc->DrawLine({content_x, action_top_y + 0.5f},
                         {content_x + kContentWidth, action_top_y + 0.5f}, br_rule.Get(), 1.0f);
            float sy = action_top_y + 1.0f + 11.0f;
            float sx = content_x;
            for (const auto& item : summary_items) {
                dc->DrawTextLayout({sx, sy + (summary_row_h - item.num.height) * 0.5f},
                                   item.num.layout.Get(), br_text.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                sx += item.num.width;
                dc->DrawTextLayout({sx, sy + (summary_row_h - item.lbl.height) * 0.5f},
                                   item.lbl.layout.Get(), br_muted.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                sx += item.lbl.width + 20.0f;
            }
            action_top_y = sy + summary_row_h + 11.0f;
        }

        dc->DrawLine({content_x, action_top_y + 0.5f},
                     {content_x + kContentWidth, action_top_y + 0.5f}, br_rule.Get(), 1.0f);
        float icon_y = action_top_y + 1.0f + 10.4f;

        ComPtr<ID2D1StrokeStyle> round_stroke;
        D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f
        );
        d2d_factory->CreateStrokeStyle(&ssp, nullptr, 0, &round_stroke);

        const char* icon_paths[5] = {
            kReplyIconPath, kRepostIconPath, kLikeIconPath, kBookmarkIconPath, kShareIconPath
        };
        const std::string counts[4] = {
            format_card_count(tweet.metrics.replies, options.chinese_ui),
            format_card_count(tweet.metrics.reposts, options.chinese_ui),
            format_card_count(tweet.metrics.likes, options.chinese_ui),
            format_card_count(tweet.metrics.bookmarks, options.chinese_ui),
        };

        const float inset_x = 12.0f;
        const float count_gap = 5.0f;
        const float max_cnt_w = 104.0f;
        std::vector<MeasuredLayout> cnt_lays(4);
        float group_w[5]{};
        float total_group_w = 0.0f;
        for (int i = 0; i < 4; ++i) {
            cnt_lays[i] = make_layout(dw_factory, utf8_to_utf16(counts[i]), fmt_action.Get(), max_cnt_w);
            group_w[i] = kActionIconSize + count_gap + cnt_lays[i].width;
            total_group_w += group_w[i];
        }
        group_w[4] = kActionIconSize;
        total_group_w += group_w[4];

        float usable_w = kContentWidth - inset_x * 2.0f;
        float item_gap = std::max(8.0f, (usable_w - total_group_w) / 4.0f);
        float ix = content_x + inset_x;

        for (int i = 0; i < 5; ++i) {
            D2D1_MATRIX_3X2_F old_tx;
            dc->GetTransform(&old_tx);
            float is = kActionIconSize / 24.0f;
            dc->SetTransform(D2D1::Matrix3x2F::Scale(is, is) *
                             D2D1::Matrix3x2F::Translation(ix, icon_y) * old_tx);
            auto icon_geom = parse_svg_path(d2d_factory, icon_paths[i], D2D1_FILL_MODE_WINDING);
            dc->DrawGeometry(icon_geom.Get(), br_action.Get(), 1.85f, round_stroke.Get());
            dc->SetTransform(old_tx);

            if (i < 4) {
                float cy = icon_y + (kActionIconSize - cnt_lays[i].height) * 0.5f;
                dc->DrawTextLayout({ix + kActionIconSize + count_gap, cy}, cnt_lays[i].layout.Get(), br_action.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            }
            ix += group_w[i] + item_gap;
        }
    }

    if (has_mark) {
        ColorRgba mark_col = bg.dark_tone
            ? rgba(0xff, 0xff, 0xff, 0xd1)
            : rgba(0x0f, 0x14, 0x19, 0xad);
        ComPtr<ID2D1SolidColorBrush> br_mark;
        dc->CreateSolidColorBrush(to_d2d(mark_col), &br_mark);
        float total_mark_w = lay_mark_prefix.width + lay_mark_brand.width;
        float mx = card_x + kCardWidth - total_mark_w;
        float my = card_y + card_height + kMarkGap;
        dc->DrawTextLayout({mx, my}, lay_mark_prefix.layout.Get(), br_mark.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        dc->DrawTextLayout({mx + lay_mark_prefix.width, my}, lay_mark_brand.layout.Get(), br_mark.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }

    HRESULT hr_end = dc->EndDraw();
    if (FAILED(hr_end)) {
        throw std::runtime_error("提交渲染绘制失败 (EndDraw)");
    }

    return RenderedBitmap{wic_bmp, px_w, px_h, frame_w, frame_h};
}

} // namespace

bool load_font_collection_from_file(
    IDWriteFactory* dw_factory,
    const std::wstring& file_path,
    LoadedCustomFont& out
) {
    out = LoadedCustomFont{};
    if (!dw_factory || file_path.empty()) return false;

    ComPtr<IDWriteFactory5> dw5;
    if (FAILED(dw_factory->QueryInterface(IID_PPV_ARGS(&dw5))) || !dw5) return false;

    if (has_woff_extension_or_magic(file_path)) {
        std::vector<uint8_t> raw_bytes;
        if (!read_file_bytes_limited(file_path, raw_bytes, 64ull * 1024 * 1024)) {
            return false;
        }
        return load_font_from_memory_bytes(dw_factory, raw_bytes.data(), raw_bytes.size(), true, out);
    }

    ComPtr<IDWriteFontFile> font_file;
    if (FAILED(dw5->CreateFontFileReference(file_path.c_str(), nullptr, &font_file)) || !font_file) {
        return false;
    }
    return build_collection_from_font_file(dw5.Get(), font_file.Get(), out.family_name, out.collection);
}

struct RenderSession::Impl {
    ComPtr<ID2D1Factory1> d2d_factory;
    ComPtr<IDWriteFactory> dw_factory;
    ComPtr<IWICImagingFactory> wic_factory;

    bool prepared = false;
    TweetData tweet;
    PreparedTweetAssets assets;

    bool has_font_cache = false;
    std::string cached_font_family;
    bool cached_chinese_ui = true;
    FontConfig cached_font_cfg;

    void ensure_factories() {
        ensure_render_factories(d2d_factory, dw_factory, wic_factory);
    }
};

RenderSession::RenderSession() : impl_(std::make_unique<Impl>()) {}
RenderSession::~RenderSession() = default;

void RenderSession::prepare(const TweetData& tweet) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    impl_->ensure_factories();
    impl_->tweet = tweet;
    impl_->assets = decode_tweet_assets(impl_->wic_factory.Get(), impl_->tweet);
    impl_->prepared = true;
}

void RenderSession::set_translations_from(const TweetData& tweet) {
    if (!impl_->prepared) return;
    impl_->tweet.translation = tweet.translation;
    if (impl_->tweet.quoted.has_value() && tweet.quoted.has_value()) {
        impl_->tweet.quoted->translation = tweet.quoted->translation;
    }
    size_t n = std::min(impl_->tweet.parent_chain.size(), tweet.parent_chain.size());
    for (size_t i = 0; i < n; ++i) {
        impl_->tweet.parent_chain[i].translation = tweet.parent_chain[i].translation;
        if (impl_->tweet.parent_chain[i].quoted.has_value() && tweet.parent_chain[i].quoted.has_value()) {
            impl_->tweet.parent_chain[i].quoted->translation = tweet.parent_chain[i].quoted->translation;
        }
    }
}

void RenderSession::clear() {
    impl_->prepared = false;
    impl_->tweet = TweetData{};
    impl_->assets = PreparedTweetAssets{};
}

bool RenderSession::has_tweet() const {
    return impl_->prepared;
}

RenderedBitmap RenderSession::render(const RenderOptions& options) const {
    if (!impl_->prepared) {
        throw std::runtime_error("渲染会话尚未准备推文数据");
    }
    impl_->ensure_factories();
    if (!impl_->has_font_cache ||
        impl_->cached_font_family != options.font_family ||
        impl_->cached_chinese_ui != options.chinese_ui) {
        impl_->cached_font_cfg = resolve_font_config(impl_->dw_factory.Get(), options);
        impl_->cached_font_family = options.font_family;
        impl_->cached_chinese_ui = options.chinese_ui;
        impl_->has_font_cache = true;
    }
    return render_prepared(
        impl_->d2d_factory.Get(),
        impl_->dw_factory.Get(),
        impl_->wic_factory.Get(),
        impl_->tweet,
        impl_->assets,
        impl_->cached_font_cfg,
        options
    );
}

std::pair<int, int> compute_frame_dimensions(
    double content_width,
    double content_height,
    int padding_px,
    double aspect_ratio
) {
    int width = std::max(1, static_cast<int>(std::ceil(content_width)) + padding_px * 2);
    int height = std::max(1, static_cast<int>(std::ceil(content_height)) + padding_px * 2);
    if (aspect_ratio <= 0.0 || !std::isfinite(aspect_ratio)) {
        return {width, height};
    }
    if (static_cast<double>(width) / static_cast<double>(height) < aspect_ratio) {
        return {static_cast<int>(std::ceil(static_cast<double>(height) * aspect_ratio)), height};
    }
    return {width, static_cast<int>(std::ceil(static_cast<double>(width) / aspect_ratio))};
}

RenderedBitmap render_tweet_to_wic_bitmap(const TweetData& tweet, const RenderOptions& options) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<ID2D1Factory1> d2d_factory;
    ComPtr<IDWriteFactory> dw_factory;
    ComPtr<IWICImagingFactory> wic_factory;
    ensure_render_factories(d2d_factory, dw_factory, wic_factory);

    FontConfig fc = resolve_font_config(dw_factory.Get(), options);
    PreparedTweetAssets assets = decode_tweet_assets(wic_factory.Get(), tweet);
    return render_prepared(
        d2d_factory.Get(), dw_factory.Get(), wic_factory.Get(),
        tweet, assets, fc, options
    );
}

namespace {

GUID container_guid_for_format(ImageFormat fmt) {
    switch (fmt) {
        case ImageFormat::Jpeg: return GUID_ContainerFormatJpeg;
        case ImageFormat::Bmp:  return GUID_ContainerFormatBmp;
        case ImageFormat::Tiff: return GUID_ContainerFormatTiff;
        case ImageFormat::Webp: return GUID_ContainerFormatWebp;
        case ImageFormat::Png:
        default:                return GUID_ContainerFormatPng;
    }
}

bool format_requires_opaque_rgb(ImageFormat fmt) {
    return fmt == ImageFormat::Jpeg || fmt == ImageFormat::Bmp;
}

ComPtr<IWICBitmap> flatten_wic_to_opaque_bgr24(IWICImagingFactory* wic_factory, IWICBitmap* src) {
    UINT w = 0, h = 0;
    if (FAILED(src->GetSize(&w, &h)) || w == 0 || h == 0) {
        throw std::runtime_error("无效的 WIC 位图尺寸");
    }

    ComPtr<IWICFormatConverter> pbgra_conv;
    if (FAILED(wic_factory->CreateFormatConverter(&pbgra_conv)) ||
        FAILED(pbgra_conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                      nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        throw std::runtime_error("WIC PBGRA 格式转换失败");
    }

    UINT src_stride = w * 4;
    std::vector<uint8_t> pbgra(static_cast<size_t>(src_stride) * h);
    WICRect rc{0, 0, static_cast<INT>(w), static_cast<INT>(h)};
    if (FAILED(pbgra_conv->CopyPixels(&rc, src_stride, static_cast<UINT>(pbgra.size()), pbgra.data()))) {
        throw std::runtime_error("WIC 复制像素数据失败");
    }

    UINT dst_stride = w * 3;
    std::vector<uint8_t> bgr(static_cast<size_t>(dst_stride) * h);
    for (UINT y = 0; y < h; ++y) {
        const uint8_t* srow = pbgra.data() + static_cast<size_t>(y) * src_stride;
        uint8_t* drow = bgr.data() + static_cast<size_t>(y) * dst_stride;
        for (UINT x = 0; x < w; ++x) {
            uint8_t a = srow[x * 4 + 3];
            uint8_t inv_a = static_cast<uint8_t>(255 - a);
            drow[x * 3 + 0] = static_cast<uint8_t>(std::min<int>(255, srow[x * 4 + 0] + inv_a));
            drow[x * 3 + 1] = static_cast<uint8_t>(std::min<int>(255, srow[x * 4 + 1] + inv_a));
            drow[x * 3 + 2] = static_cast<uint8_t>(std::min<int>(255, srow[x * 4 + 2] + inv_a));
        }
    }

    ComPtr<IWICBitmap> out;
    if (FAILED(wic_factory->CreateBitmapFromMemory(
            w, h, GUID_WICPixelFormat24bppBGR, dst_stride, static_cast<UINT>(bgr.size()), bgr.data(), &out))) {
        throw std::runtime_error("WIC 从内存创建 BGR24 位图失败");
    }
    return out;
}

} // namespace

bool is_image_format_supported(ImageFormat format) {
    if (format != ImageFormat::Webp) return true;
    ComPtr<IWICImagingFactory> wic_factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic_factory)))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    return SUCCEEDED(wic_factory->CreateEncoder(GUID_ContainerFormatWebp, nullptr, &encoder));
}

std::vector<uint8_t> encode_wic_bitmap(IWICBitmap* wic_bmp, ImageFormat format) {
    if (!wic_bmp) throw std::invalid_argument("空 WIC 位图对象");
    UINT px_w = 0, px_h = 0;
    if (FAILED(wic_bmp->GetSize(&px_w, &px_h))) {
        throw std::runtime_error("获取 WIC 位图尺寸失败");
    }

    ComPtr<IWICImagingFactory> wic_factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic_factory)))) {
        throw std::runtime_error("初始化 WIC 图像工厂失败");
    }

    ComPtr<IWICBitmap> source_bmp = format_requires_opaque_rgb(format)
        ? flatten_wic_to_opaque_bgr24(wic_factory.Get(), wic_bmp)
        : ComPtr<IWICBitmap>(wic_bmp);

    ComPtr<IStream> mem_stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem_stream))) {
        throw std::runtime_error("创建内存流失败 (CreateStreamOnHGlobal)");
    }

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(wic_factory->CreateEncoder(container_guid_for_format(format), nullptr, &encoder))) {
        throw std::runtime_error("当前系统缺少所选图片格式的 WIC 编码器");
    }
    if (FAILED(encoder->Initialize(mem_stream.Get(), WICBitmapEncoderNoCache))) {
        throw std::runtime_error("初始化 WIC 编码器失败");
    }

    ComPtr<IWICBitmapFrameEncode> frame_enc;
    ComPtr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(&frame_enc, &props))) {
        throw std::runtime_error("创建 WIC 图像帧失败");
    }
    if (format == ImageFormat::Jpeg && props) {
        PROPBAG2 option{};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT val{};
        val.vt = VT_R4;
        val.fltVal = 0.95f;
        props->Write(1, &option, &val);
    }
    if (FAILED(frame_enc->Initialize(props.Get()))) {
        throw std::runtime_error("初始化 WIC 图像帧失败");
    }
    if (FAILED(frame_enc->SetSize(px_w, px_h))) {
        throw std::runtime_error("设置 WIC 图像尺寸失败");
    }
    WICPixelFormatGUID pf = format_requires_opaque_rgb(format)
        ? GUID_WICPixelFormat24bppBGR
        : GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame_enc->SetPixelFormat(&pf))) {
        throw std::runtime_error("设置 WIC 像素格式失败");
    }
    if (FAILED(frame_enc->WriteSource(source_bmp.Get(), nullptr))) {
        throw std::runtime_error("写入 WIC 图像像素数据失败");
    }
    if (FAILED(frame_enc->Commit()) || FAILED(encoder->Commit())) {
        throw std::runtime_error("提交 WIC 图像编码失败");
    }

    HGLOBAL hglobal = nullptr;
    if (FAILED(GetHGlobalFromStream(mem_stream.Get(), &hglobal)) || !hglobal) {
        throw std::runtime_error("获取图像内存句柄失败 (GetHGlobalFromStream)");
    }
    SIZE_T out_size = GlobalSize(hglobal);
    const void* ptr = GlobalLock(hglobal);
    if (!ptr) throw std::runtime_error("锁定图像内存句柄失败 (GlobalLock)");
    std::vector<uint8_t> out(static_cast<const uint8_t*>(ptr),
                             static_cast<const uint8_t*>(ptr) + out_size);
    GlobalUnlock(hglobal);
    return out;
}

std::vector<uint8_t> encode_wic_bitmap_to_png(IWICBitmap* wic_bmp) {
    return encode_wic_bitmap(wic_bmp, ImageFormat::Png);
}

std::vector<uint8_t> render_tweet_to_png(const TweetData& tweet, const RenderOptions& options) {
    HRESULT hr_co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool com_owned = SUCCEEDED(hr_co);
    struct ComGuard {
        bool owned;
        ~ComGuard() {
            if (owned) CoUninitialize();
        }
    } com_guard{com_owned};

    RenderedBitmap bmp = render_tweet_to_wic_bitmap(tweet, options);
    return encode_wic_bitmap_to_png(bmp.bitmap.Get());
}

void save_wic_bitmap_to_file(
    IWICBitmap* bitmap,
    const std::string& output_path_utf8,
    ImageFormat format
) {
    std::vector<uint8_t> bytes = encode_wic_bitmap(bitmap, format);
    std::wstring wpath = utf8_to_utf16(output_path_utf8);
    HANDLE hFile = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("无法打开输出文件进行写入：" + output_path_utf8);
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(hFile);
    if (!ok || written != bytes.size()) {
        throw std::runtime_error("写入图片文件失败：" + output_path_utf8);
    }
}

void save_wic_bitmap_to_png_file(IWICBitmap* bitmap, const std::string& output_path_utf8) {
    save_wic_bitmap_to_file(bitmap, output_path_utf8, ImageFormat::Png);
}

void render_tweet_to_png_file(
    const TweetData& tweet,
    const std::string& output_path_utf8,
    const RenderOptions& options
) {
    HRESULT hr_co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool com_owned = SUCCEEDED(hr_co);
    struct ComGuard {
        bool owned;
        ~ComGuard() {
            if (owned) CoUninitialize();
        }
    } com_guard{com_owned};

    RenderedBitmap bmp = render_tweet_to_wic_bitmap(tweet, options);
    save_wic_bitmap_to_png_file(bmp.bitmap.Get(), output_path_utf8);
}

} // namespace ttp
