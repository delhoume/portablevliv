#include "overview.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <stdexcept>

namespace {
constexpr uint32_t region_size = 1024;

uint32_t sample(uint32_t position, uint32_t source, uint32_t output) {
    return static_cast<uint32_t>((static_cast<uint64_t>(position) * 2 + 1) * source /
                                 (static_cast<uint64_t>(output) * 2));
}
uint32_t overview_level(const std::vector<LevelSize>& levels, uint32_t target_width) {
    if (levels.size() < 2)
        throw std::runtime_error("Invalid overview dimensions");
    uint32_t selected = 1;
    auto distance = [target_width](uint32_t width) {
        return width > target_width ? width - target_width : target_width - width;
    };
    for (uint32_t i = 1; i < levels.size(); ++i) {
        if (!levels[i].width || !levels[i].height)
            throw std::runtime_error("Invalid overview pyramid level");
        if (distance(levels[i].width) < distance(levels[selected].width))
            selected = i;
    }
    return selected;
}
}

uint32_t closest_pyramid_level(const std::vector<LevelSize>& levels, uint32_t target) {
    if (levels.empty() || !target)
        throw std::runtime_error("Invalid pyramid level target");
    auto distance = [target](LevelSize level) {
        if (!level.width || !level.height)
            throw std::runtime_error("Invalid pyramid level dimensions");
        uint32_t longest = std::max(level.width, level.height);
        return longest > target ? longest - target : target - longest;
    };
    uint32_t selected = 0;
    uint32_t best = distance(levels[0]);
    for (uint32_t i = 1; i < levels.size(); ++i) {
        uint32_t candidate = distance(levels[i]);
        if (candidate < best) {
            selected = i;
            best = candidate;
        }
    }
    return selected;
}

Overview::Overview(const std::vector<LevelSize>& levels, uint32_t target_width, uint32_t target_height)
    : Overview(levels, target_width, target_height, overview_level(levels, target_width)) {}

Overview::Overview(const std::vector<LevelSize>& levels, uint32_t target_width, uint32_t target_height,
                   uint32_t level) {
    if (levels.empty() || level >= levels.size() || !target_width || !target_height ||
        !levels[0].width || !levels[0].height || !levels[level].width || !levels[level].height)
        throw std::runtime_error("Invalid overview dimensions");
    level_ = level;
    source_ = levels[level_];
    double aspect = static_cast<double>(levels[0].height) / levels[0].width;
    width_ = std::max(1u, static_cast<uint32_t>(std::floor(
        std::min(static_cast<double>(target_width), static_cast<double>(target_height) / aspect))));
    height_ = std::max(1u, static_cast<uint32_t>(std::min(static_cast<double>(target_height),
                                                          std::round(width_ * aspect))));
    if (static_cast<size_t>(width_) > std::numeric_limits<size_t>::max() / 4 / height_)
        throw std::runtime_error("Overview exceeds supported memory range");
    pixels_.resize(static_cast<size_t>(width_) * height_ * 4);
    for (size_t i = 0; i < pixels_.size(); i += 4) {
        pixels_[i] = pixels_[i + 1] = pixels_[i + 2] = 45;
        pixels_[i + 3] = 255;
    }
}

