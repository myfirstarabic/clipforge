cmake_minimum_required(VERSION 3.21)
project(ClipForge VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CLIPFORGE_BUILD_TESTS "Build and register the engine tests" ON)
option(CLIPFORGE_BUILD_CLI   "Build the clipforge_cli command line tool" ON)
option(CLIPFORGE_BUILD_APP   "Build the Qt 6 application when a Qt 6.5+ kit is found" ON)

enable_testing()

# ---------------------------------------------------------------------------
# Engine: pure C++17, standard library only. No Qt, no FFmpeg, no Android SDK,
# no platform API. Every rule of the project lives here and is covered by the
# test executables in tests/.
# ---------------------------------------------------------------------------
add_library(clipforge_engine STATIC
  src/timeline/timeline.cpp
  src/timeline/export_plan.cpp
  src/subtitles/cue.cpp
  src/subtitles/srt.cpp
  src/subtitles/ass.cpp
  src/subtitles/subtitles.cpp
  src/project/json.cpp
  src/project/cfs.cpp
)
target_include_directories(clipforge_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(clipforge_engine PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4>
  $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>)

# ---------------------------------------------------------------------------
# Tests: built and run on the desktop toolchain, without Qt. Each executable
# prints how many checks it ran and returns non-zero on the first failure.
# ---------------------------------------------------------------------------
if(CLIPFORGE_BUILD_TESTS AND NOT ANDROID)
  foreach(name core timeline subtitles project undo)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE clipforge_engine)
    target_compile_options(test_${name} PRIVATE
      $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
      $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME ${name} COMMAND test_${name})
  endforeach()
endif()

# ---------------------------------------------------------------------------
# Command line tool: drives the engine without any UI.
# ---------------------------------------------------------------------------
if(CLIPFORGE_BUILD_CLI AND NOT ANDROID)
  add_executable(clipforge_cli tools/clipforge_cli.cpp)
  target_link_libraries(clipforge_cli PRIVATE clipforge_engine)
endif()

# ---------------------------------------------------------------------------
# Media and export layer (stage 2). FFmpeg and libass are found through
# pkg-config; without them the engine, the tests and the CLI still build, and
# only the export tool is skipped.
#
# FFmpeg must stay LGPL: the encoder is chosen at run time from the LGPL-safe
# H.264 encoders the installed FFmpeg provides (libopenh264). libx264 is GPL and
# is only reachable when CLIPFORGE_ALLOW_GPL_ENCODERS is switched on, which makes
# the resulting binary GPL.
# ---------------------------------------------------------------------------
option(CLIPFORGE_WITH_MEDIA "Build the FFmpeg/libass media and export layer when available" ON)
option(CLIPFORGE_ALLOW_GPL_ENCODERS "Allow GPL-only encoders such as libx264 (makes the binary GPL)" OFF)

if(CLIPFORGE_WITH_MEDIA AND ANDROID AND CLIPFORGE_ANDROID_DEPS)
  # Android: the media stack is cross-compiled by tools/android/build-deps.sh
  # (openh264, freetype, fribidi, libass and FFmpeg, all static) into one prefix.
  set(_deps "${CLIPFORGE_ANDROID_DEPS}")
  add_library(clipforge_media STATIC
    src/media/media.cpp
    src/render/subtitle_renderer.cpp
    src/render/export.cpp
    src/render/timeline_export.cpp)
  # The Android FFmpeg is built with --enable-mediacodec, so the export asks for
  # the platform encoder first and falls back to openh264 when a device refuses.
  target_compile_definitions(clipforge_media PRIVATE CLIPFORGE_HAVE_MEDIACODEC=1)
  target_include_directories(clipforge_media PUBLIC ${_deps}/include)
  target_link_libraries(clipforge_media PUBLIC clipforge_engine
    ${_deps}/lib/libass.a
    ${_deps}/lib/libharfbuzz.a
    ${_deps}/lib/libfreetype.a
    ${_deps}/lib/libfribidi.a
    ${_deps}/lib/libavformat.so
    ${_deps}/lib/libavcodec.so
    ${_deps}/lib/libswscale.so
    ${_deps}/lib/libswresample.so
    ${_deps}/lib/libavutil.so
    ${_deps}/lib/libopenh264.a
    log)
  add_executable(clipforge_export tools/clipforge_export.cpp)
  target_link_libraries(clipforge_export PRIVATE clipforge_media)
