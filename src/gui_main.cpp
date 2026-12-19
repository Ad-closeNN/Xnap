#include "embedded_font.hpp"
#include "json.hpp"
#include "models.hpp"
#include "renderer.hpp"
#include "fxtwitter_client.hpp"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <d2d1_1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT WM_APP_FETCH_OK = WM_APP + 1;
constexpr UINT WM_APP_FETCH_ERR = WM_APP + 2;
constexpr UINT WM_APP_FETCH_STATUS = WM_APP + 3;
constexpr UINT WM_APP_REBUILD_PREVIEW = WM_APP + 4;
constexpr UINT WM_APP_TRANSLATE_OK = WM_APP + 5;
constexpr UINT WM_APP_TRANSLATE_ERR = WM_APP + 6;

// Minimalist light palette
constexpr COLORREF kRgbWinBg = RGB(0xF6, 0xF7, 0xF9);
constexpr COLORREF kRgbPanelBg = RGB(0xFF, 0xFF, 0xFF);
constexpr COLORREF kRgbEditBg = RGB(0xFF, 0xFF, 0xFF);
constexpr COLORREF kRgbTextMain = RGB(0x0F, 0x14, 0x19);
constexpr COLORREF kRgbTextMuted = RGB(0x53, 0x64, 0x71);
constexpr COLORREF kRgbSuccess = RGB(0x15, 0x80, 0x3D);
constexpr COLORREF kRgbError = RGB(0xDC, 0x26, 0x26);

enum ControlId : int {
    IDC_URL_EDIT = 1001,
    IDC_BTN_FETCH = 1002,
    IDC_BTN_SAVE = 1003,
    IDC_BTN_COPY = 1004,

    IDC_THEME_LIGHT = 1101,
    IDC_THEME_DIM = 1102,
    IDC_THEME_DARK = 1103,

    IDC_BG_GRADIENT = 1201,
    IDC_BG_SOLID = 1202,
    IDC_BG_NONE = 1203,

    IDC_SWATCH_BASE = 1300, // 0..4

    IDC_PAD_NONE = 1401,
    IDC_PAD_SMALL = 1402,
    IDC_PAD_MEDIUM = 1403,
    IDC_PAD_LARGE = 1404,

    IDC_ASPECT_AUTO = 1501,
    IDC_ASPECT_SQUARE = 1502,
    IDC_ASPECT_PORTRAIT = 1503,
    IDC_ASPECT_LANDSCAPE = 1504,

    IDC_SCALE_1 = 1601,
    IDC_SCALE_2 = 1602,
    IDC_SCALE_3 = 1603,
    IDC_SCALE_4 = 1604,

    IDC_FONT_EDIT = 1650,
    IDC_FONT_COMBO = 1651,
    IDC_BTN_FONT_FILE = 1652,

    IDC_CHK_METRICS = 1701,
    IDC_CHK_DATE = 1702,
    IDC_CHK_REPLIES = 1703,
    IDC_CHK_SMOOTH_SCROLL = 1704,
    IDC_BTN_TRANSLATE = 1705,
    IDC_CHK_AUTHOR = 1706,

    IDM_SAVE_PNG = 2001,
    IDM_SAVE_JPEG = 2002,
    IDM_SAVE_BMP = 2003,
    IDM_SAVE_TIFF = 2004,
    IDM_SAVE_WEBP = 2005,
};

struct FetchResultMsg {
    uint64_t request_id = 0;
    std::optional<ttp::TweetData> tweet;
    std::string error;
};

struct TranslateResultMsg {
    uint64_t request_id = 0;
    std::string root_key;
    std::unordered_map<std::string, ttp::TweetTranslation> translations;
    std::string error;
};

struct ButtonVisual {
    enum class Kind { Primary, Secondary, Segment, Swatch, Switch };
    Kind kind = Kind::Secondary;
    bool active = false;
    bool split_dropdown = false;
    bool on_card_bg = false;
    bool switch_pos_init = false;
    float switch_pos = 0.0f;
    std::wstring label;
    ttp::BackgroundPreset preset{};
};

struct TrackRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct SidebarLabel {
    RECT rc{};
    const wchar_t* text = nullptr;
};

struct ComboFontEntry {
    std::wstring label;
    std::wstring option_value;
    std::wstring preview_family;
    std::wstring preview_sample;
    std::shared_ptr<void> font_guard;
    ComPtr<IDWriteFontCollection> preview_collection;
    bool use_ui_for_label = false;
    bool label_has_cjk = false;
};

struct AppState {
    HWND main_hwnd = nullptr;
    HWND preview_hwnd = nullptr;
    UINT dpi = 96;

    // Controls
    HWND url_edit = nullptr;
    HWND btn_fetch = nullptr;
    HWND btn_save = nullptr;
    HWND btn_copy = nullptr;
    HWND font_edit = nullptr;
    HWND font_combo = nullptr;
    HWND btn_font_file = nullptr;
    HWND btn_translate = nullptr;

    std::vector<ComboFontEntry> combo_fonts;
    int committed_font_idx = 0;

    std::vector<HWND> swatch_hwnds;
    std::vector<TrackRect> segment_tracks;
    std::vector<SidebarLabel> sidebar_labels;
    TrackRect sidebar_rect{};
    TrackRect url_box_rect{};
    TrackRect font_box_rect{};
    RECT status_rect{};
    RECT size_rect{};

    // Fonts & Brushes
    HANDLE gdi_font_res = nullptr;
    std::wstring ui_font_family = L"Microsoft YaHei UI";
    HFONT ui_font = nullptr;
    HBRUSH br_win_bg = nullptr;
    HBRUSH br_panel_bg = nullptr;
    HBRUSH br_edit_bg = nullptr;

    // Direct2D / DirectWrite
    ComPtr<ID2D1Factory1> d2d_factory;
    ComPtr<IDWriteFactory> dw_factory;
    ComPtr<IDWriteFactory5> ui_dw5;
    ComPtr<IDWriteInMemoryFontFileLoader> ui_mem_loader;
    ComPtr<IDWriteFontCollection1> ui_font_col;
    ComPtr<IDWriteRenderingParams> ui_render_params;
    ComPtr<ID2D1DCRenderTarget> dc_rt;
    ComPtr<ID2D1HwndRenderTarget> preview_rt;
    ComPtr<ID2D1Bitmap> preview_d2d_bmp;
    ComPtr<ID2D1BitmapBrush> preview_checker_brush;
    ComPtr<ID2D1SolidColorBrush> preview_stage_brush;
    ComPtr<ID2D1SolidColorBrush> preview_border_brush;
    ComPtr<ID2D1RoundedRectangleGeometry> preview_clip_geo;
    float preview_clip_w = 0.0f;
    float preview_clip_h = 0.0f;

    // Focus tracking for external clipboard managers (e.g. Ditto)
    HWND last_focus_hwnd = nullptr;
    DWORD url_sel_start = 0;
    DWORD url_sel_end = 0;

    // Tweet + Render State
    std::optional<ttp::TweetData> tweet;
    ttp::RenderSession render_session;
    ttp::RenderOptions options;
    ttp::RenderedBitmap last_preview;
    ttp::ImageFormat export_format = ttp::ImageFormat::Png;
    float preview_zoom = 1.0f;
    float preview_target_zoom = 1.0f;
    float preview_pan_x = 0.0f;
    float preview_pan_y = 0.0f;
    float preview_target_pan_x = 0.0f;
    float preview_target_pan_y = 0.0f;
    bool smooth_scroll = true;
    bool smooth_scroll_active = false;
    bool switch_anim_active = false;
    bool timer_period_active = false;
    bool smooth_zoom_has_anchor = false;
    POINT smooth_zoom_anchor{};
    ULONGLONG smooth_scroll_last_tick = 0;
    ULONGLONG switch_anim_last_tick = 0;
    bool preview_dragging = false;
    POINT preview_drag_start{};
    float preview_pan_start_x = 0.0f;
    float preview_pan_start_y = 0.0f;
    bool is_fetching = false;
    bool is_translating = false;
    bool preview_rebuild_pending = false;
    bool was_minimized = false;
    bool showing_translation = false;
    std::string cached_translation_root_key;
    std::unordered_map<std::string, ttp::TweetTranslation> cached_translations_by_id;
    uint64_t next_request_id = 1;
    uint64_t active_request_id = 0;
    uint64_t active_translate_request_id = 0;
    std::wstring status_text = L"就绪";
    COLORREF status_color = kRgbTextMuted;
    std::wstring size_text;
    std::string initial_from_json;
    std::string initial_url;
    std::string smoke_shot_path;
    std::string smoke_font_shot_path;
    std::string smoke_max_shot_path;
};

AppState* g_app = nullptr;

int dp(const AppState* app, int px) {
    return MulDiv(px, static_cast<int>(app ? app->dpi : 96), 96);
}

D2D1_COLOR_F d2d_rgb(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

D2D1_COLOR_F d2d_rgba(const ttp::ColorRgba& c) {
    return D2D1::ColorF(c.r, c.g, c.b, c.a);
}

D2D1_COLOR_F d2d_colorref(COLORREF c) {
    return d2d_rgb(GetRValue(c), GetGValue(c), GetBValue(c));
}

struct ScopedD2DBitmapDC {
    HDC mem_dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old_bmp = nullptr;
    void* bits = nullptr;
    int width = 0;
    int height = 0;

    ScopedD2DBitmapDC(HDC ref_dc, int w, int h)
        : width(std::max(1, w)), height(std::max(1, h)) {
        mem_dc = CreateCompatibleDC(ref_dc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width;
        bmi.bmiHeader.biHeight = -height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (mem_dc && bmp) old_bmp = SelectObject(mem_dc, bmp);
    }

    ~ScopedD2DBitmapDC() {
        if (mem_dc && old_bmp) SelectObject(mem_dc, old_bmp);
        if (bmp) DeleteObject(bmp);
        if (mem_dc) DeleteDC(mem_dc);
    }

    ScopedD2DBitmapDC(const ScopedD2DBitmapDC&) = delete;
    ScopedD2DBitmapDC& operator=(const ScopedD2DBitmapDC&) = delete;

    RECT rect() const { return {0, 0, width, height}; }
    bool valid() const { return mem_dc && bmp && bits; }
};

void set_status(AppState* app, const std::wstring& msg, COLORREF color = kRgbTextMuted) {
    app->status_text = msg;
    app->status_color = color;
    if (app->main_hwnd && !IsRectEmpty(&app->status_rect)) {
        InvalidateRect(app->main_hwnd, &app->status_rect, FALSE);
    }
}

struct ExportFormatSpec {
    ttp::ImageFormat format;
    UINT menu_id;
    const wchar_t* short_btn_label;
    const wchar_t* ext;
    const wchar_t* filter_desc;
    const wchar_t* filter_pattern;
    const wchar_t* menu_label;
};

const std::vector<ExportFormatSpec>& available_export_formats() {
    static const std::vector<ExportFormatSpec> formats = []() {
        std::vector<ExportFormatSpec> list = {
            {ttp::ImageFormat::Png, IDM_SAVE_PNG, L"保存 PNG", L"png",
             L"PNG 图片 (*.png)", L"*.png", L"PNG 图片 (*.png) — 无损 / 支持透明"},
            {ttp::ImageFormat::Jpeg, IDM_SAVE_JPEG, L"保存 JPG", L"jpg",
             L"JPEG 图片 (*.jpg;*.jpeg)", L"*.jpg;*.jpeg", L"JPEG 图片 (*.jpg) — 体积更小"},
            {ttp::ImageFormat::Bmp, IDM_SAVE_BMP, L"保存 BMP", L"bmp",
             L"BMP 位图 (*.bmp)", L"*.bmp", L"BMP 位图 (*.bmp) — 无压缩"},
            {ttp::ImageFormat::Tiff, IDM_SAVE_TIFF, L"保存 TIFF", L"tiff",
             L"TIFF 图片 (*.tif;*.tiff)", L"*.tif;*.tiff", L"TIFF 图片 (*.tiff) — 无损"},
        };
        if (ttp::is_image_format_supported(ttp::ImageFormat::Webp)) {
            list.push_back({ttp::ImageFormat::Webp, IDM_SAVE_WEBP, L"保存 WebP", L"webp",
                            L"WebP 图片 (*.webp)", L"*.webp", L"WebP 图片 (*.webp)"});
        }
        return list;
    }();
    return formats;
}

const ExportFormatSpec& find_export_format_spec(ttp::ImageFormat fmt) {
    const auto& list = available_export_formats();
    for (const auto& s : list) {
        if (s.format == fmt) return s;
    }
    return list.front();
}

constexpr UINT_PTR kTimerSwitchAnim = 2;

void update_button_state(AppState* app, int id, ButtonVisual::Kind kind, bool active, const std::wstring& label,
                         const ttp::BackgroundPreset* preset = nullptr, bool split_dropdown = false,
                         bool on_card_bg = false) {
    HWND h = GetDlgItem(app->main_hwnd, id);
    if (!h) return;
    auto* vis = reinterpret_cast<ButtonVisual*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!vis) {
        vis = new ButtonVisual();
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(vis));
    }
    bool changed_switch = (kind == ButtonVisual::Kind::Switch && vis->switch_pos_init && vis->active != active);
    vis->kind = kind;
    vis->active = active;
    vis->split_dropdown = split_dropdown;
    vis->on_card_bg = on_card_bg;
    if (!vis->switch_pos_init) {
        vis->switch_pos = active ? 1.0f : 0.0f;
        vis->switch_pos_init = true;
    }
    vis->label = label;
    if (preset) vis->preset = *preset;
    InvalidateRect(h, nullptr, FALSE);
    if (changed_switch && app->main_hwnd) {
        if (!app->timer_period_active) {
            timeBeginPeriod(1);
            app->timer_period_active = true;
        }
        if (!app->switch_anim_active) {
            app->switch_anim_active = true;
            app->switch_anim_last_tick = GetTickCount64();
            SetTimer(app->main_hwnd, kTimerSwitchAnim, 8, nullptr);
        }
    }
}

void sync_controls_ui(AppState* app) {
    const auto& o = app->options;
    bool busy = app->is_fetching || app->is_translating;
    update_button_state(app, IDC_BTN_FETCH, ButtonVisual::Kind::Primary, !busy,
                        app->is_fetching ? L"加载中..." : L"生成图片");
    EnableWindow(app->btn_fetch, !busy);
    EnableWindow(app->btn_save, app->tweet.has_value() && !busy);
    EnableWindow(app->btn_copy, app->tweet.has_value() && !busy);
    EnableWindow(app->btn_translate, app->tweet.has_value() && !busy);
    update_button_state(app, IDC_BTN_SAVE, ButtonVisual::Kind::Secondary, false,
                        find_export_format_spec(app->export_format).short_btn_label, nullptr, true);
    update_button_state(app, IDC_BTN_COPY, ButtonVisual::Kind::Secondary, false, L"复制图片");

    update_button_state(app, IDC_THEME_LIGHT, ButtonVisual::Kind::Segment, o.theme == ttp::Theme::Light, L"浅色");
    update_button_state(app, IDC_THEME_DIM, ButtonVisual::Kind::Segment, o.theme == ttp::Theme::Dim, L"深蓝");
    update_button_state(app, IDC_THEME_DARK, ButtonVisual::Kind::Segment, o.theme == ttp::Theme::Dark, L"纯黑");

    update_button_state(app, IDC_BG_GRADIENT, ButtonVisual::Kind::Segment,
                        o.background == ttp::BackgroundKind::Gradient, L"渐变");
    update_button_state(app, IDC_BG_SOLID, ButtonVisual::Kind::Segment,
                        o.background == ttp::BackgroundKind::Solid, L"纯色");
    update_button_state(app, IDC_BG_NONE, ButtonVisual::Kind::Segment,
                        o.background == ttp::BackgroundKind::None, L"透明");

    const auto& list = (o.background == ttp::BackgroundKind::Solid)
        ? ttp::solid_presets()
        : ttp::gradient_presets();
    const std::string& active_id = (o.background == ttp::BackgroundKind::Solid)
        ? o.solid_id
        : o.gradient_id;

    for (size_t i = 0; i < app->swatch_hwnds.size(); ++i) {
        HWND sw = app->swatch_hwnds[i];
        if (o.background != ttp::BackgroundKind::None && i < list.size()) {
            ShowWindow(sw, SW_SHOW);
            update_button_state(app, IDC_SWATCH_BASE + static_cast<int>(i), ButtonVisual::Kind::Swatch,
                                list[i].id == active_id, ttp::utf8_to_utf16(list[i].label), &list[i]);
        } else {
            ShowWindow(sw, SW_HIDE);
        }
    }

    update_button_state(app, IDC_PAD_NONE, ButtonVisual::Kind::Segment, o.padding_px == 0, L"无");
    update_button_state(app, IDC_PAD_SMALL, ButtonVisual::Kind::Segment, o.padding_px == 32, L"小");
    update_button_state(app, IDC_PAD_MEDIUM, ButtonVisual::Kind::Segment, o.padding_px == 64, L"中");
    update_button_state(app, IDC_PAD_LARGE, ButtonVisual::Kind::Segment, o.padding_px == 112, L"大");

    update_button_state(app, IDC_ASPECT_AUTO, ButtonVisual::Kind::Segment, o.aspect_ratio <= 0.0, L"自适应");
    update_button_state(app, IDC_ASPECT_SQUARE, ButtonVisual::Kind::Segment,
                        std::abs(o.aspect_ratio - 1.0) < 0.01, L"1:1");
    update_button_state(app, IDC_ASPECT_PORTRAIT, ButtonVisual::Kind::Segment,
                        std::abs(o.aspect_ratio - 0.8) < 0.01, L"4:5");
    update_button_state(app, IDC_ASPECT_LANDSCAPE, ButtonVisual::Kind::Segment,
                        std::abs(o.aspect_ratio - (16.0 / 9.0)) < 0.01, L"16:9");

    update_button_state(app, IDC_SCALE_1, ButtonVisual::Kind::Segment, o.scale == 1, L"1x");
    update_button_state(app, IDC_SCALE_2, ButtonVisual::Kind::Segment, o.scale == 2, L"2x");
    update_button_state(app, IDC_SCALE_3, ButtonVisual::Kind::Segment, o.scale == 3, L"3x");
    update_button_state(app, IDC_SCALE_4, ButtonVisual::Kind::Segment, o.scale == 4, L"4x");

    update_button_state(app, IDC_CHK_METRICS, ButtonVisual::Kind::Switch, o.show_metrics, L"互动数据与浏览量");
    update_button_state(app, IDC_CHK_DATE, ButtonVisual::Kind::Switch, o.show_date, L"发布时间");
    update_button_state(app, IDC_CHK_REPLIES, ButtonVisual::Kind::Switch, o.show_replies, L"回复上下文");
    update_button_state(app, IDC_CHK_AUTHOR, ButtonVisual::Kind::Switch, o.show_author, L"作者信息");
    update_button_state(app, IDC_CHK_SMOOTH_SCROLL, ButtonVisual::Kind::Switch, app->smooth_scroll, L"平滑滚动");
    const wchar_t* tr_label = app->is_translating ? L"翻译中..."
                            : (app->showing_translation ? L"还原原文" : L"翻译为中文");
    update_button_state(app, IDC_BTN_TRANSLATE, ButtonVisual::Kind::Secondary, app->showing_translation,
                        tr_label, nullptr, false, true);
    update_button_state(app, IDC_BTN_FONT_FILE, ButtonVisual::Kind::Secondary, false,
                        L"字体文件", nullptr, false, true);
}

