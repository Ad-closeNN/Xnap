#include "fxtwitter_client.hpp"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <numbers>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace ttp {
namespace {

constexpr size_t kMaxImageBytes = 8 * 1024 * 1024;
constexpr int kMaxMediaAssets = 4;

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool is_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_ascii_alnum_underscore(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

bool is_all_digits(const std::string& s) {
    if (s.empty() || s.size() > 30) return false;
    return std::all_of(s.begin(), s.end(), is_ascii_digit);
}

std::string trim_ascii_ws(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool starts_with_ci(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::string url_encode(const std::string& value) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

bool decode_next_utf8(const std::string& s, size_t& pos, uint32_t& cp) {
    if (pos >= s.size()) return false;
    unsigned char b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) {
        cp = b0;
        pos += 1;
        return true;
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
        cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3F);
        pos += 2;
        return true;
    }
    if ((b0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
        cp = ((b0 & 0x0F) << 12) |
             ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[pos + 2]) & 0x3F);
        pos += 3;
        return true;
    }
    if ((b0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
        cp = ((b0 & 0x07) << 18) |
             ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 12) |
             ((static_cast<unsigned char>(s[pos + 2]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[pos + 3]) & 0x3F);
        pos += 4;
        return true;
    }
    cp = b0;
    pos += 1;
    return true;
}

void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool is_unicode_space(uint32_t cp) {
    if (cp <= 0x20 && (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v')) {
        return true;
    }
    if (cp <= 0xFFFF) {
        WORD t = 0;
        wchar_t wc = static_cast<wchar_t>(cp);
        if (GetStringTypeW(CT_CTYPE1, &wc, 1, &t)) {
            return (t & C1_SPACE) != 0;
        }
    }
    return false;
}

bool is_unicode_letter(uint32_t cp) {
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return true;
    if (cp < 0x80) return false;
    if (cp <= 0xFFFF) {
        WORD t = 0;
        wchar_t wc = static_cast<wchar_t>(cp);
        if (GetStringTypeW(CT_CTYPE1, &wc, 1, &t)) {
            return (t & C1_ALPHA) != 0;
        }
    }
    // Supplementary CJK unified ideographs
    return cp >= 0x20000 && cp <= 0x2FA1F;
}

bool is_unicode_digit(uint32_t cp) {
    if (cp >= '0' && cp <= '9') return true;
    if (cp < 0x80) return false;
    if (cp <= 0xFFFF) {
        WORD t = 0;
        wchar_t wc = static_cast<wchar_t>(cp);
        if (GetStringTypeW(CT_CTYPE1, &wc, 1, &t)) {
            return (t & C1_DIGIT) != 0;
        }
    }
    return false;
}

bool is_unicode_word(uint32_t cp) {
    return cp == '_' || is_unicode_letter(cp) || is_unicode_digit(cp);
}

struct HttpResponse {
    DWORD status_code = 0;
    std::string content_type;
    std::vector<uint8_t> body;
};

HttpResponse winhttp_get(const std::string& url, const std::wstring& extra_headers, size_t max_bytes) {
    std::wstring wurl = utf8_to_utf16(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[256]{};
    wchar_t path_buf[4096]{};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host_buf));
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path_buf));

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        throw std::runtime_error("无效的 URL：" + url);
    }

    const wchar_t* ua =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
        L"AppleWebKit/537.36 (KHTML, like Gecko) Chrome/145.0.0.0 Safari/537.36";

    HINTERNET hSession = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) throw std::runtime_error("初始化网络会话失败 (WinHttpOpen)");

    auto close_session = [&]() { WinHttpCloseHandle(hSession); };
    WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 20000);

    HINTERNET hConnect = WinHttpConnect(hSession, host_buf, uc.nPort, 0);
    if (!hConnect) {
        close_session();
        throw std::runtime_error("连接服务器失败 (WinHttpConnect)");
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, L"GET", path_buf, nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, flags
    );
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        close_session();
        throw std::runtime_error("创建网络请求失败 (WinHttpOpenRequest)");
    }

    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));

    if (!extra_headers.empty()) {
        WinHttpAddRequestHeaders(hRequest, extra_headers.c_str(),
                                 static_cast<DWORD>(extra_headers.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD);
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) {
        ok = WinHttpReceiveResponse(hRequest, nullptr);
    }
    if (!ok) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        close_session();
        throw std::runtime_error("网络请求失败 (Win32 错误码 " + std::to_string(err) + ")");
    }

    HttpResponse resp;
    DWORD status_size = sizeof(resp.status_code);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &resp.status_code, &status_size,
                        WINHTTP_NO_HEADER_INDEX);

    wchar_t ct_buf[256]{};
    DWORD ct_size = sizeof(ct_buf);
    if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                            ct_buf, &ct_size, WINHTTP_NO_HEADER_INDEX)) {
        resp.content_type = to_lower_ascii(utf16_to_utf8(std::wstring(ct_buf)));
    }

    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
        size_t old_size = resp.body.size();
        if (old_size + avail > max_bytes) {
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            close_session();
            throw std::runtime_error("响应数据超出最大字节限制");
        }
        resp.body.resize(old_size + avail);
        DWORD read = 0;
        if (!WinHttpReadData(hRequest, resp.body.data() + old_size, avail, &read)) {
            break;
        }
        resp.body.resize(old_size + read);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    close_session();
    return resp;
}

std::vector<uint8_t> download_image_bytes(const std::string& url) {
    if (url.empty()) return {};
    try {
        HttpResponse r = winhttp_get(url, L"", kMaxImageBytes);
        if (r.status_code == 200 && r.content_type.rfind("image/", 0) == 0) {
            return r.body;
        }
    } catch (...) {
    }
    return {};
}

bool extract_status_from_path(const std::string& path, std::string& out_user, std::string& out_id) {
    // Match /status/<id> or /statuses/<id> and optional leading /@?<username>/
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == '/') ++i;
        if (i >= path.size()) break;
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        parts.push_back(path.substr(i, j - i));
        i = j;
    }

    for (size_t idx = 0; idx + 1 < parts.size(); ++idx) {
        std::string seg = to_lower_ascii(parts[idx]);
        if ((seg == "status" || seg == "statuses") && is_all_digits(parts[idx + 1])) {
            out_id = parts[idx + 1];
            if (idx == 1) {
                std::string candidate = parts[0];
                if (!candidate.empty() && candidate[0] == '@') candidate.erase(0, 1);
                if (!candidate.empty() && candidate.size() <= 15 &&
                    std::all_of(candidate.begin(), candidate.end(), is_ascii_alnum_underscore)) {
                    out_user = (to_lower_ascii(candidate) == "i") ? "i" : candidate;
                } else {
                    out_user = "i";
                }
            } else {
                out_user = "i";
            }
            return true;
        }
    }
    return false;
}

bool extract_status_from_url(const std::string& url, std::string& out_user, std::string& out_id) {
    size_t scheme = url.find("://");
    if (scheme == std::string::npos) {
        return extract_status_from_path(url, out_user, out_id);
    }
    size_t slash = url.find('/', scheme + 3);
    if (slash == std::string::npos) return false;
    return extract_status_from_path(url.substr(slash), out_user, out_id);
}

} // namespace

std::wstring utf8_to_utf16(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string utf16_to_utf8(const std::wstring& utf16) {
    if (utf16.empty()) return {};
    int needed = WideCharToMultiByte(
        CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()), nullptr, 0, nullptr, nullptr
    );
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()), out.data(), needed, nullptr, nullptr
    );
    return out;
}

