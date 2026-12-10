# Dependency Map

The `vliv_portable` CMake project declares 12 external library dependencies, plus two optional tools used by tests. System-library versions are generally not pinned in CMake.

## Dependencies

<!-- mermaid-checked: no \n, no em-dash/en-dash, no {} in labels, subgraphs are id["label"], arrows are -->|"label"|, all subgraphs closed by end, ids unique -->
```mermaid
flowchart LR
    App["vliv-portable"]
    ImageTarget["vliv_image"]
    UiTarget["vliv_imgui"]

    App --> ImageTarget
    App --> UiTarget

    subgraph Media["Image and media"]
        Vips["libvips version unspecified"]
        Avformat["FFmpeg libavformat version unspecified"]
        Avcodec["FFmpeg libavcodec version unspecified"]
        Avutil["FFmpeg libavutil version unspecified"]
        Swscale["FFmpeg libswscale version unspecified"]
    end
    subgraph Network["Network and XML"]
        Curl["libcurl 7.62.0 or newer"]
        Xml["libxml2 version unspecified"]
    end
    subgraph Graphics["UI and graphics"]
        Imgui["Dear ImGui commit f5befd2"]
        Glfw["GLFW 3.3 or newer"]
        OpenGL["OpenGL version unspecified"]
        Nfd["Native File Dialog Extended commit cf47e2a"]
    end
    subgraph Data["Data utilities"]
        Json["nlohmann json commit 65ee684"]
    end

    ImageTarget --> Vips
    ImageTarget --> Avformat
    ImageTarget --> Avcodec
    ImageTarget --> Avutil
    ImageTarget --> Swscale
    ImageTarget --> Curl
    ImageTarget --> Xml
    ImageTarget --> Json
    UiTarget --> Imgui
    UiTarget --> Glfw
    UiTarget --> OpenGL
    App --> Nfd
```

### Dependency Summary

| Category | Count | Key Libraries | Notes |
|---|---:|---|---|
| Image and media | 5 | libvips; FFmpeg libavformat, libavcodec, libavutil, libswscale | Required via pkg-config; versions are not constrained in CMake. |
| Network and XML | 2 | libcurl, libxml2 | libcurl has a minimum version of 7.62.0; libxml2 is unconstrained. |
| UI and graphics | 4 | Dear ImGui, GLFW, OpenGL, Native File Dialog Extended | GLFW minimum is 3.3; ImGui and Native File Dialog Extended are pinned to Git commits. |
| Data utilities | 1 | nlohmann json | Pinned to a Git commit through FetchContent. |

### Version & Compatibility Risks

Most system dependencies have no version constraints, so compatibility depends on the environment's installed packages. The CMake configuration requires libcurl 7.62.0 or newer and GLFW 3.3 or newer. Dear ImGui, Native File Dialog Extended, and nlohmann json are pinned to commit hashes rather than release versions, which makes the selected revisions reproducible but less transparent to audit for upgrades.

### Notable Observations

- FFmpeg is consumed as four separate libraries; the optional AVI test also uses the `ffmpeg` executable to generate a fixture.
- Three FetchContent dependencies are pinned to specific commits.
- The project links `${CMAKE_DL_LIBS}` for dynamic loading; this is supplied by the platform and is not counted as an external package.

## Test Dependencies

| Framework or tool | Version | Notes |
|---|---|---|
| Python 3 interpreter | Unspecified | Optional; enables the Khufu mock-server test when found. |
| FFmpeg executable | Unspecified | Optional; enables AVI fixture generation and related tests when found. |

Total test-scope dependencies: 2

No dedicated C++ test framework is declared; tests are standalone executables registered with CTest. Python and the FFmpeg executable are optional test tools rather than required library dependencies.