std::wstring pick_dwrite_localized_name(IDWriteLocalizedStrings* names) {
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
    std::wstring s(len + 1, L'\0');
    if (FAILED(names->GetString(idx, s.data(), len + 1))) return L"";
    s.resize(len);
    return s;
}

std::wstring get_dwrite_english_name(IDWriteLocalizedStrings* names) {
    if (!names) return L"";
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"en-us", &idx, &exists)) || !exists) {
        idx = 0;
        exists = (names->GetCount() > 0);
    }
    if (!exists) return L"";
    UINT32 len = 0;
    if (FAILED(names->GetStringLength(idx, &len)) || len == 0) return L"";
    std::wstring s(len + 1, L'\0');
    if (FAILED(names->GetString(idx, s.data(), len + 1))) return L"";
    s.resize(len);
    return s;
}

bool has_cjk_ideograph(const std::wstring& text) {
    for (wchar_t ch : text) {
        if ((ch >= 0x4E00 && ch <= 0x9FFF) || (ch >= 0x3400 && ch <= 0x4DBF)) {
            return true;
        }
    }
    return false;
}

void append_codepoint_utf16(std::wstring& out, uint32_t cp) {
    if (cp <= 0xFFFF) {
        out.push_back(static_cast<wchar_t>(cp));
    } else if (cp <= 0x10FFFF) {
        uint32_t v = cp - 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (v >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (v & 0x3FF)));
    }
}

void inspect_dwrite_font_family(IDWriteFontFamily* fam, ComboFontEntry& entry) {
    entry.use_ui_for_label = false;
    entry.preview_sample.clear();
    if (!fam) return;

    ComPtr<IDWriteFont> font;
    if (FAILED(fam->GetFirstMatchingFont(
            DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) || !font) {
        return;
    }

    auto has_cp = [&](uint32_t cp) -> bool {
        BOOL exists = FALSE;
        return SUCCEEDED(font->HasCharacter(cp, &exists)) && exists != FALSE;
    };

    bool is_symbol = (font->IsSymbolFont() != FALSE);
    bool has_han = !is_symbol && has_cp(0x6C49); // '汉'
    bool has_wen = !is_symbol && has_cp(0x6587); // '文'
    bool has_cjk = (has_han || has_wen) && has_cp(0x5B57); // '字'
    bool has_latin = !is_symbol && has_cp('A') && has_cp('a') && has_cp('B') && has_cp('b');

    if (is_symbol || (!has_cjk && !has_latin)) {
        entry.use_ui_for_label = true;
        // Pick up to 3 glyphs actually present in symbol/icon/math/emoji fonts to avoid .notdef boxes
        const uint32_t kCandidates[] = {
            0x2605, 0x2665, 0x2713, 0x2211, 0x221E, 0x2192,
            0x1F600, 0x1F680, 0x1F525,
            0xF04A, 0xF02A, 0xF03C, 0xF054,
            0xE734, 0xE721, 0xE700,
            'a', 'b', 'c', '1', '2'
        };
        int count = 0;
        for (uint32_t cp : kCandidates) {
            if (has_cp(cp)) {
                append_codepoint_utf16(entry.preview_sample, cp);
                if (++count >= 3) break;
            }
        }
        return;
    }

    if (has_cjk) {
        if (!entry.label_has_cjk) {
            entry.preview_sample = has_han ? L"\u6C49\u5B57" : L"\u6587\u5B57";
        }
    } else if (has_latin) {
        entry.preview_sample = L"AaBb";
    }
}

void append_combo_font(AppState* app, ComboFontEntry entry) {
    if (!app || !app->font_combo) return;
    SendMessageW(app->font_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.label.c_str()));
    app->combo_fonts.push_back(std::move(entry));
}

ComboFontEntry build_custom_font_entry(
    AppState* app,
    const std::wstring& label,
    const std::wstring& file_path
) {
    ComboFontEntry entry;
    entry.label = label;
    entry.option_value = file_path;
    entry.preview_family = app->ui_font_family;
    entry.preview_collection = app->ui_font_col;

    if (app && app->dw_factory) {
        ttp::LoadedCustomFont loaded;
        if (ttp::load_font_collection_from_file(app->dw_factory.Get(), file_path, loaded) &&
            loaded.collection && loaded.collection->GetFontFamilyCount() > 0) {
            ComPtr<IDWriteFontFamily1> fam;
            ComPtr<IDWriteLocalizedStrings> names;
            if (SUCCEEDED(loaded.collection->GetFontFamily(0, &fam)) && fam) {
                if (SUCCEEDED(fam->GetFamilyNames(&names))) {
                    std::wstring fam_name = pick_dwrite_localized_name(names.Get());
                    if (fam_name.empty()) fam_name = get_dwrite_english_name(names.Get());
                    if (!fam_name.empty()) {
                        entry.preview_family = fam_name;
                    }
                }
                entry.font_guard = std::move(loaded.lifetime_guard);
                entry.preview_collection = loaded.collection;
                entry.label_has_cjk = has_cjk_ideograph(entry.preview_family);
                inspect_dwrite_font_family(fam.Get(), entry);
            }
        }
    }
    return entry;
}

void populate_font_combo(AppState* app) {
    if (!app || !app->font_combo || !app->dw_factory) return;
    SendMessageW(app->font_combo, CB_RESETCONTENT, 0, 0);
    app->combo_fonts.clear();

    {
        ComboFontEntry builtin;
        builtin.label = ttp::embedded_font_display_name();
        builtin.option_value = L"";
        builtin.preview_family = app->ui_font_family;
        builtin.preview_collection = app->ui_font_col;
        builtin.preview_sample = L"\u6C49\u5B57";
        builtin.label_has_cjk = false;
        append_combo_font(app, std::move(builtin));
    }

    ComPtr<IDWriteFontCollection> sys_fonts;
    std::vector<ComboFontEntry> system_entries;
    if (SUCCEEDED(app->dw_factory->GetSystemFontCollection(&sys_fonts, FALSE)) && sys_fonts) {
        UINT32 count = sys_fonts->GetFontFamilyCount();
        system_entries.reserve(count);
        for (UINT32 i = 0; i < count; ++i) {
            ComPtr<IDWriteFontFamily> fam;
            ComPtr<IDWriteLocalizedStrings> names;
            if (FAILED(sys_fonts->GetFontFamily(i, &fam)) || FAILED(fam->GetFamilyNames(&names))) continue;
            std::wstring loc = pick_dwrite_localized_name(names.Get());
            std::wstring eng = get_dwrite_english_name(names.Get());
            if (eng.empty()) eng = loc;
            if (loc.empty()) loc = eng;
            if (eng.empty()) continue;

            ComboFontEntry e;
            e.label = (loc != eng) ? (loc + L" (" + eng + L")") : eng;
            e.option_value = eng;
            e.preview_family = eng;
            e.label_has_cjk = has_cjk_ideograph(loc);
            inspect_dwrite_font_family(fam.Get(), e);
            system_entries.push_back(std::move(e));
        }
    }

    {
        ComboFontEntry segoe;
        segoe.label = L"Segoe UI (\u7CFB\u7EDF\u9ED8\u8BA4)";
        segoe.option_value = L"Segoe UI";
        segoe.preview_family = L"Segoe UI";
        segoe.preview_sample = L"AaBb";
        for (const auto& se : system_entries) {
            if (_wcsicmp(se.option_value.c_str(), L"Segoe UI") == 0) {
                segoe.use_ui_for_label = se.use_ui_for_label;
                if (!se.preview_sample.empty()) segoe.preview_sample = se.preview_sample;
                break;
            }
        }
        append_combo_font(app, std::move(segoe));
    }

    // Prioritize clean CJK / UI fonts at the top if installed, then remaining sorted fonts
    const std::initializer_list<const wchar_t*> kPreferred = {
        L"Microsoft YaHei UI", L"Microsoft YaHei", L"PingFang SC", L"HarmonyOS Sans SC",
        L"MiSans", L"Noto Sans CJK SC", L"Noto Sans SC", L"Source Han Sans SC",
        L"LXGW WenKai", L"Sarasa UI SC", L"DengXian", L"SimHei", L"SimSun", L"KaiTi", L"Consolas"
    };
    std::vector<bool> used(system_entries.size(), false);
    for (const wchar_t* pref : kPreferred) {
        for (size_t i = 0; i < system_entries.size(); ++i) {
            if (!used[i] && _wcsicmp(system_entries[i].option_value.c_str(), pref) == 0) {
                used[i] = true;
                append_combo_font(app, system_entries[i]);
            }
        }
    }

    std::vector<ComboFontEntry> rest;
    for (size_t i = 0; i < system_entries.size(); ++i) {
        if (!used[i]) rest.push_back(std::move(system_entries[i]));
    }
    std::sort(rest.begin(), rest.end(), [](const ComboFontEntry& a, const ComboFontEntry& b) {
        return _wcsicmp(a.label.c_str(), b.label.c_str()) < 0;
    });
    for (auto& entry : rest) {
        append_combo_font(app, std::move(entry));
    }

    std::wstring target = ttp::utf8_to_utf16(app->options.font_family);
    int sel = 0;
    if (!target.empty()) {
        bool found = false;
        for (size_t i = 0; i < app->combo_fonts.size(); ++i) {
            if (_wcsicmp(app->combo_fonts[i].option_value.c_str(), target.c_str()) == 0) {
                sel = static_cast<int>(i);
                found = true;
                break;
            }
        }
        if (!found) {
            std::filesystem::path p(target);
            std::wstring disp = L"[\u81EA\u5B9A\u4E49] " + p.filename().wstring();
            append_combo_font(app, build_custom_font_entry(app, disp, target));
            sel = static_cast<int>(app->combo_fonts.size() - 1);
        }
    }
    app->committed_font_idx = sel;
    SendMessageW(app->font_combo, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
}

void rebuild_preview(AppState* app);

void sync_font_edit_from_options(AppState* app) {
    if (!app || !app->font_edit) return;
    if (GetFocus() == app->font_edit) return;
    std::wstring val = ttp::utf8_to_utf16(app->options.font_family);
    if (val.empty()) val = L"builtin:harmony";
    SetWindowTextW(app->font_edit, val.c_str());
}

void commit_font_edit(AppState* app) {
    if (!app || !app->font_edit) return;
    int len = GetWindowTextLengthW(app->font_edit);
    std::wstring buf(static_cast<size_t>(std::max(0, len)), L'\0');
    if (len > 0) {
        GetWindowTextW(app->font_edit, buf.data(), len + 1);
    }
    while (!buf.empty() && iswspace(buf.front())) buf.erase(0, 1);
    while (!buf.empty() && iswspace(buf.back())) buf.pop_back();
    if (buf.empty()) buf = L"builtin:harmony";
    std::string next_font = ttp::utf16_to_utf8(buf);
    if (app->options.font_family != next_font) {
        app->options.font_family = std::move(next_font);
        rebuild_preview(app);
    }
}

void apply_picked_font(AppState* app, const std::wstring& picked_val) {
    if (!app) return;
    std::wstring cur;
    if (app->font_edit) {
        int len = GetWindowTextLengthW(app->font_edit);
        cur.resize(static_cast<size_t>(std::max(0, len)));
        if (len > 0) GetWindowTextW(app->font_edit, cur.data(), len + 1);
        while (!cur.empty() && iswspace(cur.back())) cur.pop_back();
    }
    std::wstring combined = picked_val;
    if (!cur.empty() && (cur.back() == L',' || cur.back() == L'\uFF0C')) {
        if (cur.back() == L'\uFF0C') cur.back() = L',';
        combined = cur + L" " + picked_val;
    }
    if (app->font_edit) {
        SetWindowTextW(app->font_edit, combined.c_str());
    }
    std::string next_font = ttp::utf16_to_utf8(combined);
    if (app->options.font_family != next_font) {
        app->options.font_family = std::move(next_font);
        rebuild_preview(app);
    }
}

void browse_font_file_dialog(AppState* app) {
    wchar_t file_buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app->main_hwnd;
    ofn.lpstrFilter = L"\u5B57\u4F53\u6587\u4EF6 (*.ttf;*.otf;*.ttc;*.woff;*.woff2)\0*.ttf;*.otf;*.ttc;*.woff;*.woff2\0\u6240\u6709\u6587\u4EF6 (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    std::wstring wpath(file_buf);
    std::filesystem::path p(wpath);
    std::wstring label = L"[\u6587\u4EF6] " + p.filename().wstring();
    append_combo_font(app, build_custom_font_entry(app, label, wpath));
    int idx = static_cast<int>(app->combo_fonts.size() - 1);
    app->committed_font_idx = idx;
    SendMessageW(app->font_combo, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
    apply_picked_font(app, wpath);
    set_status(app, L"已切换字体：" + p.filename().wstring(), kRgbSuccess);
}

void update_export_size_label(AppState* app) {
    if (!app->last_preview.bitmap) {
        app->size_text.clear();
    } else {
        int export_w = app->last_preview.logical_width * app->options.scale;
        int export_h = app->last_preview.logical_height * app->options.scale;
        app->size_text = std::to_wstring(export_w) + L" \u00D7 " + std::to_wstring(export_h) + L" px";
        if (std::abs(app->preview_zoom - 1.0f) >= 0.01f) {
            int pct = static_cast<int>(std::lround(app->preview_zoom * 100.0f));
            app->size_text += L" \u00B7 " + std::to_wstring(pct) + L"%";
        }
    }
    if (app->main_hwnd && !IsRectEmpty(&app->size_rect)) {
        InvalidateRect(app->main_hwnd, &app->size_rect, FALSE);
    }
}

constexpr UINT_PTR kTimerSmoothScroll = 1;
constexpr UINT kSmoothScrollIntervalMs = 8;

void ensure_smooth_timer(AppState* app) {
    if (!app || !app->preview_hwnd) return;
    if (!app->timer_period_active) {
        timeBeginPeriod(1);
        app->timer_period_active = true;
    }
    if (!app->smooth_scroll_active) {
        app->smooth_scroll_active = true;
        app->smooth_scroll_last_tick = GetTickCount64();
        SetTimer(app->preview_hwnd, kTimerSmoothScroll, kSmoothScrollIntervalMs, nullptr);
    }
}

void rebuild_preview(AppState* app);
void update_export_size_label(AppState* app);

void stop_smooth_scroll(AppState* app, bool snap_to_target) {
    if (!app) return;
    if (app->smooth_scroll_active && app->preview_hwnd) {
        KillTimer(app->preview_hwnd, kTimerSmoothScroll);
    }
    app->smooth_scroll_active = false;
    if (app->timer_period_active) {
        timeEndPeriod(1);
        app->timer_period_active = false;
    }
    app->smooth_zoom_has_anchor = false;
    if (snap_to_target) {
        bool prev_hi = (app->last_preview.pixel_width > static_cast<UINT>(app->last_preview.logical_width));
        bool next_hi = (app->preview_target_zoom > 1.25f);
        app->preview_zoom = app->preview_target_zoom;
        app->preview_pan_x = app->preview_target_pan_x;
        app->preview_pan_y = app->preview_target_pan_y;
        if (app->last_preview.bitmap && prev_hi != next_hi) {
            rebuild_preview(app);
        } else {
            update_export_size_label(app);
            if (app->preview_hwnd) {
                InvalidateRect(app->preview_hwnd, nullptr, FALSE);
            }
        }
    } else {
        app->preview_target_zoom = app->preview_zoom;
        app->preview_target_pan_x = app->preview_pan_x;
        app->preview_target_pan_y = app->preview_pan_y;
    }
}

void reset_preview_view(AppState* app) {
    if (!app) return;
    stop_smooth_scroll(app, false);
    app->preview_zoom = 1.0f;
    app->preview_target_zoom = 1.0f;
    app->preview_pan_x = 0.0f;
    app->preview_pan_y = 0.0f;
    app->preview_target_pan_x = 0.0f;
    app->preview_target_pan_y = 0.0f;
    app->preview_dragging = false;
}

void rebuild_preview(AppState* app) {
    app->preview_d2d_bmp.Reset();
    app->last_preview = {};

    if (!app->tweet.has_value() || !app->render_session.has_tweet()) {
        update_export_size_label(app);
        if (app->preview_hwnd) InvalidateRect(app->preview_hwnd, nullptr, FALSE);
        return;
    }

    try {
        ttp::RenderOptions preview_opts = app->options;
        // Fast 1x logical preview at fit scale; upgrade to 2x when zoomed in past 1.25x for crisp text
        preview_opts.scale = (app->preview_zoom > 1.25f) ? 2 : 1;
        app->last_preview = app->render_session.render(preview_opts);
        update_export_size_label(app);
    } catch (const std::exception& ex) {
        set_status(app, L"渲染失败：" + ttp::utf8_to_utf16(ex.what()), kRgbError);
    }

    if (app->preview_hwnd) {
        InvalidateRect(app->preview_hwnd, nullptr, FALSE);
    }
}

std::string tweet_cache_key(const ttp::TweetData& t) {
    if (!t.tweet_id.empty() && t.tweet_id != "post") return "id:" + t.tweet_id;
    if (!t.tweet_url.empty()) return "url:" + t.tweet_url;
    return "txt:" + t.text;
}

std::string quoted_cache_key(const ttp::QuotedTweet& q) {
    if (!q.tweet_id.empty() && q.tweet_id != "post") return "id:" + q.tweet_id;
    if (!q.tweet_url.empty()) return "url:" + q.tweet_url;
    return "qtxt:" + q.text;
}

bool is_zh_or_non_linguistic_lang(const std::string& raw_lang) {
    std::string lang;
    for (char c : raw_lang) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lang == "zh" || lang == "zh-cn" || lang == "zh-tw" ||
           lang == "zh-hans" || lang == "zh-hant" ||
           lang == "zxx" || lang == "qme" || lang == "qam" || lang == "art";
}

bool has_translatable_words(const std::string& text) {
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isspace(c)) {
            ++i;
            continue;
        }
        if (c == '@') {
            while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) ++i;
            continue;
        }
        if (text.compare(i, 7, "http://") == 0 || text.compare(i, 8, "https://") == 0) {
            while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) ++i;
            continue;
        }
        if (std::isalpha(c) || c >= 0xC0) return true;
        ++i;
    }
    return false;
}

