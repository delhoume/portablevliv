cmake_minimum_required(VERSION 3.20)
project(vliv_portable VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(VIPS REQUIRED IMPORTED_TARGET vips)
if(NOT VIPS_LDFLAGS)
  message(FATAL_ERROR
    "pkg-config found vips but returned no linker flags. Check its output with "
    "'pkg-config --cflags --libs vips' and fix any missing dependencies. "
    "After correcting PKG_CONFIG_PATH, rerun CMake with "
    "'-U __pkg_config_checked_VIPS' to refresh its cached result.")
endif()
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
if(NOT FFMPEG_LDFLAGS)
  message(FATAL_ERROR "pkg-config could not resolve the FFmpeg development libraries")
endif()
pkg_check_modules(DEEPZOOM REQUIRED IMPORTED_TARGET libxml-2.0 libcurl>=7.62.0)
find_package(glfw3 3.3 REQUIRED)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

include(FetchContent)
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG f5befd2d29e66809cd1110a152e375a7f1981f06
  GIT_SHALLOW FALSE)
FetchContent_Declare(nfd
  GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
  GIT_TAG cf47e2a62ba2186d3ed9cc9fb54f6a0506970710
  GIT_SHALLOW FALSE)
FetchContent_Declare(nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG 65ee68451d8eb2b5f3a30b410476ab83deb3289b
  GIT_SHALLOW FALSE)
if(APPLE)
  enable_language(OBJC)
endif()
FetchContent_MakeAvailable(imgui)
FetchContent_MakeAvailable(nfd)
FetchContent_MakeAvailable(nlohmann_json)

