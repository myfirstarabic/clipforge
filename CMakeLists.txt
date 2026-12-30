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
    # RESOURCE_PREFIX /qt/qml is not decoration. Without it the module lands at
    # :/ClipForge/qmldir, which is not on the engine's import path, and
    # loadFromModule("ClipForge", "Main") answers "Module 'ClipForge' contains no
    # type named 'Main'" on every platform - the APK's own qmldir said
    # "prefer :/ClipForge/". controller.hpp already reads the fonts from
    # :/qt/qml/ClipForge/assets/fonts, so this is also the path the rest of the code
    # was written against.
    qt_add_qml_module(ClipForge
      URI ClipForge
      VERSION 1.0
      RESOURCE_PREFIX /qt/qml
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

      # Renders the interface offscreen and writes PNGs, so the layout can be looked
      # at where there is no screen. Desktop only: it needs a Qt that can run.
      if(NOT ANDROID)
        # controller.hpp is listed as a source so AUTOMOC runs on it: the class has
        # Q_OBJECT, and a target that only includes the header gets no vtable.
        add_executable(ui_snapshot tools/ui_snapshot.cpp src/ui/controller.hpp)
        target_include_directories(ui_snapshot PRIVATE src/ui)
        target_link_libraries(ui_snapshot PRIVATE
          Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia clipforge_engine clipforge_media)
        target_compile_options(ui_snapshot PRIVATE
          $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        target_compile_definitions(ui_snapshot PRIVATE
          CLIPFORGE_QML_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/ui")
      endif()
      if(ANDROID AND CLIPFORGE_ANDROID_DEPS)
        # FFmpeg is a shared library on Android; it has to travel inside the APK.
        set_target_properties(ClipForge PROPERTIES QT_ANDROID_EXTRA_LIBS
          "${_deps}/lib/libavformat.so;${_deps}/lib/libavcodec.so;${_deps}/lib/libavutil.so;${_deps}/lib/libswscale.so;${_deps}/lib/libswresample.so")
      endif()
    endif()
    target_compile_options(ClipForge PRIVATE
      $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    # Android: an export has to keep running when the user leaves the app, which
    # means a foreground service declared in the APK's manifest. The manifest is
    # built from Qt's own template rather than from a copy in this repository,
    # because the template carries the placeholders androiddeployqt fills in and a
    # stale copy would ship an app that cannot start. The service declaration and
    # its permissions are injected into that template here, and the build fails if
    # the template cannot be found or does not have the shape this expects: an APK
    # without the service would look fine and lose the export in the background.
    set(_android_package_dir "")
    # TARGET clipforge_media, not CLIPFORGE_WITH_EXPORT: that name is a compile
    # definition handed to the compiler, not a CMake variable, and testing it here
    # quietly skipped this whole block on the first attempt.
    if(ANDROID AND TARGET clipforge_media)
      get_filename_component(_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
      set(_qt_template "${_qt_prefix}/src/android/templates/AndroidManifest.xml")
      if(NOT EXISTS "${_qt_template}")
        message(FATAL_ERROR
          "Qt's Android manifest template is not at ${_qt_template}. The export "
          "foreground service is declared in the manifest, so the APK cannot be "
          "packaged without it. Pass -DCLIPFORGE_QT_ANDROID_TEMPLATE=<dir> to point "
          "at Qt's src/android/templates directory.")
      endif()
      file(READ "${_qt_template}" _manifest)
      file(READ "${CMAKE_CURRENT_SOURCE_DIR}/android/foreground-permissions.xml" _perms)
      file(READ "${CMAKE_CURRENT_SOURCE_DIR}/android/application-attributes.xml" _attrs)
      # androiddeployqt rewrites the package name in the template it copies, and then
      # copies this package directory over it - so a manifest from here would carry the
      # template's org.qtproject.example and the app would install under that name.
      # The rewrite happens here instead, and the configure fails if it did not.
      string(REPLACE "package=\"org.qtproject.example\"" "package=\"com.clipforge.studio\""
             _manifest "${_manifest}")
      file(READ "${CMAKE_CURRENT_SOURCE_DIR}/android/foreground-service.xml" _service)
      string(FIND "${_manifest}" "<application" _has_app)
      string(FIND "${_manifest}" "</application>" _has_app_end)
      if(_has_app EQUAL -1 OR _has_app_end EQUAL -1)
        message(FATAL_ERROR
          "Qt's Android manifest template at ${_qt_template} has no <application> "
          "element, so the export service cannot be declared in it.")
      endif()
      string(REPLACE "<application" "<application${_attrs}" _manifest "${_manifest}")
      string(REPLACE "<application" "${_perms}\n    <application" _manifest "${_manifest}")
      string(REPLACE "</application>" "${_service}\n    </application>" _manifest "${_manifest}")
      set(_android_package_dir "${CMAKE_CURRENT_BINARY_DIR}/android-package")
      file(MAKE_DIRECTORY "${_android_package_dir}")
      file(WRITE "${_android_package_dir}/AndroidManifest.xml" "${_manifest}")
      file(READ "${_android_package_dir}/AndroidManifest.xml" _written)
      if(NOT _written MATCHES "com.clipforge.studio.ExportService")
        message(FATAL_ERROR "the export service did not make it into the generated manifest")
      endif()
      if(NOT _written MATCHES "@mipmap/ic_launcher")
        message(FATAL_ERROR "the launcher icon is not referenced by the generated manifest")
      endif()
      if(_written MATCHES "org.qtproject.example")
        message(FATAL_ERROR "the generated manifest still carries the template package name")
      endif()
      message(STATUS "Android package source: ${_android_package_dir} (export service declared)")
      # Gradle compiles java from <package dir>/src and resources from <package dir>/res;
      # the service class and the launcher icon live there.
      file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/android/src" DESTINATION "${_android_package_dir}")
      file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/android/res" DESTINATION "${_android_package_dir}")
    endif()

    set_target_properties(ClipForge PROPERTIES
      WIN32_EXECUTABLE ON
      MACOSX_BUNDLE OFF
      QT_ANDROID_PACKAGE_NAME com.clipforge.studio
      QT_ANDROID_VERSION_NAME "0.3.0"
      QT_ANDROID_VERSION_CODE 3
      QT_ANDROID_TARGET_SDK_VERSION 34
      QT_ANDROID_MIN_SDK_VERSION 23)
    if(_android_package_dir)
      set_target_properties(ClipForge PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${_android_package_dir}")
    endif()
  else()
    message(STATUS "Qt 6.5+ not found: the engine, the tests and the CLI are built, the app is skipped.")
  endif()
endif()