bool Overview::step(Image& image, size_t max_regions) {
    bool changed = false;
    for (size_t n = 0; n < max_regions && !complete(); ++n) {
        uint32_t sx = sample(next_x_, source_.width, width_);
        uint32_t sy = sample(next_y_, source_.height, height_);
        uint32_t end_x = next_x_ + 1, end_y = next_y_ + 1;
        while (end_x < width_ && sample(end_x, source_.width, width_) / region_size == sx / region_size)
            ++end_x;
        while (end_y < height_ && sample(end_y, source_.height, height_) / region_size == sy / region_size)
            ++end_y;
        uint32_t right = sample(end_x - 1, source_.width, width_) + 1;
        uint32_t bottom = sample(end_y - 1, source_.height, height_) + 1;
        auto region = image.read(level_, sx, sy, right - sx, bottom - sy);
        size_t expected = static_cast<size_t>(right - sx) * (bottom - sy) * 4;
        if (region.size() != expected)
            throw std::runtime_error("Overview source returned an invalid region");
        for (uint32_t y = next_y_; y < end_y; ++y) {
            size_t src_y = sample(y, source_.height, height_) - sy;
            for (uint32_t x = next_x_; x < end_x; ++x) {
                size_t src_x = sample(x, source_.width, width_) - sx;
                const uint8_t *src = region.data() + (src_y * (right - sx) + src_x) * 4;
                uint8_t *dst = pixels_.data() + (static_cast<size_t>(y) * width_ + x) * 4;
                std::copy(src, src + 4, dst);
            }
        }
        next_x_ = end_x;
        if (next_x_ == width_) {
            next_x_ = 0;
            next_y_ = end_y;
        }
        changed = true;
    }
    return changed;
}

ImageThumbnail make_thumbnail(Image& image, uint32_t width, uint32_t height) {
    const auto& levels = image.levels();
    constexpr uint64_t max_flat_pixels = 10000ull * 10000ull;
    if (levels.size() < 2 &&
        static_cast<uint64_t>(levels[0].width) * levels[0].height >= max_flat_pixels)
        return {0, 0, {}, levels[0], levels.size()};
    uint32_t selected = closest_pyramid_level(levels, 512);
    Overview thumbnail(levels, width, height, selected);
    while (!thumbnail.complete())
        thumbnail.step(image, 1);
    return {thumbnail.width(), thumbnail.height(), thumbnail.pixels(), levels[0], levels.size()};
}

OverviewViewport overview_viewport(double offset_x, double offset_y, double scale_x, double scale_y,
                                   double view_width, double view_height, LevelSize level) {
    double raw_left = -offset_x / scale_x / level.width;
    double raw_top = -offset_y / scale_y / level.height;
    double raw_right = (view_width - offset_x) / scale_x / level.width;
    double raw_bottom = (view_height - offset_y) / scale_y / level.height;
    double left = std::clamp(raw_left, 0.0, 1.0);
    double top = std::clamp(raw_top, 0.0, 1.0);
    double right = std::clamp(raw_right, 0.0, 1.0);
    double bottom = std::clamp(raw_bottom, 0.0, 1.0);
    bool visible = right > left && bottom > top;
    int edges = 0;
    if (visible) {
        if (raw_left >= 0 && raw_left <= 1) edges |= OverviewLeft;
        if (raw_right >= 0 && raw_right <= 1) edges |= OverviewRight;
        if (raw_top >= 0 && raw_top <= 1) edges |= OverviewTop;
        if (raw_bottom >= 0 && raw_bottom <= 1) edges |= OverviewBottom;
    }
    return {left, top, right, bottom, visible, edges};
}

double overview_drag_offset(double offset, double delta, double overview_extent,
                            double image_extent, double view_extent) {
    if (image_extent <= view_extent)
        return offset;
    return std::clamp(offset - delta * image_extent / overview_extent,
                      view_extent - image_extent, 0.0);
}

OverviewLayout read_overview_layout(std::istream& input) {
    OverviewLayout layout{};
    if (!(input >> layout.x >> layout.y >> layout.width >> layout.height) ||
        !std::isfinite(layout.x) || !std::isfinite(layout.y) ||
        !std::isfinite(layout.width) || !std::isfinite(layout.height) ||
        layout.x < 0 || layout.y < 0 || layout.width <= 0 || layout.height <= 0 ||
        layout.x > 1000000 || layout.y > 1000000 ||
        layout.width > 1000000 || layout.height > 1000000)
        throw std::runtime_error("Invalid overview layout");
    input >> std::ws;
    if (!input.eof())
        throw std::runtime_error("Invalid overview layout");
    return layout;
}

