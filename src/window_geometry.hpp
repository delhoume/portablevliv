#ifndef VLIV_PORTABLE_WINDOW_GEOMETRY_HPP
#define VLIV_PORTABLE_WINDOW_GEOMETRY_HPP

#include <algorithm>
#include <cstdint>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <vector>

struct WindowGeometry {
    int x = 0, y = 0, width = 1200, height = 800;
    bool maximized = false;
};

struct WindowWorkArea {
    int x, y, width, height;
};

inline WindowGeometry read_window_geometry(std::istream& input) {
    WindowGeometry geometry;
    int maximized = 0;
    if (!(input >> geometry.x >> geometry.y >> geometry.width >> geometry.height >> maximized) ||
        geometry.width <= 0 || geometry.height <= 0 ||
        geometry.width > 32768 || geometry.height > 32768 || (maximized != 0 && maximized != 1))
        throw std::runtime_error("Invalid window geometry");
    input >> std::ws;
    if (!input.eof())
        throw std::runtime_error("Invalid window geometry");
    geometry.maximized = maximized != 0;
    return geometry;
}

inline void write_window_geometry(std::ostream& output, const WindowGeometry& geometry) {
    output << geometry.x << ' ' << geometry.y << ' ' << geometry.width << ' '
           << geometry.height << ' ' << (geometry.maximized ? 1 : 0) << '\n';
    if (!output)
        throw std::runtime_error("Cannot write window geometry");
}

inline WindowGeometry visible_window_geometry(WindowGeometry geometry,
                                              const std::vector<WindowWorkArea>& areas) {
    for (const auto& area : areas) {
        const int64_t left = std::max<int64_t>(geometry.x, area.x);
        const int64_t right = std::min<int64_t>(int64_t(geometry.x) + geometry.width,
                                                int64_t(area.x) + area.width);
        if (right - left >= std::min(64, geometry.width) &&
            geometry.y >= area.y &&
            int64_t(geometry.y) + std::min(32, geometry.height) <= int64_t(area.y) + area.height)
            return geometry;
    }
    if (!areas.empty()) {
        const auto& area = areas.front();
        geometry.width = std::min(geometry.width, area.width);
        geometry.height = std::min(geometry.height, area.height);
        geometry.x = area.x + (area.width - geometry.width) / 2;
        geometry.y = area.y + (area.height - geometry.height) / 2;
    }
    return geometry;
}

#endif