add_library(vliv_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl2.cpp)
target_include_directories(vliv_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(vliv_imgui PUBLIC glfw OpenGL::GL)

add_library(vliv_image STATIC src/image.cpp src/avi.cpp src/deepzoom.cpp src/http.cpp src/khufu.cpp src/plugins.cpp src/tile_budget.cpp src/viewer_status.cpp src/overview.cpp src/directory_gallery.cpp)
target_include_directories(vliv_image PUBLIC src)
target_link_libraries(vliv_image PUBLIC PkgConfig::VIPS PkgConfig::FFMPEG PkgConfig::DEEPZOOM ${CMAKE_DL_LIBS}
  PRIVATE nlohmann_json::nlohmann_json)

add_executable(vliv-portable src/main.cpp)
target_link_libraries(vliv-portable PRIVATE vliv_image vliv_imgui nfd Threads::Threads)

if(APPLE)
  set(VLIV_MACOS_BUNDLE_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}" CACHE PATH
      "Directory for the macOS application bundle (use a native macOS filesystem)")
  set_source_files_properties(assets/vliv.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(vliv-macos MACOSX_BUNDLE EXCLUDE_FROM_ALL src/main.cpp assets/vliv.icns)
  target_link_libraries(vliv-macos PRIVATE vliv_image vliv_imgui nfd Threads::Threads)
  target_compile_definitions(vliv-macos PRIVATE VLIV_MACOS_BUNDLE=1)
  set_target_properties(vliv-macos PROPERTIES
    OUTPUT_NAME vliv-portable
    RUNTIME_OUTPUT_DIRECTORY "${VLIV_MACOS_BUNDLE_OUTPUT_DIR}"
    MACOSX_BUNDLE_BUNDLE_NAME "Vliv"
    MACOSX_BUNDLE_ICON_FILE "vliv.icns"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.vliv.viewer")
  pkg_get_variable(VIPS_LIBRARY_DIR vips libdir)
  if(NOT VIPS_LIBRARY_DIR)
    message(FATAL_ERROR "Cannot determine the libvips library directory for macOS packaging")
  endif()
  string(REGEX MATCH "^[0-9]+\\.[0-9]+" VIPS_MODULE_VERSION "${VIPS_VERSION}")
  if(NOT VIPS_MODULE_VERSION)
    message(FATAL_ERROR "Cannot determine the libvips module version")
  endif()
  pkg_get_variable(MAGICK_LIBRARY_DIR MagickCore libdir)
  pkg_get_variable(MAGICK_PREFIX MagickCore prefix)
  configure_file(src/bundle-macos.cmake.in
                 "${CMAKE_CURRENT_BINARY_DIR}/bundle-macos.cmake" @ONLY)
  add_custom_target(vliv-macos-bundle
    COMMAND ${CMAKE_COMMAND}
      "-DAPP=$<TARGET_BUNDLE_DIR:vliv-macos>"
      -P "${CMAKE_CURRENT_BINARY_DIR}/bundle-macos.cmake"
    DEPENDS vliv-macos
    VERBATIM)
endif()

include(CTest)
if(BUILD_TESTING)
  add_library(vliv_test_plugin MODULE src/test_plugin.c)
  set_target_properties(vliv_test_plugin PROPERTIES PREFIX "")
  add_executable(vliv_window_geometry_test src/window_geometry_test.cpp)
  add_test(NAME portable-window-geometry COMMAND vliv_window_geometry_test)
  add_executable(vliv_recent_history_test src/recent_history_test.cpp)
  add_test(NAME portable-recent-history COMMAND vliv_recent_history_test)
  add_executable(vliv_overview_test src/overview_test.cpp)
  target_link_libraries(vliv_overview_test PRIVATE vliv_image)
  add_test(NAME portable-overview COMMAND vliv_overview_test)
  add_executable(vliv_tile_test src/tile_budget_test.cpp)
  target_link_libraries(vliv_tile_test PRIVATE vliv_image)
  add_test(NAME portable-tile-budget COMMAND vliv_tile_test)
  add_executable(vliv_image_test src/image_test.cpp)
  target_link_libraries(vliv_image_test PRIVATE vliv_image)
  add_dependencies(vliv_image_test vliv_test_plugin)
  add_test(NAME portable-image
    COMMAND vliv_image_test $<TARGET_FILE:vliv_test_plugin> ${CMAKE_BINARY_DIR})
  add_executable(vliv_format_test src/format_test.cpp)
  target_link_libraries(vliv_format_test PRIVATE vliv_image)
  add_test(NAME portable-formats COMMAND vliv_format_test ${CMAKE_BINARY_DIR})
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_executable(vliv_khufu_test src/khufu_test.cpp)
    target_link_libraries(vliv_khufu_test PRIVATE vliv_image)
    add_test(NAME khufu-image COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/src/khufu_test_server.py $<TARGET_FILE:vliv_khufu_test>)
  else()
    message(WARNING "Python 3 not found; Khufu mock server tests will not run")
  endif()
  find_program(FFMPEG_EXECUTABLE ffmpeg)
  if(FFMPEG_EXECUTABLE)
    add_executable(vliv_avi_test src/avi_test.cpp)
    target_link_libraries(vliv_avi_test PRIVATE vliv_image)
    add_test(NAME avi-fixture COMMAND ${FFMPEG_EXECUTABLE} -y -v error
      -f lavfi -i testsrc2=size=32x16:rate=1 -frames:v 101 -c:v ffv1
      ${CMAKE_BINARY_DIR}/vliv-test.avi)
    set_tests_properties(avi-fixture PROPERTIES FIXTURES_SETUP avi)
    add_test(NAME avi-image COMMAND vliv_avi_test ${CMAKE_BINARY_DIR}/vliv-test.avi)
    set_tests_properties(avi-image PROPERTIES FIXTURES_REQUIRED avi)
    add_test(NAME avi-cleanup COMMAND ${CMAKE_COMMAND} -E rm -f ${CMAKE_BINARY_DIR}/vliv-test.avi)
    set_tests_properties(avi-cleanup PROPERTIES FIXTURES_CLEANUP avi)
  else()
    message(WARNING "ffmpeg executable not found; AVI fixture tests will not run")
  endif()
endif()
