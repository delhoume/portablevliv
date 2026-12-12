#include "image.hpp"
#include "http.hpp"
#include "tile_budget.hpp"
#include "viewer_status.hpp"
#include "viewer_zoom.hpp"
#include "window_geometry.hpp"
#include "recent_history.hpp"
#include "overview.hpp"

#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#endif

#include <vips/vips.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl2.h>
#include <nfd.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#include <mach-o/dyld.h>
#endif
#if defined(_WIN32) || defined(__APPLE__)
#include <nfd_glfw3.h>
#endif

#include <algorithm>
#include <fstream>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace {
constexpr uint32_t tile_size = 1024;
using TileKey = std::tuple<uint32_t, uint32_t, uint32_t>;
using ViewKey = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>;

std::filesystem::path recent_file() {
    const char *home = std::getenv("HOME");
#if defined(_WIN32)
    const char *appdata = std::getenv("APPDATA");
    if (appdata)
        return std::filesystem::path(appdata) / "vliv" / "recent.txt";
#elif defined(__APPLE__)
    if (home)
        return std::filesystem::path(home) / "Library" / "Application Support" / "vliv" / "recent.txt";
#else
    const char *config = std::getenv("XDG_CONFIG_HOME");
    if (config && *config)
        return std::filesystem::path(config) / "vliv" / "recent.txt";
    if (home)
        return std::filesystem::path(home) / ".config" / "vliv" / "recent.txt";
#endif
    return {};
}

std::optional<WindowGeometry> load_window_settings() {
    auto file = recent_file();
    if (file.empty())
        return std::nullopt;
    file = file.parent_path() / "window.txt";
    std::error_code ec;
    bool exists = std::filesystem::exists(file, ec);
    if (ec)
        throw std::runtime_error("Cannot check window settings: " + ec.message());
    if (!exists)
        return std::nullopt;
    std::ifstream input(file);
    if (!input)
        throw std::runtime_error("Cannot open window settings");
    return read_window_geometry(input);
}

void save_window_settings(const WindowGeometry& geometry) {
    auto file = recent_file();
    if (file.empty())
        throw std::runtime_error("Cannot locate the configuration directory");
    file = file.parent_path() / "window.txt";
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::trunc);
    if (!output)
        throw std::runtime_error("Cannot open window settings for writing");
    write_window_geometry(output, geometry);
    output.close();
    if (!output)
        throw std::runtime_error("Cannot finish writing window settings");
}

std::vector<WindowWorkArea> window_work_areas() {
    int count = 0;
    GLFWmonitor **monitors = glfwGetMonitors(&count);
    GLFWmonitor *primary = glfwGetPrimaryMonitor();
    std::vector<WindowWorkArea> areas;
    for (int i = 0; i < count; ++i) {
        WindowWorkArea area{};
        glfwGetMonitorWorkarea(monitors[i], &area.x, &area.y, &area.width, &area.height);
        if (area.width <= 0 || area.height <= 0)
            continue;
        if (monitors[i] == primary)
            areas.insert(areas.begin(), area);
        else
            areas.push_back(area);
    }
    return areas;
}

void update_window_geometry(GLFWwindow *window, WindowGeometry& geometry) {
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED))
        return;
    geometry.maximized = glfwGetWindowAttrib(window, GLFW_MAXIMIZED) == GLFW_TRUE;
    if (!geometry.maximized) {
        glfwGetWindowPos(window, &geometry.x, &geometry.y);
        glfwGetWindowSize(window, &geometry.width, &geometry.height);
    }
}

struct Texture {
    GLuint id = 0;
    uint32_t width = 0, height = 0;
};

struct ThumbnailState {
    Texture texture;
    std::string error;
    uint64_t last_used = 0;
    LevelSize image_size{};
    size_t level_count = 0;
    bool too_large = false;
    bool size_checked = false;
    std::string filename;
    uint32_t bits_per_sample = 0, samples_per_pixel = 0;
    uint64_t file_size = 0;
};

std::string format_bytes(uint64_t bytes) {
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024 && unit < 4) {
        value /= 1024;
        ++unit;
    }
    char text[32];
    std::snprintf(text, sizeof(text), unit ? "%.1f %s" : "%.0f %s", value, units[unit]);
    return text;
}

std::string format_pixels(LevelSize size) {
    static const char *units[] = {"pixels", "kilopixels", "megapixels", "gigapixels", "terapixels"};
    double value = static_cast<double>(size.width) * size.height;
    int unit = 0;
    while (value >= 1000 && unit < 4) {
        value /= 1000;
        ++unit;
    }
    char text[48];
    std::snprintf(text, sizeof(text), unit ? "%.1f %s" : "%.0f %s", value, units[unit]);
    return text;
}

struct Viewer {
    Plugins plugins;
    std::unique_ptr<Image> image;
    std::map<TileKey, Texture> textures;
    std::set<TileKey> failed_tiles;
    ViewKey tile_view{};
    bool has_tile_view = false;
    bool tile_memory_failed = false;
    bool memory_check_failed = false;
    uint64_t tile_memory_budget = 0;
    TilePlan tile_plan{};
    std::unique_ptr<Overview> overview;
    GLuint overview_texture = 0;
    uint32_t overview_target_width = 0, overview_target_height = 0;
    bool overview_failed = false;
    int overview_interaction = OverviewOutside;
    ImVec2 overview_drag_start{};
    bool overview_custom_layout = false;
    bool overview_layout_dirty = false;
    OverviewLayout overview_custom{}, overview_resize_start{};
    std::chrono::steady_clock::time_point next_memory_check{};
    std::string error;
    std::string status = "No image";
    std::string pending_path;
    std::unique_ptr<KhufuCatalog> khufu;
    std::vector<LocalGalleryItem> folder_images;
    std::filesystem::path folder_path;
    bool folder_active = false;
    bool gallery_open = false;
    std::vector<ThumbnailState> thumbnails;
    std::future<ImageThumbnail> thumbnail_job;
    size_t thumbnail_index = 0;
    uint64_t thumbnail_generation = 0, job_generation = 0, thumbnail_clock = 0;
    char path[4096] = {};
    double zoom = 1, offset_x = 0, offset_y = 0;
    bool fit = false;
    bool max_zoom_request = false;
    double zoom_request = 1;
    std::vector<std::string> recent;
    std::vector<std::string> navigation_recent;
    size_t recent_index = 0;
    bool recent_open = false;
    bool up_card = false;

