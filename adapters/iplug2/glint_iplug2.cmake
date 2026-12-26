# iPlug2 plugins with a web page drawn by glint instead of a WebView, on macOS
# and Windows. Include after find_package(iPlug2) and glint's add_subdirectory():
#
#   glint_iplug2_use()                      # before iplug_add_plugin(... UI WEBVIEW)
#   iplug_add_plugin(Name ... UI WEBVIEW)
#   glint_iplug2_finish(Name WEB_DIR)       # after it; WEB_DIR has index.html
#
# Set GLINT_OBJC_PREFIX before add_subdirectory(): Objective-C classes are global
# to the host's process.

set(GLINT_IPLUG2_DIR "${CMAKE_CURRENT_LIST_DIR}")

add_library(glint_page STATIC "${GLINT_IPLUG2_DIR}/glint_page.cpp" "${GLINT_IPLUG2_DIR}/glint_page.hpp"
  "${GLINT_IPLUG2_DIR}/glint_page_platform.hpp")
target_compile_features(glint_page PUBLIC cxx_std_20)
target_include_directories(glint_page PUBLIC "${GLINT_IPLUG2_DIR}")
set_target_properties(glint_page PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(APPLE)
  target_sources(glint_page PRIVATE "${GLINT_IPLUG2_DIR}/glint_page_mac.mm")
  set_source_files_properties("${GLINT_IPLUG2_DIR}/glint_page_mac.mm" PROPERTIES
    LANGUAGE CXX COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
  target_link_libraries(glint_page PRIVATE glint::js glint::host_mac)
elseif(WIN32)
  target_sources(glint_page PRIVATE "${GLINT_IPLUG2_DIR}/glint_page_win32.cpp")
  target_link_libraries(glint_page PRIVATE glint::js glint::host_win32)
else()
  message(FATAL_ERROR "glint has no embedded view on this platform yet: use iPlug2's WebView")
endif()

# iPlug2::WebView carries its sources; ours takes the place of the platform's.
function(glint_iplug2_use)
  include("${IPLUG2_CMAKE_DIR}/WebView.cmake")
  if(APPLE)
    set(_source "${GLINT_IPLUG2_DIR}/glint_iwebview_mac.mm")
    set_property(SOURCE "${_source}" PROPERTY COMPILE_FLAGS "-fobjc-arc")
  else()
    set(_source "${GLINT_IPLUG2_DIR}/glint_iwebview_win32.cpp")
  endif()
  get_target_property(_sources iPlug2::WebView INTERFACE_SOURCES)
  list(FILTER _sources EXCLUDE REGEX "/IPlugWebView_(mac\\.mm|win\\.cpp)$")
  get_target_property(_libs iPlug2::WebView INTERFACE_LINK_LIBRARIES)
  list(FILTER _libs EXCLUDE REGEX "WebKit|WebView2Loader")
  set_target_properties(iPlug2::WebView PROPERTIES
    INTERFACE_SOURCES "${_sources};${_source}" INTERFACE_LINK_LIBRARIES "${_libs};glint_page")
endfunction()

function(glint_iplug2_finish name web_dir)
  if(APPLE)
    # Only the entry points are visible: Skia's C++ symbols would otherwise be
    # shared with another plugin's Skia in the same process.
    set(_clap _clap_entry)
    set(_vst3 _GetPluginFactory _bundleEntry _bundleExit)
    set(_au _${name}_Entry _${name}_Factory)
    foreach(_format app clap vst3 au)
      if(TARGET ${name}-${_format})
        foreach(_symbol IN LISTS _${_format})
          target_link_options(${name}-${_format} PRIVATE "-Wl,-exported_symbol,${_symbol}")
        endforeach()
        target_link_options(${name}-${_format} PRIVATE -Wl,-dead_strip)
      endif()
    endforeach()
  elseif(WIN32)
    # iPlug2 copies web resources on macOS and Linux; see findPage() in
    # glint_iwebview_win32.cpp for these places.
    foreach(_format app clap vst3)
      if(TARGET ${name}-${_format})
        set(_dest "$<TARGET_FILE:${name}-${_format}>.resources/web")
        if(_format STREQUAL vst3)
          set(_dest "$<TARGET_FILE_DIR:${name}-vst3>/../Resources/web")
        endif()
        add_custom_command(TARGET ${name}-${_format} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy_directory "${web_dir}" "${_dest}" VERBATIM)
      endif()
    endforeach()
  endif()
endfunction()
