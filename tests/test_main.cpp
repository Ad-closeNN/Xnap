#include "embedded_font.hpp"
#include "json.hpp"
#include "models.hpp"
#include "renderer.hpp"
#include "svg_path.hpp"
#include "fxtwitter_client.hpp"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

std::vector<uint8_t> make_solid_png(UINT w, UINT h, uint8_t r, uint8_t g, uint8_t b) {
    ComPtr<IWICImagingFactory> wic;
    assert(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&wic))));
    std::vector<uint8_t> pixels(w * h * 4);
    for (size_t i = 0; i < w * h; ++i) {
        pixels[i * 4 + 0] = b;
        pixels[i * 4 + 1] = g;
        pixels[i * 4 + 2] = r;
        pixels[i * 4 + 3] = 255;
    }
    ComPtr<IWICBitmap> bmp;
    assert(SUCCEEDED(wic->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA,
                                                 w * 4, static_cast<UINT>(pixels.size()),
                                                 pixels.data(), &bmp)));
    ComPtr<IStream> stream;
    assert(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)));
    ComPtr<IWICBitmapEncoder> enc;
    assert(SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)));
    assert(SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)));
    ComPtr<IWICBitmapFrameEncode> frame;
    assert(SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)));
    assert(SUCCEEDED(frame->Initialize(nullptr)));
    assert(SUCCEEDED(frame->SetSize(w, h)));
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    assert(SUCCEEDED(frame->SetPixelFormat(&pf)));
    assert(SUCCEEDED(frame->WriteSource(bmp.Get(), nullptr)));
    assert(SUCCEEDED(frame->Commit()));
    assert(SUCCEEDED(enc->Commit()));

    HGLOBAL hg = nullptr;
    assert(SUCCEEDED(GetHGlobalFromStream(stream.Get(), &hg)));
    SIZE_T sz = GlobalSize(hg);
    const void* ptr = GlobalLock(hg);
    std::vector<uint8_t> out(static_cast<const uint8_t*>(ptr), static_cast<const uint8_t*>(ptr) + sz);
    GlobalUnlock(hg);
    return out;
}

void decode_png_info(
    const std::vector<uint8_t>& png,
    UINT& out_w,
    UINT& out_h,
    uint8_t& out_corner_alpha
) {
    ComPtr<IWICImagingFactory> wic;
    assert(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&wic))));
    ComPtr<IWICStream> stream;
    assert(SUCCEEDED(wic->CreateStream(&stream)));
    assert(SUCCEEDED(stream->InitializeFromMemory(
        const_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size()))));
    ComPtr<IWICBitmapDecoder> dec;
    assert(SUCCEEDED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &dec)));
    ComPtr<IWICBitmapFrameDecode> frame;
    assert(SUCCEEDED(dec->GetFrame(0, &frame)));
    assert(SUCCEEDED(frame->GetSize(&out_w, &out_h)));

    ComPtr<IWICFormatConverter> conv;
    assert(SUCCEEDED(wic->CreateFormatConverter(&conv)));
    assert(SUCCEEDED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                      WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)));
    uint8_t pixel[4]{};
    WICRect rc{0, 0, 1, 1};
    assert(SUCCEEDED(conv->CopyPixels(&rc, 4, 4, pixel)));
    out_corner_alpha = pixel[3];
}

void test_json_parser() {
    auto v = ttp::JsonValue::parse(
        R"({"ok":true,"n":42,"emoji":"\uD83D\uDE80","cjk":"\u67ef\u857e\u7279","arr":[1,2,null]})"
    );
    assert(v.get_bool("ok") == true);
    assert(v.get_int64("n") == 42);
    assert(v.get_string("emoji") == "\xF0\x9F\x9A\x80");
    assert(v.get_string("cjk") == "\xE6\x9F\xAF\xE8\x95\xBE\xE7\x89\xB9");
    assert(v.get("arr")->as_array().size() == 3);
    assert(v.get("arr")->as_array()[2].is_null());
}