    ~Viewer() { clear_textures(); clear_overview(); clear_thumbnails(); }
    void clear_thumbnails() {
        for (auto& thumbnail : thumbnails) {
            if (thumbnail.texture.id)
                glDeleteTextures(1, &thumbnail.texture.id);
        }
        thumbnails.clear();
        ++thumbnail_generation;
    }
    void clear_overview() {
        if (overview_texture)
            glDeleteTextures(1, &overview_texture);
        overview_texture = 0;
        overview.reset();
        overview_target_width = overview_target_height = 0;
        overview_failed = false;
        overview_interaction = OverviewOutside;
    }
    void clear_textures() {
        for (auto& entry : textures)
            glDeleteTextures(1, &entry.second.id);
        textures.clear();
        failed_tiles.clear();
        has_tile_view = false;
        tile_memory_failed = false;
        memory_check_failed = false;
        tile_plan = {};
        next_memory_check = {};
    }
    void load_overview_settings() {
        auto file = recent_file();
        if (file.empty())
            return;
        file = file.parent_path() / "overview.txt";
        std::error_code ec;
        bool exists = std::filesystem::exists(file, ec);
        if (ec)
            throw std::runtime_error("Cannot check overview settings: " + ec.message());
        if (!exists)
            return;
        std::ifstream in(file);
        if (!in)
            throw std::runtime_error("Cannot open overview settings");
        overview_custom = read_overview_layout(in);
        overview_custom_layout = true;
    }
    void save_overview_settings() {
        if (!overview_layout_dirty)
            return;
        try {
            auto file = recent_file();
            if (file.empty())
                throw std::runtime_error("Cannot locate the configuration directory");
            file = file.parent_path() / "overview.txt";
            std::filesystem::create_directories(file.parent_path());
            std::ofstream out(file, std::ios::trunc);
            if (!out)
                throw std::runtime_error("Cannot open overview settings for writing");
            write_overview_layout(out, overview_custom);
            out.close();
            if (!out)
                throw std::runtime_error("Cannot finish writing overview settings");
            overview_layout_dirty = false;
        } catch (const std::exception& e) {
            error = std::string("Overview settings: ") + e.what();
            std::cerr << error << '\n';
        }
    }
    void open(const std::string& filename, bool from_gallery = false, bool from_history = false) {
        try {
            if (!is_http_url(filename) && std::filesystem::is_directory(std::filesystem::u8path(filename))) {
                auto directory = std::filesystem::absolute(std::filesystem::u8path(filename)).lexically_normal();
                if (directory != directory.root_path() && directory.filename().empty())
                    directory = directory.parent_path();
                auto entries = scan_image_directory(directory.u8string(), plugins);
                auto parent = directory.parent_path();
                const bool has_parent = !parent.empty() && parent != directory;
                if (has_parent)
                    entries.insert(entries.begin(), {parent.u8string(), false, true});
                std::vector<ThumbnailState> states(entries.size());
                clear_thumbnails();
                khufu.reset();
                folder_images = std::move(entries);
                folder_path = std::move(directory);
                up_card = has_parent;
                folder_active = true;
                recent_open = false;
                thumbnails = std::move(states);
                gallery_open = true;
                std::snprintf(path, sizeof(path), "%s", filename.c_str());
                error.clear();
                record_recent(filename, from_history);
                return;
            }
            auto next = plugins.open(filename);
            if (!next) {
                if (is_deepzoom_path(filename))
                    next = open_deepzoom_image(filename);
                else if (is_http_url(filename)) {
                    auto catalog = std::make_unique<KhufuCatalog>(load_khufu_catalog(filename));
                    std::vector<ThumbnailState> states(catalog->images.size());
                    clear_thumbnails();
                    folder_images.clear();
                    folder_active = false;
                    up_card = false;
                    khufu = std::move(catalog);
                    recent_open = false;
                    thumbnails = std::move(states);
                    gallery_open = true;
                    std::snprintf(path, sizeof(path), "%s", filename.c_str());
                    error.clear();
                    record_recent(filename, from_history);
                    return;
                }
                else
                    next = open_local_image(filename);
            }
            save_overview_settings();
            clear_textures();
            clear_overview();
            image = std::move(next);
            if (!from_gallery || recent_open) {
                clear_thumbnails();
                khufu.reset();
                folder_images.clear();
                folder_active = false;
                up_card = false;
            }
            recent_open = false;
            gallery_open = false;
            std::snprintf(path, sizeof(path), "%s", filename.c_str());
            fit = true;
            error.clear();
            record_recent(filename, from_history);
        } catch (const std::exception& e) {
            error = e.what();
        }
    }
    void load_recent() {
        auto file = recent_file();
        if (file.empty())
            return;
        std::ifstream in(file);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && std::find(recent.begin(), recent.end(), line) == recent.end())
                recent.push_back(line);
        }
        if (recent.size() > 50)
            recent.erase(recent.begin(), recent.end() - 50);
        navigation_recent = recent;
        recent_index = recent.empty() ? 0 : recent.size() - 1;
    }
    void save_recent() const {
        auto file = recent_file();
        if (file.empty())
            return;
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        std::ofstream out(file, std::ios::trunc);
        for (const auto& entry : recent)
            out << entry << '\n';
    }
    void record_recent(const std::string& source, bool from_history) {
        update_recent_history(recent, navigation_recent, recent_index, source, from_history);
        save_recent();
    }
    void clear_recent() {
        recent.clear();
        navigation_recent.clear();
        recent_index = 0;
        save_recent();
        if (recent_open) {
            const bool was_gallery_open = gallery_open;
            show_recent();
            gallery_open = was_gallery_open;
        }
    }
    void show_recent() {
        std::vector<LocalGalleryItem> items;
        for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
            bool directory = is_http_url(*it) ||
                             std::filesystem::is_directory(std::filesystem::u8path(*it));
            items.push_back({*it, !directory && plugins.accepts(*it), directory});
        }
        clear_thumbnails();
        khufu.reset();
        folder_active = false;
        folder_images = std::move(items);
        thumbnails.assign(folder_images.size(), ThumbnailState{});
        recent_open = true;
        gallery_open = true;
    }
    void open_khufu(size_t index) {
        try {
            auto next = open_khufu_image(*khufu, index);
            save_overview_settings();
            clear_textures();
            clear_overview();
            image = std::move(next);
            gallery_open = false;
            fit = true;
            error.clear();
        } catch (const std::exception& e) {
            error = e.what();
        }
    }
};

void browse_file(Viewer& viewer, GLFWwindow *window, bool folder) {
    if (NFD_Init() != NFD_OKAY) {
        const char *error = NFD_GetError();
        viewer.error = std::string("Cannot initialize file selector: ") +
                       (error ? error : "unknown error");
        return;
    }
    struct DialogGuard {
        ~DialogGuard() { NFD_Quit(); }
    } guard;
    nfdopendialogu8args_t args = {};
    nfdpickfolderu8args_t folder_args = {};
#if defined(_WIN32) || defined(__APPLE__)
    NFD_GetNativeWindowFromGLFWWindow(window, &args.parentWindow);
    folder_args.parentWindow = args.parentWindow;
#else
    (void)window;
#endif
    nfdu8char_t *path = nullptr;
    nfdresult_t result = folder ? NFD_PickFolderU8_With(&path, &folder_args)
                                : NFD_OpenDialogU8_With(&path, &args);
    if (result == NFD_OKAY) {
        std::unique_ptr<nfdu8char_t, decltype(&NFD_FreePathU8)> selected(path, &NFD_FreePathU8);
        viewer.open(selected.get());
    } else if (result == NFD_ERROR) {
        const char *error = NFD_GetError();
        viewer.error = std::string("Cannot open file selector: ") +
                       (error ? error : "unknown error");
    }
}

void drop_callback(GLFWwindow *window, int count, const char **paths) {
    if (count)
        static_cast<Viewer *>(glfwGetWindowUserPointer(window))->pending_path = paths[0];
}

