#include "overview.hpp"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

class Fixture final : public Image {
public:
    explicit Fixture(std::vector<LevelSize> sizes) : sizes_(std::move(sizes)) {}
    const std::vector<LevelSize>& levels() const override { return sizes_; }
    std::vector<uint8_t> read(uint32_t level, uint32_t x, uint32_t y,
                              uint32_t width, uint32_t height) override {
        require(level < sizes_.size() && width && height && width <= 1024 && height <= 1024 &&
                x + width <= sizes_[level].width && y + height <= sizes_[level].height,
                "Unbounded or invalid overview read");
        ++reads;
        std::vector<uint8_t> data(static_cast<size_t>(width) * height * 4);
        for (uint32_t row = 0; row < height; ++row)
            for (uint32_t col = 0; col < width; ++col) {
                size_t p = (static_cast<size_t>(row) * width + col) * 4;
                data[p] = static_cast<uint8_t>((x + col) % 251);
                data[p + 1] = static_cast<uint8_t>((y + row) % 251);
                data[p + 2] = static_cast<uint8_t>(level);
                data[p + 3] = 255;
            }
        return data;
    }
    size_t reads = 0;
private:
    std::vector<LevelSize> sizes_;
};

uint32_t sample(uint32_t value, uint32_t source, uint32_t target) {
    return static_cast<uint32_t>((static_cast<uint64_t>(2) * value + 1) * source / (2 * target));
}
}

