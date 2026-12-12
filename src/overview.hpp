#ifndef VLIV_PORTABLE_OVERVIEW_HPP
#define VLIV_PORTABLE_OVERVIEW_HPP

#include "image.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <vector>

uint32_t closest_pyramid_level(const std::vector<LevelSize>& levels, uint32_t target);

class Overview {
public:
    Overview(const std::vector<LevelSize>& levels, uint32_t target_width, uint32_t target_height);
    Overview(const std::vector<LevelSize>& levels, uint32_t target_width, uint32_t target_height,
             uint32_t level);
    bool step(Image& image, size_t max_regions);
    bool complete() const { return next_y_ == height_; }
    uint32_t level() const { return level_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    const std::vector<uint8_t>& pixels() const { return pixels_; }

private:
    uint32_t level_ = 0, width_ = 0, height_ = 0, next_x_ = 0, next_y_ = 0;
    LevelSize source_{};
    std::vector<uint8_t> pixels_;
};

ImageThumbnail make_thumbnail(Image& image, uint32_t width, uint32_t height);

enum OverviewHit {
    OverviewOutside = 0, OverviewBackground = 1, OverviewMove = 2,
    OverviewLeft = 4, OverviewRight = 8, OverviewTop = 16, OverviewBottom = 32
};

struct OverviewViewport {
    double left, top, right, bottom;
    bool visible;
    int edges = 0;
};

OverviewViewport overview_viewport(double offset_x, double offset_y, double scale_x, double scale_y,
                                   double view_width, double view_height, LevelSize level);

double overview_drag_offset(double offset, double delta, double overview_extent,
                            double image_extent, double view_extent);

struct OverviewLayout {
    double x, y, width, height;
};

OverviewLayout read_overview_layout(std::istream& input);
void write_overview_layout(std::ostream& output, OverviewLayout layout);
OverviewLayout overview_layout(double view_width, double view_height,
                               double overview_width, double overview_height);
OverviewLayout overview_clamp_layout(double view_width, double view_height, OverviewLayout layout);
OverviewLayout overview_resize_layout(OverviewLayout start, int edges, double delta_x, double delta_y,
                                      double view_width, double view_height);
int overview_hit_test(double x, double y, double width, double height, OverviewViewport viewport);

#endif