void glfw_error(int code, const char *description) {
    std::cerr << "GLFW error " << code << ": " << description << '\n';
}

uint32_t choose_level(const Image& image, double zoom) {
    const auto& levels = image.levels();
    uint32_t selected = 0;
    for (uint32_t i = 1; i < levels.size(); ++i) {
        double x = static_cast<double>(levels[i].width) / levels[0].width;
        double y = static_cast<double>(levels[i].height) / levels[0].height;
        if (std::min(x, y) < zoom)
            break;
        selected = i;
    }
    return selected;
}

struct OverviewBounds {
    ImVec2 begin, size;
};

OverviewLayout current_overview_layout(const Viewer& viewer, ImVec2 available) {
    if (viewer.overview_custom_layout) {
        auto layout = viewer.overview_custom;
        const auto base = viewer.image->levels()[0];
        layout.height = layout.width * static_cast<double>(base.height) / base.width;
        return overview_clamp_layout(available.x, available.y, layout);
    }
    return overview_layout(available.x, available.y, viewer.overview->width(), viewer.overview->height());
}

OverviewBounds overview_bounds(const Viewer& viewer, ImVec2 origin, ImVec2 available) {
    auto layout = current_overview_layout(viewer, available);
    return {ImVec2(origin.x + static_cast<float>(layout.x), origin.y + static_cast<float>(layout.y)),
            ImVec2(static_cast<float>(layout.width), static_cast<float>(layout.height))};
}

void draw_overview(Viewer& viewer, ImDrawList *draw, ImVec2 origin, ImVec2 available,
                   LevelSize level_size, double scale_x, double scale_y) {
    if (viewer.image->levels().size() < 2)
        return;
    float margin = std::min(8.0f, std::min(available.x, available.y) / 4);
    GLint max_texture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    if (max_texture <= 0) {
        if (!viewer.overview_failed)
            viewer.error = "Cannot determine maximum overview texture size";
        viewer.overview_failed = true;
        return;
    }
    uint32_t target_width = static_cast<uint32_t>(std::max(1.0f, std::floor(std::min({
        ImGui::GetWindowWidth() * 0.25f, available.x - 2 * margin, static_cast<float>(max_texture)}))));
    uint32_t target_height = static_cast<uint32_t>(std::max(1.0f, std::floor(std::min(
        available.y - 2 * margin, static_cast<float>(max_texture)))));
    if (viewer.overview_custom_layout && viewer.overview && viewer.overview_interaction != OverviewOutside) {
        target_width = viewer.overview_target_width;
        target_height = viewer.overview_target_height;
    } else if (viewer.overview_custom_layout && viewer.overview) {
        const auto layout = current_overview_layout(viewer, available);
        target_width = static_cast<uint32_t>(std::max(1.0, std::min(layout.width, static_cast<double>(max_texture))));
        target_height = static_cast<uint32_t>(std::max(1.0, std::min(layout.height, static_cast<double>(max_texture))));
    }
    if (target_width != viewer.overview_target_width || target_height != viewer.overview_target_height) {
        viewer.clear_overview();
        viewer.overview_target_width = target_width;
        viewer.overview_target_height = target_height;
    }
    if (!viewer.overview_failed) {
        try {
            if (!viewer.overview) {
                auto overview = std::make_unique<Overview>(viewer.image->levels(), target_width, target_height);
                GLuint texture = 0;
                glGenTextures(1, &texture);
                if (!texture)
                    throw std::runtime_error("Cannot allocate overview texture");
                struct TextureGuard {
                    GLuint& id;
                    ~TextureGuard() { if (id) glDeleteTextures(1, &id); }
                } guard{texture};
                glBindTexture(GL_TEXTURE_2D, texture);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, overview->width(), overview->height(), 0,
                             GL_RGBA, GL_UNSIGNED_BYTE, overview->pixels().data());
                GLenum error = glGetError();
                if (error != GL_NO_ERROR)
                    throw std::runtime_error("Cannot upload overview texture: " + std::to_string(error));
                viewer.overview_texture = texture;
                texture = 0;
                viewer.overview = std::move(overview);
            }
            if (viewer.overview->step(*viewer.image, 2)) {
                glBindTexture(GL_TEXTURE_2D, viewer.overview_texture);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, viewer.overview->width(),
                                viewer.overview->height(), GL_RGBA, GL_UNSIGNED_BYTE,
                                viewer.overview->pixels().data());
                GLenum error = glGetError();
                if (error != GL_NO_ERROR)
                    throw std::runtime_error("Cannot update overview texture: " + std::to_string(error));
            }
        } catch (const std::exception& e) {
            viewer.error = std::string("Overview: ") + e.what();
            viewer.overview_failed = true;
        }
    }
    if (!viewer.overview || !viewer.overview_texture)
        return;
    const auto bounds = overview_bounds(viewer, origin, available);
    ImVec2 begin = bounds.begin;
    ImVec2 end(begin.x + bounds.size.x, begin.y + bounds.size.y);
    draw->PushClipRect(origin, ImVec2(origin.x + available.x, origin.y + available.y), true);
    draw->AddImage((ImTextureID)(intptr_t)viewer.overview_texture, begin, end,
                   ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 180));
    draw->AddRect(begin, end, IM_COL32(255, 255, 255, 220));
    auto viewport = overview_viewport(viewer.offset_x, viewer.offset_y, scale_x, scale_y,
                                      available.x, available.y, level_size);
    if (viewport.visible) {
        ImVec2 top_left(begin.x + static_cast<float>(viewport.left * bounds.size.x),
                        begin.y + static_cast<float>(viewport.top * bounds.size.y));
        ImVec2 bottom_right(begin.x + static_cast<float>(viewport.right * bounds.size.x),
                            begin.y + static_cast<float>(viewport.bottom * bounds.size.y));
        draw->PushClipRect(begin, end, true);
        draw->AddRectFilled(top_left, bottom_right, IM_COL32(255, 50, 50, 55));
        ImU32 color = IM_COL32(255, 50, 50, 255);
        if (viewport.edges & OverviewLeft)
            draw->AddLine(top_left, ImVec2(top_left.x, bottom_right.y), color, 2.0f);
        if (viewport.edges & OverviewRight)
            draw->AddLine(ImVec2(bottom_right.x, top_left.y), bottom_right, color, 2.0f);
        if (viewport.edges & OverviewTop)
            draw->AddLine(top_left, ImVec2(bottom_right.x, top_left.y), color, 2.0f);
        if (viewport.edges & OverviewBottom)
            draw->AddLine(ImVec2(top_left.x, bottom_right.y), bottom_right, color, 2.0f);
        draw->PopClipRect();
    }
    draw->PopClipRect();
}

