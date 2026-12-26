# iPlug2 plugins with a web page drawn by glint instead of a WebView, on macOS,
# Windows and Linux. Include after find_package(iPlug2) and glint's add_subdirectory():
#
#   glint_iplug2_use()                      # before iplug_add_plugin(... UI WEBVIEW)
#   iplug_add_plugin(Name ... UI WEBVIEW)
#   glint_iplug2_finish(Name WEB_DIR)       # after it; WEB_DIR has index.html
#
# Set GLINT_OBJC_PREFIX before add_subdirectory(): Objective-C classes are global
# to the host's process. On Linux also CMAKE_POSITION_INDEPENDENT_CODE ON, and
# build with clang, as Skia is.

set(GLINT_IPLUG2_DIR "${CMAKE_CURRENT_LIST_DIR}")

add_library(glint_page STATIC "${GLINT_IPLUG2_DIR}/glint_page.cpp" "${GLINT_IPLUG2_DIR}/glint_page.hpp"
  "${GLINT_IPLUG2_DIR}/glint_page_platform.hpp")
target_compile_features(glint_page PRIVATE cxx_std_20)   # a plugin may be on 17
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
  target_sources(glint_page PRIVATE "${GLINT_IPLUG2_DIR}/glint_page_linux.cpp")
  target_link_libraries(glint_page PRIVATE glint::js glint::host_linux)
endif()

# iPlug2::WebView carries its sources; ours takes the place of the platform's.
function(glint_iplug2_use)
  # What iPlug2's WebView.cmake makes, which stands back when this target exists,
  # without the WebView: WebKit, WebView2 (a download) or WebKitGTK.
  include("${IPLUG2_CMAKE_DIR}/IPlug.cmake")
  set(_dir "${IPLUG2_DIR}/IPlug/Extras/WebView")
  if(APPLE)
    set(_sources "${_dir}/IPlugWebViewEditorDelegate.mm" "${GLINT_IPLUG2_DIR}/glint_iwebview_mac.mm")
    set_property(SOURCE "${GLINT_IPLUG2_DIR}/glint_iwebview_mac.mm" PROPERTY COMPILE_FLAGS "-fobjc-arc")
    set(_defines IPLUG_WEBVIEW_REQUIRES_10_15)
  elseif(WIN32)
    set(_sources "${_dir}/IPlugWebViewEditorDelegate.cpp" "${GLINT_IPLUG2_DIR}/glint_iwebview_win32.cpp")
  else()
    set(_sources "${_dir}/IPlugWebViewEditorDelegate.cpp" "${GLINT_IPLUG2_DIR}/glint_iwebview_linux.cpp")
  endif()
  # Imported: seen in this directory and below only
  add_library(iPlug2::WebView INTERFACE IMPORTED)
  target_sources(iPlug2::WebView INTERFACE ${_sources})
  target_include_directories(iPlug2::WebView INTERFACE "${_dir}" "${IPLUG2_DIR}/Dependencies/Extras/nlohmann")
  target_compile_definitions(iPlug2::WebView INTERFACE WEBVIEW_EDITOR_DELEGATE NO_IGRAPHICS ${_defines})
  target_link_libraries(iPlug2::WebView INTERFACE iPlug2::IPlug glint_page ${CMAKE_DL_LIBS})
endfunction()

function(glint_iplug2_finish name web_dir)
  foreach(_format app clap vst3 au)
    if(TARGET ${name}-${_format})
      target_compile_definitions(${name}-${_format} PRIVATE GLINT_PAGE_DATA="${name}")
    endif()
  endforeach()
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
  elseif(NOT WIN32)
    # As on macOS: only the entry points, which are marked in the sources
    foreach(_format app clap vst3)
      if(TARGET ${name}-${_format})
        target_link_options(${name}-${_format} PRIVATE -Wl,--exclude-libs,ALL -Wl,--gc-sections)
      endif()
    endforeach()
  else()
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