bool needs_zh_translation(const std::string& lang, const std::string& text) {
    return !is_zh_or_non_linguistic_lang(lang) && has_translatable_words(text);
}

void clear_all_translations(ttp::TweetData& t) {
    t.translation.reset();
    if (t.quoted.has_value()) t.quoted->translation.reset();
    for (auto& p : t.parent_chain) {
        p.translation.reset();
        if (p.quoted.has_value()) p.quoted->translation.reset();
    }
}

size_t apply_cached_translations_to_tweet(
    ttp::TweetData& t,
    const std::unordered_map<std::string, ttp::TweetTranslation>& cache,
    bool show_replies
) {
    size_t applied = 0;
    auto lookup = [&](const std::string& key, std::optional<ttp::TweetTranslation>& dst) {
        auto it = cache.find(key);
        if (it != cache.end() && !it->second.text.empty()) {
            dst = it->second;
            ++applied;
        } else {
            dst.reset();
        }
    };
    lookup(tweet_cache_key(t), t.translation);
    if (t.quoted.has_value()) {
        lookup(quoted_cache_key(*t.quoted), t.quoted->translation);
    }
    if (show_replies) {
        for (auto& p : t.parent_chain) {
            lookup(tweet_cache_key(p), p.translation);
            if (p.quoted.has_value()) {
                lookup(quoted_cache_key(*p.quoted), p.quoted->translation);
            }
        }
    }
    return applied;
}

void record_existing_translations(
    const ttp::TweetData& t,
    std::unordered_map<std::string, ttp::TweetTranslation>& cache
) {
    if (t.translation.has_value() && !t.translation->text.empty()) {
        cache[tweet_cache_key(t)] = *t.translation;
    }
    if (t.quoted.has_value() && t.quoted->translation.has_value() && !t.quoted->translation->text.empty()) {
        cache[quoted_cache_key(*t.quoted)] = *t.quoted->translation;
    }
    for (const auto& p : t.parent_chain) {
        if (p.translation.has_value() && !p.translation->text.empty()) {
            cache[tweet_cache_key(p)] = *p.translation;
        }
        if (p.quoted.has_value() && p.quoted->translation.has_value() && !p.quoted->translation->text.empty()) {
            cache[quoted_cache_key(*p.quoted)] = *p.quoted->translation;
        }
    }
}

void apply_translation_view(AppState* app, bool show_translation) {
    if (!app || !app->tweet.has_value()) return;
    if (show_translation) {
        size_t cnt = apply_cached_translations_to_tweet(
            *app->tweet, app->cached_translations_by_id, app->options.show_replies
        );
        app->showing_translation = (cnt > 0);
    } else {
        clear_all_translations(*app->tweet);
        app->showing_translation = false;
    }
    app->render_session.set_translations_from(*app->tweet);
    sync_controls_ui(app);
    rebuild_preview(app);
}

void toggle_or_fetch_translation(AppState* app) {
    if (!app || !app->tweet.has_value() || app->is_fetching || app->is_translating) return;

    if (app->showing_translation) {
        apply_translation_view(app, false);
        set_status(app, L"已还原原文（译文已缓存，再次点击可直接切换）", kRgbSuccess);
        return;
    }

    struct TranslateTargetJob {
        std::string cache_key;
        std::string fetch_target;
        std::string api_url;
        bool strip_tco = false;
    };
    std::vector<TranslateTargetJob> pending_jobs;
    std::unordered_set<std::string> seen_keys;
    bool any_translatable = false;
    size_t cache_hits = 0;

    auto consider = [&](const std::string& key, const std::string& lang, const std::string& text,
                        const std::string& user, const std::string& url, const std::string& id, bool strip_tco) {
        if (!needs_zh_translation(lang, text)) return;
        std::string target = !url.empty() ? url : id;
        if (target.empty()) return;
        any_translatable = true;
        if (!seen_keys.insert(key).second) return;
        if (auto it = app->cached_translations_by_id.find(key);
            it != app->cached_translations_by_id.end() && !it->second.text.empty()) {
            ++cache_hits;
            return;
        }
        pending_jobs.push_back({
            key, target, ttp::build_fxtwitter_status_url(user, url, id, "zh"), strip_tco
        });
    };

    const auto& tw = *app->tweet;
    bool show_chain = app->options.show_replies && !tw.parent_chain.empty();
    consider(tweet_cache_key(tw), tw.lang,
             (show_chain && !tw.reply_text.empty()) ? tw.reply_text : tw.text,
             tw.author.username, tw.tweet_url, tw.tweet_id, !tw.media.empty());
    if (tw.quoted.has_value()) {
        const auto& q = *tw.quoted;
        consider(quoted_cache_key(q), q.lang, q.text, q.author.username, q.tweet_url, q.tweet_id, false);
    }
    if (show_chain) {
        for (const auto& p : tw.parent_chain) {
            consider(tweet_cache_key(p), p.lang,
                     !p.reply_text.empty() ? p.reply_text : p.text,
                     p.author.username, p.tweet_url, p.tweet_id, !p.media.empty());
            if (p.quoted.has_value()) {
                const auto& pq = *p.quoted;
                consider(quoted_cache_key(pq), pq.lang, pq.text, pq.author.username, pq.tweet_url, pq.tweet_id, false);
            }
        }
    }

    if (!any_translatable) {
        set_status(app, L"当前推文及上下文均为中文，无需翻译", kRgbTextMuted);
        return;
    }

    if (pending_jobs.empty()) {
        apply_translation_view(app, true);
        if (app->showing_translation) {
            set_status(app, L"已切换中文译文（已命中缓存）", kRgbSuccess);
        } else {
            set_status(app, L"未获取到中文译文，可稍后再试", kRgbError);
        }
        return;
    }

    app->is_translating = true;
    uint64_t req_id = app->next_request_id++;
    app->active_translate_request_id = req_id;
    std::string root_key = tweet_cache_key(tw);
    sync_controls_ui(app);

    std::wstring status_msg = L"正在请求中文译文";
    if (pending_jobs.size() > 1) {
        status_msg += L"（共 " + std::to_wstring(pending_jobs.size()) + L" 条）";
    }
    status_msg += L"...";
    if (!pending_jobs.front().api_url.empty()) {
        status_msg += L" " + ttp::utf8_to_utf16(pending_jobs.front().api_url);
    }
    set_status(app, status_msg);

    HWND hwnd = app->main_hwnd;
    std::thread([hwnd, req_id, root_key, jobs = std::move(pending_jobs)]() {
        auto* msg = new TranslateResultMsg();
        msg->request_id = req_id;
        msg->root_key = root_key;
        try {
            auto status_cb = [hwnd, req_id](const std::string& utf8_status) {
                auto* ws = new std::wstring(ttp::utf8_to_utf16(utf8_status));
                if (!PostMessageW(hwnd, WM_APP_FETCH_STATUS, static_cast<WPARAM>(req_id),
                                  reinterpret_cast<LPARAM>(ws))) {
                    delete ws;
                }
            };

            std::vector<std::future<std::optional<ttp::TweetTranslation>>> futs;
            futs.reserve(jobs.size());
            for (size_t i = 0; i < jobs.size(); ++i) {
                const auto& j = jobs[i];
                auto cb = (i == 0) ? status_cb : ttp::FetchStatusCallback{};
                futs.push_back(std::async(std::launch::async, [j, cb]() {
                    return ttp::fetch_tweet_translation(j.fetch_target, "zh", j.strip_tco, cb);
                }));
            }

            std::string first_err;
            for (size_t i = 0; i < jobs.size(); ++i) {
                try {
                    auto tr = futs[i].get();
                    if (tr.has_value() && !tr->text.empty()) {
                        msg->translations[jobs[i].cache_key] = std::move(*tr);
                    }
                } catch (const std::exception& ex) {
                    if (first_err.empty()) first_err = ex.what();
                }
            }

            if (msg->translations.empty() && !first_err.empty()) {
                msg->error = first_err;
                PostMessageW(hwnd, WM_APP_TRANSLATE_ERR, 0, reinterpret_cast<LPARAM>(msg));
            } else {
                PostMessageW(hwnd, WM_APP_TRANSLATE_OK, 0, reinterpret_cast<LPARAM>(msg));
            }
        } catch (const std::exception& ex) {
            msg->error = ex.what();
            PostMessageW(hwnd, WM_APP_TRANSLATE_ERR, 0, reinterpret_cast<LPARAM>(msg));
        }
    }).detach();
}

void start_fetch(AppState* app, const std::string& raw_url) {
    if (app->is_fetching || app->is_translating) return;
    std::string trimmed = raw_url;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(0, 1);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
    if (trimmed.empty()) {
        set_status(app, L"请先输入 X / Twitter 推文链接", kRgbError);
        return;
    }

    app->is_fetching = true;
    uint64_t req_id = app->next_request_id++;
    app->active_request_id = req_id;
    app->active_translate_request_id = 0;
    sync_controls_ui(app);
    if (app->preview_hwnd) InvalidateRect(app->preview_hwnd, nullptr, FALSE);
    std::wstring status_msg = L"正在拉取推文、上下文回复与图片...";
    try {
        std::string normalized = ttp::normalize_tweet_url(trimmed);
        std::string api_url = ttp::build_fxtwitter_status_url("", normalized, "");
        if (!api_url.empty()) {
            status_msg += L" " + ttp::utf8_to_utf16(api_url);
        }
    } catch (...) {
    }
    set_status(app, status_msg);

    HWND hwnd = app->main_hwnd;
    std::thread([hwnd, req_id, trimmed]() {
        auto* msg = new FetchResultMsg();
        msg->request_id = req_id;
        try {
            auto status_cb = [hwnd, req_id](const std::string& utf8_status) {
                auto* ws = new std::wstring(ttp::utf8_to_utf16(utf8_status));
                if (!PostMessageW(hwnd, WM_APP_FETCH_STATUS, static_cast<WPARAM>(req_id),
                                  reinterpret_cast<LPARAM>(ws))) {
                    delete ws;
                }
            };
            msg->tweet = ttp::fetch_tweet_data(trimmed, true, true, true, true, "", status_cb);
            PostMessageW(hwnd, WM_APP_FETCH_OK, 0, reinterpret_cast<LPARAM>(msg));
        } catch (const std::exception& ex) {
            msg->error = ex.what();
            PostMessageW(hwnd, WM_APP_FETCH_ERR, 0, reinterpret_cast<LPARAM>(msg));
        }
    }).detach();
}

void create_dw_format_for_font(
    AppState* app,
    const std::wstring& family,
    IDWriteFontCollection* collection,
    float size_px,
    DWRITE_FONT_WEIGHT weight,
    IDWriteTextFormat** out_fmt
) {
    const wchar_t* fam_name = family.empty() ? app->ui_font_family.c_str() : family.c_str();
    IDWriteFontCollection* col = family.empty() ? app->ui_font_col.Get() : collection;
    HRESULT hr = app->dw_factory->CreateTextFormat(
        fam_name,
        col,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        size_px,
        L"zh-CN",
        out_fmt
    );
    if ((FAILED(hr) || !*out_fmt) && (col != app->ui_font_col.Get() || family != app->ui_font_family)) {
        hr = app->dw_factory->CreateTextFormat(
            app->ui_font_family.c_str(), app->ui_font_col.Get(), weight,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size_px, L"zh-CN", out_fmt
        );
    }
    if ((FAILED(hr) || !*out_fmt) && app->ui_font_col) {
        app->dw_factory->CreateTextFormat(
            L"Microsoft YaHei UI", nullptr, weight,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size_px, L"zh-CN", out_fmt
        );
    }
}

void configure_ui_dc_rt(AppState* app) {
    if (!app || !app->dc_rt) return;
    app->dc_rt->SetDpi(static_cast<float>(app->dpi), static_cast<float>(app->dpi));
    // Subpixel ClearType with Y-symmetric smoothing keeps unhinted CJK UI text crisp
    app->dc_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (app->ui_render_params) {
        app->dc_rt->SetTextRenderingParams(app->ui_render_params.Get());
    }
}

void draw_dw_text_styled(
    AppState* app,
    const std::wstring& text,
    const std::wstring& family,
    IDWriteFontCollection* collection,
    const D2D1_RECT_F& rect,
    float size_px,
    DWRITE_FONT_WEIGHT weight,
    D2D1_COLOR_F color,
    DWRITE_TEXT_ALIGNMENT h_align = DWRITE_TEXT_ALIGNMENT_LEADING,
    DWRITE_PARAGRAPH_ALIGNMENT v_align = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
    bool single_line_ellipsis = false,
    ID2D1RenderTarget* target_rt = nullptr
) {
    ID2D1RenderTarget* rt = target_rt ? target_rt : (app ? app->dc_rt.Get() : nullptr);
    if (text.empty() || !app || !rt || !app->dw_factory) return;
    ComPtr<IDWriteTextFormat> fmt;
    create_dw_format_for_font(app, family, collection, size_px, weight, &fmt);
    if (!fmt) return;

    fmt->SetTextAlignment(h_align);
    fmt->SetParagraphAlignment(v_align);
    if (single_line_ellipsis) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(app->dw_factory->CreateEllipsisTrimmingSign(fmt.Get(), &ellipsis))) {
            DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt->SetTrimming(&trimming, ellipsis.Get());
        }
    }

    ComPtr<ID2D1SolidColorBrush> br;
    rt->CreateSolidColorBrush(color, &br);
    if (br) {
        rt->DrawText(
            text.c_str(), static_cast<UINT32>(text.size()), fmt.Get(),
            rect, br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT
        );
    }
}

void draw_ui_dw_text(
    AppState* app,
    const std::wstring& text,
    const D2D1_RECT_F& rect,
    float size_px,
    DWRITE_FONT_WEIGHT weight,
    D2D1_COLOR_F color,
    DWRITE_TEXT_ALIGNMENT h_align = DWRITE_TEXT_ALIGNMENT_LEADING,
    DWRITE_PARAGRAPH_ALIGNMENT v_align = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
    bool single_line_ellipsis = false,
    ID2D1RenderTarget* target_rt = nullptr
) {
    draw_dw_text_styled(
        app, text, app->ui_font_family, app->ui_font_col.Get(),
        rect, size_px, weight, color, h_align, v_align, single_line_ellipsis, target_rt
    );
}

void draw_font_combo_item(AppState* app, const DRAWITEMSTRUCT* dis) {
    if (!app || !app->dc_rt || !dis) return;
    RECT rc = dis->rcItem;
    int w_px = rc.right - rc.left;
    int h_px = rc.bottom - rc.top;
    if (w_px <= 0 || h_px <= 0) return;

    ScopedD2DBitmapDC mem(dis->hDC, w_px, h_px);
    if (!mem.valid()) return;

    bool in_edit_box = (dis->itemState & ODS_COMBOBOXEDIT) != 0;
    if (in_edit_box) {
        // Preserve native themed combo button fill behind text to match the chevron area cleanly
        BitBlt(mem.mem_dc, 0, 0, w_px, h_px, dis->hDC, rc.left, rc.top, SRCCOPY);
    }

    RECT bind_rc = mem.rect();
    if (SUCCEEDED(app->dc_rt->BindDC(mem.mem_dc, &bind_rc))) {
        float scale = static_cast<float>(app->dpi) / 96.0f;
        float w = static_cast<float>(w_px) / scale;
        float h = static_cast<float>(h_px) / scale;

        configure_ui_dc_rt(app);
        app->dc_rt->BeginDraw();

        if (!in_edit_box) {
            app->dc_rt->Clear(d2d_rgb(0xFF, 0xFF, 0xFF));
        }

        if (dis->itemID != static_cast<UINT>(-1) && dis->itemID < app->combo_fonts.size()) {
            const ComboFontEntry& entry = app->combo_fonts[dis->itemID];
            bool selected = !in_edit_box && ((dis->itemState & ODS_SELECTED) != 0);
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            // Track committed selection separately: Win32 ComboLBox moves LB_GETCURSEL while hovering before redrawing old items
            bool is_current = !in_edit_box && (app->committed_font_idx >= 0 &&
                                               static_cast<UINT>(app->committed_font_idx) == dis->itemID);

            if (!in_edit_box) {
                if (selected || is_current) {
                    ComPtr<ID2D1SolidColorBrush> br_pill;
                    app->dc_rt->CreateSolidColorBrush(
                        selected ? d2d_rgb(0xEB, 0xF5, 0xFF) : d2d_rgb(0xF8, 0xFA, 0xFC),
                        &br_pill
                    );
                    if (br_pill) {
                        app->dc_rt->FillRoundedRectangle(
                            D2D1::RoundedRect({3.0f, 1.5f, w - 3.0f, h - 1.5f}, 6.0f, 6.0f),
                            br_pill.Get()
                        );
                    }
                }
                if (is_current) {
                    ComPtr<ID2D1SolidColorBrush> br_bar;
                    app->dc_rt->CreateSolidColorBrush(d2d_rgb(0x1D, 0x9B, 0xF0), &br_bar);
                    if (br_bar) {
                        app->dc_rt->FillRoundedRectangle(
                            D2D1::RoundedRect({7.0f, 6.0f, 9.5f, h - 6.0f}, 1.25f, 1.25f),
                            br_bar.Get()
                        );
                    }
                }
            }

            D2D1_COLOR_F fg = disabled ? d2d_rgb(0x94, 0xA3, 0xB8)
                                       : ((selected || is_current) ? d2d_rgb(0x0F, 0x14, 0x19) : d2d_rgb(0x1E, 0x29, 0x3B));
            const std::wstring& label_family = entry.use_ui_for_label ? app->ui_font_family : entry.preview_family;
            IDWriteFontCollection* label_col = entry.use_ui_for_label ? app->ui_font_col.Get() : entry.preview_collection.Get();

            if (in_edit_box) {
                draw_dw_text_styled(
                    app, entry.label, label_family, label_col,
                    D2D1::RectF(4.0f, -2.0f, w - 2.0f, h + 2.0f),
                    13.0f, DWRITE_FONT_WEIGHT_NORMAL, fg,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                );
            } else {
                const std::wstring& sample = entry.preview_sample;

                float pad_l = 15.0f;
                float pad_r = 10.0f;
                float sample_w = 52.0f;
                float label_r = sample.empty() ? (w - pad_r) : std::max(pad_l + 40.0f, w - pad_r - sample_w - 6.0f);

                draw_dw_text_styled(
                    app, entry.label, label_family, label_col,
                    D2D1::RectF(pad_l, -3.0f, label_r, h + 3.0f),
                    13.5f, DWRITE_FONT_WEIGHT_NORMAL, fg,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                );

                if (!sample.empty()) {
                    draw_dw_text_styled(
                        app, sample, entry.preview_family, entry.preview_collection.Get(),
                        D2D1::RectF(label_r + 4.0f, -3.0f, w - pad_r, h + 3.0f),
                        13.0f, DWRITE_FONT_WEIGHT_NORMAL, d2d_rgb(0x64, 0x74, 0x8B),
                        DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                    );
                }
            }
        }

        app->dc_rt->EndDraw();
    }

    BitBlt(dis->hDC, rc.left, rc.top, w_px, h_px, mem.mem_dc, 0, 0, SRCCOPY);
}