void draw_view(Viewer& viewer) {
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 available = ImGui::GetContentRegionAvail();
    available.x = std::max(1.0f, available.x);
    available.y = std::max(1.0f, available.y - ImGui::GetTextLineHeightWithSpacing());
    ImGui::InvisibleButton("image", available, ImGuiButtonFlags_MouseButtonLeft);
    ImDrawList *draw = ImGui::GetWindowDrawList();
    ImVec2 end(origin.x + available.x, origin.y + available.y);
    draw->AddRectFilled(origin, end, IM_COL32(30, 30, 30, 255));
    if (!viewer.image) {
        viewer.status = "No image";
        return;
    }

    const auto& levels = viewer.image->levels();
    const auto base = levels[0];
    const double fit_zoom = std::min(static_cast<double>(available.x) / base.width,
                                     static_cast<double>(available.y) / base.height);
    const double max_zoom = maximum_zoom(levels.size(), fit_zoom);
    if (viewer.fit || viewer.zoom < fit_zoom) {
        viewer.zoom = fit_zoom;
        viewer.offset_x = (available.x - base.width * viewer.zoom) / 2;
        viewer.offset_y = (available.y - base.height * viewer.zoom) / 2;
        viewer.fit = false;
    } else if (viewer.zoom > max_zoom) {
        zoom_at(max_zoom, fit_zoom, max_zoom, available.x / 2, available.y / 2,
                viewer.zoom, viewer.offset_x, viewer.offset_y);
    }
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemHovered() && io.MouseWheel != 0) {
        double x = io.MousePos.x - origin.x, y = io.MousePos.y - origin.y;
        zoom_at(viewer.zoom * std::pow(1.25, io.MouseWheel), fit_zoom, max_zoom, x, y,
                viewer.zoom, viewer.offset_x, viewer.offset_y);
    }
    if (viewer.zoom_request != 1 || viewer.max_zoom_request) {
        const double target = viewer.max_zoom_request ? max_zoom : viewer.zoom * viewer.zoom_request;
        zoom_at(target, fit_zoom, max_zoom, available.x / 2, available.y / 2,
                viewer.zoom, viewer.offset_x, viewer.offset_y);
        viewer.zoom_request = 1;
        viewer.max_zoom_request = false;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (viewer.overview_interaction != OverviewOutside)
            viewer.save_overview_settings();
        viewer.overview_interaction = OverviewOutside;
    }
    if (viewer.overview && viewer.overview_texture) {
        const auto bounds = overview_bounds(viewer, origin, available);
        auto viewport = overview_viewport(viewer.offset_x, viewer.offset_y, viewer.zoom, viewer.zoom,
                                          available.x, available.y, base);
        int hit = ImGui::IsItemHovered()
            ? overview_hit_test(io.MousePos.x - bounds.begin.x, io.MousePos.y - bounds.begin.y,
                                bounds.size.x, bounds.size.y, viewport)
            : OverviewOutside;
        if (hit == OverviewMove && viewport.left == 0 && viewport.top == 0 &&
            viewport.right == 1 && viewport.bottom == 1)
            hit = OverviewBackground;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hit != OverviewOutside) {
            viewer.overview_interaction = hit;
            viewer.overview_drag_start = io.MousePos;
            viewer.overview_resize_start = current_overview_layout(viewer, available);
        }
        int interaction = viewer.overview_interaction != OverviewOutside ? viewer.overview_interaction : hit;
        if (interaction == OverviewMove || interaction == OverviewBackground)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        else if (interaction >= OverviewLeft) {
            bool horizontal = interaction & (OverviewLeft | OverviewRight);
            bool vertical = interaction & (OverviewTop | OverviewBottom);
            ImGui::SetMouseCursor(horizontal && vertical
                ? ((bool(interaction & OverviewLeft) == bool(interaction & OverviewTop))
                    ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW)
                : horizontal ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        }
        if (viewer.overview_interaction == OverviewMove &&
            !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            viewer.offset_x = overview_drag_offset(viewer.offset_x, io.MouseDelta.x,
                bounds.size.x, base.width * viewer.zoom, available.x);
            viewer.offset_y = overview_drag_offset(viewer.offset_y, io.MouseDelta.y,
                bounds.size.y, base.height * viewer.zoom, available.y);
        } else if (viewer.overview_interaction == OverviewBackground &&
                   !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            auto layout = viewer.overview_resize_start;
            layout.x += io.MousePos.x - viewer.overview_drag_start.x;
            layout.y += io.MousePos.y - viewer.overview_drag_start.y;
            layout = overview_clamp_layout(available.x, available.y, layout);
            if (viewer.overview_layout_dirty ||
                layout.x != viewer.overview_resize_start.x || layout.y != viewer.overview_resize_start.y) {
                viewer.overview_custom = layout;
                viewer.overview_custom_layout = true;
                viewer.overview_layout_dirty = true;
            }
        } else if (viewer.overview_interaction >= OverviewLeft) {
            auto layout = overview_resize_layout(viewer.overview_resize_start,
                viewer.overview_interaction,
                io.MousePos.x - viewer.overview_drag_start.x,
                io.MousePos.y - viewer.overview_drag_start.y, available.x, available.y);
            if (viewer.overview_layout_dirty ||
                layout.x != viewer.overview_resize_start.x || layout.y != viewer.overview_resize_start.y ||
                layout.width != viewer.overview_resize_start.width ||
                layout.height != viewer.overview_resize_start.height) {
                viewer.overview_custom = layout;
                viewer.overview_custom_layout = true;
                viewer.overview_layout_dirty = true;
            }
        }
    }
    if (viewer.overview_interaction == OverviewOutside && ImGui::IsItemActive() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        viewer.offset_x = pan_image_offset(viewer.offset_x, io.MouseDelta.x,
                                           base.width * viewer.zoom, available.x);
        viewer.offset_y = pan_image_offset(viewer.offset_y, io.MouseDelta.y,
                                           base.height * viewer.zoom, available.y);
    }

    uint32_t level = choose_level(*viewer.image, viewer.zoom);
    LevelSize size = levels[level];
    double scale_x = viewer.zoom * base.width / size.width;
    double scale_y = viewer.zoom * base.height / size.height;
    auto coordinate = [](double value, uint32_t maximum) {
        return static_cast<uint32_t>(std::clamp(value, 0.0, static_cast<double>(maximum)));
    };
    uint32_t left = coordinate(std::floor(-viewer.offset_x / scale_x), size.width);
    uint32_t top = coordinate(std::floor(-viewer.offset_y / scale_y), size.height);
    uint32_t right = coordinate(std::ceil((available.x - viewer.offset_x) / scale_x), size.width);
    uint32_t bottom = coordinate(std::ceil((available.y - viewer.offset_y) / scale_y), size.height);
    viewer.status = image_status(base, size, level, levels.size(), left, top, right, bottom);
    if (right <= left || bottom <= top) {
        viewer.clear_textures();
        draw_overview(viewer, draw, origin, available, size, scale_x, scale_y);
        return;
    }
    uint32_t first_x = left / tile_size, first_y = top / tile_size;
    uint32_t last_x = (right - 1) / tile_size, last_y = (bottom - 1) / tile_size;
    ViewKey view(level, first_x, first_y, last_x, last_y);
    bool view_changed = !viewer.has_tile_view || view != viewer.tile_view;
    auto now = std::chrono::steady_clock::now();
    if (view_changed || now >= viewer.next_memory_check) {
        try {
            uint64_t resident = 0;
            for (const auto& entry : viewer.textures)
                resident += static_cast<uint64_t>(entry.second.width) * entry.second.height * 4;
            uint64_t free = available_memory();
            uint64_t total = free > UINT64_MAX - resident ? UINT64_MAX : free + resident;
            uint64_t budget = total / 2;
            if (view_changed || budget != viewer.tile_memory_budget) {
                uint64_t seed = (static_cast<uint64_t>(level) << 48) ^
                                (static_cast<uint64_t>(first_x) << 32) ^ first_y ^
                                (static_cast<uint64_t>(last_x) << 16) ^ last_y;
                auto plan = plan_tiles(size.width, size.height, tile_size,
                                       first_x, first_y, last_x, last_y, budget, seed);
                std::set<TileKey> selected;
                for (const auto& tile : plan.tiles)
                    selected.emplace(level, tile.x, tile.y);
                for (auto it = viewer.textures.begin(); it != viewer.textures.end();) {
                    if (!selected.count(it->first)) {
                        glDeleteTextures(1, &it->second.id);
                        it = viewer.textures.erase(it);
                    } else {
                        ++it;
                    }
                }
                for (auto it = viewer.failed_tiles.begin(); it != viewer.failed_tiles.end();) {
                    if (!selected.count(*it))
                        it = viewer.failed_tiles.erase(it);
                    else
                        ++it;
                }
                viewer.tile_plan = std::move(plan);
                viewer.tile_memory_budget = budget;
            }
            if (view_changed)
                viewer.tile_memory_failed = false;
            viewer.tile_view = view;
            viewer.has_tile_view = true;
            viewer.memory_check_failed = false;
            viewer.next_memory_check = now + std::chrono::seconds(2);
        } catch (const std::exception& e) {
            viewer.error = e.what();
            viewer.memory_check_failed = true;
            viewer.next_memory_check = now + std::chrono::seconds(2);
            if (view_changed) {
                viewer.clear_textures();
                viewer.next_memory_check = now + std::chrono::seconds(2);
                draw_overview(viewer, draw, origin, available, size, scale_x, scale_y);
                return;
            }
        }
    }
    int load_budget = 8;
    draw->PushClipRect(origin, end, true);
    for (const auto& position : viewer.tile_plan.tiles) {
        uint32_t tx = position.x, ty = position.y;
        TileKey key(level, tx, ty);
        auto it = viewer.textures.find(key);
        if (it == viewer.textures.end() && !viewer.failed_tiles.count(key) &&
            !viewer.tile_memory_failed && !viewer.memory_check_failed && load_budget > 0) {
            --load_budget;
            uint32_t x = tx * tile_size, y = ty * tile_size;
            uint32_t width = std::min(tile_size, size.width - x);
            uint32_t height = std::min(tile_size, size.height - y);
            try {
                auto pixels = viewer.image->read(level, x, y, width, height);
                Texture texture;
                texture.width = width;
                texture.height = height;
                glGenTextures(1, &texture.id);
                if (!texture.id) {
                    if (glGetError() == GL_OUT_OF_MEMORY)
                        viewer.tile_memory_failed = true;
                    throw std::runtime_error("Could not allocate an OpenGL texture");
                }
                struct TextureGuard {
                    GLuint& id;
                    ~TextureGuard() { if (id) glDeleteTextures(1, &id); }
                } guard{texture.id};
                glBindTexture(GL_TEXTURE_2D, texture.id);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                             GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                GLenum gl_error = glGetError();
                if (gl_error != GL_NO_ERROR) {
                    if (gl_error == GL_OUT_OF_MEMORY)
                        viewer.tile_memory_failed = true;
                    throw std::runtime_error("OpenGL texture upload failed: " + std::to_string(gl_error));
                }
                it = viewer.textures.emplace(key, texture).first;
                texture.id = 0;
            } catch (const std::bad_alloc&) {
                viewer.error = "Not enough memory to load more tiles";
                viewer.tile_memory_failed = true;
                load_budget = 0;
            } catch (const std::exception& e) {
                viewer.error = e.what();
                if (!viewer.tile_memory_failed)
                    viewer.failed_tiles.insert(key);
                load_budget = 0;
            }
        }
        if (it != viewer.textures.end()) {
            float x = static_cast<float>(origin.x + viewer.offset_x + tx * tile_size * scale_x);
            float y = static_cast<float>(origin.y + viewer.offset_y + ty * tile_size * scale_y);
            draw->AddImage((ImTextureID)(intptr_t)it->second.id, ImVec2(x, y),
                           ImVec2(static_cast<float>(x + it->second.width * scale_x),
                                  static_cast<float>(y + it->second.height * scale_y)));
        }
    }
    draw->PopClipRect();
    if (viewer.tile_plan.tiles.size() < viewer.tile_plan.visible ||
        viewer.tile_memory_failed || viewer.memory_check_failed) {
        std::string message = "Showing " + std::to_string(viewer.textures.size()) + " of " +
                              std::to_string(viewer.tile_plan.visible) +
                              " visible tiles (memory limited). Zoom in or use a pyramidal image.";
        draw->AddText(ImVec2(origin.x + 10, origin.y + 10), IM_COL32_WHITE, message.c_str());
    }
    draw_overview(viewer, draw, origin, available, size, scale_x, scale_y);
}

