#include "svg_path.hpp"

#include <cctype>
#include <cstdlib>
#include <stdexcept>

namespace ttp {
namespace {

class SvgPathReader {
public:
    explicit SvgPathReader(const std::string& d) : d_(d), pos_(0) {}

    bool at_end() {
        skip_sep();
        return pos_ >= d_.size();
    }

    bool peek_is_command() {
        skip_sep();
        return pos_ < d_.size() && std::isalpha(static_cast<unsigned char>(d_[pos_]));
    }

    char read_command() {
        skip_sep();
        if (pos_ >= d_.size()) throw std::runtime_error("Unexpected end of SVG path");
        return d_[pos_++];
    }

    float read_number() {
        skip_sep();
        if (pos_ >= d_.size()) throw std::runtime_error("Expected number in SVG path");
        size_t start = pos_;
        if (d_[pos_] == '+' || d_[pos_] == '-') ++pos_;
        bool seen_digit = false;
        while (pos_ < d_.size() && std::isdigit(static_cast<unsigned char>(d_[pos_]))) {
            seen_digit = true;
            ++pos_;
        }
        if (pos_ < d_.size() && d_[pos_] == '.') {
            ++pos_;
            while (pos_ < d_.size() && std::isdigit(static_cast<unsigned char>(d_[pos_]))) {
                seen_digit = true;
                ++pos_;
            }
        }
        if (seen_digit && pos_ < d_.size() && (d_[pos_] == 'e' || d_[pos_] == 'E')) {
            size_t exp_pos = pos_ + 1;
            if (exp_pos < d_.size() && (d_[exp_pos] == '+' || d_[exp_pos] == '-')) ++exp_pos;
            if (exp_pos < d_.size() && std::isdigit(static_cast<unsigned char>(d_[exp_pos]))) {
                pos_ = exp_pos;
                while (pos_ < d_.size() && std::isdigit(static_cast<unsigned char>(d_[pos_]))) {
                    ++pos_;
                }
            }
        }
        if (!seen_digit) throw std::runtime_error("Invalid number in SVG path");
        return std::strtof(d_.substr(start, pos_ - start).c_str(), nullptr);
    }

    int read_flag() {
        skip_sep();
        if (pos_ >= d_.size() || (d_[pos_] != '0' && d_[pos_] != '1')) {
            throw std::runtime_error("Expected SVG arc flag (0 or 1)");
        }
        return d_[pos_++] - '0';
    }

private:
    const std::string& d_;
    size_t pos_;

    void skip_sep() {
        while (pos_ < d_.size()) {
            char c = d_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',') {
                ++pos_;
            } else {
                break;
            }
        }
    }
};

} // namespace

