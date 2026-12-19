#include "json.hpp"

#include <cctype>
#include <cstdlib>

namespace ttp {
namespace {

void append_utf8(std::string& out, uint32_t cp) {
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

class Parser {
public:
    explicit Parser(const std::string& src) : src_(src), pos_(0) {}

    JsonValue parse_root() {
        skip_ws();
        JsonValue val = parse_value();
        skip_ws();
        if (pos_ != src_.size()) {
            throw JsonParseError("JSON 末尾存在多余字符");
        }
        return val;
    }

private:
    const std::string& src_;
    size_t pos_;

    void skip_ws() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    char peek() const {
        if (pos_ >= src_.size()) throw JsonParseError("JSON 内容意外结束");
        return src_[pos_];
    }

    char take() {
        char c = peek();
        ++pos_;
        return c;
    }

    bool match(const char* lit) {
        size_t len = std::char_traits<char>::length(lit);
        if (src_.compare(pos_, len, lit) == 0) {
            pos_ += len;
            return true;
        }
        return false;
    }

    uint32_t parse_hex4() {
        if (pos_ + 4 > src_.size()) throw JsonParseError("JSON 字符串中的 \\u 转义不完整");
        uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            code <<= 4;
            if (c >= '0' && c <= '9') code |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') code |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') code |= static_cast<uint32_t>(c - 'A' + 10);
            else throw JsonParseError("JSON \\u 转义中包含无效的十六进制字符");
        }
        return code;
    }

    std::string parse_string() {
        if (take() != '"') throw JsonParseError("JSON 字符串缺少引号 '\"'");
        std::string out;
        while (true) {
            char c = take();
            if (c == '"') break;
            if (static_cast<unsigned char>(c) < 0x20) {
                throw JsonParseError("JSON 字符串包含未转义的控制字符");
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            char esc = take();
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = parse_hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t low = parse_hex4();
                            if (low < 0xDC00 || low > 0xDFFF) {
                                throw JsonParseError("JSON 中存在无效的 UTF-16 低代理项");
                            }
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        } else {
                            throw JsonParseError("JSON 中存在未配对的 UTF-16 高代理项");
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    throw JsonParseError("JSON 字符串包含无效的转义序列");
            }
        }
        return out;
    }

    JsonValue parse_number() {
        size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size()) throw JsonParseError("无效的 JSON 数字");
        if (src_[pos_] == '0') {
            ++pos_;
        } else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        } else {
            throw JsonParseError("无效的 JSON 数字");
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                throw JsonParseError("JSON 数字的小数部分无效");
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                throw JsonParseError("JSON 数字的指数部分无效");
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        std::string num_str = src_.substr(start, pos_ - start);
        char* end_ptr = nullptr;
        double val = std::strtod(num_str.c_str(), &end_ptr);
        if (end_ptr != num_str.c_str() + num_str.size()) {
            throw JsonParseError("解析 JSON 数字失败");
        }
        return JsonValue{val};
    }

    JsonValue parse_array() {
        take(); // '['
        JsonValue::Array arr;
        skip_ws();
        if (peek() == ']') {
            take();
            return JsonValue{std::move(arr)};
        }
        while (true) {
            skip_ws();
            arr.push_back(parse_value());
            skip_ws();
            char c = take();
            if (c == ']') break;
            if (c != ',') throw JsonParseError("JSON 数组中缺少 ',' 或 ']'");
        }
        return JsonValue{std::move(arr)};
    }

    JsonValue parse_object() {
        take(); // '{'
        JsonValue::Object obj;
        skip_ws();
        if (peek() == '}') {
            take();
            return JsonValue{std::move(obj)};
        }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (take() != ':') throw JsonParseError("JSON 对象中缺少 ':'");
            skip_ws();
            obj.insert_or_assign(std::move(key), parse_value());
            skip_ws();
            char c = take();
            if (c == '}') break;
            if (c != ',') throw JsonParseError("JSON 对象中缺少 ',' 或 '}'");
        }
        return JsonValue{std::move(obj)};
    }

    JsonValue parse_value() {
        skip_ws();
        char c = peek();
        if (c == '"') return JsonValue{parse_string()};
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == 't' && match("true")) return JsonValue{true};
        if (c == 'f' && match("false")) return JsonValue{false};
        if (c == 'n' && match("null")) return JsonValue{nullptr};
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        throw JsonParseError("JSON 中存在非预期的符号");
    }
};

} // namespace

JsonValue JsonValue::parse(const std::string& input) {
    Parser p(input);
    return p.parse_root();
}

} // namespace ttp