void install_thumbnail(Viewer& viewer, size_t index, const ImageThumbnail& thumbnail) {
    if (thumbnail.has_details && viewer.khufu && index < viewer.khufu->images.size())
        viewer.khufu->images[index] = thumbnail.details;
    if (thumbnail.pixels.empty()) {
        auto& state = viewer.thumbnails[index];
        state.too_large = true;
        state.image_size = thumbnail.image_size;
        state.level_count = thumbnail.level_count;
        return;
    }
    size_t count = 0, oldest = viewer.thumbnails.size();
    for (size_t i = 0; i < viewer.thumbnails.size(); ++i) {
        if (viewer.thumbnails[i].texture.id) {
            ++count;
            if (oldest == viewer.thumbnails.size() ||
                viewer.thumbnails[i].last_used < viewer.thumbnails[oldest].last_used)
                oldest = i;
        }
    }
    if (count >= 128) {
        glDeleteTextures(1, &viewer.thumbnails[oldest].texture.id);
        viewer.thumbnails[oldest].texture = {};
    }
    Texture texture;
    texture.width = thumbnail.width;
    texture.height = thumbnail.height;
    glGenTextures(1, &texture.id);
    if (!texture.id)
        throw std::runtime_error("Cannot allocate thumbnail texture");
    glBindTexture(GL_TEXTURE_2D, texture.id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texture.width, texture.height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, thumbnail.pixels.data());
    GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        glDeleteTextures(1, &texture.id);
        throw std::runtime_error("Cannot upload thumbnail texture: " + std::to_string(error));
    }
    auto& state = viewer.thumbnails[index];
    state.texture = texture;
    state.image_size = thumbnail.image_size;
    state.level_count = thumbnail.level_count;
    state.filename = thumbnail.filename;
    state.bits_per_sample = thumbnail.bits_per_sample;
    state.samples_per_pixel = thumbnail.samples_per_pixel;
}