std::string normalize_tweet_url(const std::string& raw_input) {
    std::string token = trim_ascii_ws(raw_input);
    // Strip surrounding ASCII quotes and angle brackets up to 3 passes
    for (int pass = 0; pass < 3; ++pass) {
        size_t a = 0;
        while (a < token.size() &&
               (token[a] == '"' || token[a] == '\'' || token[a] == '<' || token[a] == '(' || token[a] == '[' || token[a] == '{')) {
            ++a;
        }
        size_t b = token.size();
        while (b > a &&
               (token[b - 1] == '"' || token[b - 1] == '\'' || token[b - 1] == '>' ||
                token[b - 1] == ')' || token[b - 1] == ']' || token[b - 1] == '}' ||
                token[b - 1] == '.' || token[b - 1] == ',' || token[b - 1] == ';' ||
                token[b - 1] == ':' || token[b - 1] == '!' || token[b - 1] == '?')) {
            --b;
        }
        std::string next = trim_ascii_ws(token.substr(a, b - a));
        if (next == token) break;
        token = next;
    }

    if (token.empty()) {
        throw std::invalid_argument("请粘贴 X 推文链接，例如 https://x.com/name/status/123。");
    }

    if (is_all_digits(token)) {
        return "https://x.com/i/status/" + token;
    }

    if (!starts_with_ci(token, "http://") && !starts_with_ci(token, "https://")) {
        token = "https://" + token;
    }

    size_t scheme_end = token.find("://");
    std::string rest = token.substr(scheme_end + 3);
    size_t path_pos = rest.find_first_of("/?#");
    std::string authority = (path_pos == std::string::npos) ? rest : rest.substr(0, path_pos);
    std::string path_and_q = (path_pos == std::string::npos) ? "/" : rest.substr(path_pos);
    size_t q_pos = path_and_q.find_first_of("?#");
    std::string path = (q_pos == std::string::npos) ? path_and_q : path_and_q.substr(0, q_pos);
    if (path.empty()) path = "/";

    std::string host = to_lower_ascii(authority);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    if (host.rfind("www.", 0) == 0) host.erase(0, 4);

    if (host.find('.') == std::string::npos) {
        throw std::invalid_argument("无效的 X 推文链接：" + raw_input);
    }

    static const std::unordered_set<std::string> kShortHosts = {"t.co", "pic.x.com", "pic.twitter.com"};
    if (kShortHosts.count(host)) {
        std::string p = path;
        if (p.size() > 1 && p.back() == '/') p.pop_back();
        if (p.size() >= 2 && p.size() <= 41 && p[0] == '/' &&
            std::all_of(p.begin() + 1, p.end(), [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
            })) {
            return "https://" + host + p;
        }
        throw std::invalid_argument("无效的 X 短链接：" + raw_input);
    }

    static const std::unordered_set<std::string> kXHosts = {
        "x.com", "twitter.com", "mobile.x.com", "mobile.twitter.com",
        "fxtwitter.com", "vxtwitter.com", "fixupx.com", "fixvx.com",
    };

    std::string user, tid;
    if (extract_status_from_path(path, user, tid)) {
        return "https://x.com/" + user + "/status/" + tid;
    }

    if (kXHosts.count(host)) {
        throw std::invalid_argument("这看起来像是 X 主页或个人资料页，而不是具体推文：" + raw_input);
    }
    throw std::invalid_argument("仅支持 X / Twitter 推文链接：" + raw_input);
}

std::string clean_username(const std::string& raw_username, const std::string& fallback) {
    std::string out;
    size_t start = 0;
    while (start < raw_username.size() && raw_username[start] == '@') ++start;
    for (size_t i = start; i < raw_username.size() && out.size() < 15; ++i) {
        if (is_ascii_alnum_underscore(raw_username[i])) {
            out.push_back(raw_username[i]);
        }
    }
    return out.empty() ? fallback : out;
}

BadgeType normalize_badge(bool verified, const std::string& verified_type) {
    std::string vt = to_lower_ascii(trim_ascii_ws(verified_type));
    if (vt == "business" || vt == "gold" || vt == "organization" ||
        vt == "verified_org" || vt == "verified_organization") {
        return BadgeType::Gold;
    }
    if (vt == "government" || vt == "gray" || vt == "grey") {
        return BadgeType::Gray;
    }
    if (vt == "blue") return BadgeType::Blue;
    if (vt == "none") return BadgeType::None;
    return verified ? BadgeType::Blue : BadgeType::None;
}

std::string decode_tweet_text(const std::string& text, bool strip_trailing_tco) {
    std::string decoded;
    decoded.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '&') {
            if (text.compare(i, 5, "&amp;") == 0) { decoded.push_back('&'); i += 5; continue; }
            if (text.compare(i, 4, "&lt;") == 0) { decoded.push_back('<'); i += 4; continue; }
            if (text.compare(i, 4, "&gt;") == 0) { decoded.push_back('>'); i += 4; continue; }
            if (text.compare(i, 6, "&quot;") == 0) { decoded.push_back('"'); i += 6; continue; }
            if (text.compare(i, 5, "&#39;") == 0) { decoded.push_back('\''); i += 5; continue; }
            if (i + 3 < text.size() && text[i + 1] == '#') {
                size_t semi = text.find(';', i + 2);
                if (semi != std::string::npos && semi - i <= 10) {
                    bool hex = (text[i + 2] == 'x' || text[i + 2] == 'X');
                    std::string num_str = text.substr(i + (hex ? 3 : 2), semi - (i + (hex ? 3 : 2)));
                    if (!num_str.empty()) {
                        try {
                            unsigned long cp = std::stoul(num_str, nullptr, hex ? 16 : 10);
                            if (cp > 0 && cp <= 0x10FFFF) {
                                append_utf8_cp(decoded, static_cast<uint32_t>(cp));
                                i = semi + 1;
                                continue;
                            }
                        } catch (...) {
                        }
                    }
                }
            }
        }
        decoded.push_back(text[i++]);
    }

    if (strip_trailing_tco) {
        size_t end = decoded.size();
        while (end > 0 && std::isspace(static_cast<unsigned char>(decoded[end - 1]))) --end;
        // Check trailing https://t.co/<alnum>
        size_t pos = end;
        while (pos > 0 && is_ascii_alnum_underscore(decoded[pos - 1])) --pos;
        const std::string kPrefix = "https://t.co/";
        if (pos < end && pos >= kPrefix.size() &&
            decoded.compare(pos - kPrefix.size(), kPrefix.size(), kPrefix) == 0) {
            size_t link_start = pos - kPrefix.size();
            if (link_start == 0 || std::isspace(static_cast<unsigned char>(decoded[link_start - 1]))) {
                decoded.erase(link_start);
            }
        }
    }

    return trim_ascii_ws(decoded);
}

std::vector<TextSegment> tokenize_tweet_text(const std::string& text) {
    std::vector<TextSegment> segments;
    if (text.empty()) return segments;

    auto push_text = [&](const std::string& chunk) {
        if (chunk.empty()) return;
        if (!segments.empty() && segments.back().kind == SegmentKind::Text) {
            segments.back().text += chunk;
        } else {
            segments.push_back({SegmentKind::Text, chunk});
        }
    };

    size_t pos = 0;
    uint32_t prev_cp = 0;
    bool has_prev = false;

    while (pos < text.size()) {
        // 1. Link: http:// or https:// followed by non-whitespace
        if (starts_with_ci(text.substr(pos, 8), "https://") ||
            starts_with_ci(text.substr(pos, 7), "http://")) {
            size_t end = pos;
            while (end < text.size()) {
                size_t next = end;
                uint32_t cp = 0;
                decode_next_utf8(text, next, cp);
                if (is_unicode_space(cp)) break;
                end = next;
            }
            std::string raw_link = text.substr(pos, end - pos);
            std::string disp = raw_link;
            if (starts_with_ci(disp, "https://")) disp.erase(0, 8);
            else if (starts_with_ci(disp, "http://")) disp.erase(0, 7);
            if (starts_with_ci(disp, "www.")) disp.erase(0, 4);
            segments.push_back({SegmentKind::Link, disp});

            size_t tmp = end > 0 ? end - 1 : 0;
            prev_cp = static_cast<unsigned char>(text[tmp]);
            has_prev = true;
            pos = end;
            continue;
        }

        // 2. @mention: (?<![\w@])(@[A-Za-z0-9_]{1,15})(?![\w@])
        if (text[pos] == '@' && (!has_prev || (!is_unicode_word(prev_cp) && prev_cp != '@'))) {
            size_t end = pos + 1;
            while (end < text.size() && (end - (pos + 1)) < 15 && is_ascii_alnum_underscore(text[end])) {
                ++end;
            }
            if (end > pos + 1) {
                size_t look = end;
                uint32_t next_cp = 0;
                bool has_next = decode_next_utf8(text, look, next_cp);
                if (!has_next || (!is_unicode_word(next_cp) && next_cp != '@')) {
                    segments.push_back({SegmentKind::Mention, text.substr(pos, end - pos)});
                    prev_cp = static_cast<unsigned char>(text[end - 1]);
                    has_prev = true;
                    pos = end;
                    continue;
                }
            }
        }

        // 3. #hashtag: (?<![\w#&])(#[\p{L}\p{N}_]*\p{L}[\p{L}\p{N}_]*)
        if (text[pos] == '#' && (!has_prev || (!is_unicode_word(prev_cp) && prev_cp != '#' && prev_cp != '&'))) {
            size_t end = pos + 1;
            bool has_letter = false;
            uint32_t last_cp = '#';
            while (end < text.size()) {
                size_t next = end;
                uint32_t cp = 0;
                decode_next_utf8(text, next, cp);
                if (!is_unicode_word(cp)) break;
                if (is_unicode_letter(cp)) has_letter = true;
                last_cp = cp;
                end = next;
            }
            if (has_letter && end > pos + 1) {
                segments.push_back({SegmentKind::Hashtag, text.substr(pos, end - pos)});
                prev_cp = last_cp;
                has_prev = true;
                pos = end;
                continue;
            }
        }

        // 4. $cashtag: (?<![\w$])(\$[A-Za-z]{1,6})(?![\w])
        if (text[pos] == '$' && (!has_prev || (!is_unicode_word(prev_cp) && prev_cp != '$'))) {
            size_t end = pos + 1;
            while (end < text.size() && (end - (pos + 1)) < 6 &&
                   ((text[end] >= 'A' && text[end] <= 'Z') || (text[end] >= 'a' && text[end] <= 'z'))) {
                ++end;
            }
            if (end > pos + 1) {
                size_t look = end;
                uint32_t next_cp = 0;
                bool has_next = decode_next_utf8(text, look, next_cp);
                if (!has_next || !is_unicode_word(next_cp)) {
                    segments.push_back({SegmentKind::Cashtag, text.substr(pos, end - pos)});
                    prev_cp = static_cast<unsigned char>(text[end - 1]);
                    has_prev = true;
                    pos = end;
                    continue;
                }
            }
        }

        // Plain codepoint
        size_t next = pos;
        uint32_t cp = 0;
        decode_next_utf8(text, next, cp);
        push_text(text.substr(pos, next - pos));
        prev_cp = cp;
        has_prev = true;
        pos = next;
    }

    return segments;
}