void test_url_and_formatters() {
    assert(ttp::normalize_tweet_url("https://x.com/MinakoOikawa/status/2122915154824438153?s=20") ==
           "https://x.com/MinakoOikawa/status/2122915154824438153");
    assert(ttp::normalize_tweet_url("twitter.com/jack/statuses/20") ==
           "https://x.com/jack/status/20");
    assert(ttp::normalize_tweet_url("2122915154824438153") ==
           "https://x.com/i/status/2122915154824438153");

    bool threw = false;
    try { ttp::normalize_tweet_url("https://x.com/MinakoOikawa"); } catch (...) { threw = true; }
    assert(threw);

    assert(ttp::format_compact_number(999) == "999");
    assert(ttp::format_compact_number(1000) == "1K");
    assert(ttp::format_compact_number(2654) == "2.7K");
    assert(ttp::format_compact_number(457134) == "457.1K");
    assert(ttp::format_compact_number(2000000) == "2M");

    assert(ttp::format_grouped_int(367) == "367");
    assert(ttp::format_grouped_int(1585) == "1,585");
    assert(ttp::format_compact_number_zh(1585) == "1,585");
    assert(ttp::format_compact_number_zh(10000) == "1\xE4\xB8\x87");
    assert(ttp::format_compact_number_zh(135000) == "13.5\xE4\xB8\x87");
    assert(ttp::format_compact_number_zh(150000000) == "1.5\xE4\xBA\xBF");

    auto [t, d] = ttp::format_timestamp("2026-11-18T04:49:49.000Z", true);
    assert(t == "4:49 AM" && d == "Nov 18, 2026");

    auto [t2, d2] = ttp::format_timestamp("Fri Dec 04 15:52:18 +0000 2026", true);
    assert(t2 == "3:52 PM" && d2 == "Dec 04, 2026");

    assert(ttp::format_timestamp_zh("2026-12-04T11:33:00.000Z", true) ==
           "\xE4\xB8\x8A\xE5\x8D\x88" "11:33 \xC2\xB7 2026\xE5\xB9\xB4" "12\xE6\x9C\x88" "4\xE6\x97\xA5");
    assert(ttp::format_timestamp_zh("2025-07-04T22:54:00.000Z", true) ==
           "\xE4\xB8\x8B\xE5\x8D\x88" "10:54 \xC2\xB7 2025\xE5\xB9\xB4" "7\xE6\x9C\x88" "4\xE6\x97\xA5");

    assert(ttp::slice_utf8_codepoints("@smooth_chocola @youy1qwq elonfans", 26) == "elonfans");
    assert(ttp::slice_utf8_codepoints("中文ABC", 2) == "ABC");
    assert(!ttp::compute_syndication_token("2128880080453619830").empty());

    std::string raw = "Hi &amp; @XnapApp https://www.example.com/a #中文123 #123 $NVDA https://t.co/abc";
    std::string clean = ttp::decode_tweet_text(raw, true);
    assert(clean == "Hi & @XnapApp https://www.example.com/a #中文123 #123 $NVDA");

    auto segs = ttp::tokenize_tweet_text(clean);
    bool seen_mention = false, seen_link = false, seen_hash = false, seen_cash = false;
    for (const auto& s : segs) {
        if (s.kind == ttp::SegmentKind::Mention && s.text == "@XnapApp") seen_mention = true;
        if (s.kind == ttp::SegmentKind::Link && s.text == "example.com/a") seen_link = true;
        if (s.kind == ttp::SegmentKind::Hashtag && s.text == "#中文123") seen_hash = true;
        if (s.kind == ttp::SegmentKind::Hashtag && s.text == "#123") assert(false);
        if (s.kind == ttp::SegmentKind::Cashtag && s.text == "$NVDA") seen_cash = true;
    }
    assert(seen_mention && seen_link && seen_hash && seen_cash);

    assert(ttp::rewrite_avatar_url("https://pbs.twimg.com/profile_images/1/abc_normal.jpg") ==
           "https://pbs.twimg.com/profile_images/1/abc_400x400.jpg");
    assert(ttp::rewrite_media_url("https://pbs.twimg.com/media/X?format=jpg&name=orig") ==
           "https://pbs.twimg.com/media/X?format=jpg&name=large");
}