Microsoft::WRL::ComPtr<ID2D1PathGeometry> parse_svg_path(
    ID2D1Factory* factory,
    const std::string& d,
    D2D1_FILL_MODE fill_mode
) {
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geom;
    HRESULT hr = factory->CreatePathGeometry(&geom);
    if (FAILED(hr)) throw std::runtime_error("CreatePathGeometry failed");

    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    hr = geom->Open(&sink);
    if (FAILED(hr)) throw std::runtime_error("ID2D1PathGeometry::Open failed");
    sink->SetFillMode(fill_mode);

    SvgPathReader r(d);
    D2D1_POINT_2F curr{0.0f, 0.0f};
    D2D1_POINT_2F fig_start{0.0f, 0.0f};
    D2D1_POINT_2F last_ctrl{0.0f, 0.0f};
    char last_cmd = 0;
    bool in_figure = false;

    auto close_open_figure = [&]() {
        if (in_figure) {
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            in_figure = false;
        }
    };

    char cmd = 0;
    while (!r.at_end()) {
        if (r.peek_is_command()) {
            cmd = r.read_command();
        } else if (cmd == 0) {
            throw std::runtime_error("SVG path missing initial command");
        }

        switch (cmd) {
            case 'M':
            case 'm': {
                close_open_figure();
                float x = r.read_number();
                float y = r.read_number();
                if (cmd == 'm') {
                    x += curr.x;
                    y += curr.y;
                }
                curr = {x, y};
                fig_start = curr;
                sink->BeginFigure(curr, D2D1_FIGURE_BEGIN_FILLED);
                in_figure = true;
                last_cmd = cmd;
                // Subsequent implicit pairs after M/m are treated as L/l
                cmd = (cmd == 'M') ? 'L' : 'l';
                break;
            }
            case 'L':
            case 'l': {
                float x = r.read_number();
                float y = r.read_number();
                if (cmd == 'l') {
                    x += curr.x;
                    y += curr.y;
                }
                curr = {x, y};
                sink->AddLine(curr);
                last_cmd = cmd;
                break;
            }
            case 'H':
            case 'h': {
                float x = r.read_number();
                if (cmd == 'h') x += curr.x;
                curr.x = x;
                sink->AddLine(curr);
                last_cmd = cmd;
                break;
            }
            case 'V':
            case 'v': {
                float y = r.read_number();
                if (cmd == 'v') y += curr.y;
                curr.y = y;
                sink->AddLine(curr);
                last_cmd = cmd;
                break;
            }
            case 'C':
            case 'c': {
                float x1 = r.read_number(), y1 = r.read_number();
                float x2 = r.read_number(), y2 = r.read_number();
                float x = r.read_number(), y = r.read_number();
                if (cmd == 'c') {
                    x1 += curr.x; y1 += curr.y;
                    x2 += curr.x; y2 += curr.y;
                    x += curr.x; y += curr.y;
                }
                sink->AddBezier(D2D1::BezierSegment({x1, y1}, {x2, y2}, {x, y}));
                last_ctrl = {x2, y2};
                curr = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'S':
            case 's': {
                D2D1_POINT_2F c1 = curr;
                if (last_cmd == 'C' || last_cmd == 'c' || last_cmd == 'S' || last_cmd == 's') {
                    c1 = {2.0f * curr.x - last_ctrl.x, 2.0f * curr.y - last_ctrl.y};
                }
                float x2 = r.read_number(), y2 = r.read_number();
                float x = r.read_number(), y = r.read_number();
                if (cmd == 's') {
                    x2 += curr.x; y2 += curr.y;
                    x += curr.x; y += curr.y;
                }
                sink->AddBezier(D2D1::BezierSegment(c1, {x2, y2}, {x, y}));
                last_ctrl = {x2, y2};
                curr = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'Q':
            case 'q': {
                float x1 = r.read_number(), y1 = r.read_number();
                float x = r.read_number(), y = r.read_number();
                if (cmd == 'q') {
                    x1 += curr.x; y1 += curr.y;
                    x += curr.x; y += curr.y;
                }
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({x1, y1}, {x, y}));
                last_ctrl = {x1, y1};
                curr = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'A':
            case 'a': {
                float rx = r.read_number();
                float ry = r.read_number();
                float angle = r.read_number();
                int large_arc = r.read_flag();
                int sweep = r.read_flag();
                float x = r.read_number();
                float y = r.read_number();
                if (cmd == 'a') {
                    x += curr.x;
                    y += curr.y;
                }
                if (rx <= 0.0f || ry <= 0.0f) {
                    sink->AddLine({x, y});
                } else {
                    sink->AddArc(D2D1::ArcSegment(
                        {x, y},
                        D2D1::SizeF(rx, ry),
                        angle,
                        sweep ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                        large_arc ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL
                    ));
                }
                curr = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'Z':
            case 'z': {
                if (in_figure) {
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    in_figure = false;
                    curr = fig_start;
                }
                last_cmd = cmd;
                cmd = 0;
                break;
            }
            default:
                throw std::runtime_error(std::string("Unsupported SVG path command: ") + cmd);
        }
    }

    close_open_figure();
    hr = sink->Close();
    if (FAILED(hr)) throw std::runtime_error("ID2D1GeometrySink::Close failed");
    return geom;
}

} // namespace ttp
