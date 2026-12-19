#pragma once

#include <d2d1_1.h>
#include <wrl/client.h>

#include <string>

namespace ttp {

// Parse an SVG path `d` attribute string into a Direct2D ID2D1PathGeometry.
Microsoft::WRL::ComPtr<ID2D1PathGeometry> parse_svg_path(
    ID2D1Factory* factory,
    const std::string& d,
    D2D1_FILL_MODE fill_mode = D2D1_FILL_MODE_WINDING
);

} // namespace ttp