void finish_thumbnail(Viewer& viewer) {
    if (!viewer.thumbnail_job.valid() ||
        viewer.thumbnail_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const bool current = viewer.job_generation == viewer.thumbnail_generation &&
                         viewer.thumbnail_index < viewer.thumbnails.size();
    try {
        auto thumbnail = viewer.thumbnail_job.get();
        if (current)
            install_thumbnail(viewer, viewer.thumbnail_index, thumbnail);
    } catch (const std::exception& e) {
        if (current)
        {
            viewer.thumbnails[viewer.thumbnail_index].error = e.what();
            std::cerr << "Thumbnail failed: " << e.what() << '\n';
        }
        else
            std::cerr << "Thumbnail from previous catalog: " << e.what() << '\n';
    }
}

void draw_gallery(Viewer& viewer) {
    finish_thumbnail(viewer);
    const size_t count = viewer.khufu ? viewer.khufu->images.size() : viewer.folder_images.size();
    if (!count) {
        ImGui::TextUnformatted(viewer.khufu ? "Khufu server has no images."
                               : viewer.recent_open ? "No recently opened sources."
                               : "Folder has no supported images or subfolders.");
        return;
    }
    constexpr float card_width = 192.0f;
    constexpr float preview_height = 144.0f;
    bool requested = false;
    ImGui::BeginChild("Image gallery", ImVec2(0, 0), ImGuiChildFlags_Borders);
    int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / (card_width + 16)));
    if (ImGui::BeginTable("Gallery items", columns, ImGuiTableFlags_SizingFixedFit)) {
        for (int column = 0; column < columns; ++column)
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, card_width);
        for (size_t i = 0; i < count; ++i) {
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            const KhufuImageInfo *info = viewer.khufu ? &viewer.khufu->images[i] : nullptr;
            const LocalGalleryItem *item = viewer.khufu ? nullptr : &viewer.folder_images[i];
            const bool up = item && i == 0 && viewer.up_card && viewer.folder_active;
            auto& state = viewer.thumbnails[i];
            bool visible = ImGui::IsRectVisible(ImVec2(card_width, preview_height));
            if (visible) {
                state.last_used = ++viewer.thumbnail_clock;
                if (!state.size_checked && item && !item->directory) {
                    state.size_checked = true;
                    std::error_code ec;
                    auto bytes = std::filesystem::file_size(std::filesystem::u8path(item->path), ec);
                    if (!ec)
                        state.file_size = bytes;
                }
                if (!state.texture.id && !state.too_large && state.error.empty() &&
                    (!info || (info->error.empty() && (info->tiled || info->needs_details))) &&
                    (!item || !item->directory) && !viewer.thumbnail_job.valid() && !requested) {
                    try {
                        requested = true;
                        viewer.thumbnail_index = i;
                        viewer.job_generation = viewer.thumbnail_generation;
                        if (info) {
                            KhufuCatalog request{viewer.khufu->base_url, {*info}};
                            viewer.thumbnail_job = std::async(std::launch::async,
                                [request = std::move(request)] {
                                    return read_khufu_thumbnail(request, 0, 192, 144);
                                });
                        } else if (item->plugin) {
                            auto image = viewer.plugins.open(item->path);
                            if (!image)
                                throw std::runtime_error("Plugin no longer accepts this image");
                            install_thumbnail(viewer, i, make_thumbnail(*image, 192, 144));
                        } else {
                            viewer.thumbnail_job = std::async(std::launch::async,
                                [path = item->path] {
                                    auto image = open_local_image(path);
                                    return make_thumbnail(*image, 192, 144);
                                });
                        }
                    } catch (const std::exception& e) {
                        state.error = e.what();
                        std::cerr << "Thumbnail failed: " << e.what() << '\n';
                    }
                }
            }
            ImVec2 start = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("thumbnail", ImVec2(card_width, preview_height));
            bool clicked = ImGui::IsItemClicked();
            ImDrawList *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(start, ImVec2(start.x + card_width, start.y + preview_height),
                                IM_COL32(45, 45, 45, 255));
            if (item && is_http_url(item->path)) {
                ImVec2 c(start.x + card_width / 2, start.y + preview_height / 2);
                ImU32 blue = IM_COL32(90, 170, 240, 255);
                draw->AddCircle(c, 44, blue, 0, 3);
                draw->AddEllipse(c, ImVec2(18, 44), blue, 0, 0, 2);
                draw->AddLine(ImVec2(c.x - 44, c.y), ImVec2(c.x + 44, c.y), blue, 2);
                draw->AddLine(ImVec2(c.x, c.y - 44), ImVec2(c.x, c.y + 44), blue, 2);
                draw->AddLine(ImVec2(c.x - 38, c.y - 22), ImVec2(c.x + 38, c.y - 22), blue, 2);
                draw->AddLine(ImVec2(c.x - 38, c.y + 22), ImVec2(c.x + 38, c.y + 22), blue, 2);
            } else if (item && item->directory) {
                draw->AddRectFilled(ImVec2(start.x + 42, start.y + 38),
                                    ImVec2(start.x + 92, start.y + 60), IM_COL32(232, 179, 78, 255), 5);
                draw->AddRectFilled(ImVec2(start.x + 42, start.y + 51),
                                    ImVec2(start.x + 150, start.y + 112), IM_COL32(255, 202, 97, 255), 6);
                if (up) {
                    ImU32 arrow = IM_COL32(60, 45, 20, 255);
                    draw->AddTriangleFilled(ImVec2(start.x + 96, start.y + 60), ImVec2(start.x + 74, start.y + 84),
                                            ImVec2(start.x + 118, start.y + 84), arrow);
                    draw->AddRectFilled(ImVec2(start.x + 89, start.y + 82), ImVec2(start.x + 103, start.y + 104), arrow);
                }
            } else if (state.texture.id) {
                float x = start.x + (card_width - state.texture.width) / 2;
                float y = start.y + (preview_height - state.texture.height) / 2;
                draw->AddImage((ImTextureID)(intptr_t)state.texture.id, ImVec2(x, y),
                               ImVec2(x + state.texture.width, y + state.texture.height));
            } else {
                const char *label = state.too_large ? "Too large for preview" :
                    (info && (!info->error.empty() || (!info->tiled && !info->needs_details))) || !state.error.empty()
                    ? "Preview unavailable" : "Loading preview...";
                draw->AddText(ImVec2(start.x + 8, start.y + 8), IM_COL32_WHITE, label);
            }
            if (clicked) {
                if (info)
                    viewer.open_khufu(i);
                else if (item->directory || viewer.recent_open)
                    viewer.pending_path = item->path;
                else
                    viewer.open(item->path, true);
            }
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + card_width);
            std::string label = info ? info->id : is_http_url(item->path) ? item->path
                                                                 : std::filesystem::u8path(item->path).filename().u8string();
            if (label.empty())
                label = item->path;
            if (up)
                label = "Up";
            ImGui::TextWrapped("%s", label.c_str());
            if (info) {
                if (!info->levels.empty())
                {
                    ImGui::Text("%u x %u", info->levels[0].width, info->levels[0].height);
                    ImGui::TextUnformatted(format_pixels(info->levels[0]).c_str());
                }
                if (info->needs_details)
                    ImGui::TextUnformatted("Loading info...");
                else if (info->tiled)
                    ImGui::Text("%ux%u tiles", info->tile_width, info->tile_height);
                else
                    ImGui::TextUnformatted("Not tiled");
                if (!info->needs_details)
                {
                    if (info->levels.size() > 1)
                        ImGui::Text("%zu Levels", info->levels.size());
                    else
                        ImGui::TextUnformatted("No levels");
                }
                if (state.bits_per_sample && state.samples_per_pixel)
                    ImGui::Text("%u bits x %u channels", state.bits_per_sample, state.samples_per_pixel);
                if (!info->error.empty())
                    ImGui::TextWrapped("Invalid metadata: %s", info->error.c_str());
            } else if (item->directory) {
                ImGui::TextUnformatted(up ? "Parent folder"
                                       : is_http_url(item->path) ? "Khufu server" : "Folder");
            } else if (state.level_count) {
                ImGui::Text("%u x %u", state.image_size.width, state.image_size.height);
                ImGui::TextUnformatted(format_pixels(state.image_size).c_str());
                if (state.level_count > 1)
                    ImGui::Text("%zu Levels", state.level_count);
                else
                    ImGui::TextUnformatted("No levels");
            }
            if (state.file_size)
                ImGui::TextUnformatted(format_bytes(state.file_size).c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void load_plugins(Viewer& viewer, const std::filesystem::path& directory) {
    for (const auto& error : viewer.plugins.load_directory(directory.u8string())) {
        if (!viewer.error.empty())
            viewer.error += "\n";
        viewer.error += error;
    }
}
}

