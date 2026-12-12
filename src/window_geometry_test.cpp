#include "window_geometry.hpp"

#include <iostream>
#include <sstream>

static void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

int main() {
    try {
        WindowGeometry saved{-1200, 50, 900, 600, true};
        std::stringstream settings;
        write_window_geometry(settings, saved);
        auto restored = read_window_geometry(settings);
        require(restored.x == saved.x && restored.y == saved.y &&
                restored.width == saved.width && restored.height == saved.height && restored.maximized,
                "Window geometry did not round-trip");
        for (const char *invalid : {"0 0 0 600 0", "0 0 800 600 2", "0 0 800 600",
                                    "0 0 800 600 0 extra", "0 0 40000 600 0"}) {
            std::istringstream input(invalid);
            bool rejected = false;
            try { read_window_geometry(input); } catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "Invalid window geometry was accepted");
        }
        std::vector<WindowWorkArea> monitors{{0, 25, 1920, 1055}, {-1920, 0, 1920, 1080}};
        auto visible = visible_window_geometry(saved, monitors);
        require(visible.x == saved.x && visible.y == saved.y && visible.width == saved.width,
                "Visible window on a secondary monitor was moved");
        WindowGeometry missing{4000, 4000, 2500, 1500, false};
        auto recovered = visible_window_geometry(missing, monitors);
        require(recovered.x == 0 && recovered.y == 25 &&
                recovered.width == 1920 && recovered.height == 1055,
                "Offscreen window was not recovered within the primary work area");
        WindowGeometry partial{-850, 50, 900, 600, false};
        auto kept = visible_window_geometry(partial, {{0, 0, 1920, 1080}});
        require(kept.x >= 0, "Inaccessible window was left offscreen");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