elseif(CLIPFORGE_WITH_MEDIA AND WIN32 AND CLIPFORGE_WINDOWS_DEPS)
  # Windows: FFmpeg comes from an LGPL shared build (BtbN) and libass from vcpkg;
  # both are pointed at explicitly so the build never guesses.
  set(_ff "${CLIPFORGE_WINDOWS_DEPS}")
  set(_ass "${CLIPFORGE_WINDOWS_LIBASS}")
  find_library(CLIPFORGE_LIBASS_LIBRARY NAMES ass libass
               PATHS "${_ass}/lib" "${_ass}/lib/manual-link" NO_DEFAULT_PATH)
  if(NOT CLIPFORGE_LIBASS_LIBRARY)
    message(FATAL_ERROR "libass was not found under ${_ass}/lib (looked for ass.lib/libass.lib). "
                        "Point CLIPFORGE_WINDOWS_LIBASS at the vcpkg installed prefix.")
  endif()
  message(STATUS "libass: ${CLIPFORGE_LIBASS_LIBRARY}")
  add_library(clipforge_media STATIC
    src/media/media.cpp
    src/render/subtitle_renderer.cpp
    src/render/export.cpp
    src/render/timeline_export.cpp)
  target_include_directories(clipforge_media PUBLIC ${_ff}/include ${_ass}/include)
  target_link_libraries(clipforge_media PUBLIC clipforge_engine
    ${_ff}/lib/avformat.lib
    ${_ff}/lib/avcodec.lib
    ${_ff}/lib/swscale.lib
    ${_ff}/lib/swresample.lib
    ${_ff}/lib/avutil.lib
    ${CLIPFORGE_LIBASS_LIBRARY})
  add_executable(clipforge_export tools/clipforge_export.cpp)
  target_link_libraries(clipforge_export PRIVATE clipforge_media)
elseif(CLIPFORGE_WITH_MEDIA AND NOT ANDROID)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET
      libavformat>=59 libavcodec>=59 libavutil>=57 libswscale>=6 libswresample>=4)
    pkg_check_modules(ASS QUIET IMPORTED_TARGET libass>=0.17)
  endif()
  if(FFMPEG_FOUND AND ASS_FOUND)
    add_library(clipforge_media STATIC
      src/media/media.cpp
      src/render/subtitle_renderer.cpp
      src/render/export.cpp
      src/render/timeline_export.cpp)
    target_link_libraries(clipforge_media PUBLIC clipforge_engine PkgConfig::FFMPEG PkgConfig::ASS)
    if(CLIPFORGE_ALLOW_GPL_ENCODERS)
      target_compile_definitions(clipforge_media PRIVATE CLIPFORGE_ALLOW_GPL_ENCODERS=1)
      message(WARNING "CLIPFORGE_ALLOW_GPL_ENCODERS=ON: libx264 makes this build GPL")
    endif()
    add_executable(clipforge_export tools/clipforge_export.cpp)
    target_link_libraries(clipforge_export PRIVATE clipforge_media)
  else()
    message(STATUS "FFmpeg >= 5.1 or libass not found: the media and export layer is skipped")
  endif()
endif()

# ---------------------------------------------------------------------------
# Qt 6 shell (desktop and Android). Built only when a Qt 6.5+ kit is found.
# No editing logic lives here: every call below goes into the engine.
# ---------------------------------------------------------------------------
if(CLIPFORGE_BUILD_APP)
  find_package(Qt6 6.5 QUIET COMPONENTS Quick QuickControls2 Multimedia)
  if(Qt6_FOUND)
    qt_standard_project_setup()
    qt_add_executable(ClipForge src/ui/main.cpp src/ui/controller.hpp)
    qt_add_qml_module(ClipForge
      URI ClipForge
      VERSION 1.0
      QML_FILES
        src/ui/Main.qml
        src/ui/TimelineView.qml
      RESOURCES
        assets/fonts/DejaVuSans.ttf
        assets/fonts/NotoSansArabic-Regular.ttf)
    target_link_libraries(ClipForge PRIVATE
      Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia clipforge_engine)
    if(TARGET clipforge_media)
      target_link_libraries(ClipForge PRIVATE clipforge_media)
      target_compile_definitions(ClipForge PRIVATE CLIPFORGE_WITH_EXPORT=1)
      if(ANDROID AND CLIPFORGE_ANDROID_DEPS)
        # FFmpeg is a shared library on Android; it has to travel inside the APK.
        set_target_properties(ClipForge PROPERTIES QT_ANDROID_EXTRA_LIBS
          "${_deps}/lib/libavformat.so;${_deps}/lib/libavcodec.so;${_deps}/lib/libavutil.so;${_deps}/lib/libswscale.so;${_deps}/lib/libswresample.so")
      endif()
    endif()
    target_compile_options(ClipForge PRIVATE
      $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    set_target_properties(ClipForge PROPERTIES
      WIN32_EXECUTABLE ON
      MACOSX_BUNDLE OFF
      QT_ANDROID_PACKAGE_NAME com.clipforge.studio
      QT_ANDROID_VERSION_NAME "0.3.0"
      QT_ANDROID_VERSION_CODE 3
      QT_ANDROID_TARGET_SDK_VERSION 34
      QT_ANDROID_MIN_SDK_VERSION 23)
  else()
    message(STATUS "Qt 6.5+ not found: the engine, the tests and the CLI are built, the app is skipped.")
  endif()
endif()