void test_payload_and_render() {
    auto sample = ttp::JsonValue::parse(R"({
      "ok": true,
      "tweet": {
        "tweetId": "2122915154824438153",
        "tweetUrl": "https://x.com/MinakoOikawa/status/2122915154824438153",
        "text": "Hello @XnapApp #Cpp https://example.com https://t.co/xyz",
        "publishedAt": "2026-11-18T04:49:49.000Z",
        "likeCount": 2654, "retweetCount": 138, "replyCount": 253,
        "quoteCount": 49, "viewCount": 457134, "bookmarkCount": 293,
        "hasMedia": true
      },
      "author": {
        "username": "MinakoOikawa",
        "name": "柯蕾特・アナスタシア",
        "verified": true,
        "verifiedType": null
      },
      "quotedTweet": {
        "text": "Quoted &amp; gold badge",
        "publishedAt": "2026-12-16T10:00:00.000Z",
        "hasMedia": false,
        "author": {"username": "xnapapp", "name": "Xnap App", "verified": true, "verifiedType": "business"}
      },
      "assets": []
    })");

    ttp::TweetData tweet = ttp::build_tweet_data(sample, false);
    assert(tweet.text == "Hello @XnapApp #Cpp https://example.com");
    assert(tweet.author.badge == ttp::BadgeType::Blue);
    assert(tweet.quoted.has_value() && tweet.quoted->author.badge == ttp::BadgeType::Gold);
    assert(tweet.quoted->published_at_iso == "2026-12-16T10:00:00.000Z");

    // Attach synthetic PNG avatar & 2 photos for offline rendering verification
    tweet.author.avatar_bytes = make_solid_png(128, 128, 29, 155, 240);
    tweet.media.push_back({"m1", "1.png", "", make_solid_png(400, 250, 220, 110, 170), false, 400, 250});
    tweet.media.push_back({"m2", "2.png", "", make_solid_png(400, 250, 90, 170, 240), true, 400, 250});

    // 0. Verify new default RenderOptions + embedded font size (< 3 MB)
    assert(ttp::embedded_font_bytes() != nullptr);
    assert(ttp::embedded_font_size() > 100000 && ttp::embedded_font_size() < 3u * 1024u * 1024u);
    ttp::RenderOptions opts_def;
    assert(opts_def.theme == ttp::Theme::Light);
    assert(opts_def.background == ttp::BackgroundKind::None);
    assert(opts_def.padding_px == 0 && opts_def.padding_is_none);
    assert(opts_def.aspect_ratio == 0.0);
    assert(opts_def.scale == 2);
    assert(opts_def.font_family.empty());
    auto png_def = ttp::render_tweet_to_png(tweet, opts_def);
    UINT wd = 0, hd = 0; uint8_t ad = 255;
    decode_png_info(png_def, wd, hd, ad);
    assert(wd == 744 * 2 && hd > 600 && ad == 0);

    // 1. Gradient 2x PNG (also verify two-step WIC bitmap + PNG encode path)
    ttp::RenderOptions opts1;
    opts1.background = ttp::BackgroundKind::Gradient;
    opts1.padding_px = 64;
    opts1.padding_is_none = false;
    opts1.scale = 2;
    opts1.show_mark = true;
    auto wic1 = ttp::render_tweet_to_wic_bitmap(tweet, opts1);
    assert(wic1.logical_width == 744 + 64 * 2);
    assert(wic1.pixel_width == static_cast<UINT>(wic1.logical_width * 2));
    auto png1 = ttp::encode_wic_bitmap_to_png(wic1.bitmap.Get());
    UINT w1 = 0, h1 = 0; uint8_t a1 = 0;
    decode_png_info(png1, w1, h1, a1);
    assert(w1 == (744 + 64 * 2) * 2);
    assert(h1 > 600 && a1 == 255);

    // 2. Square dark theme
    ttp::RenderOptions opts2;
    opts2.theme = ttp::Theme::Dark;
    opts2.background = ttp::BackgroundKind::Solid;
    opts2.aspect_ratio = 1.0;
    opts2.scale = 1;
    auto png2 = ttp::render_tweet_to_png(tweet, opts2);
    UINT w2 = 0, h2 = 0; uint8_t a2 = 0;
    decode_png_info(png2, w2, h2, a2);
    assert(w2 == h2 && a2 == 255);

    // 3. Transparent background + no padding -> corner pixel alpha == 0
    ttp::RenderOptions opts3;
    opts3.theme = ttp::Theme::Dim;
    opts3.background = ttp::BackgroundKind::None;
    opts3.padding_px = 0;
    opts3.padding_is_none = true;
    opts3.scale = 1;
    auto png3 = ttp::render_tweet_to_png(tweet, opts3);
    UINT w3 = 0, h3 = 0; uint8_t a3 = 255;
    decode_png_info(png3, w3, h3, a3);
    assert(w3 == 744 && a3 == 0);

    // 4. Multi-reply stacked parent chain (2 ancestors + focal tweet)
    ttp::TweetData p1;
    p1.tweet_id = "100";
    p1.author = {"youy1qwq", "由依", ttp::BadgeType::Blue, "", make_solid_png(96, 96, 250, 140, 180)};
    p1.published_at_iso = "2026-12-04T06:44:06.000Z";
    p1.text = "这个必须支持";
    p1.metrics.likes = 7652;
    p1.media.push_back({"pm1", "p.png", "", make_solid_png(400, 300, 120, 180, 230), false, 400, 300});

    ttp::TweetData p2;
    p2.tweet_id = "101";
    p2.author = {"smooth_chocola", "Edwin", ttp::BadgeType::None, "", {}};
    p2.published_at_iso = "2026-12-04T09:46:22.000Z";
    p2.text = "三个月内就会进化成onlyfans";
    p2.metrics.replies = 18;
    p2.metrics.reposts = 4;
    p2.metrics.likes = 1180;

    tweet.parent_chain.push_back(p1);
    tweet.parent_chain.push_back(p2);
    tweet.reply_to_handles = {"@smooth_chocola", "@youy1qwq"};
    tweet.reply_text = "elonfans";
    auto png_chain = ttp::render_tweet_to_png(tweet, opts1);
    UINT wc = 0, hc = 0; uint8_t ac = 0;
    decode_png_info(png_chain, wc, hc, ac);
    assert(wc == w1 && hc > h1 && ac == 255);

    // 5. Custom font family & custom font file (.ttc/.ttf if present on Windows)
    ttp::RenderOptions opts_font = opts1;
    opts_font.font_family = "Microsoft YaHei UI";
    auto png_font = ttp::render_tweet_to_png(tweet, opts_font);
    UINT wf = 0, hf = 0; uint8_t af = 0;
    decode_png_info(png_font, wf, hf, af);
    assert(wf == w1 && hf > h1 && af == 255);

    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\msyh.ttc") != INVALID_FILE_ATTRIBUTES) {
        ttp::RenderOptions opts_ffile = opts1;
        opts_ffile.font_family = "C:\\Windows\\Fonts\\msyh.ttc";
        auto png_ffile = ttp::render_tweet_to_png(tweet, opts_ffile);
        UINT wff = 0, hff = 0; uint8_t aff = 0;
        decode_png_info(png_ffile, wff, hff, aff);
        assert(wff == w1 && hff > h1 && aff == 255);
    }

    // 6. RenderSession cache verification + latency benchmark
    ttp::RenderSession session;
    assert(!session.has_tweet());
    session.prepare(tweet);
    assert(session.has_tweet());

    ttp::RenderOptions prev_opts = opts1;
    prev_opts.scale = 1;
    auto t0 = std::chrono::steady_clock::now();
    auto cold_2x = ttp::render_tweet_to_wic_bitmap(tweet, opts1);
    auto png_bytes = ttp::encode_wic_bitmap(cold_2x.bitmap.Get(), ttp::ImageFormat::Png);
    auto jpg_bytes = ttp::encode_wic_bitmap(cold_2x.bitmap.Get(), ttp::ImageFormat::Jpeg);
    auto bmp_bytes = ttp::encode_wic_bitmap(cold_2x.bitmap.Get(), ttp::ImageFormat::Bmp);
    auto tif_bytes = ttp::encode_wic_bitmap(cold_2x.bitmap.Get(), ttp::ImageFormat::Tiff);
    assert(png_bytes.size() > 8 && png_bytes[0] == 0x89 && png_bytes[1] == 'P');
    assert(jpg_bytes.size() > 4 && jpg_bytes[0] == 0xFF && jpg_bytes[1] == 0xD8);
    assert(bmp_bytes.size() > 4 && bmp_bytes[0] == 'B' && bmp_bytes[1] == 'M');
    assert(tif_bytes.size() > 4 && ((tif_bytes[0] == 'I' && tif_bytes[1] == 'I') || (tif_bytes[0] == 'M' && tif_bytes[1] == 'M')));
    if (ttp::is_image_format_supported(ttp::ImageFormat::Webp)) {
        auto webp_bytes = ttp::encode_wic_bitmap(cold_2x.bitmap.Get(), ttp::ImageFormat::Webp);
        assert(webp_bytes.size() > 12 && webp_bytes[0] == 'R' && webp_bytes[1] == 'I' && webp_bytes[8] == 'W');
    }
    auto t1 = std::chrono::steady_clock::now();
    auto warm_preview = session.render(prev_opts);
    auto t2 = std::chrono::steady_clock::now();
    prev_opts.font_family = "Microsoft YaHei UI";
    auto warm_font = session.render(prev_opts);
    auto t3 = std::chrono::steady_clock::now();
    auto warm_font_repeat = session.render(prev_opts);
    auto t4 = std::chrono::steady_clock::now();

    assert(cold_2x.pixel_width == wc && cold_2x.pixel_height == hc);
    assert(warm_preview.pixel_width == static_cast<UINT>(warm_preview.logical_width));
    assert(warm_font.bitmap && warm_font_repeat.bitmap);

    auto ms = [](auto a, auto b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::cout << "Render timings (ms): cold_2x=" << ms(t0, t1)
              << " warm_1x=" << ms(t1, t2)
              << " warm_font_switch_1x=" << ms(t2, t3)
              << " warm_repeat_1x=" << ms(t3, t4) << "\n";

    session.clear();
    assert(!session.has_tweet());
}

