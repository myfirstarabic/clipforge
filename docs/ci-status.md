# CI status

Every push runs four GitHub Actions jobs. This file records what they actually
prove, and the errors that were real on the way there, because a job that has
never failed has not told you anything yet.

Repository: <https://github.com/myfirstarabic/clipforge>
Workflow: `.github/workflows/ci.yml`

## Current state

Last recorded run: [run 52593396174](https://github.com/myfirstarabic/clipforge/actions/runs/52593396174)
on commit `b7ea3d1`, 2026-12-29. All four jobs pass.

| Job | Result | What it proves |
| --- | --- | --- |
| `Linux - engine build and tests (no Qt)` | **pass** | g++ and CMake build the engine, all 812 checks pass in 5 executables, and a grep fails the job if an engine source includes a Qt or FFmpeg header |
| `Linux - headless export (FFmpeg + libass)` | **pass** | An LGPL FFmpeg is built from source, a test clip is probed and exported with a burned subtitle, the MP4 is checked with ffprobe and against a reference burn, and a cancelled export exits 2 and leaves no file |
| `Windows - Qt application (MSVC 2022)` | **pass** | Qt 6.8.3 through `aqtinstall`, MSVC builds the app, the engine tests pass on a second compiler, and `clipforge_export.exe` exports and verifies a real MP4 |
| `Android - APK (arm64-v8a)` | **pass** | The media stack is cross-compiled for arm64, the APK is built, the media symbols and FFmpeg libraries are found inside it, and the APK is signed, verified and published as a release asset |

### The proof lines

Linux export job:

```
video: 640x360 at 25.000 fps (h264)
video: 640x360 at 25 fps, encoder libopenh264
frames: 50, audio samples: 95979, audio encoder: aac
subtitle band: source avg 30.0 max 30 -> export avg 30.7 max 238
PASS: MP4 2.00s, h264 640x360, audio aac, subtitle burned in
```

Windows job, same export on a different compiler and a different FFmpeg build:

```
video: 640x360 at 25 fps, encoder libopenh264
frames: 50, audio samples: 95979, audio encoder: aac
subtitle band: source avg 30.0 max 30 -> export avg 30.7 max 239
PASS: MP4 2.00s, h264 640x360, audio aac, subtitle burned in
```

Android job:

```
referenced: ass_render_frame
referenced: FT_Init_FreeType
referenced: avcodec_send_frame
referenced: avformat_open_input
arm64 export tool: build-android/clipforge_export
packaged: libavcodec.so
```

The APK that job publishes:
<https://github.com/myfirstarabic/clipforge/releases/download/android-b7ea3d1/ClipForge-b7ea3d1-arm64-debug.apk>
- 29,945,059 bytes, arm64-v8a only, minSdk 23 (Android 6.0), targetSdk 34.
- Signed with a generated debug key (alias `androiddebugkey`), verified by
  `apksigner verify` in the job. It installs; it cannot be updated by a build
  signed with another key, and Android will show an unknown-developer warning.

## How it got there

The failures below are the ones that taught something. Each one is a real defect
in this repository, not runner noise.

### Stage 1: the engine and the three original jobs

**Run 1 (`f559f05`), Windows `Configure`:**
```
CMake Error at CMakeLists.txt:2 (project):
  could not find any instance of Visual Studio.
```
The VS generator found no installation on the hosted runner. Fixed by pinning
`windows-2022` and setting up MSVC with `ilammy/msvc-dev-cmd`, then building
with Ninja.

**Run 1, Android `setup-android`:**
```
Warning: Failed to find package 'tools'
Error: The process '/usr/local/lib/android/sdk/cmdline-tools/16.0/bin/sdkmanager'
       failed with exit code 1
```
That action installs a `tools` package the SDK repository no longer serves.
Dropped the action and used the SDK already on the runner image.

**Run 2 (`7c90282`), Windows `Build`:**
```
tests\test_project.cpp(17): error C2039: 'mkdir': is not a member of '`global namespace''
```
POSIX `::mkdir` and a hard-coded `/tmp`. Fixed with `std::filesystem`.

**Run 2, Android `Build the APK`:**
```
src/ui/controller.hpp:45:23: error: no viable overloaded '='
        project_.path = root_ + "/project.cfs";
src/ui/controller.hpp:112:35: error: 'this' argument to member function 'history'
        has type 'const cf::Project', but function is not marked const
```
`QString` assigned straight to `std::string` under libc++, and a const accessor
calling a non-const method. Fixed with `.toStdString()` and a const overload.

**Run 3 (`c6e0c82`), Android `Build the APK`:**
```
> Task :processReleaseResources FAILED
> Android resource linking failed
  aapt2 E ... ApkAssets.cpp:149] Failed to load resources table in APK
  '/usr/local/lib/android/sdk/platforms/android-36-ext19/android.jar'.