std::string format_compact_number(int64_t value) {
    int64_t n = std::max<int64_t>(0, value);
    auto fmt = [](double num, const char* suffix) {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.1f", num);
        std::string s(buf);
        if (s.size() >= 2 && s.compare(s.size() - 2, 2, ".0") == 0) {
            s.erase(s.size() - 2);
        }
        return s + suffix;
    };
    if (n >= 1'000'000'000) return fmt(static_cast<double>(n) / 1e9, "B");
    if (n >= 1'000'000) return fmt(static_cast<double>(n) / 1e6, "M");
    if (n >= 1'000) return fmt(static_cast<double>(n) / 1e3, "K");
    return std::to_string(n);
}

std::string format_grouped_int(int64_t value) {
    int64_t n = std::max<int64_t>(0, value);
    std::string digits = std::to_string(n);
    std::string out;
    out.reserve(digits.size() + digits.size() / 3);
    int cnt = 0;
    for (size_t i = digits.size(); i > 0; --i) {
        if (cnt > 0 && (cnt % 3) == 0) out.push_back(',');
        out.push_back(digits[i - 1]);
        ++cnt;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::string format_compact_number_zh(int64_t value) {
    int64_t n = std::max<int64_t>(0, value);
    auto fmt = [](double num, const char* suffix) {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.1f", num);
        std::string s(buf);
        if (s.size() >= 2 && s.compare(s.size() - 2, 2, ".0") == 0) {
            s.erase(s.size() - 2);
        }
        return s + suffix;
    };
    if (n >= 100'000'000) return fmt(static_cast<double>(n) / 1e8, "\xE4\xBA\xBF"); // 亿
    if (n >= 10'000) return fmt(static_cast<double>(n) / 1e4, "\xE4\xB8\x87");      // 万
    return format_grouped_int(n);
}

namespace {

constexpr int kMaxReplyDepth = 8;

const char* const kMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

int month_index_from_abbr(const char* abbr) {
    for (int i = 0; i < 12; ++i) {
        if (std::tolower(static_cast<unsigned char>(abbr[0])) == std::tolower(static_cast<unsigned char>(kMonths[i][0])) &&
            std::tolower(static_cast<unsigned char>(abbr[1])) == std::tolower(static_cast<unsigned char>(kMonths[i][1])) &&
            std::tolower(static_cast<unsigned char>(abbr[2])) == std::tolower(static_cast<unsigned char>(kMonths[i][2]))) {
            return i + 1;
        }
    }
    return 0;
}

bool parse_utc_systemtime(const std::string& ts, bool use_utc, SYSTEMTIME& out_st) {
    if (ts.size() < 19) return false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;

    if (std::sscanf(ts.c_str(), "%d-%d-%dT%d:%d:%d",
                    &year, &month, &day, &hour, &minute, &second) == 6) {
        // ISO-8601 matched
    } else {
        // Twitter legacy format: "Fri Dec 04 15:52:18 +0000 2026"
        char dow[8]{}, mon[8]{}, tz[16]{};
        if (std::sscanf(ts.c_str(), "%7s %7s %d %d:%d:%d %15s %d",
                        dow, mon, &day, &hour, &minute, &second, tz, &year) == 8) {
            month = month_index_from_abbr(mon);
            if (month == 0) return false;
        } else {
            return false;
        }
    }

    SYSTEMTIME utc_st{};
    utc_st.wYear = static_cast<WORD>(year);
    utc_st.wMonth = static_cast<WORD>(month);
    utc_st.wDay = static_cast<WORD>(day);
    utc_st.wHour = static_cast<WORD>(hour);
    utc_st.wMinute = static_cast<WORD>(minute);
    utc_st.wSecond = static_cast<WORD>(second);

    out_st = utc_st;
    if (!use_utc) {
        SYSTEMTIME local_st{};
        if (SystemTimeToTzSpecificLocalTime(nullptr, &utc_st, &local_st)) {
            out_st = local_st;
        }
    }
    return true;
}

} // namespace

std::pair<std::string, std::string> format_timestamp(const std::string& iso_or_rfc, bool use_utc) {
    SYSTEMTIME out_st{};
    if (!parse_utc_systemtime(iso_or_rfc, use_utc, out_st)) return {"", ""};

    int m_idx = std::clamp(static_cast<int>(out_st.wMonth) - 1, 0, 11);
    int h12 = out_st.wHour % 12;
    if (h12 == 0) h12 = 12;
    const char* period = out_st.wHour >= 12 ? "PM" : "AM";

    char time_buf[32]{};
    char date_buf[32]{};
    std::snprintf(time_buf, sizeof(time_buf), "%d:%02d %s", h12, static_cast<int>(out_st.wMinute), period);
    std::snprintf(date_buf, sizeof(date_buf), "%s %02d, %04d",
                  kMonths[m_idx], static_cast<int>(out_st.wDay), static_cast<int>(out_st.wYear));
    return {time_buf, date_buf};
}

std::string format_timestamp_zh(const std::string& iso_or_rfc, bool use_utc) {
    SYSTEMTIME out_st{};
    if (!parse_utc_systemtime(iso_or_rfc, use_utc, out_st)) return "";
    const char* period = (out_st.wHour >= 12) ? "\xE4\xB8\x8B\xE5\x8D\x88" : "\xE4\xB8\x8A\xE5\x8D\x88";
    int h12 = out_st.wHour % 12;
    if (h12 == 0) h12 = 12;
    char buf[64]{};
    // "下午10:54 · 2025年7月4日"
    std::snprintf(buf, sizeof(buf), "%s%d:%02d \xC2\xB7 %04d\xE5\xB9\xB4%d\xE6\x9C\x88%d\xE6\x97\xA5",
                  period,
                  h12,
                  static_cast<int>(out_st.wMinute),
                  static_cast<int>(out_st.wYear),
                  static_cast<int>(out_st.wMonth),
                  static_cast<int>(out_st.wDay));
    return buf;
}

std::string format_short_date(const std::string& iso_or_rfc, bool use_utc) {
    SYSTEMTIME out_st{};
    if (!parse_utc_systemtime(iso_or_rfc, use_utc, out_st)) return "";

    SYSTEMTIME now_st{};
    if (use_utc) GetSystemTime(&now_st);
    else GetLocalTime(&now_st);

    int m_idx = std::clamp(static_cast<int>(out_st.wMonth) - 1, 0, 11);
    char buf[32]{};
    if (out_st.wYear == now_st.wYear) {
        std::snprintf(buf, sizeof(buf), "%s %d", kMonths[m_idx], static_cast<int>(out_st.wDay));
    } else {
        std::snprintf(buf, sizeof(buf), "%s %d, %04d",
                      kMonths[m_idx], static_cast<int>(out_st.wDay), static_cast<int>(out_st.wYear));
    }
    return buf;
}

std::string format_short_date_zh(const std::string& iso_or_rfc, bool use_utc) {
    SYSTEMTIME out_st{};
    if (!parse_utc_systemtime(iso_or_rfc, use_utc, out_st)) return "";

    SYSTEMTIME now_st{};
    if (use_utc) GetSystemTime(&now_st);
    else GetLocalTime(&now_st);

    char buf[48]{};
    if (out_st.wYear == now_st.wYear) {
        std::snprintf(buf, sizeof(buf), "%d\xE6\x9C\x88%d\xE6\x97\xA5",
                      static_cast<int>(out_st.wMonth), static_cast<int>(out_st.wDay));
    } else {
        std::snprintf(buf, sizeof(buf), "%02d\xE5\xB9\xB4%d\xE6\x9C\x88%d\xE6\x97\xA5",
                      static_cast<int>(out_st.wYear % 100),
                      static_cast<int>(out_st.wMonth), static_cast<int>(out_st.wDay));
    }
    return buf;
}

std::string slice_utf8_codepoints(const std::string& utf8, size_t start_cp, size_t end_cp) {
    size_t pos = 0;
    size_t cp_idx = 0;
    size_t start_byte = utf8.size();
    size_t end_byte = utf8.size();

    while (pos < utf8.size()) {
        if (cp_idx == start_cp) start_byte = pos;
        if (end_cp != std::string::npos && cp_idx == end_cp) {
            end_byte = pos;
            break;
        }
        size_t next = pos;
        uint32_t cp = 0;
        decode_next_utf8(utf8, next, cp);
        pos = next;
        ++cp_idx;
    }
    if (cp_idx == start_cp && start_byte == utf8.size()) start_byte = utf8.size();
    if (start_byte >= end_byte) return "";
    return utf8.substr(start_byte, end_byte - start_byte);
}

std::string compute_syndication_token(const std::string& tweet_id) {
    if (tweet_id.empty()) return "a";
    double id_num = std::strtod(tweet_id.c_str(), nullptr);
    if (!(id_num > 0.0)) return "a";
    double val = (id_num / 1e15) * std::numbers::pi;
    static const char kDigits[] = "0123456789abcdefghijklmnopqrstuvwxyz";

    uint64_t int_part = static_cast<uint64_t>(std::floor(val));
    double frac = val - static_cast<double>(int_part);
    std::string res;
    if (int_part == 0) {
        res = "0";
    } else {
        while (int_part > 0) {
            res.push_back(kDigits[int_part % 36]);
            int_part /= 36;
        }
        std::reverse(res.begin(), res.end());
    }
    for (int i = 0; i < 12; ++i) {
        frac *= 36.0;
        int d = std::clamp(static_cast<int>(std::floor(frac)), 0, 35);
        res.push_back(kDigits[d]);
        frac -= static_cast<double>(d);
    }
    res.erase(std::remove(res.begin(), res.end(), '0'), res.end());
    return res.empty() ? "a" : res;
}

std::string rewrite_avatar_url(const std::string& url) {
    // Replace _(normal|bigger|mini)(.[a-z]+)(\?.*)?$ -> _400x400$2$3
    size_t q_pos = url.find('?');
    std::string path = (q_pos == std::string::npos) ? url : url.substr(0, q_pos);
    std::string query = (q_pos == std::string::npos) ? "" : url.substr(q_pos);

    size_t dot = path.rfind('.');
    if (dot == std::string::npos) return url;
    std::string ext = path.substr(dot);
    std::string stem = path.substr(0, dot);
    std::string stem_lower = to_lower_ascii(stem);
    for (const char* raw_suffix : {"_normal", "_bigger", "_mini"}) {
        std::string suffix(raw_suffix);
        if (stem_lower.size() >= suffix.size() &&
            stem_lower.compare(stem_lower.size() - suffix.size(), suffix.size(), suffix) == 0) {
            return stem.substr(0, stem.size() - suffix.size()) + "_400x400" + ext + query;
        }
    }
    return url;
}

std::string rewrite_media_url(const std::string& url, bool prefer_large) {
    if (!prefer_large) return url;
    size_t pos = url.find("name=orig");
    if (pos == std::string::npos) return url;
    if (pos > 0 && (url[pos - 1] == '?' || url[pos - 1] == '&')) {
        size_t after = pos + 9;
        if (after == url.size() || url[after] == '&') {
            std::string out = url;
            out.replace(pos, 9, "name=large");
            return out;
        }
    }
    return url;
}

std::string default_output_filename(
    const std::string& username,
    const std::string& tweet_url,
    const std::string& tweet_id
) {
    std::string clean = to_lower_ascii(clean_username(username, "x"));
    std::string tid = tweet_id;
    if (tid.empty() && !tweet_url.empty()) {
        std::string u;
        extract_status_from_url(tweet_url, u, tid);
    }
    return clean + "-" + (tid.empty() ? "post" : tid) + ".png";
}

bool should_fallback_to_fxtwitter(const TweetData& tweet) {
    return tweet.metrics.likes <= 0;
}

std::string build_fxtwitter_status_url(
    const std::string& username,
    const std::string& tweet_url,
    const std::string& tweet_id,
    const std::string& translate_lang
) {
    std::string user = clean_username(username, "");
    std::string tid = trim_ascii_ws(tweet_id);

    if ((user.empty() || !is_all_digits(tid)) && !tweet_url.empty()) {
        std::string url_user, url_id;
        if (extract_status_from_url(tweet_url, url_user, url_id)) {
            if (user.empty()) user = url_user;
            if (!is_all_digits(tid)) tid = url_id;
        }
    }

    if (!is_all_digits(tid)) return "";
    if (user.empty()) user = "i";
    std::string url = "https://api.fxtwitter.com/" + url_encode(user) + "/status/" + url_encode(tid);
    std::string lang = to_lower_ascii(trim_ascii_ws(translate_lang));
    if (!lang.empty()) {
        url += "/" + url_encode(lang);
    }
    return url;
}

bool merge_fxtwitter_metrics(TweetMetrics& metrics, const JsonValue& fx_payload) {
    const JsonValue* tw = fx_payload.get("tweet");
    if (!tw || !tw->is_object()) return false;

    metrics.replies = std::max<int64_t>({metrics.replies, 0, tw->get_int64("replies")});
    metrics.reposts = std::max<int64_t>({metrics.reposts, 0, tw->get_int64("retweets")});
    metrics.quotes = std::max<int64_t>({metrics.quotes, 0, tw->get_int64("quotes")});
    metrics.likes = std::max<int64_t>({metrics.likes, 0, tw->get_int64("likes")});
    metrics.bookmarks = std::max<int64_t>({metrics.bookmarks, 0, tw->get_int64("bookmarks")});
    metrics.views = std::max<int64_t>({metrics.views, 0, tw->get_int64("views")});
    return true;
}

std::string fetch_tweet_json_raw(const std::string& tweet_url_or_id, const std::string& translate_lang) {
    std::string normalized = normalize_tweet_url(tweet_url_or_id);
    std::string api_url = build_fxtwitter_status_url("", normalized, "", translate_lang);
    if (api_url.empty()) {
        throw std::invalid_argument("请粘贴 X 推文链接，例如 https://x.com/name/status/123。");
    }

    HttpResponse resp = winhttp_get(
        api_url,
        L"Accept: application/json, */*;q=0.8\r\n",
        4 * 1024 * 1024
    );

    std::string body(resp.body.begin(), resp.body.end());
    if (resp.status_code < 200 || resp.status_code >= 300) {
        std::string msg = "FxTwitter API 返回 HTTP " + std::to_string(resp.status_code);
        try {
            JsonValue err_json = JsonValue::parse(body);
            std::string m = err_json.get_string("message");
            if (m.empty()) {
                if (const auto* err_obj = err_json.get("error")) {
                    m = err_obj->get_string("message");
                }
            }
            if (!m.empty()) {
                if (m == "PRIVATE_TWEET") {
                    msg = "该推文为私密或受保护推文，无法公开获取 (PRIVATE_TWEET)";
                } else if (m == "NOT_FOUND") {
                    msg = "未找到该推文，可能已删除或链接有误 (NOT_FOUND)";
                } else if (m == "API_FAIL") {
                    msg = "FxTwitter 接口上游请求失败 (API_FAIL)";
                } else {
                    msg = m;
                }
            }
        } catch (...) {
        }
        throw std::runtime_error(msg);
    }
    return body;
}

namespace {

std::vector<const JsonValue*> collect_fx_media(const JsonValue* tweet_obj, bool video_posters, int& skipped_media) {
    std::vector<const JsonValue*> selected;
    skipped_media = 0;
    if (!tweet_obj) return selected;
    const JsonValue* media_obj = tweet_obj->get("media");
    if (!media_obj || !media_obj->is_object()) return selected;

    auto push_items = [&](const JsonValue* arr) {
        if (!arr || !arr->is_array()) return;
        for (const auto& item : arr->as_array()) {
            if (!item.is_object()) continue;
            std::string mtype = to_lower_ascii(item.get_string("type"));
            bool is_image = (mtype == "photo" || mtype == "image");
            bool has_poster = video_posters && !item.get_string("thumbnail_url").empty();
            if (static_cast<int>(selected.size()) < kMaxMediaAssets && (is_image || has_poster)) {
                selected.push_back(&item);
            } else if (!is_image) {
                ++skipped_media;
            }
        }
    };

    if (const JsonValue* all_arr = media_obj->get("all"); all_arr && all_arr->is_array()) {
        push_items(all_arr);
    } else {
        push_items(media_obj->get("photos"));
        push_items(media_obj->get("videos"));
    }
    return selected;
}

BadgeType parse_fx_badge(const JsonValue* author_obj) {
    if (!author_obj || !author_obj->is_object()) return BadgeType::None;
    const JsonValue* ver = author_obj->get("verification");
    if (ver && ver->is_object()) {
        return normalize_badge(ver->get_bool("verified", false), ver->get_string("type"));
    }
    return normalize_badge(author_obj->get_bool("verified", false), author_obj->get_string("verifiedType"));
}

std::optional<TweetTranslation> parse_fxtwitter_translation(
    const JsonValue* tweet_obj,
    bool strip_trailing_tco
) {
    if (!tweet_obj) return std::nullopt;
    const JsonValue* tr_obj = tweet_obj->get("translation");
    if (!tr_obj || !tr_obj->is_object()) return std::nullopt;
    std::string tr_text = decode_tweet_text(tr_obj->get_string("text"), strip_trailing_tco);
    if (tr_text.empty()) return std::nullopt;

    TweetTranslation tr;
    tr.text = std::move(tr_text);
    tr.source_lang = to_lower_ascii(trim_ascii_ws(tr_obj->get_string("source_lang")));
    tr.target_lang = to_lower_ascii(trim_ascii_ws(tr_obj->get_string("target_lang")));
    tr.provider = tr_obj->get_string("provider");
    return tr;
}

TweetData build_tweet_data_from_fxtwitter(
    const JsonValue& payload,
    bool download_images,
    bool video_posters,
    bool prefer_large_media
) {
    const JsonValue* tweet_obj = payload.get("tweet");
    if (!tweet_obj || !tweet_obj->is_object()) {
        std::string msg = payload.get_string("message");
        throw std::runtime_error(msg.empty() ? "FxTwitter API 返回了非预期的 JSON 数据" : msg);
    }

    const JsonValue* author_obj = tweet_obj->get("author");
    const JsonValue* quoted_obj = tweet_obj->get("quote");
    const JsonValue* quoted_author_obj = quoted_obj ? quoted_obj->get("author") : nullptr;

    int skipped_media = 0;
    std::vector<const JsonValue*> selected_assets = collect_fx_media(tweet_obj, video_posters, skipped_media);

    std::string main_avatar_url = author_obj ? author_obj->get_string("avatar_url") : "";
    if (!main_avatar_url.empty()) main_avatar_url = rewrite_avatar_url(main_avatar_url);

    std::string quoted_avatar_url = quoted_author_obj ? quoted_author_obj->get_string("avatar_url") : "";
    if (!quoted_avatar_url.empty()) quoted_avatar_url = rewrite_avatar_url(quoted_avatar_url);

    std::vector<std::string> media_fetch_urls;
    std::vector<bool> media_is_poster;
    for (const JsonValue* asset : selected_assets) {
        std::string mtype = to_lower_ascii(asset->get_string("type"));
        bool is_poster = (mtype != "photo" && mtype != "image");
        std::string raw = is_poster ? asset->get_string("thumbnail_url") : asset->get_string("url");
        media_is_poster.push_back(is_poster);
        media_fetch_urls.push_back(raw.empty() ? "" : rewrite_media_url(raw, prefer_large_media));
    }

    std::vector<uint8_t> main_avatar_bytes;
    std::vector<uint8_t> quoted_avatar_bytes;
    std::vector<std::vector<uint8_t>> media_bytes_list(selected_assets.size());

    if (download_images) {
        auto f_avatar = std::async(std::launch::async, download_image_bytes, main_avatar_url);
        auto f_qavatar = std::async(std::launch::async, download_image_bytes, quoted_avatar_url);
        std::vector<std::future<std::vector<uint8_t>>> f_media;
        f_media.reserve(media_fetch_urls.size());
        for (const auto& u : media_fetch_urls) {
            f_media.push_back(std::async(std::launch::async, download_image_bytes, u));
        }
        main_avatar_bytes = f_avatar.get();
        quoted_avatar_bytes = f_qavatar.get();
        for (size_t i = 0; i < f_media.size(); ++i) {
            media_bytes_list[i] = f_media[i].get();
        }
    }

    TweetData data;
    data.tweet_id = tweet_obj->get_string("id", "post");
    data.tweet_url = tweet_obj->get_string("url");
    data.published_at_iso = tweet_obj->get_string("created_at");
    data.lang = to_lower_ascii(trim_ascii_ws(tweet_obj->get_string("lang")));
    data.skipped_media_count = skipped_media;

    bool has_media = !selected_assets.empty();
    data.text = decode_tweet_text(tweet_obj->get_string("text"), has_media);
    data.translation = parse_fxtwitter_translation(tweet_obj, has_media);

    std::string uname = clean_username(author_obj ? author_obj->get_string("screen_name") : "", "x");
    std::string dname = trim_ascii_ws(author_obj ? author_obj->get_string("name") : "");
    if (dname.empty()) dname = uname;
    if (data.tweet_url.empty() && !data.tweet_id.empty() && data.tweet_id != "post") {
        data.tweet_url = "https://x.com/" + uname + "/status/" + data.tweet_id;
    }
    data.author.username = uname;
    data.author.display_name = dname;
    data.author.badge = parse_fx_badge(author_obj);
    data.author.avatar_url = main_avatar_url;
    data.author.avatar_bytes = std::move(main_avatar_bytes);

    std::string replying_to = clean_username(tweet_obj->get_string("replying_to"), "");
    if (!replying_to.empty()) {
        data.reply_to_handles.push_back("@" + replying_to);
    }

    data.metrics.replies = std::max<int64_t>(0, tweet_obj->get_int64("replies"));
    data.metrics.reposts = std::max<int64_t>(0, tweet_obj->get_int64("retweets"));
    data.metrics.quotes = std::max<int64_t>(0, tweet_obj->get_int64("quotes"));
    data.metrics.likes = std::max<int64_t>(0, tweet_obj->get_int64("likes"));
    data.metrics.bookmarks = std::max<int64_t>(0, tweet_obj->get_int64("bookmarks"));
    data.metrics.views = std::max<int64_t>(0, tweet_obj->get_int64("views"));

    for (size_t i = 0; i < selected_assets.size(); ++i) {
        const JsonValue* asset = selected_assets[i];
        if (download_images && media_bytes_list[i].empty()) {
            ++data.missing_image_count;
            continue;
        }
        TweetMedia m;
        m.id = asset->get_string("id", "import-" + std::to_string(i));
        m.name = "image-" + std::to_string(i + 1);
        m.is_poster = media_is_poster[i];
        m.source_url = media_fetch_urls[i];
        m.image_bytes = std::move(media_bytes_list[i]);
        m.width = static_cast<int>(asset->get_int64("width"));
        m.height = static_cast<int>(asset->get_int64("height"));
        data.media.push_back(std::move(m));
    }

    if (quoted_obj && quoted_obj->is_object()) {
        QuotedTweet q;
        q.tweet_id = quoted_obj->get_string("id");
        q.lang = to_lower_ascii(trim_ascii_ws(quoted_obj->get_string("lang")));
        std::string qu = clean_username(quoted_author_obj ? quoted_author_obj->get_string("screen_name") : "", "x");
        std::string qd = trim_ascii_ws(quoted_author_obj ? quoted_author_obj->get_string("name") : "");
        if (qd.empty()) qd = qu;
        q.tweet_url = quoted_obj->get_string("url");
        if (q.tweet_url.empty() && !q.tweet_id.empty()) {
            q.tweet_url = "https://x.com/" + qu + "/status/" + q.tweet_id;
        }
        q.author.username = qu;
        q.author.display_name = qd;
        q.author.badge = parse_fx_badge(quoted_author_obj);
        q.author.avatar_url = quoted_avatar_url;
        q.author.avatar_bytes = std::move(quoted_avatar_bytes);
        const JsonValue* q_media = quoted_obj->get("media");
        bool q_has_media = q_media && q_media->is_object();
        q.text = decode_tweet_text(quoted_obj->get_string("text"), q_has_media);
        q.published_at_iso = quoted_obj->get_string("created_at");
        q.translation = parse_fxtwitter_translation(quoted_obj, q_has_media);
        data.quoted = std::move(q);
    }

    return data;
}

} // namespace

TweetData build_tweet_data(
    const JsonValue& payload,
    bool download_images,
    bool video_posters,
    bool prefer_large_media
) {
    const JsonValue* tweet_obj = payload.get("tweet");
    if (tweet_obj && tweet_obj->is_object() && tweet_obj->get("author")) {
        return build_tweet_data_from_fxtwitter(payload, download_images, video_posters, prefer_large_media);
    }
    if (!payload.get_bool("ok", false) || !tweet_obj) {
        std::string msg = payload.get_string("message");
        throw std::runtime_error(msg.empty() ? "推文 API 返回了非预期的 JSON 数据" : msg);
    }

    const JsonValue* author_obj = payload.get("author");
    const JsonValue* quoted_obj = payload.get("quotedTweet");
    const JsonValue* assets_val = payload.get("assets");

    std::vector<const JsonValue*> selected_assets;
    int skipped_media = 0;
    if (assets_val && assets_val->is_array()) {
        for (const auto& asset : assets_val->as_array()) {
            if (asset.get_string("origin") != "post") continue;
            bool is_image = (asset.get_string("type") == "image");
            bool has_poster = video_posters && !asset.get_string("previewUrl").empty();
            if (static_cast<int>(selected_assets.size()) < kMaxMediaAssets && (is_image || has_poster)) {
                selected_assets.push_back(&asset);
            } else if (!is_image) {
                ++skipped_media;
            }
        }
    }

    std::string main_avatar_url = author_obj ? author_obj->get_string("profileImageUrl") : "";
    if (!main_avatar_url.empty()) main_avatar_url = rewrite_avatar_url(main_avatar_url);

    const JsonValue* quoted_author_obj = quoted_obj ? quoted_obj->get("author") : nullptr;
    std::string quoted_avatar_url = quoted_author_obj ? quoted_author_obj->get_string("profileImageUrl") : "";
    if (!quoted_avatar_url.empty()) quoted_avatar_url = rewrite_avatar_url(quoted_avatar_url);

    std::vector<std::string> media_fetch_urls;
    for (const JsonValue* asset : selected_assets) {
        bool is_poster = (asset->get_string("type") != "image");
        std::string raw = is_poster ? asset->get_string("previewUrl") : asset->get_string("url");
        media_fetch_urls.push_back(raw.empty() ? "" : rewrite_media_url(raw, prefer_large_media));
    }

    std::vector<uint8_t> main_avatar_bytes;
    std::vector<uint8_t> quoted_avatar_bytes;
    std::vector<std::vector<uint8_t>> media_bytes_list(selected_assets.size());

    if (download_images) {
        auto f_avatar = std::async(std::launch::async, download_image_bytes, main_avatar_url);
        auto f_qavatar = std::async(std::launch::async, download_image_bytes, quoted_avatar_url);
        std::vector<std::future<std::vector<uint8_t>>> f_media;
        f_media.reserve(media_fetch_urls.size());
        for (const auto& u : media_fetch_urls) {
            f_media.push_back(std::async(std::launch::async, download_image_bytes, u));
        }
        main_avatar_bytes = f_avatar.get();
        quoted_avatar_bytes = f_qavatar.get();
        for (size_t i = 0; i < f_media.size(); ++i) {
            media_bytes_list[i] = f_media[i].get();
        }
    }

    TweetData data;
    data.tweet_id = tweet_obj->get_string("tweetId", "post");
    data.tweet_url = tweet_obj->get_string("tweetUrl");
    data.published_at_iso = tweet_obj->get_string("publishedAt");
    data.skipped_media_count = skipped_media;

    bool has_media = !selected_assets.empty() || tweet_obj->get_bool("hasMedia", false);
    data.text = decode_tweet_text(tweet_obj->get_string("text"), has_media);

    std::string uname = clean_username(author_obj ? author_obj->get_string("username") : "", "x");
    std::string dname = trim_ascii_ws(author_obj ? author_obj->get_string("name") : "");
    if (dname.empty()) dname = uname;
    data.author.username = uname;
    data.author.display_name = dname;
    data.author.badge = author_obj
        ? normalize_badge(author_obj->get_bool("verified", false), author_obj->get_string("verifiedType"))
        : BadgeType::None;
    data.author.avatar_url = main_avatar_url;
    data.author.avatar_bytes = std::move(main_avatar_bytes);

    data.metrics.replies = std::max<int64_t>(0, tweet_obj->get_int64("replyCount"));
    data.metrics.reposts = std::max<int64_t>(0, tweet_obj->get_int64("retweetCount"));
    data.metrics.quotes = std::max<int64_t>(0, tweet_obj->get_int64("quoteCount"));
    data.metrics.likes = std::max<int64_t>(0, tweet_obj->get_int64("likeCount"));
    data.metrics.bookmarks = std::max<int64_t>(0, tweet_obj->get_int64("bookmarkCount"));
    data.metrics.views = std::max<int64_t>(0, tweet_obj->get_int64("viewCount"));

    for (size_t i = 0; i < selected_assets.size(); ++i) {
        const JsonValue* asset = selected_assets[i];
        if (download_images && media_bytes_list[i].empty()) {
            ++data.missing_image_count;
            continue;
        }
        TweetMedia m;
        m.id = asset->get_string("id", "import-" + std::to_string(i));
        m.name = asset->get_string("fileName", "image-" + std::to_string(i + 1));
        m.is_poster = (asset->get_string("type") != "image");
        m.source_url = media_fetch_urls[i];
        m.image_bytes = std::move(media_bytes_list[i]);
        m.width = static_cast<int>(asset->get_int64("width"));
        m.height = static_cast<int>(asset->get_int64("height"));
        data.media.push_back(std::move(m));
    }

    if (quoted_obj && quoted_obj->is_object()) {
        QuotedTweet q;
        std::string qu = clean_username(quoted_author_obj ? quoted_author_obj->get_string("username") : "", "x");
        std::string qd = trim_ascii_ws(quoted_author_obj ? quoted_author_obj->get_string("name") : "");
        if (qd.empty()) qd = qu;
        q.author.username = qu;
        q.author.display_name = qd;
        q.author.badge = quoted_author_obj
            ? normalize_badge(quoted_author_obj->get_bool("verified", false),
                              quoted_author_obj->get_string("verifiedType"))
            : BadgeType::None;
        q.author.avatar_url = quoted_avatar_url;
        q.author.avatar_bytes = std::move(quoted_avatar_bytes);
        q.text = decode_tweet_text(quoted_obj->get_string("text"), quoted_obj->get_bool("hasMedia", false));
        q.published_at_iso = quoted_obj->get_string("publishedAt");
        if (q.published_at_iso.empty()) {
            q.published_at_iso = quoted_obj->get_string("created_at");
        }
        data.quoted = std::move(q);
    }

    return data;
}

namespace {

JsonValue fetch_syndication_json(const std::string& tweet_id) {
    std::string tok = compute_syndication_token(tweet_id);
    std::string url = "https://cdn.syndication.twimg.com/tweet-result?id=" +
                      url_encode(tweet_id) + "&lang=en&token=" + url_encode(tok);
    HttpResponse resp = winhttp_get(url, L"Accept: application/json\r\n", 4 * 1024 * 1024);
    if (resp.status_code < 200 || resp.status_code >= 300) {
        throw std::runtime_error("Syndication 接口返回 HTTP " + std::to_string(resp.status_code));
    }
    std::string body(resp.body.begin(), resp.body.end());
    return JsonValue::parse(body);
}

std::string extract_syndication_display_text(const JsonValue& node, bool strip_leading_reply) {
    std::string raw = node.get_string("text");
    bool has_media = (node.get("mediaDetails") && !node.get("mediaDetails")->as_array().empty());
    size_t start_cp = 0;
    if (strip_leading_reply) {
        const JsonValue* dtr = node.get("display_text_range");
        if (dtr && dtr->is_array() && !dtr->as_array().empty()) {
            int64_t s = dtr->as_array()[0].as_int64(0);
            if (s > 0) start_cp = static_cast<size_t>(s);
        }
    }
    std::string sliced = (start_cp > 0) ? slice_utf8_codepoints(raw, start_cp) : raw;
    std::string clean = decode_tweet_text(sliced, has_media);
    if (clean.empty() && start_cp > 0 && !has_media) {
        return decode_tweet_text(raw, false);
    }
    return clean;
}

std::vector<std::string> extract_reply_to_handles(const JsonValue& node) {
    std::vector<std::string> handles;
    std::unordered_set<std::string> seen;
    auto push_handle = [&](const std::string& h) {
        std::string clean = clean_username(h, "");
        if (clean.empty()) return;
        std::string key = to_lower_ascii(clean);
        if (seen.insert(key).second) {
            handles.push_back("@" + clean);
        }
    };

    std::string raw = node.get_string("text");
    const JsonValue* dtr = node.get("display_text_range");
    if (dtr && dtr->is_array() && !dtr->as_array().empty()) {
        int64_t s = dtr->as_array()[0].as_int64(0);
        if (s > 0) {
            std::string prefix = slice_utf8_codepoints(raw, 0, static_cast<size_t>(s));
            for (size_t i = 0; i < prefix.size(); ++i) {
                if (prefix[i] == '@' && (i == 0 || !is_ascii_alnum_underscore(prefix[i - 1]))) {
                    size_t j = i + 1;
                    while (j < prefix.size() && (j - (i + 1)) < 15 && is_ascii_alnum_underscore(prefix[j])) {
                        ++j;
                    }
                    if (j > i + 1) {
                        push_handle(prefix.substr(i + 1, j - (i + 1)));
                        i = j - 1;
                    }
                }
            }
        }
    }

    if (handles.empty()) {
        std::string irt = node.get_string("in_reply_to_screen_name");
        if (!irt.empty()) push_handle(irt);
    }
    return handles;
}

TweetData parse_syndication_node(
    const JsonValue& node,
    bool has_parent_above,
    bool download_images,
    bool video_posters,
    bool prefer_large_media
) {
    TweetData t;
    t.tweet_id = node.get_string("id_str");
    const JsonValue* user_obj = node.get("user");
    std::string uname = clean_username(user_obj ? user_obj->get_string("screen_name") : "", "x");
    std::string dname = trim_ascii_ws(user_obj ? user_obj->get_string("name") : "");
    if (dname.empty()) dname = uname;

    t.tweet_url = "https://x.com/" + uname + "/status/" + t.tweet_id;
    t.published_at_iso = node.get_string("created_at");
    t.lang = to_lower_ascii(trim_ascii_ws(node.get_string("lang")));
    t.author.username = uname;
    t.author.display_name = dname;

    bool is_verified = user_obj && (user_obj->get_bool("is_blue_verified", false) ||
                                    user_obj->get_bool("verified", false));
    std::string vtype = user_obj ? user_obj->get_string("verified_type") : "";
    t.author.badge = normalize_badge(is_verified, vtype);

    std::string avatar_url = user_obj ? user_obj->get_string("profile_image_url_https") : "";
    if (!avatar_url.empty()) avatar_url = rewrite_avatar_url(avatar_url);
    t.author.avatar_url = avatar_url;

    t.text = extract_syndication_display_text(node, has_parent_above);
    t.metrics.likes = std::max<int64_t>(0, node.get_int64("favorite_count"));
    t.metrics.reposts = std::max<int64_t>(0, node.get_int64("retweet_count"));
    t.metrics.replies = std::max<int64_t>({0, node.get_int64("reply_count"), node.get_int64("conversation_count")});

    const JsonValue* media_arr = node.get("mediaDetails");
    std::vector<std::string> media_urls;
    std::vector<bool> media_is_poster;
    if (media_arr && media_arr->is_array()) {
        for (const auto& m : media_arr->as_array()) {
            if (static_cast<int>(media_urls.size()) >= kMaxMediaAssets) break;
            std::string mtype = m.get_string("type");
            bool is_photo = (mtype == "photo");
            if (!is_photo && !video_posters) continue;
            std::string murl = m.get_string("media_url_https");
            if (murl.empty()) continue;
            if (is_photo && prefer_large_media) {
                murl += (murl.find('?') == std::string::npos ? "?name=large" : "&name=large");
            }
            media_urls.push_back(murl);
            media_is_poster.push_back(!is_photo);
        }
    }

    const JsonValue* q_obj = node.get("quoted_tweet");
    std::string q_avatar_url;
    const JsonValue* q_user = q_obj ? q_obj->get("user") : nullptr;
    if (q_user) {
        q_avatar_url = q_user->get_string("profile_image_url_https");
        if (!q_avatar_url.empty()) q_avatar_url = rewrite_avatar_url(q_avatar_url);
    }

    std::vector<uint8_t> qav_bytes;
    if (download_images) {
        auto f_av = std::async(std::launch::async, download_image_bytes, avatar_url);
        auto f_qav = std::async(std::launch::async, download_image_bytes, q_avatar_url);
        std::vector<std::future<std::vector<uint8_t>>> f_med;
        for (const auto& u : media_urls) {
            f_med.push_back(std::async(std::launch::async, download_image_bytes, u));
        }
        t.author.avatar_bytes = f_av.get();
        qav_bytes = f_qav.get();

        for (size_t i = 0; i < media_urls.size(); ++i) {
            auto bytes = f_med[i].get();
            if (bytes.empty()) continue;
            TweetMedia tm;
            tm.id = "parent-" + t.tweet_id + "-" + std::to_string(i);
            tm.source_url = media_urls[i];
            tm.image_bytes = std::move(bytes);
            tm.is_poster = media_is_poster[i];
            t.media.push_back(std::move(tm));
        }
    }

    if (q_obj && q_obj->is_object()) {
        QuotedTweet qt;
        qt.tweet_id = q_obj->get_string("id_str");
        qt.lang = to_lower_ascii(trim_ascii_ws(q_obj->get_string("lang")));
        std::string qu = clean_username(q_user ? q_user->get_string("screen_name") : "", "x");
        std::string qd = trim_ascii_ws(q_user ? q_user->get_string("name") : "");
        if (qd.empty()) qd = qu;
        if (!qt.tweet_id.empty()) {
            qt.tweet_url = "https://x.com/" + qu + "/status/" + qt.tweet_id;
        }
        qt.author.username = qu;
        qt.author.display_name = qd;
        bool qv = q_user && (q_user->get_bool("is_blue_verified", false) || q_user->get_bool("verified", false));
        qt.author.badge = normalize_badge(qv, q_user ? q_user->get_string("verified_type") : "");
        qt.author.avatar_url = q_avatar_url;
        qt.author.avatar_bytes = std::move(qav_bytes);
        qt.text = extract_syndication_display_text(*q_obj, false);
        qt.published_at_iso = q_obj->get_string("created_at");
        t.quoted = std::move(qt);
    }

    return t;
}

void enrich_metrics_from_fxtwitter(TweetData& data) {
    std::string fx_url = build_fxtwitter_status_url(data.author.username, data.tweet_url, data.tweet_id);
    if (fx_url.empty()) return;
    try {
        HttpResponse resp = winhttp_get(fx_url, L"Accept: application/json\r\n", 2 * 1024 * 1024);
        if (resp.status_code < 200 || resp.status_code >= 300) return;
        std::string body(resp.body.begin(), resp.body.end());
        JsonValue root = JsonValue::parse(body);
        merge_fxtwitter_metrics(data.metrics, root);
    } catch (...) {
        // Keep existing metrics if FxTwitter is unavailable or returns an invalid payload
    }
}

JsonValue fetch_fxtwitter_payload_with_lang(
    const std::string& tweet_url_or_id,
    const std::string& translate_lang,
    const FetchStatusCallback& status_cb
) {
    std::string lang = to_lower_ascii(trim_ascii_ws(translate_lang));
    std::string normalized = normalize_tweet_url(tweet_url_or_id);
    std::string api_url = build_fxtwitter_status_url("", normalized, "", lang);

    std::string raw = fetch_tweet_json_raw(tweet_url_or_id, lang);
    JsonValue payload = JsonValue::parse(raw);

    if (!lang.empty()) {
        auto has_translation = [](const JsonValue& p) -> bool {
            const JsonValue* tw = p.get("tweet");
            const JsonValue* tr = tw ? tw->get("translation") : nullptr;
            return tr && tr->is_object() && !trim_ascii_ws(tr->get_string("text")).empty();
        };
        const JsonValue* tw0 = payload.get("tweet");
        std::string tweet_lang = to_lower_ascii(trim_ascii_ws(tw0 ? tw0->get_string("lang") : ""));
        if (tw0 && !has_translation(payload) && tweet_lang != lang) {
            constexpr int kRetryDelaysSec[] = {1, 3, 5};
            for (int i = 0; i < 3; ++i) {
                int attempt = i + 1;
                int wait_sec = kRetryDelaysSec[i];
                if (status_cb) {
                    status_cb("正在等待翻译结果（第 " + std::to_string(attempt) + "/3 次重试，" +
                              std::to_string(wait_sec) + " 秒后）... " + api_url);
                }
                std::this_thread::sleep_for(std::chrono::seconds(wait_sec));
                if (status_cb) {
                    status_cb("正在重试获取译文（第 " + std::to_string(attempt) + "/3 次）... " + api_url);
                }
                try {
                    raw = fetch_tweet_json_raw(tweet_url_or_id, lang);
                    JsonValue retry_payload = JsonValue::parse(raw);
                    payload = std::move(retry_payload);
                    if (has_translation(payload)) break;
                } catch (...) {
                    // Keep latest valid payload and continue remaining retries
                }
            }
        }
    }
    return payload;
}

} // namespace

std::optional<TweetTranslation> fetch_tweet_translation(
    const std::string& tweet_url_or_id,
    const std::string& translate_lang,
    bool strip_trailing_tco,
    const FetchStatusCallback& status_cb
) {
    std::string lang = to_lower_ascii(trim_ascii_ws(translate_lang));
    if (lang.empty()) lang = "zh";
    JsonValue payload = fetch_fxtwitter_payload_with_lang(tweet_url_or_id, lang, status_cb);
    return parse_fxtwitter_translation(payload.get("tweet"), strip_trailing_tco);
}

TweetData fetch_tweet_data(
    const std::string& tweet_url_or_id,
    bool download_images,
    bool video_posters,
    bool prefer_large_media,
    bool include_reply_chain,
    const std::string& translate_lang,
    const FetchStatusCallback& status_cb
) {
    JsonValue payload = fetch_fxtwitter_payload_with_lang(tweet_url_or_id, translate_lang, status_cb);

    TweetData data = build_tweet_data(payload, download_images, video_posters, prefer_large_media);

    if (!include_reply_chain || data.tweet_id.empty() || data.tweet_id == "post") {
        return data;
    }

    // Walk up reply chain via FxTwitter first (replying_to / replying_to_status), falling back to Syndication
    std::unordered_set<std::string> visited;
    visited.insert(data.tweet_id);
    std::vector<TweetData> fx_ancestors;

    const JsonValue* fx_tweet = payload.get("tweet");
    std::string initial_parent_id = fx_tweet ? fx_tweet->get_string("replying_to_status") : "";
    std::string next_parent_id = initial_parent_id;
    std::string next_parent_user = fx_tweet ? clean_username(fx_tweet->get_string("replying_to"), "i") : "i";
    while (!next_parent_id.empty() && static_cast<int>(fx_ancestors.size()) < kMaxReplyDepth) {
        if (!visited.insert(next_parent_id).second) break;
        try {
            std::string purl = "https://x.com/" + (next_parent_user.empty() ? "i" : next_parent_user) +
                               "/status/" + next_parent_id;
            JsonValue pjson = JsonValue::parse(fetch_tweet_json_raw(purl));
            TweetData pdata = build_tweet_data(pjson, download_images, video_posters, prefer_large_media);
            fx_ancestors.push_back(std::move(pdata));
            const JsonValue* pt = pjson.get("tweet");
            next_parent_id = pt ? pt->get_string("replying_to_status") : "";
            next_parent_user = pt ? clean_username(pt->get_string("replying_to"), "i") : "i";
        } catch (...) {
            break;
        }
    }

    if (!fx_ancestors.empty()) {
        std::reverse(fx_ancestors.begin(), fx_ancestors.end());
        data.parent_chain = std::move(fx_ancestors);
        return data;
    }

    // FxTwitter already confirmed this tweet has no parent reply; skip Syndication fallback.
    if (fx_tweet && initial_parent_id.empty()) {
        return data;
    }

    try {
        JsonValue leaf_synd = fetch_syndication_json(data.tweet_id);

        // Walk up parent replies (from direct parent towards root)
        std::vector<JsonValue> ancestor_jsons;
        std::unordered_set<std::string> synd_visited;
        synd_visited.insert(data.tweet_id);

        JsonValue cur = leaf_synd;
        while (static_cast<int>(ancestor_jsons.size()) < kMaxReplyDepth) {
            const JsonValue* embedded_parent = cur.get("parent");
            if (embedded_parent && embedded_parent->is_object()) {
                std::string pid = embedded_parent->get_string("id_str");
                if (pid.empty() || !synd_visited.insert(pid).second) break;
                ancestor_jsons.push_back(*embedded_parent);
                cur = ancestor_jsons.back();
                continue;
            }
            std::string parent_id = cur.get_string("in_reply_to_status_id_str");
            if (parent_id.empty() || !synd_visited.insert(parent_id).second) break;
            try {
                JsonValue fetched = fetch_syndication_json(parent_id);
                std::string fid = fetched.get_string("id_str");
                if (fid.empty()) break;
                ancestor_jsons.push_back(std::move(fetched));
                cur = ancestor_jsons.back();
            } catch (...) {
                break;
            }
        }

        if (!ancestor_jsons.empty()) {
            // Reverse so parent_chain is ordered [root -> ... -> direct_parent]
            std::reverse(ancestor_jsons.begin(), ancestor_jsons.end());
            std::vector<std::future<TweetData>> jobs;
            jobs.reserve(ancestor_jsons.size());
            for (size_t i = 0; i < ancestor_jsons.size(); ++i) {
                bool has_parent_above = (i > 0);
                jobs.push_back(std::async(std::launch::async, [&, i, has_parent_above]() {
                    const JsonValue& node = ancestor_jsons[i];
                    std::string pid = node.get_string("id_str");
                    const JsonValue* uobj = node.get("user");
                    std::string puname = clean_username(uobj ? uobj->get_string("screen_name") : "", "i");
                    std::string clean_reply = extract_syndication_display_text(node, has_parent_above);
                    std::vector<std::string> rhandles = extract_reply_to_handles(node);

                    if (!pid.empty()) {
                        try {
                            std::string purl = "https://x.com/" + puname + "/status/" + pid;
                            std::string xraw = fetch_tweet_json_raw(purl);
                            TweetData td = build_tweet_data(
                                JsonValue::parse(xraw), download_images, video_posters, prefer_large_media
                            );
                            if (has_parent_above && !clean_reply.empty()) {
                                td.reply_text = clean_reply;
                            }
                            td.reply_to_handles = std::move(rhandles);
                            return td;
                        } catch (...) {
                        }
                    }
                    TweetData fb = parse_syndication_node(
                        node, has_parent_above, download_images, video_posters, prefer_large_media
                    );
                    if (should_fallback_to_fxtwitter(fb)) {
                        enrich_metrics_from_fxtwitter(fb);
                    }
                    fb.reply_to_handles = std::move(rhandles);
                    return fb;
                }));
            }
            for (auto& j : jobs) {
                data.parent_chain.push_back(j.get());
            }

            // Extract reply handles & trimmed reply_text for the focal tweet
            data.reply_to_handles = extract_reply_to_handles(leaf_synd);
            if (data.reply_to_handles.empty() && !data.parent_chain.empty()) {
                data.reply_to_handles.push_back("@" + data.parent_chain.back().author.username);
            }
            std::string stripped = extract_syndication_display_text(leaf_synd, true);
            if (!stripped.empty() || !data.media.empty()) {
                data.reply_text = stripped;
            }
        }
    } catch (...) {
        // Non-fatal: single tweet from FxTwitter still renders if syndication is unavailable
    }

    return data;
}

} // namespace ttp
