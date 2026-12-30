# CI status

Every push runs four GitHub Actions jobs. This file records what they actually
prove, and the errors that were real on the way there, because a job that has
never failed has not told you anything yet.

Repository: <https://github.com/myfirstarabic/clipforge>
Workflow: `.github/workflows/ci.yml`

## Current state

Last recorded run: [run 52688071876](https://github.com/myfirstarabic/clipforge/actions/runs/52688071876)
on commit `984d9a6`, 2026-12-30. The engine, export, Windows, snapshots and APK jobs
pass. The emulator job does not: it has never booted an emulator on the runner, and
nothing here depends on it being green.

The universal APK is `ClipForge-5a94df0-universal-debug.apk`, 84,969,000 bytes with 83
native libraries for each of arm64-v8a, armeabi-v7a and x86_64, next to the arm64 APK
at 30,147,052 bytes. It was 211,740,200 bytes until the merge stopped storing the
libraries uncompressed: with `extractNativeLibs="true"` declared in the manifest they
are unpacked at install time, and the download is less than half the size. The phone
gets the arm64 one anyway: the crash that started this stage was a QML error and had
nothing to do with the ABI.

| Job | Result | What it proves |
| --- | --- | --- |
| `Linux - engine build and tests (no Qt)` | **pass** | g++ and CMake build the engine and all five test programs pass (`ctest` 5/5), and a grep fails the job if an engine source includes a Qt or FFmpeg header |
| `Linux - headless export (FFmpeg + libass)` | **pass** | An LGPL FFmpeg is built from source, a test clip is probed and exported with a burned subtitle, the MP4 is checked with ffprobe and against a reference burn, a three-clip project with two gaps is exported and every cut is checked one frame either side, and a cancelled export exits 2 and leaves no file. Each export also prints how long it took, so speed is a number and not a claim: on the runner, 6.40 s of video exported in 0.48 s (13.4x realtime) and a 720p/30 export took 1.80 s (3.56x realtime) |
| `Windows - Qt application (MSVC 2022)` | **pass** | Qt 6.8.3 through `aqtinstall`, MSVC builds the app, the engine tests pass on a second compiler, `clipforge_export.exe` exports and verifies a real MP4, the same three-clip timeline test runs on MSVC, and a staged folder runs that export with nothing but Windows on `PATH` |
| `Android - APK (arm64-v8a)` | **pass** | The media stack is cross-compiled for arm64, the APK is built, the media symbols and FFmpeg libraries are found inside it, its libavcodec is checked for the MediaCodec encoder, the packaged manifest is read out of the APK to prove the export's foreground service, its `dataSync` type, its permissions and `WRITE_EXTERNAL_STORAGE` are really there, that both java classes (`ExportService` and `MediaPublisher`) compiled into `classes.dex` with `publish`, `publishDocument` and `copyPickedFile` in it, and the APK is signed, verified and published as a release asset. The same job also builds armeabi-v7a and x86_64, merges the three into one universal APK, and checks every ABI is inside it with its libraries |
| `Linux - interface snapshots (offscreen)` | **pass** | The application is built, `qmllint` runs over the QML, and the interface is loaded offscreen with a project in it and rendered at three sizes; the PNGs are checked for being real pictures and uploaded. This is the job that found the QML error that had kept the window from ever loading, and the shadowed property that kept the strip empty |
| `Android - run the APK in an emulator (x86_64)` | **manual, green** | Boots an API 30 x86_64 emulator under software emulation (`ANDROID_I_WANT_MY_TCG=yes`; without it the emulator refuses to start at all), installs the APK, starts the launcher activity, and keeps `logcat.txt`, `pid.txt`, `screen.png` and `windows.txt`. Run 52697721537: "Emulator booted" after about six minutes, the activity reached `Displayed com.clipforge.studio/...QtActivity: +11s83ms`, pid 2569 stayed alive, and the screenshot is the application's own window. What it showed is recorded below |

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

Both jobs, the timeline export (identical results on Linux and MSVC):

```
tracks: 2 visible video track(s), 4 clip(s), 6400 ms
layer 0: V1
layer 1: V2
segment: layer 0 .../red.mp4 at 0 ms for 2000 ms from 0 ms
gap: 2000..2400 ms
segment: layer 0 .../green.mp4 at 2400 ms for 2000 ms from 400 ms
gap: 4400..4900 ms
segment: layer 0 .../blue.mp4 at 4900 ms for 1500 ms from 0 ms
segment: layer 1 .../green.mp4 at 5000 ms for 1000 ms from 0 ms
ok:   duration is 6.40 s, expected 6.40 s
ok:   packet count is 160, expected 160
ok:   last frame is at 6.360 s, expected 6.360 s
ok:   1.960 s (the frame before the cut at 2000 ms) is red: got rgb(252,0,0)
ok:   2.020 s (the frame after the cut at 2000 ms) is gap: got rgb(0,0,0)
ok:   2.360 s (the frame before the cut at 2400 ms) is gap: got rgb(0,0,0)
ok:   2.420 s (the frame after the cut at 2400 ms) is green: got rgb(0,253,0)
ok:   subtitle band at 1.80 s (before the first cut) peaks at 255
ok:   5.50 s shows the overlay clip on the upper video track: got rgb(0,253,0)
ok:   6.20 s shows blue again after the overlay ends: got rgb(0,0,252)
ok:   subtitle band at 2.60 s (over the gap) peaks at 255
```

Both jobs, the audio mix (two tones on two tracks, one at half gain, one fading
out, measured out of the exported file):

```
audio: 5 clip(s) mixed, one stereo stream
ok:   tone A alone is 0.12, the source is 0.12 (gain 1.0)
ok:   tone B is silent before its clip: 0.000
ok:   tone A is still at full gain while mixed: 0.12
ok:   tone B is 0.06, half of its source's 0.12 (clip gain 0.5)
ok:   tone A inside its fade is 0.03, well under the unfaded level
ok:   silence after both audio clips end: 0.000
```

Both jobs, the export settings (the same project at 1280x720/30, and as a
1.0-3.0 s range):

```
plan: 0..6400 ms (6400 ms), 25 fps, size from the source
tracks: 2 video layer(s), 2 audio clip(s) mixed
ok:   the 720p export is 1280x720
ok:   the 720p export is 6.40 s long
ok:   the 720p export has 192 frames at 30 fps, expected 192
ok:   the cut export is 2.00 s long, expected 2.00
ok:   the cut export has 50 frames, expected 50
ok:   cut export at 0.2 s shows the red clip, 200 ms into the export: got rgb(252,0,0)
ok:   cut export at 1.2 s shows the gap, at 1200 ms into the export: got rgb(0,0,0)
ok:   cut export at 1.6 s shows the green clip, at 1600 ms into the export: got rgb(0,253,0)
```

`tools/timeline_selftest.py` writes that project, runs the exporter and reads the
file back. It checks the container, the duration, the packet count, the last
frame time, the colour inside every clip and gap, the colour one frame either
side of every cut, and the subtitle band on both sides of a cut.

Windows job, the encoder it actually used:

```
 V....D libopenh264          OpenH264 H.264 / AVC / MPEG-4 AVC / MPEG-4 part 10
 V....D h264_mf              H264 via MediaFoundation (codec h264)
[h264_mf @ ...] MFT name: 'H264 Encoder MFT'
video: 640x360 at 25 fps, encoder h264_mf
PASS: MP4 2.00s, h264 640x360, audio aac, subtitle burned in
```

Windows job, the staged folder:

```
dropping a second FFmpeg generation: avcodec-61.dll
dropping a second FFmpeg generation: avformat-61.dll
dropping a second FFmpeg generation: avutil-59.dll
dropping a second FFmpeg generation: swresample-5.dll
dropping a second FFmpeg generation: swscale-8.dll
folder: 1379 files, 286.7 MiB
the staged folder exports on its own
PASS: MP4 2.00s, h264 640x360, audio aac, subtitle burned in
```

The folder is the `clipforge-windows-folder` artifact: `windeployqt`'s Qt DLLs and
QML imports, one FFmpeg generation, freetype, fribidi and harfbuzz,
`vc_redist.x64.exe`, and the two executables. The export above ran with `PATH`
reduced to `SystemRoot`, so every DLL it loaded came from next to the exe.

Android job:

```
encoder: h264_mediacodec is inside libavcodec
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

## What the emulator found

The application starts on Android. The window is created, the process stays alive, and
Android's own `Displayed` event fires - and the screen shows the failure screen this
repository added for exactly this case:

    تعذّر تشغيل الواجهة
    QQmlApplicationEngine failed to load component <Unknown File>:
    Module 'ClipForge' contains no type named 'Main'

So the fallback works and the interface does not: `loadFromModule("ClipForge", "Main")`
cannot find the module. The APK's own `qmldir` says `prefer :/ClipForge/`, while the
engine's default import path contains `qrc:/qt/qml` - the module was never where the
engine looks for it, on any platform. The desktop snapshots never caught this because
they load `Main.qml` from its source path and only fall back to `loadFromModule`.

Fixed in `CMakeLists.txt` with `RESOURCE_PREFIX /qt/qml`, which is also the path
`controller.hpp` already reads the fonts from (`:/qt/qml/ClipForge/assets/fonts`), and
the message handler now writes to logcat on Android so the next device failure can be
read without a screenshot.

Run 52700119627 (attempt 2, commit `cf45b1e`) is the verification: the emulator boots,
the APK installs, `Displayed ... QtActivity: +12s83ms`, pid 2843 stays alive, the
screenshot at the designed 430x880 shows the interface itself - the title, "مشروع فاضي",
"اختر مقطعًا من القائمة لتعاينه", the time ruler at 0.00s, "+V", "تصدير" and "إعدادات" -
and `logcat.txt` contains no `QQmlApplicationEngine failed` and no `contains no type`,
which it did before the fix. The interface is therefore seen on a screen, not merely
built.

Run 52710454491 renders it at the size the layout was designed for - one pixel one
density-independent pixel, `wm size 430x880` with `wm density 160`; the first attempt
used the emulator's own 420 dpi, where 430 physical pixels are a 164 dp wide screen and
the tab bar and clip list were pushed off the bottom. That screenshot shows the top bar
with فتح and حفظ, the empty preview, the ruler, تكبير, the cut-tool row, the track row
with +V/+A/+S/قفل, the المقاطع/الترجمة/المشروع tabs, the empty-strip line and the
تصدير/إعدادات bottom bar - the same layout `ui-phone.png` renders offscreen.

Two things in these screenshots belong to the emulator and not to the application: a
"System UI isn't responding" dialog, and diagonal bands where the top and bottom bars
should be rectangles. The offscreen render of the same QML has clean rectangular bars,
so the bands come from the software-rendered GPU.

The "Settings isn't responding" dialog in the screenshot belongs to the emulator's own
Settings app, not to this application: software emulation is slow enough that system
apps time out.

## What the interface and the emulator jobs add

Two jobs exist only because a crash on a phone could not otherwise be explained:

- `Linux - interface snapshots (offscreen)` builds the application, lints the QML, loads
  it with a project in it and renders three PNGs (430x880, 430x1900 and 1000x1300). It
  proves the interface loads and lays out; it cannot press a button. The first time it
  ran it found the QML error that had kept the window from ever appearing.
- `Android - run the APK in an emulator (x86_64)` builds the application for x86_64,
  signs it, installs it in an API 30 emulator, starts the activity and keeps logcat. It
  fails on a FATAL EXCEPTION or on a process that is gone after 25 seconds. The
  emulator has not yet booted successfully on the hosted runner; until it does, nothing
  here is evidence that the application runs on Android.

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

**Run `52595405044`, the staged Windows export failed at the verification.**
The export itself worked ("ok: work\staged.mp4", 50 frames, aac); the check that
followed died because `verify_export.py` calls `ffprobe` from `PATH` and the step
had deliberately emptied `PATH`:
```
FileNotFoundError: [WinError 2] The system cannot find the file specified
```
Fixed in `d6f0ab3`: the check takes `--ffprobe` and `--ffmpeg`, and the job points
them at the FFmpeg it installed.

**Run `52599985314`, Windows `Build`:**
```
src/render/export.cpp(56): error C2039: 'pix_fmts': is not a member of 'AVCodec'
```
The MediaCodec work first checked `AVCodec::pix_fmts` to see whether an encoder
takes planar frames. That field existed in FFmpeg 6 (Linux CI, Android) and was
removed in FFmpeg 7, which is what the Windows build downloads - so the same
source compiled in three jobs and failed in one. Fixed in `056903f` by asking the
*opened* encoder context for its pixel format instead, which every version
answers.

**The Windows folder shipped two FFmpeg generations.** Something in the staging
chain - vcpkg's libass package, or `windeployqt` following imports - brought a
second `avcodec` set (`avcodec-61` alongside our `avcodec-63`). Filtering the copy
at the source did not remove it (the folder stayed at 1384 files), so `5522da7`
prunes after staging instead: keep exactly the DLL names the LGPL FFmpeg ships,
drop any other `av*`/`sw*` library, and let the staged export prove nothing it
needed was dropped. It passed, so libass does not use FFmpeg. 1379 files, 286.7
MiB.

**The audio test found two things that would have shipped silently.** The first
was real: libswresample up-mixes mono to stereo at -3 dB per channel, so every mono
clip in a mix came out quieter than the timeline said (`6818e6a` converts at the
source's channel count and duplicates mono in the mixer). The second was in the
test: ffmpeg's stereo-to-mono down-mix is energy preserving, so averaging the two
identical channels of the export added a 1.41 factor and made a correct unity gain
look 1.5 times too loud (`ad08aa1` reads the export as stereo and measures one
channel). Both are the kind of error that only a measurement catches.

**The timeline test found two real bugs in the exporter on its first run.**
The exporter emitted frames only for the segments it was handed, so the space
between two clips produced no frames and no silence, and every later cut moved
earlier. And openh264 numbers its packets with its own counter, so the timestamps
the muxer saw were consecutive and the gaps disappeared from the file entirely.
Both fixed in `f13ecb0`: the exporter walks the timeline with a cursor and fills
each gap, and it writes every packet's timestamp itself from the frame index it
sent.

**The test itself was wrong twice, and both times it was caught by the numbers.**
It sampled half a frame before a cut, but `ffmpeg -ss` returns the first frame at
or after the timestamp, so three correct cuts were reported as failures (`a782f46`
takes the sample a whole frame earlier). And its fixture clips were built with
`-c:v libx264`, which the Windows job's LGPL FFmpeg does not have:
```
[vost#0:0 @ ...] Error selecting an encoder
Error opening output files: Encoder not found
```
The fixture uses `mpeg4` now (`2a151f9`), which every build in this repository has.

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
- **No UI test exists.** The QML is compiled, not exercised, and the timeline
  strip added in `a38af4b` has never been seen on a screen: its layout, its drag
  and trim gestures and its legibility on a phone are all unverified. Compiling is
  not looking.
- **Export speed is measured on one machine.** The headless job prints it: 6.40 s
  of video exported in 0.48 s (13.4x realtime), and a 720p/30 export in 1.80 s
  (3.56x), on a shared Linux runner. That is a desktop CPU with no phone in the
  picture, so it says nothing about Android. NFR-3 (200 clips + 500 cues under
  200 ms) is still unmeasured.
- **Compositing is layering, not blending.** Two visible video tracks composite
  by track order with full opacity; there are no blend modes, no per-clip
  opacity and no transitions between clips.
- **No audio beyond gain and fades.** Clips and tracks have a gain and two fades
  and are mixed; there is no compressor, no EQ, no per-clip pan.
- **MediaCodec is wired, never executed.** The Android FFmpeg carries
  `h264_mediacodec`, the export asks for it first, and CI proves the encoder is
  inside the APK's libavcodec. No Android binary has run, so whether a device
  accepts it, and how fast it is, is unknown. Media Foundation on Windows is the
  other way round: `h264_mf` is the encoder the Windows export actually uses, and
  the job log names it.
- **The Android storage and background paths are packaged, not run.** The
  foreground service that keeps an export alive, the MediaStore copy that puts the
  finished file in `Movies/ClipForge`, and the `Documents/ClipForge` route for
  subtitles and project copies are all proven present in the APK — declared in the
  manifest, compiled into the dex. None of them has executed, so whether the file
  appears in a file manager and whether the notification shows are open
  questions.
- **The Windows folder is 286.7 MiB.** One FFmpeg generation now, but
  `opengl32sw.dll` (the software OpenGL fallback) and `vc_redist.x64.exe` are
  still most of it. Dropping the OpenGL fallback is a decision about which
  machines the app must open on, not a cleanup.
- **Debug signature only.** There is no release keystore.
