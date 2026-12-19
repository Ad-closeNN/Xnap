#include "embedded_font.hpp"
#include "models.hpp"
#include "renderer.hpp"
#include "fxtwitter_client.hpp"

namespace ttp {
const uint8_t* embedded_font_bytes() { return nullptr; }
size_t embedded_font_size() { return 0; }
const wchar_t* embedded_font_display_name() { return L"Segoe UI"; }
} // namespace ttp

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string trim_ws(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32);
    }
    return s;
}

bool read_line_utf8(std::string& out) {
    out.clear();
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (hIn != INVALID_HANDLE_VALUE && GetConsoleMode(hIn, &mode)) {
        std::wstring wbuf;
        wchar_t chunk[256]{};
        DWORD read_chars = 0;
        while (ReadConsoleW(hIn, chunk, 255, &read_chars, nullptr)) {
            if (read_chars == 0) return false;
            wbuf.append(chunk, read_chars);
            if (!wbuf.empty() && wbuf.back() == L'\n') break;
        }
        while (!wbuf.empty() && (wbuf.back() == L'\n' || wbuf.back() == L'\r')) {
            wbuf.pop_back();
        }
        out = ttp::utf16_to_utf8(wbuf);
        return true;
    }
    if (!std::getline(std::cin, out)) return false;
    if (!out.empty() && out.back() == '\r') out.pop_back();
    return true;
}

std::string prompt_str(const char* label, const std::string& def_val = "") {
    std::cout << label;
    if (!def_val.empty()) {
        std::cout << " (默认 " << def_val << ")";
    }
    std::cout << ": " << std::flush;
    std::string line;
    if (!read_line_utf8(line)) return def_val;
    line = trim_ws(line);
    return line.empty() ? def_val : line;
}

bool prompt_yes_no(const char* label, bool def_yes) {
    std::cout << label << (def_yes ? " [Y/n]: " : " [y/N]: ") << std::flush;
    std::string line;
    if (!read_line_utf8(line)) return def_yes;
    line = to_lower_ascii(trim_ws(line));
    if (line.empty()) return def_yes;
    if (line == "y" || line == "yes" || line == "1") return true;
    if (line == "n" || line == "no" || line == "0") return false;
    return def_yes;
}

ttp::Theme parse_theme(const std::string& raw) {
    std::string v = to_lower_ascii(trim_ws(raw));
    if (v == "light") return ttp::Theme::Light;
    if (v == "dim") return ttp::Theme::Dim;
    if (v == "dark") return ttp::Theme::Dark;
    throw std::invalid_argument("Invalid --theme: " + raw);
}

ttp::BackgroundKind parse_background(const std::string& raw) {
    std::string v = to_lower_ascii(trim_ws(raw));
    if (v == "gradient") return ttp::BackgroundKind::Gradient;
    if (v == "solid") return ttp::BackgroundKind::Solid;
    if (v == "none") return ttp::BackgroundKind::None;
    throw std::invalid_argument("Invalid --background: " + raw);
}

int parse_padding(const std::string& raw, bool& is_none) {
    std::string val = to_lower_ascii(trim_ws(raw));
    is_none = false;
    if (val == "none") { is_none = true; return 0; }
    if (val == "small") return 32;
    if (val == "medium") return 64;
    if (val == "large") return 112;
    throw std::invalid_argument("Invalid --padding (use none | small | medium | large): " + raw);
}

double parse_aspect(const std::string& raw) {
    std::string val = to_lower_ascii(trim_ws(raw));
    if (val == "auto") return 0.0;
    if (val == "square") return 1.0;
    if (val == "portrait") return 4.0 / 5.0;
    if (val == "landscape") return 16.0 / 9.0;
    throw std::invalid_argument("Invalid --aspect (use auto | square | portrait | landscape): " + raw);
}

void render_one(
    const std::string& target,
    const std::string& requested_output,
    bool include_replies,
    const ttp::RenderOptions& opts
) {
    ttp::TweetData tweet = ttp::fetch_tweet_data(target, true, true, true, include_replies);

    std::string output_path = requested_output;
    if (output_path.empty()) {
        output_path = ttp::default_output_filename(
            tweet.author.username, tweet.tweet_url, tweet.tweet_id
        );
    } else {
        std::filesystem::path p(ttp::utf8_to_utf16(output_path));
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
    }

    auto png = ttp::render_tweet_to_png(tweet, opts);
    std::wstring wout = ttp::utf8_to_utf16(output_path);
    HANDLE hFile = CreateFileW(wout.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Cannot open output file: " + output_path);
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, png.data(), static_cast<DWORD>(png.size()), &written, nullptr);
    CloseHandle(hFile);
    if (!ok || written != png.size()) {
        throw std::runtime_error("Failed writing PNG to: " + output_path);
    }

    std::cout << "Rendered @" << tweet.author.username << " (" << tweet.tweet_id << ") -> "
              << output_path << " (" << png.size() << " bytes)\n";
}

