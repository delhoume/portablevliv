#include "image.hpp"

#include <vips/vips.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
std::string extension(const std::string& path) {
    auto ext = std::filesystem::u8path(path).extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext;
}

bool is_avi_file(const std::string& path) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot read file: " + path);
    std::array<char, 12> header{};
    file.read(header.data(), header.size());
    if (file.bad())
        throw std::runtime_error("Cannot read file: " + path);
    return file.gcount() == static_cast<std::streamsize>(header.size()) &&
           std::equal(header.begin(), header.begin() + 4, "RIFF") &&
           std::equal(header.begin() + 8, header.end(), "AVI ");
}

bool is_deepzoom_file(const std::string& path) {
    try {
        open_deepzoom_image(path);
        return true;
    } catch (const std::runtime_error& error) {
        std::cerr << "Skipping invalid Deep Zoom file " << path << ": " << error.what() << '\n';
        return false;
    }
}
}

std::unique_ptr<Image> open_local_image(const std::string& path) {
    if (is_deepzoom_path(path))
        return open_deepzoom_image(path);
    if (extension(path) == ".avi")
        return open_avi_image(path);
    return open_vips_image(path);
}

std::vector<LocalGalleryItem> scan_image_directory(const std::string& path, const Plugins& plugins) {
    std::vector<LocalGalleryItem> result;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::u8path(path))) {
        if (entry.path().filename().u8string().rfind("._", 0) == 0)
            continue;
        auto filename = entry.path().u8string();
        if (entry.is_directory()) {
            result.push_back({filename, false, true});
        } else if (!entry.is_regular_file()) {
            continue;
        } else if (plugins.accepts(filename)) {
            result.push_back({filename, true, false});
        } else {
            bool supported = false;
            if (is_deepzoom_path(filename))
                supported = is_deepzoom_file(filename);
            else if (extension(filename) == ".avi")
                supported = is_avi_file(filename);
            else if (vips_foreign_find_load(filename.c_str()))
                supported = true;
            else
                vips_error_clear();
            if (supported)
                result.push_back({filename, false, false});
        }
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        if (a.directory != b.directory)
            return a.directory;
        return a.path < b.path;
    });
    return result;
}