void test_fxtwitter_fallback_helpers() {
    auto zero_payload = ttp::JsonValue::parse(R"({
        "ok": true,
        "tweet": {
            "tweetId": "2128880080453619830",
            "tweetUrl": "https://x.com/NightBracelona/status/2128880080453619830",
            "text": "hello",
            "publishedAt": "Fri Dec 04 15:52:18 +0000 2026",
            "likeCount": 0,
            "retweetCount": 0,
            "replyCount": 0,
            "quoteCount": 0,
            "bookmarkCount": 0,
            "viewCount": 120
        },
        "author": {"username": "NightBracelona", "name": "NB"},
        "assets": []
    })");
    ttp::TweetData zero_td = ttp::build_tweet_data(zero_payload, false);
    assert(ttp::should_fallback_to_fxtwitter(zero_td));
    assert(ttp::build_fxtwitter_status_url(zero_td.author.username, zero_td.tweet_url, zero_td.tweet_id) ==
           "https://api.fxtwitter.com/NightBracelona/status/2128880080453619830");
    assert(ttp::build_fxtwitter_status_url("", "https://x.com/MinakoOikawa/status/2122915154824438153?s=20", "") ==
           "https://api.fxtwitter.com/MinakoOikawa/status/2122915154824438153");
    assert(ttp::build_fxtwitter_status_url("x", "", "post").empty());

    auto fx_payload = ttp::JsonValue::parse(R"({
        "code": 200,
        "tweet": {
            "replies": 14,
            "retweets": 9,
            "quotes": 2,
            "likes": 512,
            "bookmarks": 31,
            "views": null
        }
    })");
    assert(ttp::merge_fxtwitter_metrics(zero_td.metrics, fx_payload));
    assert(zero_td.metrics.replies == 14);
    assert(zero_td.metrics.reposts == 9);
    assert(zero_td.metrics.quotes == 2);
    assert(zero_td.metrics.likes == 512);
    assert(zero_td.metrics.bookmarks == 31);
    assert(zero_td.metrics.views == 120); // Preserve existing views when FxTwitter returns null
    assert(!ttp::should_fallback_to_fxtwitter(zero_td));

    auto bad_fx = ttp::JsonValue::parse(R"({"code":404})");
    assert(!ttp::merge_fxtwitter_metrics(zero_td.metrics, bad_fx));
}