void draw_owner_button(AppState* app, const DRAWITEMSTRUCT* dis) {
    if (!app || !app->dc_rt) return;
    HWND hwnd = dis->hwndItem;
    auto* vis = reinterpret_cast<ButtonVisual*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!vis) return;

    RECT rc = dis->rcItem;
    int w_px = rc.right - rc.left;
    int h_px = rc.bottom - rc.top;
    if (w_px <= 0 || h_px <= 0) return;
    if (FAILED(app->dc_rt->BindDC(dis->hDC, &rc))) return;

    float scale = static_cast<float>(app->dpi) / 96.0f;
    float w = static_cast<float>(w_px) / scale;
    float h = static_cast<float>(h_px) / scale;

    configure_ui_dc_rt(app);
    app->dc_rt->BeginDraw();

    if (vis->kind == ButtonVisual::Kind::Primary || vis->kind == ButtonVisual::Kind::Secondary) {
        app->dc_rt->Clear(vis->on_card_bg ? d2d_rgb(0xFF, 0xFF, 0xFF) : d2d_rgb(0xF6, 0xF7, 0xF9));
    } else if (vis->kind == ButtonVisual::Kind::Segment) {
        app->dc_rt->Clear(d2d_rgb(0xF1, 0xF3, 0xF5));
    } else {
        app->dc_rt->Clear(d2d_rgb(0xFF, 0xFF, 0xFF));
    }

    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    if (vis->kind == ButtonVisual::Kind::Swatch) {
        float cx = w * 0.5f;
        float cy = h * 0.5f;
        float r = std::min(w, h) * 0.5f - 4.0f;

        if (vis->active) {
            ComPtr<ID2D1SolidColorBrush> br_ring;
            app->dc_rt->CreateSolidColorBrush(d2d_rgb(0x1D, 0x9B, 0xF0), &br_ring);
            app->dc_rt->DrawEllipse(D2D1::Ellipse({cx, cy}, r + 2.5f, r + 2.5f), br_ring.Get(), 2.0f);
        }

        if (vis->preset.is_gradient) {
            D2D1_GRADIENT_STOP stops[] = {
                {0.0f, d2d_rgba(vis->preset.start_color)},
                {1.0f, d2d_rgba(vis->preset.end_color)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            app->dc_rt->CreateGradientStopCollection(stops, 2, &sc);
            ComPtr<ID2D1LinearGradientBrush> grad;
            app->dc_rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties({cx - r * 0.7f, cy - r * 0.7f},
                                                    {cx + r * 0.7f, cy + r * 0.7f}),
                sc.Get(), &grad
            );
            app->dc_rt->FillEllipse(D2D1::Ellipse({cx, cy}, r, r), grad.Get());
        } else {
            ComPtr<ID2D1SolidColorBrush> br_fill;
            app->dc_rt->CreateSolidColorBrush(d2d_rgba(vis->preset.start_color), &br_fill);
            app->dc_rt->FillEllipse(D2D1::Ellipse({cx, cy}, r, r), br_fill.Get());
        }

        ComPtr<ID2D1SolidColorBrush> br_border;
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0x00, 0x00, 0x00, 0.12f), &br_border);
        app->dc_rt->DrawEllipse(D2D1::Ellipse({cx, cy}, r, r), br_border.Get(), 1.0f);
    } else if (vis->kind == ButtonVisual::Kind::Switch) {
        draw_ui_dw_text(app, vis->label, D2D1::RectF(0.0f, 0.0f, w - 44.0f, h),
                        13.0f, DWRITE_FONT_WEIGHT_NORMAL, d2d_rgb(0x0F, 0x14, 0x19));

        float sw_w = 34.0f;
        float sw_h = 18.0f;
        float sx = w - sw_w - 1.0f;
        float sy = (h - sw_h) * 0.5f;

        float t = std::clamp(vis->switch_pos_init ? vis->switch_pos : (vis->active ? 1.0f : 0.0f), 0.0f, 1.0f);
        auto lerp_c = [&](float a, float b) { return (a + (b - a) * t) / 255.0f; };
        D2D1_COLOR_F track_col = D2D1::ColorF(
            lerp_c(0xCB, 0x1D),
            lerp_c(0xD5, 0x9B),
            lerp_c(0xE1, 0xF0),
            1.0f
        );

        ComPtr<ID2D1SolidColorBrush> br_track, br_thumb;
        app->dc_rt->CreateSolidColorBrush(track_col, &br_track);
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &br_thumb);

        app->dc_rt->FillRoundedRectangle(
            D2D1::RoundedRect({sx, sy, sx + sw_w, sy + sw_h}, sw_h * 0.5f, sw_h * 0.5f), br_track.Get());

        float thumb_r = 7.0f;
        float min_cx = sx + 2.0f + thumb_r;
        float max_cx = sx + sw_w - 2.0f - thumb_r;
        float thumb_cx = min_cx + (max_cx - min_cx) * t;
        app->dc_rt->FillEllipse(D2D1::Ellipse({thumb_cx, sy + sw_h * 0.5f}, thumb_r, thumb_r), br_thumb.Get());
    } else if (vis->kind == ButtonVisual::Kind::Segment) {
        if (vis->active) {
            ComPtr<ID2D1SolidColorBrush> br_pill, br_bd;
            app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &br_pill);
            app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xDF, 0xE3, 0xE8), &br_bd);
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect({0.5f, 0.5f, w - 0.5f, h - 0.5f}, 6.0f, 6.0f);
            app->dc_rt->FillRoundedRectangle(rr, br_pill.Get());
            app->dc_rt->DrawRoundedRectangle(rr, br_bd.Get(), 1.0f);
        } else if (pressed) {
            ComPtr<ID2D1SolidColorBrush> br_press;
            app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xE4, 0xE7, 0xEC), &br_press);
            app->dc_rt->FillRoundedRectangle(D2D1::RoundedRect({0.5f, 0.5f, w - 0.5f, h - 0.5f}, 6.0f, 6.0f),
                                             br_press.Get());
        }

        draw_ui_dw_text(
            app, vis->label, D2D1::RectF(2.0f, 0.0f, w - 2.0f, h), 12.5f,
            vis->active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            vis->active ? d2d_rgb(0x0F, 0x14, 0x19) : d2d_rgb(0x53, 0x64, 0x71),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    } else {
        float radius = 9.0f;
        D2D1_COLOR_F bg, border, fg;
        if (vis->kind == ButtonVisual::Kind::Primary) {
            bg = disabled ? d2d_rgb(0x1D, 0x9B, 0xF0, 0.45f)
                          : (pressed ? d2d_rgb(0x18, 0x79, 0xBD) : d2d_rgb(0x1D, 0x9B, 0xF0));
            border = bg;
            fg = d2d_rgb(0xFF, 0xFF, 0xFF);
        } else if (vis->active && !disabled) {
            bg = pressed ? d2d_rgb(0xDB, 0xEE, 0xFC) : d2d_rgb(0xE8, 0xF5, 0xFD);
            border = d2d_rgb(0x1D, 0x9B, 0xF0);
            fg = d2d_rgb(0x1D, 0x9B, 0xF0);
        } else {
            bg = pressed ? d2d_rgb(0xF1, 0xF5, 0xF9) : d2d_rgb(0xFF, 0xFF, 0xFF);
            border = disabled ? d2d_rgb(0xE8, 0xEC, 0xF0) : d2d_rgb(0xD5, 0xDC, 0xE3);
            fg = disabled ? d2d_rgb(0x94, 0xA3, 0xB8) : d2d_rgb(0x0F, 0x14, 0x19);
        }

        ComPtr<ID2D1SolidColorBrush> br_bg, br_bd;
        app->dc_rt->CreateSolidColorBrush(bg, &br_bg);
        app->dc_rt->CreateSolidColorBrush(border, &br_bd);

        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect({0.5f, 0.5f, w - 0.5f, h - 0.5f}, radius, radius);
        app->dc_rt->FillRoundedRectangle(rr, br_bg.Get());
        if (vis->kind != ButtonVisual::Kind::Primary) {
            app->dc_rt->DrawRoundedRectangle(rr, br_bd.Get(), 1.0f);
        }

        if (vis->split_dropdown) {
            float drop_w = 24.0f;
            ComPtr<ID2D1SolidColorBrush> br_fg;
            app->dc_rt->CreateSolidColorBrush(fg, &br_fg);
            if (br_bd) {
                app->dc_rt->DrawLine({w - drop_w, 7.0f}, {w - drop_w, h - 7.0f}, br_bd.Get(), 1.0f);
            }
            draw_ui_dw_text(app, vis->label, D2D1::RectF(4.0f, 0.0f, w - drop_w, h),
                            13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fg, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (br_fg) {
                float cx = w - drop_w * 0.5f;
                float cy = h * 0.5f + 0.5f;
                app->dc_rt->DrawLine({cx - 3.8f, cy - 1.8f}, {cx, cy + 2.2f}, br_fg.Get(), 1.5f);
                app->dc_rt->DrawLine({cx, cy + 2.2f}, {cx + 3.8f, cy - 1.8f}, br_fg.Get(), 1.5f);
            }
        } else {
            draw_ui_dw_text(app, vis->label, D2D1::RectF(4.0f, 0.0f, w - 4.0f, h),
                            13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fg, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }

    app->dc_rt->EndDraw();
}

float compute_preview_fit_scale(const AppState* app, float view_w, float view_h) {
    if (!app || !app->last_preview.bitmap ||
        app->last_preview.logical_width <= 0 || app->last_preview.logical_height <= 0) {
        return 1.0f;
    }
    float margin = 24.0f;
    float avail_w = std::max(20.0f, view_w - margin * 2.0f);
    float avail_h = std::max(20.0f, view_h - margin * 2.0f);
    float max_logical_fit = std::min(
        avail_w / static_cast<float>(app->last_preview.logical_width),
        avail_h / static_cast<float>(app->last_preview.logical_height)
    );
    return std::min(1.0f, max_logical_fit);
}

void clamp_preview_pan(AppState* app, float view_w, float view_h) {
    if (!app || !app->last_preview.bitmap) {
        app->preview_pan_x = 0.0f;
        app->preview_pan_y = 0.0f;
        app->preview_target_pan_x = 0.0f;
        app->preview_target_pan_y = 0.0f;
        return;
    }
    float eff = compute_preview_fit_scale(app, view_w, view_h) * app->preview_zoom;
    float draw_w = static_cast<float>(app->last_preview.logical_width) * eff;
    float draw_h = static_cast<float>(app->last_preview.logical_height) * eff;
    float max_x = (draw_w > view_w) ? ((draw_w - view_w) * 0.5f + 24.0f) : 0.0f;
    float max_y = (draw_h > view_h) ? ((draw_h - view_h) * 0.5f + 24.0f) : 0.0f;
    app->preview_pan_x = std::clamp(app->preview_pan_x, -max_x, max_x);
    app->preview_pan_y = std::clamp(app->preview_pan_y, -max_y, max_y);
    app->preview_target_pan_x = std::clamp(app->preview_target_pan_x, -max_x, max_x);
    app->preview_target_pan_y = std::clamp(app->preview_target_pan_y, -max_y, max_y);
}

void zoom_preview_to(AppState* app, float next_zoom, const POINT* client_pt = nullptr) {
    if (!app || !app->last_preview.bitmap || !app->preview_hwnd) return;
    next_zoom = std::clamp(next_zoom, 0.25f, 6.0f);
    float cmp_zoom = app->smooth_scroll ? app->preview_target_zoom : app->preview_zoom;
    if (std::abs(next_zoom - 1.0f) < 0.03f && std::abs(cmp_zoom - 1.0f) > 0.01f) {
        next_zoom = 1.0f;
    }

    if (app->smooth_scroll) {
        app->preview_target_zoom = next_zoom;
        if (client_pt) {
            app->smooth_zoom_has_anchor = true;
            app->smooth_zoom_anchor = *client_pt;
        } else {
            app->smooth_zoom_has_anchor = false;
        }
        ensure_smooth_timer(app);
        return;
    }

    stop_smooth_scroll(app, false);
    RECT rc{};
    GetClientRect(app->preview_hwnd, &rc);
    float scale = static_cast<float>(app->dpi) / 96.0f;
    float view_w = std::max(1.0f, static_cast<float>(rc.right - rc.left) / scale);
    float view_h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top) / scale);

    float fit_scale = compute_preview_fit_scale(app, view_w, view_h);
    float old_eff = fit_scale * app->preview_zoom;
    float new_eff = fit_scale * next_zoom;

    if (client_pt && old_eff > 0.0f) {
        float mx = static_cast<float>(client_pt->x) / scale;
        float my = static_cast<float>(client_pt->y) / scale;
        float cx = view_w * 0.5f + app->preview_pan_x;
        float cy = view_h * 0.5f + app->preview_pan_y;
        float ratio = new_eff / old_eff;
        app->preview_pan_x = mx - view_w * 0.5f - (mx - cx) * ratio;
        app->preview_pan_y = my - view_h * 0.5f - (my - cy) * ratio;
    }

    bool prev_hi = (app->last_preview.pixel_width > static_cast<UINT>(app->last_preview.logical_width));
    bool next_hi = (next_zoom > 1.25f);
    app->preview_zoom = next_zoom;
    app->preview_target_zoom = next_zoom;
    clamp_preview_pan(app, view_w, view_h);
    app->preview_target_pan_x = app->preview_pan_x;
    app->preview_target_pan_y = app->preview_pan_y;

    if (prev_hi != next_hi) {
        rebuild_preview(app);
    } else {
        update_export_size_label(app);
        InvalidateRect(app->preview_hwnd, nullptr, FALSE);
    }
}

void create_checker_brush(ID2D1RenderTarget* rt, ComPtr<ID2D1BitmapBrush>& out_brush) {
    if (!rt) return;
    constexpr UINT32 kCell = 12;
    constexpr UINT32 kSize = kCell * 2;
    std::vector<uint32_t> pixels(kSize * kSize);
    for (UINT32 y = 0; y < kSize; ++y) {
        for (UINT32 x = 0; x < kSize; ++x) {
            bool odd = (((x / kCell) + (y / kCell)) & 1) == 1;
            pixels[y * kSize + x] = odd ? 0xFFEEF1F5u : 0xFFFCFDFEu;
        }
    }
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    ComPtr<ID2D1Bitmap> tile;
    if (SUCCEEDED(rt->CreateBitmap(D2D1::SizeU(kSize, kSize), pixels.data(), kSize * 4, &bp, &tile)) && tile) {
        D2D1_BITMAP_BRUSH_PROPERTIES bbp = D2D1::BitmapBrushProperties(
            D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
        );
        rt->CreateBitmapBrush(tile.Get(), &bbp, nullptr, &out_brush);
    }
}

void render_preview_to_rt(AppState* app, ID2D1RenderTarget* rt, float w, float h, bool is_hw_rt) {
    rt->BeginDraw();
    rt->Clear(d2d_rgb(0xF6, 0xF7, 0xF9));

    D2D1_ROUNDED_RECT frame_rr = D2D1::RoundedRect({0.5f, 0.5f, w - 0.5f, h - 0.5f}, 12.0f, 12.0f);
    ComPtr<ID2D1RoundedRectangleGeometry> frame_clip;
    if (is_hw_rt) {
        if (!app->preview_clip_geo || std::abs(app->preview_clip_w - w) > 0.1f || std::abs(app->preview_clip_h - h) > 0.1f) {
            app->preview_clip_geo.Reset();
            app->d2d_factory->CreateRoundedRectangleGeometry(frame_rr, &app->preview_clip_geo);
            app->preview_clip_w = w;
            app->preview_clip_h = h;
        }
        frame_clip = app->preview_clip_geo;
    } else {
        app->d2d_factory->CreateRoundedRectangleGeometry(frame_rr, &frame_clip);
    }

    if (frame_clip) {
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), frame_clip.Get()), nullptr);
    }

    if (app->last_preview.bitmap) {
        if (app->options.background == ttp::BackgroundKind::None) {
            ComPtr<ID2D1BitmapBrush> checker;
            if (is_hw_rt) {
                if (!app->preview_checker_brush) {
                    create_checker_brush(rt, app->preview_checker_brush);
                }
                checker = app->preview_checker_brush;
            } else {
                create_checker_brush(rt, checker);
            }
            if (checker) {
                rt->FillRectangle({0.0f, 0.0f, w, h}, checker.Get());
            }
        } else {
            ComPtr<ID2D1SolidColorBrush> br_stage;
            if (is_hw_rt) {
                if (!app->preview_stage_brush) {
                    rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &app->preview_stage_brush);
                }
                br_stage = app->preview_stage_brush;
            } else {
                rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &br_stage);
            }
            if (br_stage) rt->FillRectangle({0.0f, 0.0f, w, h}, br_stage.Get());
        }

        ComPtr<ID2D1Bitmap> bmp;
        if (is_hw_rt) {
            if (!app->preview_d2d_bmp) {
                rt->CreateBitmapFromWicBitmap(app->last_preview.bitmap.Get(), nullptr, &app->preview_d2d_bmp);
            }
            bmp = app->preview_d2d_bmp;
        } else {
            rt->CreateBitmapFromWicBitmap(app->last_preview.bitmap.Get(), nullptr, &bmp);
        }
        if (bmp) {
            float fit_scale = compute_preview_fit_scale(app, w, h);
            float eff_scale = fit_scale * app->preview_zoom;
            float draw_w = static_cast<float>(app->last_preview.logical_width) * eff_scale;
            float draw_h = static_cast<float>(app->last_preview.logical_height) * eff_scale;
            clamp_preview_pan(app, w, h);
            float dx = (w - draw_w) * 0.5f + app->preview_pan_x;
            float dy = (h - draw_h) * 0.5f + app->preview_pan_y;
            if (std::abs(eff_scale - 1.0f) < 0.001f &&
                app->preview_pan_x == 0.0f && app->preview_pan_y == 0.0f) {
                dx = std::floor(dx);
                dy = std::floor(dy);
            }
            rt->DrawBitmap(
                bmp.Get(),
                D2D1::RectF(dx, dy, dx + draw_w, dy + draw_h),
                1.0f,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
            );
        }
    } else {
        ComPtr<ID2D1SolidColorBrush> br_stage;
        if (is_hw_rt) {
            if (!app->preview_stage_brush) {
                rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &app->preview_stage_brush);
            }
            br_stage = app->preview_stage_brush;
        } else {
            rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &br_stage);
        }
        if (br_stage) rt->FillRectangle({0.0f, 0.0f, w, h}, br_stage.Get());

        const wchar_t* hint = app->is_fetching
            ? L"正在拉取推文、上下文回复与图片..."
            : L"在上方粘贴 X 推文链接，点击「生成图片」";
        draw_ui_dw_text(app, hint, D2D1::RectF(24.0f, 0.0f, w - 24.0f, h),
                        14.5f, DWRITE_FONT_WEIGHT_NORMAL, d2d_rgb(0x94, 0xA3, 0xB8),
                        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, rt);
    }

    if (frame_clip) {
        rt->PopLayer();
    }

    ComPtr<ID2D1SolidColorBrush> br_border;
    if (is_hw_rt) {
        if (!app->preview_border_brush) {
            rt->CreateSolidColorBrush(d2d_rgb(0xE2, 0xE8, 0xF0), &app->preview_border_brush);
        }
        br_border = app->preview_border_brush;
    } else {
        rt->CreateSolidColorBrush(d2d_rgb(0xE2, 0xE8, 0xF0), &br_border);
    }
    if (br_border) rt->DrawRoundedRectangle(frame_rr, br_border.Get(), 1.0f);
}