enum class ToolIcon { ZoomOut, Fit, ZoomIn, Open, Folder, Previous, Next, Recent, Images };

float toolbar_button_width(const char *text) {
    return ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetFontSize() + 4 + ImGui::CalcTextSize(text).x;
}

bool toolbar_button(const char *text, ToolIcon icon) {
    const float size = ImGui::GetFontSize();
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    ImVec2 text_size = ImGui::CalcTextSize(text);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 button(pad.x * 2 + size + 4 + text_size.x, pad.y * 2 + size);
    ImGui::PushID(text);
    bool clicked = ImGui::Button("##tool", button);
    ImGui::PopID();
    ImDrawList *draw = ImGui::GetWindowDrawList();
    ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    ImVec2 a(pos.x + pad.x, pos.y + pad.y), b(a.x + size, a.y + size);
    ImVec2 c((a.x + b.x) / 2, (a.y + b.y) / 2);
    const float t = 1.5f;
    switch (icon) {
    case ToolIcon::ZoomOut:
    case ToolIcon::ZoomIn: {
        ImVec2 lens(c.x - size * 0.1f, c.y - size * 0.1f);
        draw->AddCircle(lens, size * 0.35f, color, 0, t);
        draw->AddLine(ImVec2(lens.x + size * 0.25f, lens.y + size * 0.25f), ImVec2(b.x, b.y), color, t + 0.5f);
        draw->AddLine(ImVec2(lens.x - size * 0.2f, lens.y), ImVec2(lens.x + size * 0.2f, lens.y), color, t);
        if (icon == ToolIcon::ZoomIn)
            draw->AddLine(ImVec2(lens.x, lens.y - size * 0.2f), ImVec2(lens.x, lens.y + size * 0.2f), color, t);
        break;
    }
    case ToolIcon::Fit: {
        float k = size * 0.35f;
        draw->AddLine(ImVec2(a.x, a.y + k), a, color, t);
        draw->AddLine(a, ImVec2(a.x + k, a.y), color, t);
        draw->AddLine(ImVec2(b.x - k, a.y), ImVec2(b.x, a.y), color, t);
        draw->AddLine(ImVec2(b.x, a.y), ImVec2(b.x, a.y + k), color, t);
        draw->AddLine(ImVec2(a.x, b.y - k), ImVec2(a.x, b.y), color, t);
        draw->AddLine(ImVec2(a.x, b.y), ImVec2(a.x + k, b.y), color, t);
        draw->AddLine(ImVec2(b.x - k, b.y), b, color, t);
        draw->AddLine(b, ImVec2(b.x, b.y - k), color, t);
        break;
    }
    case ToolIcon::Open:
        draw->AddRect(ImVec2(a.x + size * 0.15f, a.y), ImVec2(b.x - size * 0.15f, b.y), color, 1.0f, 0, t);
        draw->AddLine(ImVec2(a.x + size * 0.3f, a.y + size * 0.4f), ImVec2(b.x - size * 0.3f, a.y + size * 0.4f), color);
        draw->AddLine(ImVec2(a.x + size * 0.3f, a.y + size * 0.65f), ImVec2(b.x - size * 0.3f, a.y + size * 0.65f), color);
        break;
    case ToolIcon::Folder:
        draw->AddRectFilled(ImVec2(a.x, a.y + size * 0.15f), ImVec2(a.x + size * 0.45f, a.y + size * 0.4f), color);
        draw->AddRectFilled(ImVec2(a.x, a.y + size * 0.3f), ImVec2(b.x, b.y - size * 0.1f), color);
        break;
    case ToolIcon::Previous:
        draw->AddTriangleFilled(ImVec2(a.x, c.y), ImVec2(b.x, a.y), ImVec2(b.x, b.y), color);
        break;
    case ToolIcon::Next:
        draw->AddTriangleFilled(ImVec2(b.x, c.y), ImVec2(a.x, a.y), ImVec2(a.x, b.y), color);
        break;
    case ToolIcon::Recent:
        draw->AddCircle(c, size * 0.5f, color, 0, t);
        draw->AddLine(c, ImVec2(c.x, c.y - size * 0.33f), color, t);
        draw->AddLine(c, ImVec2(c.x + size * 0.25f, c.y), color, t);
        break;
    case ToolIcon::Images:
        for (int i = 0; i < 4; ++i) {
            ImVec2 p(a.x + (i % 2) * size * 0.55f, a.y + (i / 2) * size * 0.55f);
            draw->AddRectFilled(p, ImVec2(p.x + size * 0.45f, p.y + size * 0.45f), color);
        }
        break;
    }
    draw->AddText(ImVec2(b.x + 4, pos.y + pad.y), color, text);
    return clicked;
}

void toolbar_separator() {
    ImGui::SameLine();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float height = ImGui::GetFrameHeight();
    ImGui::Dummy(ImVec2(9, height));
    ImGui::GetWindowDrawList()->AddLine(ImVec2(pos.x + 4, pos.y + 2), ImVec2(pos.x + 4, pos.y + height - 2),
                                        ImGui::GetColorU32(ImGuiCol_Separator));
    ImGui::SameLine();
}