```
Gradle picked a preview platform as `compileSdk`. Fixed by installing
`platforms;android-34`, removing the other platform directories, and passing
`-DANDROID_PLATFORM=android-34`.

### Stage 2: the media layer

**Run `52566316102`, Linux export `Build`:**
```
src/render/subtitle_renderer.cpp:39:57: error: 'ASS_FONTS_PROVIDER_AUTODETECT' was not declared in this scope
src/render/export.cpp:405:50: error: 'reinterpret_cast' from type 'uint8_t**' {aka 'unsigned char**'} to type 'const uint8_t**'
```
libass 0.17 has no `ASS_FONTS_PROVIDER_*` enum (that arrived in 0.18), and
`sws_scale` does not accept a `const` plane pointer array. Both fixed; the font
directory is now set through `ass_set_fonts_dir`.

**Run `52567190433`, Linux export `Export`:**
The export crashed with a segmentation fault while freeing the decoded audio
frame. Fixed in `8d55ed6` ("Fix the audio free that segfaulted, and wire export
into the interface"): the frame was owned by the decoder, and freeing it twice
was the bug.

**Run `52567941871`, verification passed an export with no subtitle on it.**
The check compared the *mean* luma of the subtitle band, and a subtitle covering
a small part of a 640x360 frame moves the mean by less than one unit. Fixed in
`c7a2406`: the check now uses the band's *peak* luma, and compares the frame
against a reference burn made by ffmpeg's own `ass` filter. A silently unburned
export now fails, and the passing numbers above (max 30 -> max 238) are what
that check looks like when the subtitle is really there.

**Run `52568935958`, the reference was measured at the wrong time.** The
reference frame was taken from the start of the source rather than at the
exported timestamp, so the comparison was meaningless. Fixed in `0152256`.

**Run `52582395904`, Android `Prove the APK really carries FFmpeg and libass`:**
```
##[error]avcodec_send_frame is missing from the APK library: the media layer is not inside
```
The check grepped for the symbol without the leading space that `nm -D` prints
before an undefined symbol, so it could never match an imported function. Fixed
in `c38e4da`; the check now looks for `" $sym"` and separately confirms the
FFmpeg shared libraries are inside the APK.

**Run `52586645637`, Android `Build the APK`:**
```
src/ui/controller.hpp:184:30: error: no viable overloaded '='
```
The same `QString`/`std::string` trap as stage 1, this time on the font
directory. Fixed with `.toStdString()` in `c5fa488`.

**Run `52588848724`, Windows `Build`:**
```
ninja: error: 'C:/vcpkg/installed/x64-windows/lib/libass.lib', needed by
'clipforge_export.exe', missing and no known rule to make it
```
vcpkg installs libass's import library as `ass.lib`, not `libass.lib`. Fixed in
`816aa01`: CMake now searches for the library and prints what it found.

**The Android dependency builds took seven runs.** The chain is built from
source for arm64-v8a, and each of these was a real problem:

- freetype's configure script refused to run under CMake 4 (`6158b30`);
- openh264's makefile does not survive NDK r26, so it is built with meson
  (`17eb3a0`);
- openh264 is C++ and its static archive needs `-lc++_static -lc++abi` when the
  linker is invoked from C (`e11683e`, `fa52df4`);
- harfbuzz had to be added because libass needs it and Arabic needs it more
  (`e3acbb9`);
- FFmpeg has to be built **shared** on Android, because its aarch64 assembly is
  position-independent code and will not go into a static archive the NDK linker
  accepts (`6f8cdbd`);
- the ARM libraries had to be stripped with `llvm-strip` (`118ca42`).

**The APK was not installable until `b7ea3d1`.** `androiddeployqt` emits
`android-build-release-unsigned.apk`; the artifact uploaded before this commit
could not be installed on any device. The job now zipaligns, signs with a
generated debug key, verifies the signature, uploads the signed file, and
publishes it as a release asset.

## What is still not proven

- **No Android binary from this project has ever been executed.** Not the app,
  not `clipforge_export`, not on a device and not on an emulator. The media
  stack is linked, packaged and inspected; that is all.
- **The Windows window has never been opened.** The executable is built and the
  export tool runs in CI, but the GUI has not been launched.
- **No UI test exists.** The QML is compiled, not exercised.
- **No performance numbers.** NFR-3 (200 clips + 500 cues under 200 ms) is
  unmeasured, and no export speed figure exists on any platform.
- **One clip per export.** The export takes a single clip's source range; a
  multi-clip timeline export with gaps and audio mixing is not built.
- **No hardware encoder.** Every platform encodes H.264 with openh264 on the
  CPU. MediaCodec and Media Foundation are not wired.
- **No Windows distributable folder.** The CI executable runs only because the
  job puts the FFmpeg and libass DLL directories on `PATH`; nothing copies them
  next to the exe yet.
- **Debug signature only.** There is no release keystore.