void reset_preview_rt_resources(AppState* app) {
    if (!app) return;
    app->preview_d2d_bmp.Reset();
    app->preview_checker_brush.Reset();
    app->preview_stage_brush.Reset();
    app->preview_border_brush.Reset();
    app->preview_clip_geo.Reset();
    app->preview_rt.Reset();
}

void paint_preview_to_dc(AppState* app, HDC target_dc);

void paint_preview_hw(AppState* app, HDC fallback_dc) {
    if (!app || !app->preview_hwnd || !app->d2d_factory) return;
    RECT rc{};
    GetClientRect(app->preview_hwnd, &rc);
    UINT pw = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    UINT ph = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));

    if (!app->preview_rt) {
        D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            static_cast<float>(app->dpi),
            static_cast<float>(app->dpi)
        );
        D2D1_HWND_RENDER_TARGET_PROPERTIES hrtp = D2D1::HwndRenderTargetProperties(
            app->preview_hwnd,
            D2D1::SizeU(pw, ph),
            D2D1_PRESENT_OPTIONS_NONE
        );
        if (FAILED(app->d2d_factory->CreateHwndRenderTarget(rtp, hrtp, &app->preview_rt))) {
            if (fallback_dc) paint_preview_to_dc(app, fallback_dc);
            return;
        }
        app->preview_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        if (app->ui_render_params) {
            app->preview_rt->SetTextRenderingParams(app->ui_render_params.Get());
        }
    }

    float scale = static_cast<float>(app->dpi) / 96.0f;
    float w = static_cast<float>(pw) / scale;
    float h = static_cast<float>(ph) / scale;
    render_preview_to_rt(app, app->preview_rt.Get(), w, h, true);
    if (app->preview_rt->EndDraw() == D2DERR_RECREATE_TARGET) {
        reset_preview_rt_resources(app);
    }
}

void paint_preview_to_dc(AppState* app, HDC target_dc) {
    RECT rc{};
    GetClientRect(app->preview_hwnd, &rc);
    int pw = std::max<int>(1, static_cast<int>(rc.right - rc.left));
    int ph = std::max<int>(1, static_cast<int>(rc.bottom - rc.top));
    if (!app->dc_rt) return;

    ScopedD2DBitmapDC mem(target_dc, pw, ph);
    if (!mem.valid()) return;

    RECT bind_rc = mem.rect();
    if (SUCCEEDED(app->dc_rt->BindDC(mem.mem_dc, &bind_rc))) {
        configure_ui_dc_rt(app);
        float scale = static_cast<float>(app->dpi) / 96.0f;
        float w = static_cast<float>(pw) / scale;
        float h = static_cast<float>(ph) / scale;
        render_preview_to_rt(app, app->dc_rt.Get(), w, h, false);
        app->dc_rt->EndDraw();
    }

    BitBlt(target_dc, 0, 0, pw, ph, mem.mem_dc, 0, 0, SRCCOPY);
}

void handle_preview_wheel(AppState* app, int delta, bool ctrl_held, bool shift_held, const POINT& screen_pt) {
    if (!app || !app->preview_hwnd || !app->last_preview.bitmap) return;
    POINT client_pt = screen_pt;
    ScreenToClient(app->preview_hwnd, &client_pt);

    if (ctrl_held) {
        float step = std::pow(1.15f, static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA));
        float base_zoom = app->smooth_scroll ? app->preview_target_zoom : app->preview_zoom;
        zoom_preview_to(app, base_zoom * step, &client_pt);
    } else {
        RECT rc{};
        GetClientRect(app->preview_hwnd, &rc);
        float scale = static_cast<float>(app->dpi) / 96.0f;
        float view_w = std::max(1.0f, static_cast<float>(rc.right - rc.left) / scale);
        float view_h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top) / scale);
        float pan_delta = static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA) * 60.0f;
        if (!app->smooth_scroll) {
            if (shift_held) {
                app->preview_pan_x += pan_delta;
            } else {
                app->preview_pan_y += pan_delta;
            }
            clamp_preview_pan(app, view_w, view_h);
            app->preview_target_pan_x = app->preview_pan_x;
            app->preview_target_pan_y = app->preview_pan_y;
            InvalidateRect(app->preview_hwnd, nullptr, FALSE);
        } else {
            if (!app->smooth_scroll_active) {
                app->preview_target_pan_x = app->preview_pan_x;
                app->preview_target_pan_y = app->preview_pan_y;
            }
            if (shift_held) {
                app->preview_target_pan_x += pan_delta;
            } else {
                app->preview_target_pan_y += pan_delta;
            }
            clamp_preview_pan(app, view_w, view_h);
            ensure_smooth_timer(app);
        }
    }
}

LRESULT CALLBACK preview_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_PAINT && g_app) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_preview_hw(g_app, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_SIZE && g_app && g_app->preview_rt) {
        if (wparam == SIZE_MINIMIZED) return 0;
        UINT pw = static_cast<UINT>(std::max<int>(1, LOWORD(lparam)));
        UINT ph = static_cast<UINT>(std::max<int>(1, HIWORD(lparam)));
        g_app->preview_rt->Resize(D2D1::SizeU(pw, ph));
        g_app->preview_rt->SetDpi(static_cast<float>(g_app->dpi), static_cast<float>(g_app->dpi));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_PRINTCLIENT && g_app) {
        paint_preview_to_dc(g_app, reinterpret_cast<HDC>(wparam));
        return 0;
    }
    if (msg == WM_SETCURSOR && g_app && reinterpret_cast<HWND>(wparam) == hwnd && LOWORD(lparam) == HTCLIENT) {
        if (g_app->last_preview.bitmap && g_app->preview_zoom > 1.0f) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return TRUE;
        }
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    if (msg == WM_LBUTTONDBLCLK && g_app && g_app->last_preview.bitmap) {
        if (g_app->smooth_scroll) {
            g_app->preview_target_zoom = 1.0f;
            g_app->preview_target_pan_x = 0.0f;
            g_app->preview_target_pan_y = 0.0f;
            g_app->smooth_zoom_has_anchor = false;
            ensure_smooth_timer(g_app);
        } else {
            zoom_preview_to(g_app, 1.0f);
            if (g_app->preview_pan_x != 0.0f || g_app->preview_pan_y != 0.0f) {
                reset_preview_view(g_app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }
    if (msg == WM_TIMER && wparam == kTimerSmoothScroll && g_app) {
        if (!g_app->smooth_scroll || !g_app->last_preview.bitmap) {
            stop_smooth_scroll(g_app, g_app->last_preview.bitmap != nullptr);
            return 0;
        }
        ULONGLONG now = GetTickCount64();
        float dt = std::clamp(static_cast<float>(now - g_app->smooth_scroll_last_tick) / 1000.0f, 0.001f, 0.05f);
        g_app->smooth_scroll_last_tick = now;
        float alpha = 1.0f - std::exp(-20.0f * dt);

        bool zoom_done = true;
        if (std::abs(g_app->preview_target_zoom - g_app->preview_zoom) > 0.0015f) {
            zoom_done = false;
            float log_cur = std::log(std::max(0.01f, g_app->preview_zoom));
            float log_tgt = std::log(std::max(0.01f, g_app->preview_target_zoom));
            float next_zoom = std::exp(log_cur + (log_tgt - log_cur) * alpha);
            if (std::abs(next_zoom - g_app->preview_target_zoom) <= 0.0015f) {
                next_zoom = g_app->preview_target_zoom;
                zoom_done = true;
            }
            RECT rc{};
            GetClientRect(hwnd, &rc);
            float scale = static_cast<float>(g_app->dpi) / 96.0f;
            float view_w = std::max(1.0f, static_cast<float>(rc.right - rc.left) / scale);
            float view_h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top) / scale);
            float fit_scale = compute_preview_fit_scale(g_app, view_w, view_h);
            float old_eff = fit_scale * g_app->preview_zoom;
            float new_eff = fit_scale * next_zoom;
            if (g_app->smooth_zoom_has_anchor && old_eff > 0.0f) {
                float mx = static_cast<float>(g_app->smooth_zoom_anchor.x) / scale;
                float my = static_cast<float>(g_app->smooth_zoom_anchor.y) / scale;
                float cx = view_w * 0.5f + g_app->preview_pan_x;
                float cy = view_h * 0.5f + g_app->preview_pan_y;
                float ratio = new_eff / old_eff;
                g_app->preview_pan_x = mx - view_w * 0.5f - (mx - cx) * ratio;
                g_app->preview_pan_y = my - view_h * 0.5f - (my - cy) * ratio;
                g_app->preview_target_pan_x = g_app->preview_pan_x;
                g_app->preview_target_pan_y = g_app->preview_pan_y;
            }
            bool prev_hi = (g_app->last_preview.pixel_width > static_cast<UINT>(g_app->last_preview.logical_width));
            bool next_hi = (next_zoom > 1.25f);
            g_app->preview_zoom = next_zoom;
            clamp_preview_pan(g_app, view_w, view_h);
            if (prev_hi != next_hi) {
                rebuild_preview(g_app);
            } else {
                update_export_size_label(g_app);
            }
        } else if (g_app->preview_zoom != g_app->preview_target_zoom) {
            g_app->preview_zoom = g_app->preview_target_zoom;
            g_app->smooth_zoom_has_anchor = false;
            update_export_size_label(g_app);
        }

        float dx = g_app->preview_target_pan_x - g_app->preview_pan_x;
        float dy = g_app->preview_target_pan_y - g_app->preview_pan_y;
        bool pan_done = (std::abs(dx) < 0.25f && std::abs(dy) < 0.25f);
        if (pan_done) {
            g_app->preview_pan_x = g_app->preview_target_pan_x;
            g_app->preview_pan_y = g_app->preview_target_pan_y;
        } else {
            g_app->preview_pan_x += dx * alpha;
            g_app->preview_pan_y += dy * alpha;
        }
        if (zoom_done && pan_done) {
            stop_smooth_scroll(g_app, false);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN && g_app && g_app->main_hwnd) {
        g_app->last_focus_hwnd = nullptr;
        SetFocus(hwnd);
        if (g_app->last_preview.bitmap) {
            stop_smooth_scroll(g_app, false);
            g_app->preview_dragging = true;
            g_app->preview_drag_start = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            g_app->preview_pan_start_x = g_app->preview_pan_x;
            g_app->preview_pan_start_y = g_app->preview_pan_y;
            SetCapture(hwnd);
        }
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_app && g_app->preview_dragging) {
        float scale = static_cast<float>(g_app->dpi) / 96.0f;
        int cur_x = GET_X_LPARAM(lparam);
        int cur_y = GET_Y_LPARAM(lparam);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        float view_w = std::max(1.0f, static_cast<float>(rc.right - rc.left) / scale);
        float view_h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top) / scale);
        g_app->preview_pan_x = g_app->preview_pan_start_x + static_cast<float>(cur_x - g_app->preview_drag_start.x) / scale;
        g_app->preview_pan_y = g_app->preview_pan_start_y + static_cast<float>(cur_y - g_app->preview_drag_start.y) / scale;
        clamp_preview_pan(g_app, view_w, view_h);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONUP && g_app && g_app->preview_dragging) {
        g_app->preview_dragging = false;
        ReleaseCapture();
        return 0;
    }
    if (msg == WM_CAPTURECHANGED && g_app) {
        g_app->preview_dragging = false;
        return 0;
    }
    if (msg == WM_MOUSEWHEEL && g_app) {
        POINT spt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        handle_preview_wheel(g_app, GET_WHEEL_DELTA_WPARAM(wparam),
                             (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) != 0,
                             (GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT) != 0, spt);
        return 0;
    }
    if (msg == WM_MOUSEHWHEEL && g_app) {
        POINT spt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        handle_preview_wheel(g_app, -GET_WHEEL_DELTA_WPARAM(wparam), false, true, spt);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

constexpr wchar_t kUrlCueText[] = L"\u7C98\u8D34 X / Twitter \u63A8\u6587\u94FE\u63A5\uFF0C\u4F8B\u5982 https://x.com/name/status/123...";

void draw_url_cue_banner(AppState* app, HWND hwnd, HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = std::max<int>(1, rc.right - rc.left);
    int h = std::max<int>(1, rc.bottom - rc.top);

    ScopedD2DBitmapDC mem(hdc, w, h);
    if (!mem.valid()) return;

    RECT bind_rc = mem.rect();
    if (app && app->dc_rt && SUCCEEDED(app->dc_rt->BindDC(mem.mem_dc, &bind_rc))) {
        configure_ui_dc_rt(app);
        float scale = static_cast<float>(app->dpi) / 96.0f;
        float w_dip = static_cast<float>(w) / scale;
        float h_dip = static_cast<float>(h) / scale;

        app->dc_rt->BeginDraw();
        app->dc_rt->Clear(d2d_rgb(0xFF, 0xFF, 0xFF));
        draw_ui_dw_text(
            app, kUrlCueText, D2D1::RectF(2.0f, 0.0f, w_dip, h_dip),
            13.33f, DWRITE_FONT_WEIGHT_NORMAL, d2d_rgb(0x94, 0xA3, 0xB8),
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
        );
        app->dc_rt->EndDraw();
    } else {
        FillRect(mem.mem_dc, &bind_rc, app->br_edit_bg);
        HFONT font = app->ui_font ? app->ui_font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        HGDIOBJ old_font = SelectObject(mem.mem_dc, font);
        SetBkMode(mem.mem_dc, TRANSPARENT);
        SetTextColor(mem.mem_dc, RGB(0x94, 0xA3, 0xB8));
        RECT trc{bind_rc.left + dp(app, 2), bind_rc.top, bind_rc.right, bind_rc.bottom};
        DrawTextW(mem.mem_dc, kUrlCueText, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(mem.mem_dc, old_font);
    }

    BitBlt(hdc, 0, 0, w, h, mem.mem_dc, 0, 0, SRCCOPY);
}

WNDPROC g_orig_edit_proc = nullptr;
LRESULT CALLBACK url_edit_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto is_empty = [&]() {
        return CallWindowProcW(g_orig_edit_proc, hwnd, WM_GETTEXTLENGTH, 0, 0) == 0;
    };

    if (msg == WM_ERASEBKGND && is_empty()) {
        return 1;
    }
    if (msg == WM_PAINT && g_app && is_empty()) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        draw_url_cue_banner(g_app, hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_PRINTCLIENT && g_app && is_empty()) {
        draw_url_cue_banner(g_app, hwnd, reinterpret_cast<HDC>(wparam));
        return 0;
    }
    if (msg == WM_LBUTTONDOWN && is_empty()) {
        if (GetFocus() != hwnd) {
            SetFocus(hwnd);
        }
        return 0;
    }
    if ((msg == WM_LBUTTONDBLCLK || (msg == WM_MOUSEMOVE && (wparam & MK_LBUTTON) != 0)) && is_empty()) {
        return 0;
    }
    if (msg == WM_SETFOCUS) {
        LRESULT res = CallWindowProcW(g_orig_edit_proc, hwnd, msg, wparam, lparam);
        if (is_empty()) InvalidateRect(hwnd, nullptr, FALSE);
        return res;
    }
    if (msg == WM_KILLFOCUS) {
        HWND next_focus = reinterpret_cast<HWND>(wparam);
        if (g_app) {
            bool staying_in_app = (next_focus != nullptr &&
                                   (next_focus == g_app->main_hwnd || IsChild(g_app->main_hwnd, next_focus)));
            if (!staying_in_app) {
                // Switching to external window (e.g. Ditto): remember URL box + selection for reactivation
                g_app->last_focus_hwnd = hwnd;
                CallWindowProcW(g_orig_edit_proc, hwnd, EM_GETSEL,
                                reinterpret_cast<WPARAM>(&g_app->url_sel_start),
                                reinterpret_cast<LPARAM>(&g_app->url_sel_end));
            } else {
                g_app->last_focus_hwnd = nullptr;
            }
        }
        LRESULT res = CallWindowProcW(g_orig_edit_proc, hwnd, msg, wparam, lparam);
        if (is_empty()) InvalidateRect(hwnd, nullptr, FALSE);
        return res;
    }
    if (msg == WM_KEYDOWN && wparam == VK_RETURN && g_app) {
        LRESULT len = CallWindowProcW(g_orig_edit_proc, hwnd, WM_GETTEXTLENGTH, 0, 0);
        std::wstring buf(static_cast<size_t>(std::max<LRESULT>(0, len)) + 1, L'\0');
        if (len > 0) {
            CallWindowProcW(g_orig_edit_proc, hwnd, WM_GETTEXT,
                            static_cast<WPARAM>(buf.size()), reinterpret_cast<LPARAM>(buf.data()));
        }
        buf.resize(wcslen(buf.c_str()));
        start_fetch(g_app, ttp::utf16_to_utf8(buf));
        return 0;
    }
    if (msg == WM_CHAR && wparam == '\r') return 0;
    return CallWindowProcW(g_orig_edit_proc, hwnd, msg, wparam, lparam);
}

void layout_window(AppState* app) {
    if (!app || !app->main_hwnd) return;
    RECT rc{};
    GetClientRect(app->main_hwnd, &rc);
    int W = static_cast<int>(rc.right - rc.left);
    int H = static_cast<int>(rc.bottom - rc.top);
    int m = dp(app, 16);
    int top_h = dp(app, 38);

    int btn_copy_w = dp(app, 92);
    int btn_save_w = dp(app, 114);
    int btn_fetch_w = dp(app, 106);
    int gap = dp(app, 8);
    int box_w = std::max(dp(app, 180), W - m * 2 - btn_fetch_w - btn_save_w - btn_copy_w - gap * 3);

    app->url_box_rect = {m, m, m + box_w, m + top_h};
    int edit_pad_x = dp(app, 12);
    int edit_h = dp(app, 20);
    MoveWindow(app->url_edit, m + edit_pad_x, m + (top_h - edit_h) / 2,
               box_w - edit_pad_x * 2, edit_h, TRUE);

    int x = m + box_w + gap;
    MoveWindow(app->btn_fetch, x, m, btn_fetch_w, top_h, TRUE);
    x += btn_fetch_w + gap;
    MoveWindow(app->btn_save, x, m, btn_save_w, top_h, TRUE);
    x += btn_save_w + gap;
    MoveWindow(app->btn_copy, x, m, btn_copy_w, top_h, TRUE);

    int body_y = m + top_h + dp(app, 14);
    int status_h = dp(app, 20);
    int body_h = std::max<int>(dp(app, 300), H - body_y - status_h - dp(app, 14));

    int side_w = dp(app, 276);
    int side_x = m;
    app->sidebar_rect = {side_x, body_y, side_x + side_w, body_y + body_h};

    // Total ideal sidebar height in 96-DPI DIPs:
    // pad_in*2 (28) + 5*seg(56) + swatch(36) + font(93) + display(135) + preview(52) + translate(49) = 673
    const int ideal_side_h = dp(app, 673);
    float fit_y = (ideal_side_h > body_h && body_h > 0)
        ? std::max(0.68f, static_cast<float>(body_h) / static_cast<float>(ideal_side_h))
        : 1.0f;
    auto sy_dp = [&](int px) {
        return std::max(1, static_cast<int>(std::lround(static_cast<float>(dp(app, px)) * fit_y)));
    };

    int pad_in = dp(app, 14);
    int pad_y = sy_dp(14);
    int inner_w = side_w - pad_in * 2;
    int cy = body_y + pad_y;

    app->segment_tracks.clear();
    app->sidebar_labels.clear();

    auto add_lbl = [&](const wchar_t* text) {
        app->sidebar_labels.push_back({RECT{side_x + pad_in, cy, side_x + pad_in + inner_w, cy + sy_dp(15)}, text});
        cy += sy_dp(19);
    };

    auto move_seg_row = [&](std::initializer_list<int> ids) {
        int track_h = sy_dp(30);
        int tp = std::max(2, sy_dp(3));
        app->segment_tracks.push_back({side_x + pad_in, cy, inner_w, track_h});

        int n = static_cast<int>(ids.size());
        int g = dp(app, 3);
        int bw = (inner_w - tp * 2 - g * (n - 1)) / n;
        int bh = track_h - tp * 2;
        int bx = side_x + pad_in + tp;
        for (int id : ids) {
            MoveWindow(GetDlgItem(app->main_hwnd, id), bx, cy + tp, bw, bh, TRUE);
            bx += bw + g;
        }
        cy += track_h + sy_dp(7);
    };

    add_lbl(L"卡片主题");
    move_seg_row({IDC_THEME_LIGHT, IDC_THEME_DIM, IDC_THEME_DARK});

    add_lbl(L"背景样式");
    move_seg_row({IDC_BG_GRADIENT, IDC_BG_SOLID, IDC_BG_NONE});

    int sw_sz = sy_dp(28);
    int sw_gap = dp(app, 10);
    int sw_x = side_x + pad_in;
    for (HWND sw : app->swatch_hwnds) {
        MoveWindow(sw, sw_x, cy - sy_dp(1), sw_sz, sw_sz, TRUE);
        sw_x += sw_sz + sw_gap;
    }
    cy += sw_sz + sy_dp(8);

    add_lbl(L"外边距");
    move_seg_row({IDC_PAD_NONE, IDC_PAD_SMALL, IDC_PAD_MEDIUM, IDC_PAD_LARGE});

    add_lbl(L"画面比例");
    move_seg_row({IDC_ASPECT_AUTO, IDC_ASPECT_SQUARE, IDC_ASPECT_PORTRAIT, IDC_ASPECT_LANDSCAPE});

    add_lbl(L"导出倍率");
    move_seg_row({IDC_SCALE_1, IDC_SCALE_2, IDC_SCALE_3, IDC_SCALE_4});

    add_lbl(L"推文字体");
    {
        int box_h = sy_dp(30);
        app->font_box_rect = {side_x + pad_in, cy, side_x + pad_in + inner_w, cy + box_h};
        int edit_pad_x = dp(app, 10);
        int edit_h = std::min(box_h - 4, dp(app, 18));
        MoveWindow(app->font_edit, side_x + pad_in + edit_pad_x, cy + (box_h - edit_h) / 2,
                   inner_w - edit_pad_x * 2, edit_h, TRUE);
        cy += box_h + sy_dp(6);

        int row_h_font = sy_dp(30);
        int combo_h = std::min(row_h_font, dp(app, 28));
        int btn_fw = dp(app, 62);
        int gap_f = dp(app, 6);
        int combo_w = inner_w - btn_fw - gap_f;
        MoveWindow(app->font_combo, side_x + pad_in, cy + (row_h_font - combo_h) / 2, combo_w, dp(app, 320), TRUE);
        SendMessageW(app->font_combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), std::max(16, sy_dp(22)));
        SendMessageW(app->font_combo, CB_SETITEMHEIGHT, 0, dp(app, 28));
        SendMessageW(app->font_combo, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(dp(app, 300)), 0);
        MoveWindow(app->btn_font_file, side_x + pad_in + combo_w + gap_f, cy, btn_fw, row_h_font, TRUE);
        cy += row_h_font + sy_dp(8);
    }

    add_lbl(L"显示选项");
    int row_h = sy_dp(25);
    MoveWindow(GetDlgItem(app->main_hwnd, IDC_CHK_METRICS), side_x + pad_in, cy, inner_w, row_h, TRUE);
    cy += row_h + sy_dp(2);
    MoveWindow(GetDlgItem(app->main_hwnd, IDC_CHK_DATE), side_x + pad_in, cy, inner_w, row_h, TRUE);
    cy += row_h + sy_dp(2);
    MoveWindow(GetDlgItem(app->main_hwnd, IDC_CHK_REPLIES), side_x + pad_in, cy, inner_w, row_h, TRUE);
    cy += row_h + sy_dp(2);
    MoveWindow(GetDlgItem(app->main_hwnd, IDC_CHK_AUTHOR), side_x + pad_in, cy, inner_w, row_h, TRUE);
    cy += row_h + sy_dp(10);
    add_lbl(L"预览交互");
    MoveWindow(GetDlgItem(app->main_hwnd, IDC_CHK_SMOOTH_SCROLL), side_x + pad_in, cy, inner_w, row_h, TRUE);
    cy += row_h + sy_dp(8);
    add_lbl(L"推文翻译");
    MoveWindow(app->btn_translate, side_x + pad_in, cy, inner_w, sy_dp(30), TRUE);

    int prev_x = side_x + side_w + dp(app, 14);
    int prev_w = std::max(dp(app, 240), W - prev_x - m);
    MoveWindow(app->preview_hwnd, prev_x, body_y, prev_w, body_h, TRUE);

    int sy = body_y + body_h + dp(app, 8);
    int sz_w = dp(app, 210);
    app->status_rect = {m, sy, m + std::max(dp(app, 200), W - m * 2 - sz_w), sy + status_h};
    app->size_rect = {W - m - sz_w, sy, W - m, sy + status_h};

    InvalidateRect(app->preview_hwnd, nullptr, FALSE);
    InvalidateRect(app->main_hwnd, nullptr, FALSE);
}