void test_fxtwitter_build_tweet_data() {
    auto fx = ttp::JsonValue::parse(R"({
        "code": 200,
        "message": "OK",
        "tweet": {
            "url": "https://x.com/SpaceX/status/1845442658397049011",
            "id": "1845442658397049011",
            "text": "Mechazilla has caught the Super Heavy booster! https://t.co/abc",
            "author": {
                "screen_name": "SpaceX",
                "name": "SpaceX",
                "avatar_url": "https://pbs.twimg.com/profile_images/1/abc_normal.jpg",
                "verification": {"verified": true, "type": "organization"}
            },
            "replies": 11159,
            "retweets": 59765,
            "likes": 243646,
            "bookmarks": 19744,
            "quotes": 27457,
            "views": 45665558,
            "created_at": "Sun Oct 13 12:33:11 +0000 2024",
            "replying_to": "nasa",
            "media": {
                "all": [
                    {
                        "id": "m1",
                        "type": "photo",
                        "url": "https://pbs.twimg.com/media/foo.jpg",
                        "width": 1200,
                        "height": 800
                    },
                    {
                        "id": "m2",
                        "type": "video",
                        "url": "https://video.twimg.com/v.mp4",
                        "thumbnail_url": "https://pbs.twimg.com/thumb/bar.jpg",
                        "width": 1920,
                        "height": 1080
                    }
                ]
            },
            "quote": {
                "text": "Quoted text",
                "author": {
                    "screen_name": "elonmusk",
                    "name": "Elon Musk",
                    "verification": {"verified": true, "type": "individual"}
                }
            }
        }
    })");

    ttp::TweetData td = ttp::build_tweet_data(fx, false, true, true);
    assert(td.tweet_id == "1845442658397049011");
    assert(td.author.username == "SpaceX");
    assert(td.author.badge == ttp::BadgeType::Gold);
    assert(td.author.avatar_url == "https://pbs.twimg.com/profile_images/1/abc_400x400.jpg");
    assert(td.text == "Mechazilla has caught the Super Heavy booster!");
    assert(td.metrics.replies == 11159);
    assert(td.metrics.reposts == 59765);
    assert(td.metrics.quotes == 27457);
    assert(td.metrics.likes == 243646);
    assert(td.metrics.bookmarks == 19744);
    assert(td.metrics.views == 45665558);
    assert(td.reply_to_handles.size() == 1 && td.reply_to_handles[0] == "@nasa");
    assert(td.media.size() == 2);
    assert(!td.media[0].is_poster && td.media[0].source_url == "https://pbs.twimg.com/media/foo.jpg?name=large");
    assert(td.media[1].is_poster && td.media[1].source_url == "https://pbs.twimg.com/thumb/bar.jpg?name=large");
    assert(td.quoted.has_value());
    assert(td.quoted->author.username == "elonmusk");
    assert(td.quoted->author.badge == ttp::BadgeType::Blue);
    assert(td.quoted->text == "Quoted text");

    assert(ttp::build_fxtwitter_status_url("", "https://x.com/SpaceX/status/1845442658397049011", "", "ZH") ==
           "https://api.fxtwitter.com/SpaceX/status/1845442658397049011/zh");

    auto fx_tr = ttp::JsonValue::parse(R"({
        "code": 200,
        "tweet": {
            "id": "2133778388502638689",
            "text": "Hello world",
            "lang": "en",
            "author": {"screen_name": "user", "name": "User"},
            "translation": {
                "text": "你好世界",
                "source_lang": "en",
                "target_lang": "zh",
                "provider": "grok"
            }
        }
    })");
    ttp::TweetData td_tr = ttp::build_tweet_data(fx_tr, false, true, true);
    assert(td_tr.lang == "en");
    assert(td_tr.translation.has_value());
    assert(td_tr.translation->text == "你好世界");
    assert(td_tr.translation->source_lang == "en");
    assert(td_tr.translation->target_lang == "zh");
    auto tr_png = ttp::render_tweet_to_png(td_tr, ttp::RenderOptions{});
    assert(!tr_png.empty());

    td_tr.translation->provider = "google";
    td_tr.translation->source_lang = "es";
    auto tr_google_png = ttp::render_tweet_to_png(td_tr, ttp::RenderOptions{});
    assert(!tr_google_png.empty());

    ttp::RenderOptions anon_opts;
    anon_opts.show_author = false;
    auto anon_png = ttp::render_tweet_to_png(td, anon_opts);
    assert(!anon_png.empty());
    assert(anon_png.size() < png.size());

    ttp::TweetData chain_td = td;
    chain_td.reply_to_handles = {"@alice"};
    ttp::TweetData parent_td = td;
    parent_td.tweet_id = "2129148917371511100";
    parent_td.author.username = "alice";
    parent_td.author.display_name = "Alice";
    chain_td.parent_chain.push_back(parent_td);
    auto anon_chain_png = ttp::render_tweet_to_png(chain_td, anon_opts);
    assert(!anon_chain_png.empty());

    ttp::TweetData chain_tr = td;
    chain_tr.lang = "zh";
    chain_tr.text = "中文回复";
    ttp::TweetData parent_tr = parent_td;
    parent_tr.lang = "it";
    parent_tr.text = "Ma cosa";
    parent_tr.translation = ttp::TweetTranslation{"怎么回事", "it", "zh", "grok"};
    if (parent_tr.quoted.has_value()) {
        parent_tr.quoted->translation = ttp::TweetTranslation{"引用译文", "en", "zh", "grok"};
    }
    chain_tr.parent_chain.push_back(parent_tr);
    auto chain_tr_png = ttp::render_tweet_to_png(chain_tr, ttp::RenderOptions{});
    assert(!chain_tr_png.empty());

    // Verify embedded COLRv1 Twemoji WOFF2 + WOFF2 file import + actual colored pixel output
    assert(ttp::embedded_emoji_font_bytes() != nullptr);
    assert(ttp::embedded_emoji_font_size() > 100000 && ttp::embedded_emoji_font_size() < 2u * 1024u * 1024u);

    ttp::TweetData emoji_td;
    emoji_td.tweet_id = "2133778388502638690";
    emoji_td.text = "\xF0\x9F\x9A\x80\xF0\x9F\x94\xA5\xE2\x9C\xA8\xF0\x9F\xA5\xB0\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5"; // 🚀🔥✨🥰🇯🇵
    ttp::RenderOptions emoji_opts;
    emoji_opts.show_author = false;
    emoji_opts.show_metrics = false;
    emoji_opts.show_date = false;
    emoji_opts.scale = 1;
    auto emoji_wic = ttp::render_tweet_to_wic_bitmap(emoji_td, emoji_opts);
    assert(emoji_wic.bitmap && emoji_wic.pixel_width > 0 && emoji_wic.pixel_height > 0);
    std::vector<uint8_t> emoji_px(static_cast<size_t>(emoji_wic.pixel_width) * emoji_wic.pixel_height * 4);
    WICRect erc{0, 0, static_cast<INT>(emoji_wic.pixel_width), static_cast<INT>(emoji_wic.pixel_height)};
    assert(SUCCEEDED(emoji_wic.bitmap->CopyPixels(&erc, emoji_wic.pixel_width * 4,
                                                  static_cast<UINT>(emoji_px.size()), emoji_px.data())));
    int color_pixels = 0;
    for (size_t i = 0; i + 3 < emoji_px.size(); i += 4) {
        int b = emoji_px[i + 0];
        int g = emoji_px[i + 1];
        int r = emoji_px[i + 2];
        if (std::abs(r - g) > 15 || std::abs(g - b) > 15 || std::abs(r - b) > 15) {
            ++color_pixels;
        }
    }
    assert(color_pixels > 50);

    const char* woff2_rel = (GetFileAttributesA("assets/JdeckedTwemoji-COLRv1.woff2") != INVALID_FILE_ATTRIBUTES)
        ? "assets/JdeckedTwemoji-COLRv1.woff2"
        : "../assets/JdeckedTwemoji-COLRv1.woff2";
    assert(GetFileAttributesA(woff2_rel) != INVALID_FILE_ATTRIBUTES);
    ttp::RenderOptions woff2_opts = emoji_opts;
    woff2_opts.font_family = std::string("Segoe UI, ") + woff2_rel;
    auto woff2_png = ttp::render_tweet_to_png(emoji_td, woff2_opts);
    assert(!woff2_png.empty());
}

} // namespace

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    test_json_parser();
    test_url_and_formatters();
    test_fxtwitter_fallback_helpers();
    test_fxtwitter_build_tweet_data();
    test_payload_and_render();
    CoUninitialize();
    std::cout << "All C++ tests passed!\n";
    return 0;
}
