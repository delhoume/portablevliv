#include "image.hpp"
#include "overview.hpp"

#include <vips/vips.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

static void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

int main(int argc, char **argv) {
    if ((argc != 3 && argc != 4) || VIPS_INIT(argv[0]))
        return 1;
    int result = 0;
    try {
        std::filesystem::path dir = std::filesystem::u8path(argv[2]);
        auto file = dir / "vliv-test-pyramid.tif";
        VipsImage *black = nullptr;
        require(vips_black(&black, 1024, 1024, "bands", 3, nullptr) == 0,
                "Could not create fixture");
        int saved = vips_tiffsave(black, file.string().c_str(), "tile", TRUE,
                                  "pyramid", TRUE, "subifd", TRUE,
                                  "tile_width", 256, "tile_height", 256, nullptr);
        g_object_unref(black);
        require(saved == 0, "Could not save pyramid fixture");
        auto image = open_vips_image(file.string());
        require(image->levels().size() > 1, "Sub-IFD pyramid not detected");
        require(image->levels()[0].width == 1024, "Wrong base dimensions");
        auto pixels = image->read(0, 1000, 1000, 24, 24);
        require(pixels.size() == 24 * 24 * 4 && pixels[0] == 0 && pixels[3] == 255,
                "Wrong TIFF pixels");
        require(image->read(1, 0, 0, 1, 1)[3] == 255, "Cannot read reduced level");
        bool rejected = false;
        try { image->read(0, 1023, 0, 2, 1); } catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Out-of-bounds region accepted");
        image.reset();
        std::filesystem::remove(file);

        auto dzdir = dir / "vliv-test-deepzoom";
        require(std::filesystem::create_directory(dzdir), "Deep Zoom fixture directory already exists");
        struct Cleanup {
            std::filesystem::path path;
            ~Cleanup() { std::error_code ec; std::filesystem::remove_all(path, ec); }
        } cleanup{dzdir};
        std::vector<uint8_t> rgb(513 * 257 * 3);
        for (size_t y = 0; y < 257; ++y) {
            for (size_t x = 0; x < 513; ++x) {
                size_t pos = (y * 513 + x) * 3;
                rgb[pos] = static_cast<uint8_t>(x % 251);
                rgb[pos + 1] = static_cast<uint8_t>(y % 251);
                rgb[pos + 2] = 37;
            }
        }
        VipsImage *dzraw = vips_image_new_from_memory(rgb.data(), rgb.size(), 513, 257, 3,
                                                       VIPS_FORMAT_UCHAR);
        require(dzraw != nullptr, "Could not create Deep Zoom fixture");
        VipsImage *dzsrgb = nullptr;
        require(vips_copy(dzraw, &dzsrgb, "interpretation", VIPS_INTERPRETATION_sRGB, nullptr) == 0,
                "Could not label Deep Zoom fixture");
        g_object_unref(dzraw);
        std::string dzbase = (dzdir / "image").string();
        int dzsaved = vips_dzsave(dzsrgb, dzbase.c_str(), "tile_size", 256,
                                  "overlap", 1, "suffix", ".png", nullptr);
        g_object_unref(dzsrgb);
        require(dzsaved == 0, "Could not save Deep Zoom fixture");
        auto dzi = dzdir / "image.dzi";
        require(is_deepzoom_path(dzi.string()), "Deep Zoom extension not recognized");
        image = open_deepzoom_image(dzi.string());
        require(image->levels()[0].width == 513 && image->levels()[0].height == 257,
                "Wrong Deep Zoom dimensions");
        pixels = image->read(0, 255, 255, 4, 2);
        if (argc == 4) {
            auto remote = open_deepzoom_image(argv[3]);
            require(remote->read(0, 255, 255, 4, 2) == pixels, "HTTP Deep Zoom tiles differ");
        }
        for (size_t row = 0; row < 2; ++row) {
            for (size_t col = 0; col < 4; ++col) {
                size_t pos = (row * 4 + col) * 4;
                require(pixels[pos] == (255 + col) % 251 &&
                        pixels[pos + 1] == (255 + row) % 251 &&
                        pixels[pos + 2] == 37 && pixels[pos + 3] == 255,
                        "Incorrect Deep Zoom tile overlap");
            }
        }
        require(image->read(1, 0, 0, 1, 1).size() == 4, "Cannot read Deep Zoom reduced level");
        std::ifstream descriptor(dzi, std::ios::binary);
        std::string xml((std::istreambuf_iterator<char>(descriptor)), std::istreambuf_iterator<char>());
        auto root = xml.find("<Image");
        require(root != std::string::npos, "Deep Zoom descriptor has no Image element");
        xml.insert(root + 6, " Url=\"image_files/\"");
        { std::ofstream out(dzi, std::ios::binary | std::ios::trunc); out << xml; require(out.good(), "Cannot update descriptor"); }
        auto relative = open_deepzoom_image(dzi.string());
        require(relative->read(0, 255, 255, 4, 2) == pixels, "Relative Deep Zoom tile path failed");
        if (argc == 4) {
            auto remote = open_deepzoom_image(argv[3]);
            require(remote->read(0, 255, 255, 4, 2) == pixels, "Relative HTTP tile URL failed");
        }
        std::filesystem::remove(dzdir / "image_files" / "10" / "0_0.png");
        rejected = false;
        try { image->read(0, 0, 0, 1, 1); } catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Missing Deep Zoom tile accepted");
        image.reset();

        file = dir / "vliv-test-rgba.png";
        const unsigned char rgba[] = {12, 34, 56, 78, 100, 120, 140, 255};
        VipsImage *raw = vips_image_new_from_memory(rgba, sizeof(rgba), 2, 1, 4,
                                                     VIPS_FORMAT_UCHAR);
        require(raw != nullptr, "Could not create RGBA fixture");
        VipsImage *srgb = nullptr;
        require(vips_copy(raw, &srgb, "interpretation", VIPS_INTERPRETATION_sRGB, nullptr) == 0,
                "Could not label RGBA fixture");
        g_object_unref(raw);
        saved = vips_pngsave(srgb, file.string().c_str(), nullptr);
        g_object_unref(srgb);
        require(saved == 0, "Could not save RGBA fixture");
        image = open_vips_image(file.string());
        pixels = image->read(0, 0, 0, 2, 1);
        require(pixels == std::vector<uint8_t>(rgba, rgba + sizeof(rgba)),
                "RGBA pixels changed while decoding");
        image.reset();
        std::filesystem::remove(file);

        file = dir / "vliv-test-ifd-pyramid.tif";
        require(vips_black(&black, 1024, 1024, "bands", 3, nullptr) == 0,
                "Could not create fixture");
        saved = vips_tiffsave(black, file.string().c_str(), "tile", TRUE,
                              "pyramid", TRUE, "tile_width", 256,
                              "tile_height", 256, nullptr);
        g_object_unref(black);
        require(saved == 0, "Could not save IFD pyramid fixture");
        image = open_vips_image(file.string());
        require(image->levels().size() > 1, "Top-level IFD pyramid not detected");
        require(image->read(1, 0, 0, 1, 1)[3] == 255, "Cannot read IFD pyramid level");
        image.reset();
        std::filesystem::remove(file);

        auto plugin_image = dir / "vliv-test.fixture";
        { std::ofstream out(plugin_image); require(out.good(), "Cannot create plugin fixture"); }
        auto plugin_dir = dir / "vliv-plugin-scan-test";
        require(std::filesystem::create_directory(plugin_dir), "Plugin fixture directory already exists");
        struct PluginCleanup {
            std::filesystem::path path;
            ~PluginCleanup() { std::error_code ec; std::filesystem::remove_all(path, ec); }
        } plugin_cleanup{plugin_dir};
        auto plugin_path = std::filesystem::u8path(argv[1]);
        std::filesystem::copy_file(plugin_path, plugin_dir / plugin_path.filename());
        { std::ofstream out(plugin_dir / ("._" + plugin_path.filename().u8string()));
          out << "AppleDouble metadata"; require(out.good(), "Cannot create metadata fixture"); }
        auto bad_plugin = plugin_dir / ("broken" + plugin_path.extension().u8string());
        { std::ofstream out(bad_plugin); out << "invalid plugin";
          require(out.good(), "Cannot create invalid plugin fixture"); }
        {
            Plugins scanned;
            auto errors = scanned.load_directory(plugin_dir.u8string());
            require(errors.size() == 1 && errors[0].find("broken") != std::string::npos,
                    "Plugin scan did not ignore metadata or report invalid plugin");
            auto scanned_image = scanned.open(plugin_image.u8string());
            require(scanned_image && scanned_image->levels().size() == 2,
                    "Valid test plugin was not loaded");
        }
        {
            Plugins plugins;
            plugins.load(argv[1]);
            image = plugins.open(plugin_image.string());
            require(image && image->levels().size() == 2, "Plugin image not opened");
            require(!plugins.open("other.png"), "Plugin accepted wrong extension");

            auto gallery_dir = dir / "vliv-directory-gallery-test";
            require(std::filesystem::create_directory(gallery_dir), "Gallery fixture directory already exists");
            struct GalleryCleanup {
                std::filesystem::path path;
                ~GalleryCleanup() { std::error_code ec; std::filesystem::remove_all(path, ec); }
            } gallery_cleanup{gallery_dir};
            require(std::filesystem::create_directory(gallery_dir / "nested"), "Cannot create gallery subfolder");
            VipsImage *gallery_raw = nullptr;
            require(vips_black(&gallery_raw, 16, 8, "bands", 3, nullptr) == 0,
                    "Cannot create gallery fixture");
            int png_saved = vips_pngsave(gallery_raw, (gallery_dir / "image.png").string().c_str(), nullptr);
            int tif_saved = vips_tiffsave(gallery_raw, (gallery_dir / "image.tif").string().c_str(), nullptr);
            g_object_unref(gallery_raw);
            require(png_saved == 0 && tif_saved == 0, "Cannot save gallery fixtures");
            { std::ofstream out(gallery_dir / "._image.png"); out << "AppleDouble metadata";
              require(out.good(), "Cannot create gallery metadata fixture"); }
            std::filesystem::copy_file(gallery_dir / "image.png", gallery_dir / "nested" / "hidden.png");
            std::filesystem::copy_file(dzi, gallery_dir / "image.dzi");
            for (const char *name : {"notes.txt", "fake.dzi", "fake.avi", "fake.tif",
                                     "fake.png", "plugin.fixture"}) {
                std::ofstream out(gallery_dir / name);
                require(out.good(), "Cannot create gallery fixture");
            }
            {
                const char avi_header[] = {'R', 'I', 'F', 'F', 4, 0, 0, 0, 'A', 'V', 'I', ' '};
                std::ofstream out(gallery_dir / "movie.avi", std::ios::binary);
                out.write(avi_header, sizeof(avi_header));
                require(out.good(), "Cannot create AVI header fixture");
            }
            auto entries = scan_image_directory(gallery_dir.string(), plugins);
            require(entries.size() == 6 && entries.front().directory &&
                    std::filesystem::path(entries.front().path).filename() == "nested",
                    "Gallery did not filter files or put folders first");
            bool found_tiff = false, found_plugin = false;
            for (const auto& entry : entries) {
                auto name = std::filesystem::path(entry.path).filename().string();
                require(name != "notes.txt" && name != "._image.png" && name != "hidden.png" &&
                        name != "fake.dzi" && name != "fake.avi" &&
                        name != "fake.tif" && name != "fake.png",
                        "Gallery included unsupported or recursive content");
                if (name == "image.tif") {
                    found_tiff = true;
                    auto tiff = open_local_image(entry.path);
                    auto preview = make_thumbnail(*tiff, 20, 20);
                    require(preview.image_size.width == 16 && preview.image_size.height == 8 &&
                            preview.width == 20 && preview.height == 10 && preview.pixels[3] == 255,
                            "Cannot create a local TIFF thumbnail");
                }
                if (name == "plugin.fixture")
                    found_plugin = entry.plugin;
            }
            require(found_tiff && found_plugin, "Gallery missed TIFF or plugin-supported image");
        }
        pixels = image->read(0, 1, 1, 1, 1);
        require(pixels[0] == 12 && pixels[1] == 34 && pixels[2] == 56 && pixels[3] == 255,
                "Plugin image did not outlive its registry");
        pixels = image->read(0, 3, 3, 1, 1);
        require(pixels[3] == 255, "Could not read the far edge of the plugin image");
        image.reset();
        std::filesystem::remove(plugin_image);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        result = 1;
    }
    vips_shutdown();
    return result;
}