void init_embedded_ui_font(AppState* app) {
    if (!app || !app->dw_factory || !ttp::embedded_font_bytes() || ttp::embedded_font_size() == 0) {
        return;
    }

    DWORD gdi_count = 0;
    app->gdi_font_res = AddFontMemResourceEx(
        const_cast<uint8_t*>(ttp::embedded_font_bytes()),
        static_cast<DWORD>(ttp::embedded_font_size()),
        nullptr,
        &gdi_count
    );

    if (SUCCEEDED(app->dw_factory.As(&app->ui_dw5))) {
        if (SUCCEEDED(app->ui_dw5->CreateInMemoryFontFileLoader(&app->ui_mem_loader)) &&
            SUCCEEDED(app->ui_dw5->RegisterFontFileLoader(app->ui_mem_loader.Get()))) {
            ComPtr<IDWriteFontFile> ff;
            ComPtr<IDWriteFontSetBuilder1> builder;
            ComPtr<IDWriteFontSet> fset;
            if (SUCCEEDED(app->ui_mem_loader->CreateInMemoryFontFileReference(
                    app->dw_factory.Get(),
                    ttp::embedded_font_bytes(),
                    static_cast<UINT32>(ttp::embedded_font_size()),
                    nullptr,
                    &ff)) &&
                SUCCEEDED(app->ui_dw5->CreateFontSetBuilder(&builder)) &&
                SUCCEEDED(builder->AddFontFile(ff.Get())) &&
                SUCCEEDED(builder->CreateFontSet(&fset)) &&
                SUCCEEDED(app->ui_dw5->CreateFontCollectionFromFontSet(fset.Get(), &app->ui_font_col)) &&
                app->ui_font_col->GetFontFamilyCount() > 0) {
                ComPtr<IDWriteFontFamily1> fam;
                ComPtr<IDWriteLocalizedStrings> names;
                if (SUCCEEDED(app->ui_font_col->GetFontFamily(0, &fam)) &&
                    SUCCEEDED(fam->GetFamilyNames(&names))) {
                    std::wstring fam_name = get_dwrite_english_name(names.Get());
                    if (!fam_name.empty()) {
                        app->ui_font_family = fam_name;
                    }
                }
                return;
            }
            app->ui_dw5->UnregisterFontFileLoader(app->ui_mem_loader.Get());
        }
        app->ui_mem_loader.Reset();
        app->ui_font_col.Reset();
    }
}

void rebuild_fonts(AppState* app) {
    if (app->ui_font) DeleteObject(app->ui_font);
    int h_reg = -MulDiv(10, static_cast<int>(app->dpi), 72);
    app->ui_font = CreateFontW(h_reg, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, app->ui_font_family.c_str());
    auto apply = [&](HWND h, HFONT f) {
        if (h) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
    };
    apply(app->url_edit, app->ui_font);
    apply(app->font_edit, app->ui_font);
    apply(app->font_combo, app->ui_font);
}

ttp::ImageFormat detect_export_format_from_path(const std::wstring& wpath, ttp::ImageFormat fallback) {
    std::wstring ext = std::filesystem::path(wpath).extension().wstring();
    for (wchar_t& ch : ext) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch + 32);
    }
    if (ext == L".png") return ttp::ImageFormat::Png;
    if (ext == L".jpg" || ext == L".jpeg") return ttp::ImageFormat::Jpeg;
    if (ext == L".bmp") return ttp::ImageFormat::Bmp;
    if (ext == L".tif" || ext == L".tiff") return ttp::ImageFormat::Tiff;
    if (ext == L".webp" && ttp::is_image_format_supported(ttp::ImageFormat::Webp)) {
        return ttp::ImageFormat::Webp;
    }
    return fallback;
}

void save_image_dialog(AppState* app, ttp::ImageFormat preferred_format) {
    if (!app->tweet.has_value()) return;
    const auto& formats = available_export_formats();
    const ExportFormatSpec& spec = find_export_format_spec(preferred_format);

    std::string def_name = ttp::default_output_filename(
        app->tweet->author.username, app->tweet->tweet_url, app->tweet->tweet_id
    );
    std::filesystem::path def_path(ttp::utf8_to_utf16(def_name));
    def_path.replace_extension(spec.ext);

    wchar_t file_buf[MAX_PATH]{};
    wcsncpy_s(file_buf, def_path.wstring().c_str(), MAX_PATH - 1);

    std::wstring filter_str;
    DWORD filter_idx = 1;
    for (size_t i = 0; i < formats.size(); ++i) {
        if (formats[i].format == spec.format) filter_idx = static_cast<DWORD>(i + 1);
        filter_str.append(formats[i].filter_desc);
        filter_str.push_back(L'\0');
        filter_str.append(formats[i].filter_pattern);
        filter_str.push_back(L'\0');
    }
    filter_str.append(L"所有文件 (*.*)");
    filter_str.push_back(L'\0');
    filter_str.append(L"*.*");
    filter_str.push_back(L'\0');
    filter_str.push_back(L'\0');

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app->main_hwnd;
    ofn.lpstrFilter = filter_str.c_str();
    ofn.nFilterIndex = filter_idx;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = spec.ext;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    ttp::ImageFormat selected_filter_fmt = spec.format;
    if (ofn.nFilterIndex >= 1 && ofn.nFilterIndex <= formats.size()) {
        selected_filter_fmt = formats[ofn.nFilterIndex - 1].format;
    }
    ttp::ImageFormat final_fmt = detect_export_format_from_path(file_buf, selected_filter_fmt);

    try {
        std::string out_path = ttp::utf16_to_utf8(file_buf);
        ttp::RenderedBitmap rendered = app->render_session.has_tweet()
            ? app->render_session.render(app->options)
            : ttp::render_tweet_to_wic_bitmap(*app->tweet, app->options);
        ttp::save_wic_bitmap_to_file(rendered.bitmap.Get(), out_path, final_fmt);
        app->export_format = final_fmt;
        sync_controls_ui(app);
        set_status(app, L"已保存：" + std::wstring(file_buf), kRgbSuccess);
    } catch (const std::exception& ex) {
        set_status(app, L"保存失败：" + ttp::utf8_to_utf16(ex.what()), kRgbError);
    }
}

void show_save_format_menu(AppState* app) {
    if (!app || !app->btn_save || !app->tweet.has_value()) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const auto& formats = available_export_formats();
    for (const auto& fmt_spec : formats) {
        UINT flags = MF_STRING | ((fmt_spec.format == app->export_format) ? MF_CHECKED : 0);
        AppendMenuW(menu, flags, fmt_spec.menu_id, fmt_spec.menu_label);
    }

    RECT rc_btn{};
    GetWindowRect(app->btn_save, &rc_btn);
    UINT cmd = static_cast<UINT>(TrackPopupMenuEx(
        menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
        rc_btn.left, rc_btn.bottom + dp(app, 4), app->main_hwnd, nullptr
    ));
    DestroyMenu(menu);

    for (const auto& fmt_spec : formats) {
        if (fmt_spec.menu_id == cmd) {
            app->export_format = fmt_spec.format;
            sync_controls_ui(app);
            save_image_dialog(app, fmt_spec.format);
            break;
        }
    }
}

void copy_image_to_clipboard(AppState* app) {
    if (!app->tweet.has_value()) return;
    try {
        ttp::RenderedBitmap rendered = app->render_session.has_tweet()
            ? app->render_session.render(app->options)
            : ttp::render_tweet_to_wic_bitmap(*app->tweet, app->options);
        std::vector<uint8_t> png_bytes = ttp::encode_wic_bitmap_to_png(rendered.bitmap.Get());

        UINT w = rendered.pixel_width;
        UINT h = rendered.pixel_height;
        UINT stride = w * 4;
        std::vector<uint8_t> top_down(static_cast<size_t>(stride) * h);
        WICRect rc{0, 0, static_cast<INT>(w), static_cast<INT>(h)};
        if (FAILED(rendered.bitmap->CopyPixels(&rc, stride, static_cast<UINT>(top_down.size()), top_down.data()))) {
            throw std::runtime_error("读取渲染位图像素失败 (CopyPixels)");
        }

        SIZE_T dib_size = sizeof(BITMAPINFOHEADER) + static_cast<SIZE_T>(stride) * h;
        HGLOBAL h_dib = GlobalAlloc(GMEM_MOVEABLE, dib_size);
        if (!h_dib) throw std::runtime_error("分配剪贴板 DIB 内存失败 (GlobalAlloc)");
        uint8_t* dib_ptr = static_cast<uint8_t*>(GlobalLock(h_dib));
        auto* bih = reinterpret_cast<BITMAPINFOHEADER*>(dib_ptr);
        *bih = BITMAPINFOHEADER{};
        bih->biSize = sizeof(BITMAPINFOHEADER);
        bih->biWidth = static_cast<LONG>(w);
        bih->biHeight = static_cast<LONG>(h);
        bih->biPlanes = 1;
        bih->biBitCount = 32;
        bih->biCompression = BI_RGB;
        bih->biSizeImage = static_cast<DWORD>(static_cast<size_t>(stride) * h);

        uint8_t* dst_pixels = dib_ptr + sizeof(BITMAPINFOHEADER);
        for (UINT row = 0; row < h; ++row) {
            const uint8_t* src_row = top_down.data() + static_cast<size_t>(h - 1 - row) * stride;
            uint8_t* dst_row = dst_pixels + static_cast<size_t>(row) * stride;
            for (UINT col = 0; col < w; ++col) {
                uint8_t b = src_row[col * 4 + 0];
                uint8_t g = src_row[col * 4 + 1];
                uint8_t r = src_row[col * 4 + 2];
                uint8_t a = src_row[col * 4 + 3];
                uint8_t inv_a = static_cast<uint8_t>(255 - a);
                dst_row[col * 4 + 0] = static_cast<uint8_t>(std::min<int>(255, b + inv_a));
                dst_row[col * 4 + 1] = static_cast<uint8_t>(std::min<int>(255, g + inv_a));
                dst_row[col * 4 + 2] = static_cast<uint8_t>(std::min<int>(255, r + inv_a));
                dst_row[col * 4 + 3] = 255;
            }
        }
        GlobalUnlock(h_dib);

        HGLOBAL h_png = GlobalAlloc(GMEM_MOVEABLE, png_bytes.size());
        if (!h_png) {
            GlobalFree(h_dib);
            throw std::runtime_error("分配剪贴板 PNG 内存失败 (GlobalAlloc)");
        }
        void* png_ptr = GlobalLock(h_png);
        std::memcpy(png_ptr, png_bytes.data(), png_bytes.size());
        GlobalUnlock(h_png);

        if (!OpenClipboard(app->main_hwnd)) {
            GlobalFree(h_dib);
            GlobalFree(h_png);
            throw std::runtime_error("打开系统剪贴板失败，可能被其他程序占用");
        }
        EmptyClipboard();
        UINT cf_png = RegisterClipboardFormatW(L"PNG");
        if (cf_png) SetClipboardData(cf_png, h_png);
        else GlobalFree(h_png);
        SetClipboardData(CF_DIB, h_dib);
        CloseClipboard();

        set_status(app, L"已复制图片到剪贴板", kRgbSuccess);
    } catch (const std::exception& ex) {
        set_status(app, L"复制失败：" + ttp::utf8_to_utf16(ex.what()), kRgbError);
    }
}

