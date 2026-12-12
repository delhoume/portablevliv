#ifndef VLIV_PORTABLE_VIEWER_ZOOM_HPP
#define VLIV_PORTABLE_VIEWER_ZOOM_HPP

#include <algorithm>
#include <cstddef>

inline double maximum_zoom(size_t level_count, double fit_zoom) {
    return std::max(level_count > 1 ? 1.0 : 64.0, fit_zoom);
}

inline void zoom_at(double target, double fit_zoom, double max_zoom, double x, double y,
                    double& zoom, double& offset_x, double& offset_y) {
    const double old = zoom;
    zoom = std::clamp(target, fit_zoom, max_zoom);
    offset_x = x - (x - offset_x) * zoom / old;
    offset_y = y - (y - offset_y) * zoom / old;
}

inline double pan_image_offset(double offset, double delta, double image_extent, double view_extent) {
    const double difference = view_extent - image_extent;
    return std::clamp(offset + delta, std::min(0.0, difference), std::max(0.0, difference));
}

#endif