void write_overview_layout(std::ostream& output, OverviewLayout layout) {
    output << std::setprecision(std::numeric_limits<double>::max_digits10)
           << layout.x << ' ' << layout.y << ' ' << layout.width << ' ' << layout.height << '\n';
    if (!output)
        throw std::runtime_error("Cannot write overview layout");
}

OverviewLayout overview_layout(double view_width, double view_height,
                               double overview_width, double overview_height) {
    const double margin = std::min({8.0, std::max(0.0, (view_width - 1) / 2),
                                    std::max(0.0, (view_height - 1) / 2)});
    const double scale = std::min({1.0, (view_width - 2 * margin) / overview_width,
                                   (view_height - 2 * margin) / overview_height});
    const double width = overview_width * scale, height = overview_height * scale;
    return {view_width - margin - width, margin, width, height};
}

OverviewLayout overview_clamp_layout(double view_width, double view_height, OverviewLayout layout) {
    const double scale = std::min({1.0, view_width / layout.width, view_height / layout.height});
    layout.width *= scale;
    layout.height *= scale;
    layout.x = std::clamp(layout.x, 0.0, view_width - layout.width);
    layout.y = std::clamp(layout.y, 0.0, view_height - layout.height);
    return layout;
}

OverviewLayout overview_resize_layout(OverviewLayout start, int edges, double delta_x, double delta_y,
                                      double view_width, double view_height) {
    const double ax = edges & OverviewLeft ? 1 : edges & OverviewRight ? 0 : 0.5;
    const double ay = edges & OverviewTop ? 1 : edges & OverviewBottom ? 0 : 0.5;
    const double anchor_x = start.x + ax * start.width, anchor_y = start.y + ay * start.height;
    double numerator = 0, denominator = 0;
    if (edges & (OverviewLeft | OverviewRight)) {
        numerator += start.width * ((edges & OverviewLeft) ? -delta_x : delta_x);
        denominator += start.width * start.width;
    }
    if (edges & (OverviewTop | OverviewBottom)) {
        numerator += start.height * ((edges & OverviewTop) ? -delta_y : delta_y);
        denominator += start.height * start.height;
    }
    double maximum = std::numeric_limits<double>::infinity();
    if (ax > 0) maximum = std::min(maximum, anchor_x / (ax * start.width));
    if (ax < 1) maximum = std::min(maximum, (view_width - anchor_x) / ((1 - ax) * start.width));
    if (ay > 0) maximum = std::min(maximum, anchor_y / (ay * start.height));
    if (ay < 1) maximum = std::min(maximum, (view_height - anchor_y) / ((1 - ay) * start.height));
    const double minimum = std::min(maximum, std::min(1.0, 32.0 / std::max(start.width, start.height)));
    const double scale = std::clamp(1 + numerator / denominator, minimum, maximum);
    const double width = start.width * scale, height = start.height * scale;
    return {anchor_x - ax * width, anchor_y - ay * height, width, height};
}

int overview_hit_test(double x, double y, double width, double height, OverviewViewport viewport) {
    if (x < 0 || y < 0 || x > width || y > height)
        return OverviewOutside;
    const double border_x = std::min(5.0, width / 4);
    const double border_y = std::min(5.0, height / 4);
    int edges = 0;
    if (x <= border_x) edges |= OverviewLeft;
    if (width - x <= border_x) edges |= OverviewRight;
    if (y <= border_y) edges |= OverviewTop;
    if (height - y <= border_y) edges |= OverviewBottom;
    if (edges)
        return edges;
    const double left = viewport.left * width, right = viewport.right * width;
    const double top = viewport.top * height, bottom = viewport.bottom * height;
    if (!viewport.visible || x < left || x > right || y < top || y > bottom)
        return OverviewBackground;
    return OverviewMove;
}