int main(int argc, char **argv) {
    if (!g_setenv("MAGICK_DISK_LIMIT", "0", TRUE)) {
        std::cerr << "Cannot disable ImageMagick's disk cache\n";
        return 1;
    }
#ifdef VLIV_MACOS_BUNDLE
    uint32_t executable_size = 0;
    _NSGetExecutablePath(nullptr, &executable_size);
    std::vector<char> executable(executable_size);
    if (_NSGetExecutablePath(executable.data(), &executable_size) != 0) {
        std::cerr << "Cannot locate the executable\n";
        return 1;
    }
    std::error_code path_error;
    auto binary_path = std::filesystem::canonical(executable.data(), path_error);
    if (path_error) {
        std::cerr << "Cannot resolve the executable path: " << path_error.message() << '\n';
        return 1;
    }
    auto contents = binary_path.parent_path().parent_path();
    if (setenv("VIPSHOME", contents.string().c_str(), 1) != 0) {
        std::cerr << "Cannot set the bundled libvips module path\n";
        return 1;
    }
    if (std::filesystem::is_directory(contents / "lib" / "magick-coders") &&
        setenv("MAGICK_CODER_MODULE_PATH", (contents / "lib" / "magick-coders").string().c_str(), 1) != 0) {
        std::cerr << "Cannot set the bundled ImageMagick coder path\n";
        return 1;
    }
    if (std::filesystem::is_directory(contents / "etc" / "ImageMagick-7") &&
        setenv("MAGICK_CONFIGURE_PATH", (contents / "etc" / "ImageMagick-7").string().c_str(), 1) != 0) {
        std::cerr << "Cannot set the bundled ImageMagick configuration path\n";
        return 1;
    }
#endif
    if (VIPS_INIT(argv[0])) {
        std::cerr << "libvips initialization failed: " << vips_error_buffer() << '\n';
        return 1;
    }
    vips_cache_set_max_mem(64 * 1024 * 1024);
    glfwSetErrorCallback(glfw_error);
    if (!glfwInit()) {
        vips_shutdown();
        return 1;
    }
    std::optional<WindowGeometry> saved_window;
    std::string window_settings_error;
    bool restore_position = false;
    try {
        saved_window = load_window_settings();
        if (saved_window) {
            auto areas = window_work_areas();
            if (areas.empty()) {
                std::cerr << "Cannot determine monitor work areas; using the default window position\n";
            } else {
                *saved_window = visible_window_geometry(*saved_window, areas);
                restore_position = true;
            }
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        }
    } catch (const std::exception& e) {
        window_settings_error = std::string("Window settings: ") + e.what();
        std::cerr << window_settings_error << '\n';
    }
    GLFWwindow *window = glfwCreateWindow(saved_window ? saved_window->width : 1200,
                                          saved_window ? saved_window->height : 800,
                                          "vliv portable", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        vips_shutdown();
        return 1;
    }
    if (saved_window) {
        if (restore_position)
            glfwSetWindowPos(window, saved_window->x, saved_window->y);
        glfwShowWindow(window);
    }
    WindowGeometry window_geometry;
    update_window_geometry(window, window_geometry);
    if (saved_window && saved_window->maximized) {
        glfwMaximizeWindow(window);
        window_geometry.maximized = true;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL2_Init();
    {
        Viewer viewer;
        viewer.error = window_settings_error;
        glfwSetWindowUserPointer(window, &viewer);
        glfwSetDropCallback(window, drop_callback);
        try {
            viewer.load_overview_settings();
        } catch (const std::exception& e) {
            if (!viewer.error.empty())
                viewer.error += '\n';
            viewer.error += std::string("Overview settings: ") + e.what();
        }
        try {
            viewer.load_recent();
            load_plugins(viewer, std::filesystem::current_path() / "plugins");
            std::string plugin_errors = viewer.error;
            if (argc > 1) {
                viewer.open(argv[1]);
                if (!plugin_errors.empty()) {
                    if (!viewer.error.empty())
                        plugin_errors += "\n" + viewer.error;
                    viewer.error = plugin_errors;
                }
            } else {
                viewer.show_recent();
            }
        } catch (const std::exception& e) {
            viewer.error = e.what();
        }
        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            update_window_geometry(window, window_geometry);
            if (!viewer.pending_path.empty()) {
                viewer.open(viewer.pending_path);
                viewer.pending_path.clear();
            }
            ImGui_ImplOpenGL2_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ImGuiViewport *viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            ImGui::Begin("Viewer", nullptr, ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            if (toolbar_button("Open File", ToolIcon::Open))
                browse_file(viewer, window, false);
            ImGui::SameLine();
            if (toolbar_button("Open Folder", ToolIcon::Folder))
                browse_file(viewer, window, true);
            ImGui::SameLine();
            ImGui::BeginDisabled(viewer.navigation_recent.empty() || viewer.recent_index == 0);
            if (toolbar_button("Previous", ToolIcon::Previous))
                viewer.open(viewer.navigation_recent[viewer.recent_index - 1], false, true);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(viewer.navigation_recent.empty() || viewer.recent_index + 1 >= viewer.navigation_recent.size());
            if (toolbar_button("Next", ToolIcon::Next))
                viewer.open(viewer.navigation_recent[viewer.recent_index + 1], false, true);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (toolbar_button("Recent", ToolIcon::Recent)) {
                if (viewer.recent_open && viewer.image)
                    viewer.gallery_open = false;
                else
                    viewer.show_recent();
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(viewer.recent.empty());
            if (ImGui::Button("Clear Recent"))
                viewer.clear_recent();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##path", viewer.path, sizeof(viewer.path),
                                 ImGuiInputTextFlags_EnterReturnsTrue))
                viewer.open(viewer.path);
            ImGui::Dummy(ImVec2(0, 0));
            const bool can_zoom = viewer.image && !viewer.gallery_open;
            ImGui::BeginDisabled(!can_zoom);
            if (toolbar_button("Zoom In", ToolIcon::ZoomIn))
                viewer.zoom_request = 1.5;
            ImGui::SameLine();
            if (toolbar_button("Fit", ToolIcon::Fit))
                viewer.fit = true;
            ImGui::SameLine();
            if (toolbar_button("Max", ToolIcon::ZoomIn))
                viewer.max_zoom_request = true;
            ImGui::SameLine();
            if (toolbar_button("Zoom Out", ToolIcon::ZoomOut))
                viewer.zoom_request = 1 / 1.5;
            ImGui::EndDisabled();
            if ((viewer.khufu || viewer.folder_active) && !viewer.gallery_open) {
                ImGui::SameLine();
                if (toolbar_button("Images", ToolIcon::Images))
                    viewer.gallery_open = true;
            }
            if (!viewer.error.empty()) {
                ImGui::TextWrapped("Error: %s", viewer.error.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Dismiss"))
                    viewer.error.clear();
            }
            if (viewer.gallery_open) {
                if (viewer.overview_interaction != OverviewOutside)
                    viewer.save_overview_settings();
                viewer.overview_interaction = OverviewOutside;
                draw_gallery(viewer);
            } else {
                draw_view(viewer);
                ImGui::TextUnformatted(viewer.status.c_str());
            }
            ImGui::End();
            ImGui::Render();
            int width, height;
            glfwGetFramebufferSize(window, &width, &height);
            glViewport(0, 0, width, height);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(window);
        }
        viewer.save_overview_settings();
        try {
            save_window_settings(window_geometry);
        } catch (const std::exception& e) {
            std::cerr << "Window settings: " << e.what() << '\n';
        }
    }
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    vips_shutdown();
    return 0;
}
