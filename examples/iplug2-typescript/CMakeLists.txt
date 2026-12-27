cmake_minimum_required(VERSION 3.24)
project(GlintExample VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)   # glint goes into the plugins' libraries
if(APPLE)
  enable_language(OBJC OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 20)
  set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
endif()

# Who draws the page: glint, or iPlug2's own WebView to compare
set(EXAMPLE_UI GLINT CACHE STRING "GLINT, or WEBVIEW (macOS, Linux)")
set_property(CACHE EXAMPLE_UI PROPERTY STRINGS GLINT WEBVIEW)
if(WIN32 AND EXAMPLE_UI STREQUAL WEBVIEW)
  message(FATAL_ERROR "EXAMPLE_UI=WEBVIEW: this example only does it on macOS and Linux")
endif()

set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/iPlug2" CACHE PATH "iPlug2 with its VST3 and CLAP SDKs (setup.sh)")
if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
  message(FATAL_ERROR "iPlug2 is not in ${IPLUG2_DIR}: run setup.sh")
endif()
set(IPLUG_DEPLOY_PLUGINS OFF CACHE BOOL "Install the plugins that are built")
include("${IPLUG2_DIR}/iPlug2.cmake")
find_package(iPlug2 REQUIRED)


### The page: ui/ bundled into three files ###

find_program(NPM NAMES npm.cmd npm REQUIRED)
if(WIN32)
  set(NPM cmd /c "${NPM}")
endif()
set(UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ui")
set(WEB_DIR "${CMAKE_CURRENT_BINARY_DIR}/resources/web")   # iPlug2 looks for "resources/web"
set(WEB_FILES "${WEB_DIR}/index.html" "${WEB_DIR}/index.css" "${WEB_DIR}/index.js")
file(GLOB UI_SOURCES CONFIGURE_DEPENDS "${UI_DIR}/*.*" "${UI_DIR}/src/*.ts")
add_custom_command(OUTPUT ${WEB_FILES}
  COMMAND ${NPM} ci --no-audit --no-fund
  COMMAND ${NPM} run build -- "${WEB_DIR}"
  WORKING_DIRECTORY "${UI_DIR}" DEPENDS ${UI_SOURCES} COMMENT "Bundling the page" VERBATIM)
add_custom_target(ExampleWeb DEPENDS ${WEB_FILES})


### glint ###

if(EXAMPLE_UI STREQUAL GLINT)
  set(GLINT_WITH_JS ON CACHE BOOL "")
  set(GLINT_ENABLE_INSPECTOR OFF CACHE BOOL "")
  set(GLINT_OBJC_PREFIX "GlintExample_1_0_0_" CACHE STRING "")
  # glint's folder must be called "glint": its headers are included as "glint/..."
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." glint EXCLUDE_FROM_ALL)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../../adapters/iplug2/glint_iplug2.cmake")
  glint_iplug2_use()
endif()


### The plugin ###

iplug_add_plugin(GlintExample
  SOURCES GlintExample.cpp GlintExample.h config.h resources/resource.h
  WEB_RESOURCES ${WEB_FILES}
  FORMATS APP VST3 CLAP AU
  UI WEBVIEW
)
foreach(_format app vst3 clap au)
  if(TARGET GlintExample-${_format})
    add_dependencies(GlintExample-${_format} ExampleWeb)
  endif()
endforeach()

if(EXAMPLE_UI STREQUAL GLINT)
  glint_iplug2_finish(GlintExample "${WEB_DIR}")

  # The page in a window that stays hidden, without a host
  enable_testing()
  add_executable(page_test test/page_test.cpp)
  add_dependencies(page_test ExampleWeb)
  target_link_libraries(page_test PRIVATE glint_page)
  set_target_properties(page_test PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  if(APPLE)
    set_source_files_properties(test/page_test.cpp PROPERTIES COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
    target_link_libraries(page_test PRIVATE "-framework Cocoa")
  elseif(WIN32)
    target_link_libraries(page_test PRIVATE ole32 oleaut32)
  else()
    target_link_libraries(page_test PRIVATE X11)   # it needs a display: xvfb-run
  endif()
  add_test(NAME page COMMAND page_test "${WEB_DIR}/index.html")
endif()