int main() {
    try {
        require(closest_pyramid_level({{2048, 1024}, {1024, 512}, {512, 256}, {256, 128}}, 512) == 2,
                "Thumbnail did not select the 512-pixel level");
        require(closest_pyramid_level({{100, 1024}, {50, 480}, {25, 240}}, 512) == 1,
                "Thumbnail level selection ignored the longest side");
        require(closest_pyramid_level({{512, 300}}, 512) == 0,
                "Thumbnail did not select a single base level");
        Fixture image({{10000, 5000}, {1001, 501}, {251, 126}, {20, 10}});
        Overview preview(image.levels(), 200, 200);
        require(preview.level() == 2 && preview.width() == 200 && preview.height() == 100,
                "Wrong overview level or dimensions");
        require(preview.step(image, 1) && preview.complete() && !preview.step(image, 1),
                "Incorrect progressive overview completion");
        for (uint32_t y = 0; y < preview.height(); ++y)
            for (uint32_t x = 0; x < preview.width(); ++x) {
                size_t p = (static_cast<size_t>(y) * preview.width() + x) * 4;
                require(preview.pixels()[p] == sample(x, 251, 200) % 251 &&
                        preview.pixels()[p + 1] == sample(y, 126, 100) % 251 &&
                        preview.pixels()[p + 2] == 2 && preview.pixels()[p + 3] == 255,
                        "Incorrect overview pixels");
            }
        Overview tall({{100, 1000}, {50, 500}}, 200, 100);
        require(tall.width() == 10 && tall.height() == 100, "Tall overview does not fit");
        Fixture huge({{100000, 50000}, {50000, 25000}});
        Overview sampled(huge.levels(), 20, 100);
        require(sampled.level() == 1 && sampled.width() == 20 && sampled.height() == 10,
                "Incorrect large-image overview");
        while (!sampled.complete()) {
            size_t before = huge.reads;
            sampled.step(huge, 2);
            require(huge.reads - before <= 2, "Overview exceeded per-frame read budget");
        }
        require(huge.reads == 200, "Overview did not sample large image incrementally");
        for (uint32_t y = 0; y < sampled.height(); ++y)
            for (uint32_t x = 0; x < sampled.width(); ++x) {
                size_t p = (static_cast<size_t>(y) * sampled.width() + x) * 4;
                require(sampled.pixels()[p] == sample(x, 50000, 20) % 251 &&
                        sampled.pixels()[p + 1] == sample(y, 25000, 10) % 251,
                        "Incorrect sparse overview pixels");
            }
        auto view = overview_viewport(-25, -10, 0.5, 0.5, 100, 50, {400, 200});
        require(view.visible && std::abs(view.left - 0.125) < 1e-9 &&
                std::abs(view.top - 0.1) < 1e-9 && std::abs(view.right - 0.625) < 1e-9 &&
                std::abs(view.bottom - 0.6) < 1e-9 &&
                view.edges == (OverviewLeft | OverviewRight | OverviewTop | OverviewBottom),
                "Incorrect overview viewport");
        require(overview_viewport(10, -25, 1, 1, 50, 50, {100, 100}).edges ==
                    (OverviewRight | OverviewTop | OverviewBottom) &&
                overview_viewport(-60, -25, 1, 1, 50, 50, {100, 100}).edges ==
                    (OverviewLeft | OverviewTop | OverviewBottom) &&
                overview_viewport(-25, 10, 1, 1, 50, 50, {100, 100}).edges ==
                    (OverviewLeft | OverviewRight | OverviewBottom) &&
                overview_viewport(-25, -60, 1, 1, 50, 50, {100, 100}).edges ==
                    (OverviewLeft | OverviewRight | OverviewTop),
                "Overview showed an edge outside the image");
        require(overview_viewport(0, 0, 1, 1, 100, 100, {100, 100}).edges ==
                    (OverviewLeft | OverviewRight | OverviewTop | OverviewBottom) &&
                overview_viewport(10, 10, 1, 1, 200, 200, {100, 100}).edges == 0,
                "Overview boundary edges were not handled correctly");
        view = overview_viewport(100, 100, 1, 1, 50, 50, {400, 200});
        require(!view.visible && view.edges == 0, "Offscreen viewport was drawn");
        view = overview_viewport(0, 0, 1, 1, 1000, 1000, {400, 200});
        require(view.visible && view.left == 0 && view.top == 0 &&
                view.right == 1 && view.bottom == 1, "Full-image viewport was not clipped");
        require(overview_drag_offset(-200, 10, 100, 1000, 400) == -300 &&
                overview_drag_offset(-300, -10, 100, 1000, 400) == -200,
                "Overview drag did not move the image in the opposite direction");
        require(overview_drag_offset(-200, 100, 100, 1000, 400) == -600 &&
                overview_drag_offset(-200, -100, 100, 1000, 400) == 0,
                "Overview drag exceeded the image bounds");
        require(overview_drag_offset(50, 20, 100, 300, 400) == 50,
                "Overview drag moved an image that fits the viewport");
        for (auto size : {LevelSize{1, 1}, LevelSize{50, 20}, LevelSize{100, 300}}) {
            auto layout = overview_layout(size.width, size.height, 200, 100);
            require(layout.x >= 0 && layout.y >= 0 && layout.width > 0 && layout.height > 0 &&
                    layout.x + layout.width <= size.width + 1e-9 &&
                    layout.y + layout.height <= size.height + 1e-9 &&
                    std::abs(layout.width / layout.height - 2) < 1e-9,
                    "Overview panel does not fit the available area");
        }
        OverviewViewport selection{0.2, 0.2, 0.8, 0.8, true};
        require(overview_hit_test(-1, 50, 100, 100, selection) == OverviewOutside &&
                overview_hit_test(10, 50, 100, 100, selection) == OverviewBackground &&
                overview_hit_test(50, 50, 100, 100, selection) == OverviewMove &&
                overview_hit_test(21, 21, 100, 100, selection) == OverviewMove &&
                overview_hit_test(1, 1, 100, 100, selection) == (OverviewLeft | OverviewTop) &&
                overview_hit_test(99, 50, 100, 100, selection) == OverviewRight,
                "Overview panel and selection hit testing failed");
        OverviewLayout start{50, 30, 100, 50};
        auto resized = overview_resize_layout(start, OverviewLeft, -50, 0, 300, 200);
        require(resized.width == 150 && resized.height == 75 &&
                resized.x + resized.width == 150 && resized.y == 17.5,
                "Overview edge resize did not preserve aspect ratio and opposite edge");
        resized = overview_resize_layout(start, OverviewLeft | OverviewTop, -50, -25, 300, 200);
        require(resized.width == 150 && resized.height == 75 &&
                resized.x == 0 && resized.y == 5,
                "Overview corner resize did not preserve the opposite corner");
        resized = overview_resize_layout(start, OverviewLeft | OverviewTop, -500, -500, 300, 200);
        require(resized.x >= 0 && resized.y >= 0 &&
                resized.x + resized.width <= 300 && resized.y + resized.height <= 200 &&
                std::abs(resized.width / resized.height - 2) < 1e-9,
                "Overview resize escaped the viewport");
        resized = overview_clamp_layout(40, 40, start);
        require(resized.x >= 0 && resized.y >= 0 && resized.width == 40 &&
                resized.height == 20 && resized.x + resized.width <= 40 &&
                resized.y + resized.height <= 40, "Resized window clipped the overview");
        auto moved = overview_clamp_layout(300, 200, {-50, 180, 100, 50});
        require(moved.x == 0 && moved.y == 150 && moved.width == 100 && moved.height == 50,
                "Moved overview was not constrained to the window");
        std::stringstream settings;
        const OverviewLayout saved{12.25, 30.5, 120.125, 60.0625};
        write_overview_layout(settings, saved);
        auto restored = read_overview_layout(settings);
        require(restored.x == saved.x && restored.y == saved.y &&
                restored.width == saved.width && restored.height == saved.height,
                "Overview settings did not round-trip");
        for (const char *invalid : {"1 2 -3 4", "1 2 3", "1 2 3 4 extra", "nan 2 3 4"}) {
            std::istringstream input(invalid);
            bool rejected = false;
            try { read_overview_layout(input); } catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "Invalid overview settings were accepted");
        }
        Fixture single({{8, 4}});
        Overview single_preview(single.levels(), 4, 4, 0);
        require(single_preview.level() == 0 && single_preview.width() == 4 &&
                single_preview.height() == 2 && single_preview.step(single, 1) &&
                single_preview.complete(), "Explicit base-level preview failed");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