int run_interactive(ttp::RenderOptions opts, bool include_replies, const std::string& default_output) {
    std::cout << "Xnap CLI 交互模式 (直接回车使用默认值，输入 q 退出)\n\n";
    while (true) {
        std::cout << "推文链接或 ID (q 退出): " << std::flush;
        std::string target;
        if (!read_line_utf8(target)) break;
        target = trim_ws(target);
        std::string lower_target = to_lower_ascii(target);
        if (target.empty() || lower_target == "q" || lower_target == "exit" || lower_target == "quit") {
            break;
        }

        try {
            ttp::RenderOptions cur = opts;
            bool cur_replies = include_replies;

            cur.theme = parse_theme(prompt_str("卡片主题 [light/dim/dark]", "light"));
            cur.background = parse_background(prompt_str("背景样式 [none/solid/gradient]", "none"));
            if (cur.background == ttp::BackgroundKind::Solid) {
                cur.solid_id = to_lower_ascii(prompt_str("纯色预设 [graphite/paper/sky/plum]", cur.solid_id));
            } else if (cur.background == ttp::BackgroundKind::Gradient) {
                cur.gradient_id = to_lower_ascii(prompt_str("渐变预设 [violet/midnight/ocean/sunset/mist]", cur.gradient_id));
            }
            cur.padding_px = parse_padding(prompt_str("外边距 [none/small/medium/large]", "none"), cur.padding_is_none);
            cur.aspect_ratio = parse_aspect(prompt_str("画面比例 [auto/square/portrait/landscape]", "auto"));

            int s = std::stoi(prompt_str("导出倍率 [1..4]", std::to_string(cur.scale)));
            if (s < 1 || s > 4) throw std::invalid_argument("--scale must be 1..4");
            cur.scale = s;

            cur.font_family = prompt_str("推文字体", cur.font_family);
            cur.show_metrics = prompt_yes_no("显示互动数据与浏览量", cur.show_metrics);
            cur.show_date = prompt_yes_no("显示发布时间", cur.show_date);
            cur_replies = prompt_yes_no("包含上级回复上下文", cur_replies);
            cur.show_replies = cur_replies;

            std::string out_path = prompt_str("输出路径 (留空自动命名)", default_output);
            std::cout << "正在拉取并渲染...\n";
            render_one(target, out_path, cur_replies, cur);
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << "\n";
        }
        std::cout << "\n";
    }
    return 0;
}

void print_help() {
    std::cout <<
R"(Xnap CLI - Pure C++ Tweet-to-Image renderer (FxTwitter API + Direct2D/DirectWrite/WIC)

Usage:
  xnap-cli                          Enter interactive mode
  xnap-cli <tweet_url_or_id> [options]

Options:
  -o, --output <path>       Output PNG path (default: <username>-<tweetId>.png)
  --theme <name>            Card theme: light | dim | dark (default: light)
  --background <kind>       Frame background: gradient | solid | none (default: none)
  --solid <id>              Solid preset: graphite | paper | sky | plum (default: graphite)
  --gradient <id>           Gradient preset: violet | midnight | ocean | sunset | mist (default: violet)
  --padding <val>           none | small | medium | large (default: none)
  --aspect <val>            auto | square | portrait | landscape (default: auto)
  --scale <1..4>            PNG pixel ratio multiplier (default: 2)
  --font <name_or_path>     System font name(s) or font file (default: Microsoft YaHei UI, Segoe UI)
  --no-metrics              Hide likes/reposts/replies/bookmarks/views
  --no-date                 Hide timestamp and date
  --no-replies              Do not include parent reply chain context
  -h, --help                Show this help message
)";
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv) {
        std::cerr << "Error: Failed to parse command line\n";
        return 1;
    }

    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(wargc));
    for (int i = 0; i < wargc; ++i) {
        args.push_back(ttp::utf16_to_utf8(wargv[i]));
    }
    LocalFree(wargv);

    std::string target;
    std::string output_path;
    bool include_replies = true;
    ttp::RenderOptions opts;
    opts.font_family = "Microsoft YaHei UI, Segoe UI";

    try {
        for (size_t i = 1; i < args.size(); ++i) {
            const std::string& a = args[i];
            auto need_val = [&](const char* flag) -> const std::string& {
                if (i + 1 >= args.size()) {
                    throw std::invalid_argument(std::string("Missing value for ") + flag);
                }
                return args[++i];
            };

            if (a == "-h" || a == "--help") {
                print_help();
                return 0;
            } else if (a == "-o" || a == "--output") {
                output_path = need_val("-o/--output");
            } else if (a == "--theme") {
                opts.theme = parse_theme(need_val("--theme"));
            } else if (a == "--background") {
                opts.background = parse_background(need_val("--background"));
            } else if (a == "--solid") {
                opts.solid_id = need_val("--solid");
            } else if (a == "--gradient") {
                opts.gradient_id = need_val("--gradient");
            } else if (a == "--padding") {
                opts.padding_px = parse_padding(need_val("--padding"), opts.padding_is_none);
            } else if (a == "--aspect") {
                opts.aspect_ratio = parse_aspect(need_val("--aspect"));
            } else if (a == "--scale") {
                int s = std::stoi(need_val("--scale"));
                if (s < 1 || s > 4) throw std::invalid_argument("--scale must be 1..4");
                opts.scale = s;
            } else if (a == "--font") {
                opts.font_family = need_val("--font");
            } else if (a == "--no-metrics") {
                opts.show_metrics = false;
            } else if (a == "--no-date") {
                opts.show_date = false;
            } else if (a == "--no-replies") {
                include_replies = false;
                opts.show_replies = false;
            } else if (!a.empty() && a[0] == '-') {
                throw std::invalid_argument("Unknown option: " + a);
            } else if (target.empty()) {
                target = a;
            } else {
                throw std::invalid_argument("Unexpected positional argument: " + a);
            }
        }

        if (target.empty()) {
            return run_interactive(opts, include_replies, output_path);
        }

        render_one(target, output_path, include_replies, opts);
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }
}
