# glint_bench — headless reflow benchmark and layout-snapshot gate.
#
# Standalone project; it pulls glint in the same way the demo does:
#
#   cmake -S third_party/glint/bench -B build/bench -G "Visual Studio 17 2022" -A x64
#   cmake --build build/bench --config Release --target glint_bench
#   build/bench/Release/glint_bench.exe --list
#
# Benchmark Release only: glint compiles RelWithDebInfo with /Od.

cmake_minimum_required(VERSION 3.25)
project(glint_bench LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(GLINT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(GLINT_REPO_ROOT "${GLINT_DIR}/../.." ABSOLUTE)
if(NOT DEFINED GLINT_DEPS_DIR OR
   NOT EXISTS "${GLINT_DEPS_DIR}/src/skia/include/core/SkCanvas.h")
  set(GLINT_DEPS_DIR "${GLINT_REPO_ROOT}/third_party/skia" CACHE PATH
    "Skia dependency root." FORCE)
endif()

add_subdirectory("${GLINT_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/glint")

# Match Skia's static runtime: /MTd for Debug, /MT otherwise.
if(WIN32)
  foreach(_t glint_core glint_host glint_host_win32 glint_host_win32_support)
    if(TARGET ${_t})
      set_property(TARGET ${_t} PROPERTY INTERFACE_MSVC_RUNTIME_LIBRARY
        "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
  endforeach()
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(glint_bench glint_bench.cpp glint_snapshot.hpp)
set_property(TARGET glint_bench PROPERTY
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# Counters must be on in every TU that compiles glint headers (ODR), so set
# them on the core interface rather than just this target.
target_compile_definitions(glint_core INTERFACE GLINT_PERF_COUNTERS)
target_include_directories(glint_bench PRIVATE "${CMAKE_CURRENT_LIST_DIR}")

if(WIN32)
  target_link_libraries(glint_bench PRIVATE glint::host_win32)
elseif(APPLE)
  target_link_libraries(glint_bench PRIVATE glint::host_mac)
else()
  target_link_libraries(glint_bench PRIVATE glint::host_linux)
endif()

# glint_html_test — tree/layout checks for glint::html (exit 1 on failure).
if(TARGET glint::html)
  add_executable(glint_html_test glint_html_test.cpp glint_snapshot.hpp)
  set_property(TARGET glint_html_test PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_include_directories(glint_html_test PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
  if(WIN32)
    target_link_libraries(glint_html_test PRIVATE glint::html glint::host_win32)
  elseif(APPLE)
    target_link_libraries(glint_html_test PRIVATE glint::html glint::host_mac)
  else()
    target_link_libraries(glint_html_test PRIVATE glint::html glint::host_linux)
  endif()
endif()

# glint_partial_test - partial repaints against full ones.
if(APPLE AND TARGET glint::html)
  add_executable(glint_partial_test glint_partial_test.cpp)
  target_link_libraries(glint_partial_test PRIVATE glint::html glint::host_mac)
  add_executable(glint_shot glint_shot.cpp)
  target_link_libraries(glint_shot PRIVATE glint::html glint::host_mac)
  if(TARGET glint::js)
    target_link_libraries(glint_shot PRIVATE glint::js)
    target_compile_definitions(glint_shot PRIVATE GLINT_SHOT_JS)
    # glint_view_test - the macOS view: keys, focus, appearance, tooltips.
    add_executable(glint_view_test glint_view_test.mm)
    target_link_libraries(glint_view_test PRIVATE glint::js glint::host_mac)
    set_source_files_properties(glint_view_test.mm PROPERTIES LANGUAGE CXX COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
  endif()
endif()

# glint_shot on Windows: a page drawn to a file, to compare with macOS and browsers.
if(WIN32 AND TARGET glint::html)
  add_executable(glint_shot glint_shot.cpp)
  set_property(TARGET glint_shot PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_libraries(glint_shot PRIVATE glint::html glint::host_win32)
endif()

# glint_css_test - layout and styles of web pages.
if(TARGET glint::html)
  add_executable(glint_css_test glint_css_test.cpp)
  set_property(TARGET glint_css_test PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  if(WIN32)
    target_link_libraries(glint_css_test PRIVATE glint::html glint::host_win32)
  elseif(APPLE)
    target_link_libraries(glint_css_test PRIVATE glint::html glint::host_mac)
  else()
    target_link_libraries(glint_css_test PRIVATE glint::html glint::host_linux)
  endif()
endif()

# glint_ax_test - what a screen reader gets of a page.
if(TARGET glint::html)
  add_executable(glint_ax_test glint_ax_test.cpp)
  set_property(TARGET glint_ax_test PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  if(WIN32)
    target_link_libraries(glint_ax_test PRIVATE glint::html glint::host_win32)
  elseif(APPLE)
    target_link_libraries(glint_ax_test PRIVATE glint::html glint::host_mac)
  else()
    target_link_libraries(glint_ax_test PRIVATE glint::html glint::host_linux)
  endif()
endif()

# glint_js_test - checks for glint::js (configure with -DGLINT_WITH_JS=ON).
if(TARGET glint::js)
  add_executable(glint_js_test ../glint_js/glint_js_test.cpp)
  set_property(TARGET glint_js_test PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  if(WIN32)
    target_link_libraries(glint_js_test PRIVATE glint::js glint::host_win32)
    add_executable(glint_view_win32_test glint_view_win32_test.cpp)
    set_property(TARGET glint_view_win32_test PROPERTY
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_libraries(glint_view_win32_test PRIVATE glint::js glint::host_win32)
  elseif(APPLE)
    target_link_libraries(glint_js_test PRIVATE glint::js glint::host_mac)
  else()
    target_link_libraries(glint_js_test PRIVATE glint::js glint::host_linux)
    add_executable(glint_view_linux_test glint_view_linux_test.cpp)   # xvfb-run it
    target_link_libraries(glint_view_linux_test PRIVATE glint::js glint::host_linux)
  endif()

  # The plugin adapter's page, without iPlug2
  include("${CMAKE_CURRENT_SOURCE_DIR}/../adapters/iplug2/glint_iplug2.cmake")
  add_executable(glint_page_test ../adapters/iplug2/glint_page_test.cpp)
  set_property(TARGET glint_page_test PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_libraries(glint_page_test PRIVATE glint_page)
  if(APPLE)
    set_source_files_properties(../adapters/iplug2/glint_page_test.cpp PROPERTIES LANGUAGE CXX COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
    target_link_libraries(glint_page_test PRIVATE "-framework Cocoa")
  elseif(NOT WIN32)
    target_link_libraries(glint_page_test PRIVATE X11)
  endif()

  if(APPLE)
    add_executable(glint_js_demo ../glint_js/demo/main.mm)
    target_link_libraries(glint_js_demo PRIVATE glint::js glint::host_mac)
    add_executable(webview_demo ../glint_js/demo/webview_main.mm)
    target_link_libraries(webview_demo PRIVATE "-framework Cocoa" "-framework WebKit")
    set_source_files_properties(../glint_js/demo/main.mm ../glint_js/demo/webview_main.mm
      PROPERTIES LANGUAGE CXX COMPILE_FLAGS "-x objective-c++ -fobjc-arc")

    # The same page in a DAW: -DCLAP_INCLUDE_DIR=<clap>/include
    if(CLAP_INCLUDE_DIR)
      set(_page "${GLINT_DIR}/glint_js/demo/index.html" "${GLINT_DIR}/glint_js/demo/page.js"
        "${GLINT_DIR}/glint_js/demo/wave.html" "${GLINT_DIR}/glint_js/demo/wave.js")
      add_library(glint_ui_test MODULE ../glint_js/demo/clap/plugin.mm ${_page})
      target_include_directories(glint_ui_test PRIVATE "${CLAP_INCLUDE_DIR}")
      target_link_libraries(glint_ui_test PRIVATE glint::js glint::host_mac "-framework WebKit")
      set_target_properties(glint_ui_test PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION clap OUTPUT_NAME GlintUITest
        CXX_VISIBILITY_PRESET hidden MACOSX_BUNDLE_GUI_IDENTIFIER org.glint.uitest)
      set_source_files_properties(${_page} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/page)
      add_custom_command(TARGET glint_ui_test POST_BUILD
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:glint_ui_test>")
      add_executable(uitest_host ../glint_js/demo/clap/host.mm)
      target_include_directories(uitest_host PRIVATE "${CLAP_INCLUDE_DIR}")
      target_link_libraries(uitest_host PRIVATE "-framework Cocoa" "-framework CoreImage" "-framework IOSurface")
      set_source_files_properties(../glint_js/demo/clap/plugin.mm ../glint_js/demo/clap/host.mm
        PROPERTIES LANGUAGE CXX COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
    endif()
  endif()
endif()