void capture_window_png(HWND hwnd, const std::string& out_path) {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    int w = static_cast<int>(rc.right - rc.left);
    int h = static_cast<int>(rc.bottom - rc.top);
    if (w <= 0 || h <= 0) return;

    HDC hdc_win = GetWindowDC(hwnd);
    ScopedD2DBitmapDC mem(hdc_win, w, h);
    if (mem.valid()) {
        PrintWindow(hwnd, mem.mem_dc, PW_RENDERFULLCONTENT);

        ComPtr<IWICImagingFactory> wic;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
        ComPtr<IWICBitmap> wic_bmp;
        wic->CreateBitmapFromMemory(static_cast<UINT>(w), static_cast<UINT>(h),
                                    GUID_WICPixelFormat32bppBGRA, static_cast<UINT>(w * 4),
                                    static_cast<UINT>(w * h * 4), static_cast<BYTE*>(mem.bits), &wic_bmp);
        auto png = ttp::encode_wic_bitmap_to_png(wic_bmp.Get());
        std::wstring wp = ttp::utf8_to_utf16(out_path);
        HANDLE hf = CreateFileW(wp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hf, png.data(), static_cast<DWORD>(png.size()), &wr, nullptr);
            CloseHandle(hf);
        }
    }

    ReleaseDC(hwnd, hdc_win);
}

void paint_main_window(AppState* app, HDC hdc) {
    RECT rc{};
    GetClientRect(app->main_hwnd, &rc);
    int W = static_cast<int>(rc.right - rc.left);
    int H = static_cast<int>(rc.bottom - rc.top);
    if (W <= 0 || H <= 0 || !app->dc_rt) return;

    ScopedD2DBitmapDC mem(hdc, W, H);
    if (!mem.valid()) return;

    RECT bind_rc = mem.rect();
    if (SUCCEEDED(app->dc_rt->BindDC(mem.mem_dc, &bind_rc))) {
        float scale = static_cast<float>(app->dpi) / 96.0f;
        auto to_dip = [&](int px) { return static_cast<float>(px) / scale; };
        auto rect_to_d2d = [&](const RECT& r) {
            return D2D1::RectF(to_dip(r.left), to_dip(r.top), to_dip(r.right), to_dip(r.bottom));
        };

        configure_ui_dc_rt(app);
        app->dc_rt->BeginDraw();
        app->dc_rt->Clear(d2d_rgb(0xF6, 0xF7, 0xF9));

        ComPtr<ID2D1SolidColorBrush> br_white, br_border, br_focus, br_track;
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xFF, 0xFF, 0xFF), &br_white);
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xE2, 0xE8, 0xF0), &br_border);
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0x1D, 0x9B, 0xF0), &br_focus);
        app->dc_rt->CreateSolidColorBrush(d2d_rgb(0xF1, 0xF3, 0xF5), &br_track);

        HWND focus = GetFocus();
        {
            const auto& r = app->url_box_rect;
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                {to_dip(r.x) + 0.5f, to_dip(r.y) + 0.5f, to_dip(r.w) - 0.5f, to_dip(r.h) - 0.5f},
                9.0f, 9.0f
            );
            app->dc_rt->FillRoundedRectangle(rr, br_white.Get());
            app->dc_rt->DrawRoundedRectangle(
                rr, (focus == app->url_edit) ? br_focus.Get() : br_border.Get(),
                (focus == app->url_edit) ? 1.5f : 1.0f
            );
        }

        {
            const auto& r = app->sidebar_rect;
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                {to_dip(r.x) + 0.5f, to_dip(r.y) + 0.5f, to_dip(r.w) - 0.5f, to_dip(r.h) - 0.5f},
                12.0f, 12.0f
            );
            app->dc_rt->FillRoundedRectangle(rr, br_white.Get());
            app->dc_rt->DrawRoundedRectangle(rr, br_border.Get(), 1.0f);
        }

        {
            const auto& r = app->font_box_rect;
            if (r.w > r.x && r.h > r.y) {
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    {to_dip(r.x) + 0.5f, to_dip(r.y) + 0.5f, to_dip(r.w) - 0.5f, to_dip(r.h) - 0.5f},
                    7.0f, 7.0f
                );
                app->dc_rt->FillRoundedRectangle(rr, br_white.Get());
                app->dc_rt->DrawRoundedRectangle(
                    rr, (focus == app->font_edit) ? br_focus.Get() : br_border.Get(),
                    (focus == app->font_edit) ? 1.5f : 1.0f
                );
            }
        }

        for (const auto& t : app->segment_tracks) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                {to_dip(t.x), to_dip(t.y), to_dip(t.x + t.w), to_dip(t.y + t.h)},
                8.0f, 8.0f
            );
            app->dc_rt->FillRoundedRectangle(rr, br_track.Get());
        }

        for (const auto& lbl : app->sidebar_labels) {
            if (lbl.text) {
                draw_ui_dw_text(app, lbl.text, rect_to_d2d(lbl.rc),
                                12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, d2d_rgb(0x53, 0x64, 0x71),
                                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
            }
        }
        draw_ui_dw_text(app, app->status_text, rect_to_d2d(app->status_rect),
                        13.0f, DWRITE_FONT_WEIGHT_NORMAL, d2d_colorref(app->status_color),
                        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
        if (!app->size_text.empty()) {
            draw_ui_dw_text(app, app->size_text, rect_to_d2d(app->size_rect),
                            13.0f, DWRITE_FONT_WEIGHT_NORMAL, d2d_rgb(0x53, 0x64, 0x71),
                            DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
        }

        app->dc_rt->EndDraw();
    }

    BitBlt(hdc, 0, 0, W, H, mem.mem_dc, 0, 0, SRCCOPY);
}

HWND resolve_restore_focus(AppState* app) {
    if (!app || !app->last_focus_hwnd) return nullptr;
    if (IsWindow(app->last_focus_hwnd) && IsWindowVisible(app->last_focus_hwnd)) {
        return app->last_focus_hwnd;
    }
    return nullptr;
}

void restore_focus_target(AppState* app, HWND target) {
    if (!app || !target || !IsWindow(target)) return;
    SetFocus(target);
    if (target == app->url_edit) {
        SendMessageW(app->url_edit, EM_SETSEL, app->url_sel_start, app->url_sel_end);
    }
}

WNDPROC g_orig_btn_proc = nullptr;

LRESULT CALLBACK fast_button_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_LBUTTONDBLCLK) {
        msg = WM_LBUTTONDOWN;
    }
    return CallWindowProcW(g_orig_btn_proc, hwnd, msg, wparam, lparam);
}

void schedule_rebuild_preview(AppState* app) {
    if (!app || !app->main_hwnd || app->preview_rebuild_pending) return;
    app->preview_rebuild_pending = true;
    PostMessageW(app->main_hwnd, WM_APP_REBUILD_PREVIEW, 0, 0);
}

LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    AppState* app = g_app;
    switch (msg) {
        case WM_CREATE: {
            app->main_hwnd = hwnd;
            app->dpi = GetDpiForWindow(hwnd);
            BOOL dark = FALSE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

            app->br_win_bg = CreateSolidBrush(kRgbWinBg);
            app->br_panel_bg = CreateSolidBrush(kRgbPanelBg);
            app->br_edit_bg = CreateSolidBrush(kRgbEditBg);

            D2D1_FACTORY_OPTIONS fopts{D2D1_DEBUG_LEVEL_NONE};
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fopts, &app->d2d_factory);
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(app->dw_factory.GetAddressOf()));

            D2D1_RENDER_TARGET_PROPERTIES dc_rtp = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)
            );
            app->d2d_factory->CreateDCRenderTarget(&dc_rtp, &app->dc_rt);

            ComPtr<IDWriteRenderingParams> base_params;
            if (app->dw_factory && SUCCEEDED(app->dw_factory->CreateRenderingParams(&base_params))) {
                FLOAT ct_level = base_params->GetClearTypeLevel();
                if (ct_level <= 0.0f) ct_level = 1.0f;
                DWRITE_PIXEL_GEOMETRY geom = base_params->GetPixelGeometry();
                if (geom == DWRITE_PIXEL_GEOMETRY_FLAT) geom = DWRITE_PIXEL_GEOMETRY_RGB;
                app->dw_factory->CreateCustomRenderingParams(
                    base_params->GetGamma(),
                    std::max(0.45f, base_params->GetEnhancedContrast()),
                    ct_level,
                    geom,
                    DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC,
                    &app->ui_render_params
                );
            }

            auto mk_btn = [&](int id, const wchar_t* text = L"") -> HWND {
                HWND b = CreateWindowExW(0, L"BUTTON", text,
                                         WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                         0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         nullptr, nullptr);
                if (b) {
                    WNDPROC prev = reinterpret_cast<WNDPROC>(
                        SetWindowLongPtrW(b, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(fast_button_proc)));
                    if (!g_orig_btn_proc) g_orig_btn_proc = prev;
                }
                return b;
            };

            app->url_edit = CreateWindowExW(
                0, L"EDIT", ttp::utf8_to_utf16(app->initial_url).c_str(),
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NOHIDESEL,
                0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_URL_EDIT)),
                nullptr, nullptr
            );
            g_orig_edit_proc = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(app->url_edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(url_edit_proc))
            );

            app->btn_fetch = mk_btn(IDC_BTN_FETCH);
            app->btn_save = mk_btn(IDC_BTN_SAVE);
            app->btn_copy = mk_btn(IDC_BTN_COPY);

            mk_btn(IDC_THEME_LIGHT); mk_btn(IDC_THEME_DIM); mk_btn(IDC_THEME_DARK);

            mk_btn(IDC_BG_GRADIENT); mk_btn(IDC_BG_SOLID); mk_btn(IDC_BG_NONE);
            for (int i = 0; i < 5; ++i) {
                app->swatch_hwnds.push_back(mk_btn(IDC_SWATCH_BASE + i));
            }

            mk_btn(IDC_PAD_NONE); mk_btn(IDC_PAD_SMALL); mk_btn(IDC_PAD_MEDIUM); mk_btn(IDC_PAD_LARGE);

            mk_btn(IDC_ASPECT_AUTO); mk_btn(IDC_ASPECT_SQUARE); mk_btn(IDC_ASPECT_PORTRAIT); mk_btn(IDC_ASPECT_LANDSCAPE);

            mk_btn(IDC_SCALE_1); mk_btn(IDC_SCALE_2); mk_btn(IDC_SCALE_3); mk_btn(IDC_SCALE_4);

            app->font_edit = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FONT_EDIT)),
                nullptr, nullptr
            );
            SendMessageW(app->font_edit, EM_SETCUEBANNER, TRUE,
                         reinterpret_cast<LPARAM>(L"\u8F93\u5165\u5B57\u4F53\u6216\u9017\u53F7\u5206\u9694\u7EC4\u5408..."));

            app->font_combo = CreateWindowExW(
                0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FONT_COMBO)),
                nullptr, nullptr
            );
            app->btn_font_file = mk_btn(IDC_BTN_FONT_FILE);

            mk_btn(IDC_CHK_METRICS);
            mk_btn(IDC_CHK_DATE);
            mk_btn(IDC_CHK_REPLIES);
            mk_btn(IDC_CHK_AUTHOR);
            mk_btn(IDC_CHK_SMOOTH_SCROLL);
            app->btn_translate = mk_btn(IDC_BTN_TRANSLATE);

            app->preview_hwnd = CreateWindowExW(
                0, L"XnapPreview", L"", WS_CHILD | WS_VISIBLE,
                0, 0, 10, 10, hwnd, nullptr, nullptr, nullptr
            );
            if (app->br_win_bg) {
                SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(app->br_win_bg));
            }
            if (app->br_edit_bg && app->preview_hwnd) {
                SetClassLongPtrW(app->preview_hwnd, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(app->br_edit_bg));
            }

            init_embedded_ui_font(app);
            rebuild_fonts(app);
            populate_font_combo(app);
            sync_font_edit_from_options(app);
            sync_controls_ui(app);
            layout_window(app);

            if (!app->initial_from_json.empty()) {
                try {
                    std::ifstream ifs(std::filesystem::path(ttp::utf8_to_utf16(app->initial_from_json)), std::ios::binary);
                    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    app->tweet = ttp::build_tweet_data(ttp::JsonValue::parse(raw), false);
                    app->render_session.prepare(*app->tweet);
                    app->cached_translation_root_key = tweet_cache_key(*app->tweet);
                    app->cached_translations_by_id.clear();
                    record_existing_translations(*app->tweet, app->cached_translations_by_id);
                    app->showing_translation = !app->cached_translations_by_id.empty();
                    if (!app->tweet->tweet_url.empty()) {
                        SetWindowTextW(app->url_edit, ttp::utf8_to_utf16(app->tweet->tweet_url).c_str());
                    }
                    reset_preview_view(app);
                    sync_controls_ui(app);
                    rebuild_preview(app);
                    set_status(app, L"已加载 @" + ttp::utf8_to_utf16(app->tweet->author.username), kRgbSuccess);
                } catch (const std::exception& ex) {
                    set_status(app, L"加载失败：" + ttp::utf8_to_utf16(ex.what()), kRgbError);
                }
            } else if (!app->initial_url.empty()) {
                start_fetch(app, app->initial_url);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint_main_window(app, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: {
            paint_main_window(app, reinterpret_cast<HDC>(wparam));
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER: {
            if (wparam == kTimerSwitchAnim) {
                ULONGLONG now = GetTickCount64();
                float dt = std::clamp(static_cast<float>(now - app->switch_anim_last_tick) / 1000.0f, 0.001f, 0.05f);
                app->switch_anim_last_tick = now;
                float alpha = 1.0f - std::exp(-24.0f * dt);
                bool any_active = false;
                for (int id : {IDC_CHK_METRICS, IDC_CHK_DATE, IDC_CHK_REPLIES, IDC_CHK_AUTHOR, IDC_CHK_SMOOTH_SCROLL}) {
                    HWND h = GetDlgItem(hwnd, id);
                    if (!h) continue;
                    auto* vis = reinterpret_cast<ButtonVisual*>(GetWindowLongPtrW(h, GWLP_USERDATA));
                    if (!vis || vis->kind != ButtonVisual::Kind::Switch) continue;
                    float target = vis->active ? 1.0f : 0.0f;
                    float diff = target - vis->switch_pos;
                    if (std::abs(diff) > 0.005f) {
                        vis->switch_pos += diff * alpha;
                        any_active = true;
                        InvalidateRect(h, nullptr, FALSE);
                    } else if (vis->switch_pos != target) {
                        vis->switch_pos = target;
                        InvalidateRect(h, nullptr, FALSE);
                    }
                }
                if (!any_active) {
                    KillTimer(hwnd, kTimerSwitchAnim);
                    app->switch_anim_active = false;
                    if (!app->smooth_scroll_active && app->timer_period_active) {
                        timeEndPeriod(1);
                        app->timer_period_active = false;
                    }
                }
                return 0;
            }
            break;
        }
        case WM_MEASUREITEM: {
            auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);
            if (mis && mis->CtlID == IDC_FONT_COMBO) {
                mis->itemHeight = static_cast<UINT>(dp(app, 28));
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
            if (dis && (dis->CtlType == ODT_COMBOBOX || dis->CtlID == IDC_FONT_COMBO)) {
                draw_font_combo_item(app, dis);
                return TRUE;
            }
            draw_owner_button(app, dis);
            return TRUE;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, kRgbTextMuted);
            return reinterpret_cast<LRESULT>(app->br_panel_bg);
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            SetTextColor(hdc, kRgbTextMain);
            SetBkColor(hdc, kRgbEditBg);
            return reinterpret_cast<LRESULT>(app->br_edit_bg);
        }
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                app->was_minimized = true;
                return 0;
            }
            layout_window(app);
            if (app->was_minimized) {
                app->was_minimized = false;
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
            mmi->ptMinTrackSize.x = dp(app, 840);
            mmi->ptMinTrackSize.y = dp(app, 640);
            return 0;
        }
        case WM_DPICHANGED: {
            app->dpi = HIWORD(wparam);
            rebuild_fonts(app);
            const auto* prc = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd, nullptr, prc->left, prc->top,
                         prc->right - prc->left, prc->bottom - prc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layout_window(app);
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wparam);
            int code = HIWORD(wparam);

            if (id == IDC_URL_EDIT && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
                if (code == EN_SETFOCUS) {
                    app->last_focus_hwnd = app->url_edit;
                }
                const TrackRect& tr = app->url_box_rect;
                RECT inv{tr.x, tr.y, tr.w, tr.h};
                InvalidateRect(hwnd, &inv, FALSE);
                return 0;
            }

            if (id == IDC_FONT_EDIT && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
                if (code == EN_SETFOCUS) {
                    app->last_focus_hwnd = app->font_edit;
                } else if (code == EN_KILLFOCUS) {
                    commit_font_edit(app);
                }
                const TrackRect& tr = app->font_box_rect;
                RECT inv{tr.x, tr.y, tr.w, tr.h};
                InvalidateRect(hwnd, &inv, FALSE);
                return 0;
            }

            if (id == IDC_FONT_COMBO && (code == CBN_SELCHANGE || code == CBN_SELENDOK)) {
                app->last_focus_hwnd = nullptr;
                LRESULT sel = SendMessageW(app->font_combo, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < app->combo_fonts.size()) {
                    int idx = static_cast<int>(sel);
                    if (idx != app->committed_font_idx || code == CBN_SELENDOK) {
                        app->committed_font_idx = idx;
                        const std::wstring& val = app->combo_fonts[static_cast<size_t>(idx)].option_value;
                        apply_picked_font(app, val);
                    }
                }
                return 0;
            }

            if (code != BN_CLICKED) break;
            app->last_focus_hwnd = nullptr;

            if (id == IDC_BTN_FETCH) {
                int len = GetWindowTextLengthW(app->url_edit);
                std::wstring buf(static_cast<size_t>(len), L'\0');
                if (len > 0) GetWindowTextW(app->url_edit, buf.data(), len + 1);
                start_fetch(app, ttp::utf16_to_utf8(buf));
                return 0;
            }
            if (id == IDC_BTN_SAVE) {
                DWORD msg_pos = GetMessagePos();
                POINT pt{GET_X_LPARAM(msg_pos), GET_Y_LPARAM(msg_pos)};
                RECT btn_rc{};
                GetClientRect(app->btn_save, &btn_rc);
                ScreenToClient(app->btn_save, &pt);
                if (PtInRect(&btn_rc, pt) && pt.x >= btn_rc.right - dp(app, 24)) {
                    show_save_format_menu(app);
                } else {
                    save_image_dialog(app, app->export_format);
                }
                return 0;
            }
            if (id == IDC_BTN_COPY) { copy_image_to_clipboard(app); return 0; }
            if (id == IDC_BTN_FONT_FILE) { browse_font_file_dialog(app); return 0; }

            bool dirty = true;
            bool scale_only = false;
            switch (id) {
                case IDC_THEME_LIGHT: app->options.theme = ttp::Theme::Light; break;
                case IDC_THEME_DIM: app->options.theme = ttp::Theme::Dim; break;
                case IDC_THEME_DARK: app->options.theme = ttp::Theme::Dark; break;
                case IDC_BG_GRADIENT: app->options.background = ttp::BackgroundKind::Gradient; break;
                case IDC_BG_SOLID: app->options.background = ttp::BackgroundKind::Solid; break;
                case IDC_BG_NONE: app->options.background = ttp::BackgroundKind::None; break;
                case IDC_PAD_NONE: app->options.padding_px = 0; app->options.padding_is_none = true; break;
                case IDC_PAD_SMALL: app->options.padding_px = 32; app->options.padding_is_none = false; break;
                case IDC_PAD_MEDIUM: app->options.padding_px = 64; app->options.padding_is_none = false; break;
                case IDC_PAD_LARGE: app->options.padding_px = 112; app->options.padding_is_none = false; break;
                case IDC_ASPECT_AUTO: app->options.aspect_ratio = 0.0; break;
                case IDC_ASPECT_SQUARE: app->options.aspect_ratio = 1.0; break;
                case IDC_ASPECT_PORTRAIT: app->options.aspect_ratio = 0.8; break;
                case IDC_ASPECT_LANDSCAPE: app->options.aspect_ratio = 16.0 / 9.0; break;
                case IDC_SCALE_1: app->options.scale = 1; scale_only = true; break;
                case IDC_SCALE_2: app->options.scale = 2; scale_only = true; break;
                case IDC_SCALE_3: app->options.scale = 3; scale_only = true; break;
                case IDC_SCALE_4: app->options.scale = 4; scale_only = true; break;
                case IDC_CHK_METRICS: app->options.show_metrics = !app->options.show_metrics; break;
                case IDC_CHK_DATE: app->options.show_date = !app->options.show_date; break;
                case IDC_CHK_REPLIES:
                    app->options.show_replies = !app->options.show_replies;
                    if (app->showing_translation && app->tweet.has_value()) {
                        size_t cnt = apply_cached_translations_to_tweet(
                            *app->tweet, app->cached_translations_by_id, app->options.show_replies
                        );
                        app->showing_translation = (cnt > 0);
                        app->render_session.set_translations_from(*app->tweet);
                    }
                    break;
                case IDC_CHK_AUTHOR: app->options.show_author = !app->options.show_author; break;
                case IDC_CHK_SMOOTH_SCROLL:
                    app->smooth_scroll = !app->smooth_scroll;
                    if (!app->smooth_scroll) {
                        stop_smooth_scroll(app, true);
                    }
                    scale_only = true;
                    break;
                case IDC_BTN_TRANSLATE:
                    toggle_or_fetch_translation(app);
                    return 0;
                default:
                    if (id >= IDC_SWATCH_BASE && id < IDC_SWATCH_BASE + 5) {
                        size_t idx = static_cast<size_t>(id - IDC_SWATCH_BASE);
                        if (app->options.background == ttp::BackgroundKind::Solid) {
                            const auto& s = ttp::solid_presets();
                            if (idx < s.size()) app->options.solid_id = s[idx].id;
                        } else if (app->options.background == ttp::BackgroundKind::Gradient) {
                            const auto& g = ttp::gradient_presets();
                            if (idx < g.size()) app->options.gradient_id = g[idx].id;
                        }
                    } else {
                        dirty = false;
                    }
                    break;
            }
            if (dirty) {
                sync_controls_ui(app);
                if (scale_only) update_export_size_label(app);
                else schedule_rebuild_preview(app);
            }
            return 0;
        }
        case WM_APP_REBUILD_PREVIEW: {
            app->preview_rebuild_pending = false;
            rebuild_preview(app);
            return 0;
        }
        case WM_ACTIVATE: {
            if (LOWORD(wparam) == WA_INACTIVE) {
                return DefWindowProcW(hwnd, msg, wparam, lparam);
            }
            HWND target = (LOWORD(wparam) == WA_ACTIVE) ? resolve_restore_focus(app) : nullptr;
            LRESULT lr = DefWindowProcW(hwnd, msg, wparam, lparam);
            if (target) {
                restore_focus_target(app, target);
            }
            return lr;
        }
        case WM_SETFOCUS: {
            if (HWND target = resolve_restore_focus(app)) {
                restore_focus_target(app, target);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            app->last_focus_hwnd = nullptr;
            SetFocus(hwnd);
            return 0;
        }
        case WM_PASTE: {
            if (app->url_edit) {
                SetFocus(app->url_edit);
                app->last_focus_hwnd = app->url_edit;
                SendMessageW(app->url_edit, WM_PASTE, 0, 0);
            }
            return 0;
        }
        case WM_APP_FETCH_STATUS: {
            std::unique_ptr<std::wstring> msg_ptr(reinterpret_cast<std::wstring*>(lparam));
            uint64_t req_id = static_cast<uint64_t>(wparam);
            if ((req_id == app->active_request_id || req_id == app->active_translate_request_id) && msg_ptr) {
                set_status(app, *msg_ptr, kRgbTextMuted);
            }
            return 0;
        }
        case WM_APP_FETCH_OK: {
            std::unique_ptr<FetchResultMsg> msg_ptr(reinterpret_cast<FetchResultMsg*>(lparam));
            if (msg_ptr->request_id == app->active_request_id) {
                app->is_fetching = false;
                app->tweet = std::move(msg_ptr->tweet);
                std::string new_key = tweet_cache_key(*app->tweet);
                app->showing_translation = false;
                if (new_key != app->cached_translation_root_key) {
                    app->cached_translation_root_key = new_key;
                    app->cached_translations_by_id.clear();
                }
                app->render_session.prepare(*app->tweet);
                reset_preview_view(app);
                sync_controls_ui(app);
                rebuild_preview(app);
                std::wstring status = L"已加载 @" + ttp::utf8_to_utf16(app->tweet->author.username);
                if (!app->tweet->parent_chain.empty()) {
                    status += L"（含 " + std::to_wstring(app->tweet->parent_chain.size()) + L" 条上级回复）";
                }
                set_status(app, status, kRgbSuccess);
            }
            return 0;
        }
        case WM_APP_FETCH_ERR: {
            std::unique_ptr<FetchResultMsg> msg_ptr(reinterpret_cast<FetchResultMsg*>(lparam));
            if (msg_ptr->request_id == app->active_request_id) {
                app->is_fetching = false;
                sync_controls_ui(app);
                if (app->preview_hwnd) InvalidateRect(app->preview_hwnd, nullptr, FALSE);
                set_status(app, L"加载失败：" + ttp::utf8_to_utf16(msg_ptr->error), kRgbError);
            }
            return 0;
        }
        case WM_APP_TRANSLATE_OK: {
            std::unique_ptr<TranslateResultMsg> msg_ptr(reinterpret_cast<TranslateResultMsg*>(lparam));
            if (msg_ptr->request_id == app->active_translate_request_id) {
                app->is_translating = false;
                bool same_tweet = app->tweet.has_value() &&
                                  (tweet_cache_key(*app->tweet) == msg_ptr->root_key);
                if (same_tweet) {
                    app->cached_translation_root_key = msg_ptr->root_key;
                    for (auto& kv : msg_ptr->translations) {
                        app->cached_translations_by_id[kv.first] = std::move(kv.second);
                    }
                    apply_translation_view(app, true);
                    if (app->showing_translation) {
                        set_status(app, L"已获取中文译文（已缓存）", kRgbSuccess);
                    } else {
                        set_status(app, L"未获取到中文译文，可稍后再试", kRgbError);
                    }
                } else {
                    sync_controls_ui(app);
                }
            }
            return 0;
        }
        case WM_APP_TRANSLATE_ERR: {
            std::unique_ptr<TranslateResultMsg> msg_ptr(reinterpret_cast<TranslateResultMsg*>(lparam));
            if (msg_ptr->request_id == app->active_translate_request_id) {
                app->is_translating = false;
                sync_controls_ui(app);
                set_status(app, L"翻译请求失败：" + ttp::utf8_to_utf16(msg_ptr->error), kRgbError);
            }
            return 0;
        }
        case WM_DESTROY: {
            stop_smooth_scroll(app, false);
            for (int id : std::initializer_list<int>{
                     IDC_BTN_FETCH, IDC_BTN_SAVE, IDC_BTN_COPY,
                     IDC_THEME_LIGHT, IDC_THEME_DIM, IDC_THEME_DARK,
                     IDC_BG_GRADIENT, IDC_BG_SOLID, IDC_BG_NONE,
                     IDC_SWATCH_BASE, IDC_SWATCH_BASE + 1, IDC_SWATCH_BASE + 2, IDC_SWATCH_BASE + 3, IDC_SWATCH_BASE + 4,
                     IDC_PAD_NONE, IDC_PAD_SMALL, IDC_PAD_MEDIUM, IDC_PAD_LARGE,
                     IDC_ASPECT_AUTO, IDC_ASPECT_SQUARE, IDC_ASPECT_PORTRAIT, IDC_ASPECT_LANDSCAPE,
                     IDC_SCALE_1, IDC_SCALE_2, IDC_SCALE_3, IDC_SCALE_4,
                     IDC_BTN_FONT_FILE,
                     IDC_CHK_METRICS, IDC_CHK_DATE, IDC_CHK_REPLIES, IDC_CHK_AUTHOR, IDC_CHK_SMOOTH_SCROLL,
                     IDC_BTN_TRANSLATE
                 }) {
                HWND h = GetDlgItem(hwnd, id);
                if (h) {
                    delete reinterpret_cast<ButtonVisual*>(GetWindowLongPtrW(h, GWLP_USERDATA));
                    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
                }
            }
            reset_preview_rt_resources(app);
            app->last_preview = {};
            app->render_session.clear();
            app->combo_fonts.clear();
            if (app->ui_font) { DeleteObject(app->ui_font); app->ui_font = nullptr; }
            app->ui_render_params.Reset();
            if (app->gdi_font_res) { RemoveFontMemResourceEx(app->gdi_font_res); app->gdi_font_res = nullptr; }
            app->ui_font_col.Reset();
            if (app->ui_dw5 && app->ui_mem_loader) {
                app->ui_dw5->UnregisterFontFileLoader(app->ui_mem_loader.Get());
            }
            app->ui_mem_loader.Reset();
            app->ui_dw5.Reset();
            if (app->br_win_bg) DeleteObject(app->br_win_bg);
            if (app->br_panel_bg) DeleteObject(app->br_panel_bg);
            if (app->br_edit_bg) DeleteObject(app->br_edit_bg);
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    AppState app;
    g_app = &app;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::string arg = ttp::utf16_to_utf8(argv[i]);
            if (arg == "--from-json" && i + 1 < argc) {
                app.initial_from_json = ttp::utf16_to_utf8(argv[++i]);
            } else if (arg == "--font" && i + 1 < argc) {
                app.options.font_family = ttp::utf16_to_utf8(argv[++i]);
            } else if (arg == "--lang" && i + 1 < argc) {
                app.options.chinese_ui = (ttp::utf16_to_utf8(argv[++i]) != "en");
            } else if (arg == "--smoke-shot" && i + 1 < argc) {
                app.smoke_shot_path = ttp::utf16_to_utf8(argv[++i]);
            } else if (arg == "--smoke-font-shot" && i + 1 < argc) {
                app.smoke_font_shot_path = ttp::utf16_to_utf8(argv[++i]);
            } else if (arg == "--smoke-max-shot" && i + 1 < argc) {
                app.smoke_max_shot_path = ttp::utf16_to_utf8(argv[++i]);
            } else if (!arg.empty() && arg[0] != '-' && app.initial_url.empty()) {
                app.initial_url = arg;
            }
        }
        LocalFree(argv);
    }

    WNDCLASSEXW wc_prev{};
    wc_prev.cbSize = sizeof(wc_prev);
    wc_prev.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc_prev.lpfnWndProc = preview_wnd_proc;
    wc_prev.hInstance = hInst;
    wc_prev.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc_prev.lpszClassName = L"XnapPreview";
    RegisterClassExW(&wc_prev);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    constexpr int IDI_APP_ICON = 101;
    wc.hIcon = reinterpret_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = reinterpret_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"XnapMain";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        L"XnapMain",
        L"Xnap",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1100, 800,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;

    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi != 96) {
        SetWindowPos(hwnd, nullptr, 0, 0,
                     MulDiv(1100, static_cast<int>(dpi), 96),
                     MulDiv(800, static_cast<int>(dpi), 96),
                     SWP_NOMOVE | SWP_NOZORDER);
    } else {
        SetWindowPos(hwnd, nullptr, 0, 0, 1100, 800, SWP_NOMOVE | SWP_NOZORDER);
    }

    ShowWindow(hwnd, nCmdShow ? nCmdShow : SW_SHOWNORMAL);
    UpdateWindow(hwnd);

    if (!app.smoke_shot_path.empty() || !app.smoke_font_shot_path.empty() || !app.smoke_max_shot_path.empty()) {
        MSG m{};
        DWORD start = GetTickCount();
        DWORD max_wait = app.initial_url.empty() ? 400 : 12000;
        while (GetTickCount() - start < max_wait) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (!app.is_fetching && (GetTickCount() - start >= 400)) break;
            Sleep(20);
        }
        if (!app.smoke_shot_path.empty()) {
            capture_window_png(hwnd, app.smoke_shot_path);
        }
        if (!app.smoke_max_shot_path.empty()) {
            ShowWindow(hwnd, SW_MAXIMIZE);
            UpdateWindow(hwnd);
            DWORD mstart = GetTickCount();
            while (GetTickCount() - mstart < 200) {
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                Sleep(15);
            }
            capture_window_png(hwnd, app.smoke_max_shot_path);
        }
        if (!app.smoke_font_shot_path.empty() && app.font_combo) {
            SendMessageW(app.font_combo, CB_SHOWDROPDOWN, TRUE, 0);
            DWORD dd_start = GetTickCount();
            while (GetTickCount() - dd_start < 250) {
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                Sleep(20);
            }
            COMBOBOXINFO cbi{};
            cbi.cbSize = sizeof(cbi);
            if (GetComboBoxInfo(app.font_combo, &cbi) && cbi.hwndList && IsWindowVisible(cbi.hwndList)) {
                int step_y = dp(&app, 28);
                for (int r = 1; r <= 5; ++r) {
                    PostMessageW(cbi.hwndList, WM_MOUSEMOVE, 0, MAKELPARAM(dp(&app, 40), r * step_y + step_y / 2));
                }
                DWORD hover_start = GetTickCount();
                while (GetTickCount() - hover_start < 120) {
                    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&m);
                        DispatchMessageW(&m);
                    }
                    Sleep(15);
                }
                capture_window_png(cbi.hwndList, app.smoke_font_shot_path);
            }
            SendMessageW(app.font_combo, CB_SHOWDROPDOWN, FALSE, 0);
        }
        DestroyWindow(hwnd);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if ((msg.message == WM_MOUSEWHEEL || msg.message == WM_MOUSEHWHEEL) && app.preview_hwnd &&
            (!app.font_combo || !SendMessageW(app.font_combo, CB_GETDROPPEDSTATE, 0, 0))) {
            POINT spt{GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam)};
            RECT prev_rc{};
            GetWindowRect(app.preview_hwnd, &prev_rc);
            if (PtInRect(&prev_rc, spt)) {
                if (msg.message == WM_MOUSEHWHEEL) {
                    handle_preview_wheel(&app, -GET_WHEEL_DELTA_WPARAM(msg.wParam), false, true, spt);
                } else {
                    bool ctrl = (GET_KEYSTATE_WPARAM(msg.wParam) & MK_CONTROL) != 0;
                    bool shift = (GET_KEYSTATE_WPARAM(msg.wParam) & MK_SHIFT) != 0;
                    handle_preview_wheel(&app, GET_WHEEL_DELTA_WPARAM(msg.wParam), ctrl, shift, spt);
                }
                continue;
            }
        }
        if (msg.message == WM_KEYDOWN) {
            HWND focus = GetFocus();
            if (msg.wParam == VK_RETURN && focus == app.font_edit) {
                commit_font_edit(&app);
                continue;
            }
            bool in_edit = (focus == app.url_edit || focus == app.font_edit);
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl) {
                if (msg.wParam == 'S') {
                    save_image_dialog(&app, app.export_format);
                    continue;
                }
                if (msg.wParam == 'C' && !in_edit) {
                    copy_image_to_clipboard(&app);
                    continue;
                }
            }
            if (ctrl || !in_edit) {
                if (msg.wParam == VK_OEM_PLUS || msg.wParam == VK_ADD) {
                    float base_zoom = app.smooth_scroll ? app.preview_target_zoom : app.preview_zoom;
                    zoom_preview_to(&app, base_zoom * 1.15f);
                    continue;
                }
                if (msg.wParam == VK_OEM_MINUS || msg.wParam == VK_SUBTRACT) {
                    float base_zoom = app.smooth_scroll ? app.preview_target_zoom : app.preview_zoom;
                    zoom_preview_to(&app, base_zoom / 1.15f);
                    continue;
                }
                if ((msg.wParam == '0' || msg.wParam == VK_NUMPAD0) && (ctrl || !in_edit)) {
                    if (app.smooth_scroll && app.last_preview.bitmap) {
                        app.preview_target_zoom = 1.0f;
                        app.preview_target_pan_x = 0.0f;
                        app.preview_target_pan_y = 0.0f;
                        app.smooth_zoom_has_anchor = false;
                        ensure_smooth_timer(&app);
                    } else {
                        reset_preview_view(&app);
                        if (app.last_preview.bitmap &&
                            app.last_preview.pixel_width > static_cast<UINT>(app.last_preview.logical_width)) {
                            rebuild_preview(&app);
                        } else {
                            update_export_size_label(&app);
                            if (app.preview_hwnd) InvalidateRect(app.preview_hwnd, nullptr, FALSE);
                        }
                    }
                    continue;
                }
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
