# vliv-portable

`vliv-portable` is a desktop image viewer for large and tiled images. It supports image formats recognized by libvips, AVI files, local or remote Deep Zoom Image (`.dzi`) sources, and tiled images exposed by a Khufu-compatible HTTP(S) server.

## Requirements

- CMake 3.20 or newer and a C/C++17 compiler
- `pkg-config`
- Development packages discoverable by CMake/pkg-config: libvips, FFmpeg (`libavformat`, `libavcodec`, `libavutil`, and `libswscale`), libxml2, libcurl 7.62.0 or newer, GLFW 3.3 or newer, and OpenGL
- Network access during the initial configure so CMake FetchContent can retrieve Dear ImGui, Native File Dialog Extended, and nlohmann json
- Optional for tests: Python 3 and the `ffmpeg` executable

## Build

From the repository root:

```sh
cmake -S . -B build
cmake --build build --target vliv-portable
```

If libvips is installed with Homebrew but CMake reports `No package 'vips' found`, check that CMake is not using another installation of `pkg-config`, such as Miniconda's. On macOS, the following configuration uses Homebrew's `pkg-config`, adds paths for keg-only dependencies, and refreshes cached package checks:

```sh
export PKG_CONFIG_PATH="$(brew --prefix libarchive)/lib/pkgconfig:$(brew --prefix libxml2)/lib/pkgconfig:$(brew --prefix curl)/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
cmake -S . -B build -U '__pkg_config_checked_*' \
  -DPKG_CONFIG_EXECUTABLE="$(brew --prefix pkgconf)/bin/pkg-config"
```

If CMake then reports a missing SDK path under `PkgConfig::VIPS`, Homebrew's `libffi.pc` may reference an SDK that is no longer installed. Add `-DPKG_CONFIG_ARGN="--define-variable=homebrew_sdkroot=$(xcrun --show-sdk-path)"` to the configuration command above; keep `-U '__pkg_config_checked_*'` to refresh the cached paths.

On macOS, build the application bundle with:

```sh
cmake --build build --target vliv-macos-bundle
```

By default, the bundle is generated in the build directory. If that directory is on a non-native filesystem, macOS signing can fail on `._` metadata files. Configure a bundle output directory on a native macOS filesystem and rebuild instead:

```sh
cmake -S . -B build -DVLIV_MACOS_BUNDLE_OUTPUT_DIR="$HOME/vliv-bundles"
cmake --build build --target vliv-macos-bundle
```

The signed bundle will be at `~/vliv-bundles/vliv-portable.app`. Choose another output directory if you already have a bundle there. For dependency details, see the [dependency map](.github/modernize/assessment/engines/facts/dependency-map.md).
The bundle icon's editable artwork is in [`assets/vliv-icon.svg`](assets/vliv-icon.svg).

## Use

Launch the viewer with no argument to open an empty window, or pass an image path or supported URL to open it immediately:

```sh
./build/vliv-portable
./build/vliv-portable /path/to/image.tif
./build/vliv-portable /path/to/image.dzi
./build/vliv-portable https://example.test/path/to/image.dzi
./build/vliv-portable https://example.test/khufu
```

You can also enter a path or URL in the window and press Enter, click **Open** to choose a local file, or drag and drop a file onto the window. Use **Fit** to fit the image to the viewing area. Scroll over the image to zoom (the fitted size is the zoom-out limit) and drag with the left mouse button to pan; dragging keeps the image within the viewing area.

The window's size and position are restored on the next launch.

Use **Max** to reach the zoom-in limit. Pyramidal images are limited to their full-resolution level (one image pixel per screen coordinate), unless fitting the image requires more magnification. Single-level images retain the 64× limit.

For pyramidal images, drag the highlighted visible area in the translucent overview to move around the image, drag the overview background to reposition it, or drag its outer border to resize it. The overview's position and size are saved for the next launch.

Use **Recent** to browse recently opened sources, with the most recently opened first, or **Clear Recent** to remove the saved recent list.

Enter or drag a folder path, or click **Folder**, to browse its supported images and subfolders as a gallery. Unsupported files are omitted; a recognized image that cannot be decoded shows an error. Click an image to open it or a folder to browse it; **Up** opens the parent folder and **Images** returns to the gallery. TIFF previews use the existing libvips TIFF reader and pyramid levels.

The URL form for a Khufu server should be its base URL (or its `/info` endpoint). The catalog opens as a gallery with image dimensions, tile dimensions, and level counts. Click a thumbnail to open an image, and use **Images** to return to the gallery. Previews use the pyramid level whose longest side is closest to 512 pixels.

## Plugins

At startup, the application looks for compatible plugin libraries in a `plugins/` directory relative to its current working directory. The plugin ABI is defined in [`src/plugin.h`](src/plugin.h).

## Tests

Configure and build the test targets, then run CTest:

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The Khufu mock-server test is added when Python 3 is available. The AVI fixture and related tests are added when the `ffmpeg` executable is available.
