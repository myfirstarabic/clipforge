# ClipForge Studio - Architecture

Version 0.4.0 (stage 2). Written 2026-12-29, revised 2026-12-29 for the media
and export stage.
Companion documents: `docs/srs.md` (what the product must do) and
`docs/cfs-schema.md` (the project file byte format).

The same status words are used here as in the SRS: **Built** (code exists and
tests pass in CI), **Run in CI** (CI executes it and asserts on the real output),
**Compiled** (CI builds it for that platform, nobody has run it), **Designed**
(specified, no code), **Out of scope**.

---

## 1. The one decision everything else follows from

The editing rules live in a library that cannot see Qt, FFmpeg or the operating
system. The user interface is a thin shell that calls into it.

Two reasons:

1. **Testability.** Every rule - no overlapping clips on a track, byte-exact SRT
   round trip, recovery order after a corrupted save - can be tested with a C++
   compiler and nothing else. CI proves it on a plain Linux runner.
2. **One rule set, two platforms.** Android and Windows get the same behaviour
   because they call the same functions. A platform difference can only be a
   difference in the shell, and the shell is small enough to review.

The cost: anything the engine needs from the outside - the current time, a file
list, the duration of a media file - is handed to it as a plain value. That is
why `Project::relinkByBasename()` takes a list of paths instead of walking a
folder, and why the Qt shell probes media duration and passes the number in.

## 2. Layers

```
+---------------------------------------------------------------+
|  QML interface            src/ui/Main.qml                     |  Compiled
|  (Arabic, RTL)                                                |
+---------------------------------------------------------------+
|  Qt shell                 src/ui/controller.hpp, main.cpp     |  Compiled
|  QObject properties, QMediaPlayer preview, file dialogs       |
+---------------------------------------------------------------+
|  Engine                   src/timeline  src/subtitles         |  Built
|  pure C++17               src/project   src/core              |  + tested
+---------------------------------------------------------------+
|  Media and render         src/media  src/render               |  Run in CI
|  libavformat, libavcodec, libswscale, libass, openh264, AAC   |  Linux+Windows
+---------------------------------------------------------------+
|  Platform layer           src/platform/windows, .../android   |  Designed
+---------------------------------------------------------------+
```

Dependencies point downward only. The engine includes nothing from the layers
below it because it does not use them; the shell includes the engine and the
media layer, never the reverse. The media layer is a separate CMake target
(`clipforge_media`) that the Qt application and the `clipforge_export` tool link
against, and it is optional: without FFmpeg and libass found, the engine, the
tests and the CLI still build. CI enforces the first half of that with a grep that fails the build
if `src/core`, `src/timeline`, `src/project` or `src/subtitles` includes a Qt or
FFmpeg header.

## 3. Directory map

| Path | Holds | Status |
| --- | --- | --- |
| `src/core` | `CommandStack`: the bounded undo/redo history | Built, 283 checks |
| `src/timeline` | `Timeline`, `Track`, `Clip`, `SnapOptions`, overlap rules | Built, 214 checks |
| `src/subtitles` | `Cue`, `SubtitleList`, SRT and ASS readers/writers | Built, 199 checks |
| `src/project` | `Project`, `.cfs` serialisation, atomic save, recovery, relink, JSON | Built, 90 checks |
| `src/ui` | Qt entry point, `Controller`, `Main.qml` | Compiled in CI |
| `src/media` | `probeMedia`: duration, frame size, frame rate, codecs through libavformat | Built, run in CI |
| `src/render` | `SubtitleRenderer` (libass) and `exportClip` (decode, burn, encode, mux) | Built, run in CI |
| `src/audio` | Gain, fades, mixing | Designed |
| `src/effects` | Effect graph, transitions, keyframes | Designed |
| `src/platform/windows` | Windows-only packaging and integration | Designed |
| `src/platform/android` | `content://`, storage, foreground export | Designed |
| `tests` | 5 executables, 812 checks, no framework | Built |
| `tools` | `clipforge_cli` (engine), `clipforge_export` (probe and export), `verify_export.py`, `android/build-deps.sh` | Built, run in CI |
| `assets` | DejaVu Sans and Noto Sans Arabic, compiled in as Qt resources | Built |
| `docs` | This document, the SRS, the project schema | Written |

`src/core` and `src/timeline` are separate on purpose: `core` holds services
that any module may use, `timeline` holds one model. The timeline arrived inside
`core` in 0.2 and was moved here in 0.3 without changing a line of logic.

## 4. The engine

### 4.1 Timeline

`Timeline` owns tracks, clips, marks and the playhead. Its state is a plain
struct (`Timeline::State`) of `std::vector`s and a couple of counters, which
makes the undo closures cheap: an edit captures the fields it touched and
restores them on undo.

The invariant that shapes the whole class: **inside one track, no two clips
overlap.** Every mutator checks before it writes and returns `false` with the
model untouched if the edit would overlap. This is why `moveClip`, `trimStart`,
`trimEnd` and `splitClip` all have a failure path that the UI has to report
("that place is taken") instead of silently doing something else.

Clips are `{id, track, start, in, dur, source, name}`:

- `start` is the position on the project timeline, in milliseconds.
- `in` is the in-point inside the source file.
- `dur` is the length. The clip plays `[in, in+dur)` of its source and occupies
  `[start, start+dur)` on the timeline.

Trimming the head moves `start` and `in` together and reduces `dur`, so the
frame under the cut does not jump. Splitting produces two clips that share the
source and cover the original range exactly.

`visibleAt(t)` answers "what is on screen now" as a list ordered by track, which
is the query the renderer will use later.

### 4.2 Subtitles

`SubtitleList` holds cues and remembers where they came from. Two design points
matter:

1. **The ASS source is kept pristine.** When an ASS file is parsed, the whole
   file is kept (`assBase_`) and the cue list is derived from it. Writing
   applies the current cues to a copy of the parsed file, so unknown sections,
   styles and comments survive, and undoing a merge brings back the exact
   original lines.
2. **Split never breaks a tag.** Splitting a cue chooses the nearest line break,
   then the nearest space, proportional to time, and refuses positions inside an
   override block such as `{\an8}`. A single word with no space stays whole in
   the first part.

ASS timings are centiseconds. Values that are not a multiple of 10 ms are
rounded on write; the tests state that explicitly rather than hiding it.

Arabic text is never reordered or reshaped by the engine: it is UTF-8 in, UTF-8
out. `hasRtl()` reports whether a cue contains right-to-left characters so the
interface can align it.

### 4.3 Project document

`Project` composes the timeline, the subtitle list and the file metadata, and
owns three things the rest of the app relies on:

- **Serialisation** to the documented `.cfs` JSON (`docs/cfs-schema.md`).
  `serialise()` and `loadText()` round-trip byte for byte.
- **Safe writes.** `save()` serialises, parses the result back, and only then
  writes `<path>.tmp` and renames it into place, keeping the previous file as
  `.bak`. A project that cannot be read back is never allowed to replace a good
  file.
- **Recovery.** `recover()` tries the project, then `.bak`, then `.autosave`, and
  reports which one it used. The shell puts that sentence on screen at startup.

Media paths under the project folder are stored relative to it. `resolve()`
turns a stored path back into a real one, `missingMedia()` lists what is not
there, and `relinkByBasename()` fixes what it can from a list of candidates the
caller supplies.

### 4.4 History

`CommandStack` is a `std::deque` of `{label, undo, redo}` closures with a limit
(200 by default). Pushing clears the redo branch. `Project` gives the timeline
and the subtitle list the *same* stack through `setHistory()`, so one Undo walks
back through both in the order the edits actually happened. Each edit pushes
only after it has succeeded, which is why a refused edit leaves no history entry.

## 5. The Qt shell

`Controller` is the only place where Qt meets the engine. It exposes:

- read-only snapshots of clips, tracks, subtitles and missing media as
  `QVariantList`, rebuilt on every `changed()` signal;
- one `Q_INVOKABLE` per edit, each of which is a single engine call plus a
  message string for the user;
- media import, which copies the picked file into the app's private media
  folder and returns a project-relative path.

The interface (`Main.qml`) contains no editing rules. Preview playback is a
`QMediaPlayer` with a `VideoOutput`; a second `QMediaPlayer` is used only to
probe a file's duration before the clip is created.

What the interface does today: a track selector, add/remove track, a playhead
slider, a clip list with trim/split/delete/ripple/move actions, undo and redo,
a subtitle list with shift/stretch/split/merge/clamp/renumber/export, project
open and save, a relink button when media is missing, a timeline strip
(`TimelineView.qml`) with a row per track, clips as blocks, a draggable playhead,
move, edge trim, zoom and the export in/out marks, and an export panel with size,
frame rate, bitrate and a whole-timeline-or-range switch that feeds the engine's
export plan.

The strip holds no copy of the model: a drag or a trim goes to the controller and
the block is redrawn from the engine's answer, so a refused edit shows the old
position instead of a lie. None of the interface has been seen on a screen - the
QML is compiled by CI, not exercised - and that is the largest unproven part of
the project.

## 6. Media and render pipeline

This section describes what exists. Where a piece is missing, it says so.

### 6.1 The path an export takes

```
clipforge_export export --input --in --out --output --srt --size --fps --font-dir
        |
        v
probeMedia (src/media, libavformat)      duration, size, frame rate, streams
        |
        v
SubtitleList::textAs(Ass)                one ASS document, styles included
        |
        v
decode loop (libavcodec + libswscale)    source frames decoded and scaled to
        |                                the output size, RGBA
        v
SubtitleRenderer (libass)                blends the cue at this timestamp into
        |                                the same RGBA buffer
        v
openh264                                 H.264, one access unit per frame
        |
        v
AAC encoder (FFmpeg's native aac)  --->  MP4 muxer (libavformat)
```

The whole path is synchronous inside one worker thread. The Qt shell starts that
thread and polls a cancel flag; the CLI can cancel after a given number of
frames, which is how CI proves the cancellation path.

The decisions the code makes, and where each comes from:

| Question | Answer |
| --- | --- |
| Which source range? | `ExportSettings::inMs`/`outMs`, applied as a seek plus a frame limit |
| Output size? | `width`/`height`, 0 meaning the source size; libswscale does the scaling |
| Output frame rate? | `fps`, 0 meaning the source rate rounded; frames are resampled by timestamp |
| Which audio? | The audio stream of the same file, decoded, resampled to the output layout, re-encoded as AAC |
| Which subtitles? | The ASS document handed in; the caller builds it from the project |
| Which font? | `fontFile` or `fontDir` when given (Android has no fontconfig), otherwise the system font database |
| How much progress? | Encoded frames over the expected count, reported once per frame |
| What does cancel do? | Stops the loop, closes the muxer, deletes the partial file, returns `Cancelled` |

### 6.2 The timeline path

`exportTimeline` (`src/render/timeline_export.cpp`) takes segments in timeline
order: each segment is a piece of a file at a position on the output, and the
space between two segments is a gap. It walks the timeline with a cursor, so
every gap is filled with black frames and silence of exactly the right length.

Two decisions make the output frame-exact:

1. **The frame and sample counts come from the timeline clock**, not from the
   sources: `round(ms * fps / 1000)` and `round(ms * 48000 / 1000)`. A source
   that ends early keeps its last picture; a source that never produces a frame
   shows black. Nothing is stretched to fit.
2. **The exporter writes each packet's timestamp itself.** openh264 numbers its
   packets with its own counter, so the timestamps the muxer sees would be
   consecutive and every gap would vanish. The frame index that was sent is kept
   in a queue and put back on the packet, which is what makes a cut land on the
   frame the project says it is on.

Subtitles are drawn at their timeline time, so a cue that crosses a cut is burned
across it, including over a gap.

### 6.2.1 The mix

Audio does not come from the video segments: every clip on every visible, unmuted
track is a voice. Each voice is decoded on its own, converted at its own channel
count (mono stays mono through the converter and is duplicated in the mixer, so a
mono clip is not quietly 3 dB down), scaled sample by sample by the clip's gain
and its two fades and by the track's gain, and summed into one stereo stream at
48 kHz. The sum is clipped at full scale rather than wrapped.

The rule the mixer applies is `cf::clipGainAt()` in the engine: zero outside the
clip, the clip gain in the middle, a linear ramp through each fade. The engine
holds it, the tests prove it, and the exporter applies it - there is no second
copy of the rule in the renderer.

### 6.2.2 What the export contains

`src/timeline/export_plan.cpp` answers the questions the exporter must not guess:
the range (whole timeline or `[start, end)`), which visible tracks take part, the
layer number of each video track, which tracks are audible, and where each piece
sits inside its clip - so a range that cuts a clip in the middle keeps that clip's
fades where the user put them. The plan lives with the model, so it is tested
without a decoder; the exporter only executes it, and the interface and the
command line both go through it, which is why they cannot disagree about what
"export the timeline" means.

### 6.2.3 Layers

The video is drawn frame by frame, not segment by segment. Each visible video
track is a layer, in the order the project stores its tracks: the later track is
higher and covers a lower one wherever it has a picture. Where the higher track
has no clip, the lower one shows through. That is the whole rule - no blending, no
per-clip opacity, no hidden priority - and it is the same order the user sees in
the timeline.

Each layer keeps its own decoder, its own scaled picture and one frame of
lookahead, so a decoded frame is never thrown away between output frames and a
layer that is idle costs nothing. A layer reopens its file only when the timeline
moves into a different clip.

### 6.3 Encoder and licence position

The build has to stay LGPL, which excludes GPL-only components such as `libx264`.
The FFmpeg CI builds are configured `--disable-gpl --enable-libopenh264`, and
`CLIPFORGE_ALLOW_GPL_ENCODERS` defaults to `OFF`.

What ships today:

1. **MediaCodec on Android**, through FFmpeg's `h264_mediacodec` wrapper. The
   Android FFmpeg is built with `--enable-jni --enable-mediacodec`, the export
   tries this encoder first, and it is skipped when the device refuses it or when
   the opened encoder resolves to a pixel format the renderer cannot produce.
   Wired and inspected, never executed.
1. **Media Foundation on Windows**, through FFmpeg's `h264_mf`. This one is proven:
   the Windows job's export runs on it and reports `encoder h264_mf` with the MFT
   name in the log, and the same MP4 and subtitle checks pass. The MFT decides
   whether to use hardware; the log cannot promise which.
2. **openh264** (BSD, Cisco) for H.264 everywhere else, and the Android fallback.
   It is the only encoder that builds identically on Linux, Windows and Android
   from this repository, which is why it came first.
3. **FFmpeg's native AAC encoder** for audio.
4. **libass** for the subtitle raster.

What is not wired:

1. **A licensed software encoder**, if quality measurements ever demand it.
2. **Any speed measurement.** No export on any platform has been timed, so nothing
   here claims the platform encoders made it faster - only that they are the ones
   being used.

### 6.4 What the engine already provides for this

`Timeline::visibleAt(t)`, clip `{start, in, dur}`, `SubtitleList::textAtTime(t)`
and `SubtitleList::textAs(Format)` are the query surface a renderer needs, and
the export uses the last of them directly. The engine was not changed to make
export possible, which was the point of keeping it free of media code.

## 6.5 Looking at the interface

Nothing in this repository had ever displayed a window, and that hid a defect that
made every build unusable: `Main.qml` assigned a property that does not exist, the QML
component failed to load, `QQmlApplicationEngine` produced no root object and `main`
returned 1 - the application started and closed in the same second, on every platform.

The answer is `tools/ui_snapshot.cpp`, run by a CI job on every push: it loads the same
QML with a project in it (two clips, a second video track, an audio track, subtitles),
renders it with the software scene graph at three sizes and writes PNGs, which are
checked for being real pictures and then uploaded. `qmllint` runs before it, so a wrong
property name reports every error at once instead of one per run. What the job cannot
do is press a button or play a video: it proves the interface loads and lays out, not
that every control does what it says.

The same trap caught the timeline strip. `TimelineView` declares a property called
`app`, so `app: app` inside its declaration bound the property to itself: the strip had
no tracks and drew nothing in every build, while compiling cleanly and looking correct
in the source.

## 7. Platform layer

### 7.1 Android

- **Storage.** The shell copies an imported file into the app's private folder
  and stores a relative path, so the engine never sees a `content://` URI. That
  works and is what 0.1 and 0.2 did. It costs a copy of every file; the
  alternative is a file-descriptor layer inside `src/platform/android` that
  resolves a URI to a readable descriptor and hands the engine a real path in
  the app cache. Designed.
- **Permissions.** Reading media needs `READ_MEDIA_VIDEO` on API 33+ and
  `READ_EXTERNAL_STORAGE` below that. The manifest change has not been made
  yet; the file picker route avoids the permission entirely.
- **The media stack.** `tools/android/build-deps.sh` cross-compiles the whole
  chain for arm64-v8a with the NDK: freetype 2.13.2, fribidi 1.0.13, harfbuzz
  8.3.0, openh264 2.4.1 (through meson, because its makefile does not survive
  this NDK) and libass 0.17.2, all static, plus FFmpeg 6.1.2 configured
  `--disable-gpl --enable-libopenh264` as **shared** libraries. FFmpeg is shared
  because its aarch64 assembly is position-independent code and will not go into
  a static archive the NDK linker accepts. The archives are stripped with
  `llvm-strip`. openh264 is C++, so its archive needs `-lc++_static -lc++abi`
  when the linker is invoked from C; the CMake target passes them.
- **Fonts.** Android has no fontconfig. The bundled fonts are Qt resources, so
  the shell unpacks them into the cache folder and hands that directory to libass
  as `fontDir`. Without it libass draws nothing, which is exactly what happened
  before the fonts were bundled.
- **MediaCodec.** Wired through FFmpeg's wrapper rather than a hand-written
  `AMediaCodec` loop: FFmpeg already handles the surface and byte-buffer modes
  and the avcC extradata, and a hand-rolled loop would be hundreds of lines that
  nothing in this repository can execute. CI proves the encoder is inside the
  APK's libavcodec; it cannot prove it encodes on a device, because no runner
  here has a hardware encoder or an emulator.
- **Packaging.** `androiddeployqt` emits an *unsigned* release APK, which cannot
  be installed. CI zipaligns it, signs it with a generated debug key, verifies
  the signature, uploads it, and publishes it as a release asset so there is a
  download link that needs no account. A real release needs a real keystore.
  ABI: arm64-v8a only, because each extra ABI multiplies the Qt and FFmpeg
  payload.
- **What has not run.** No Android binary from this project has been executed,
  on a device or an emulator. The media stack is linked, packaged and inspected;
  it is not proven to run.
- **Long exports.** An export used to die the moment the user left the app:
  Android freezes or kills an application with no visible activity, and the export
  is a thread inside that application. It is now held by a foreground service in
  the same process, `com.clipforge.studio.ExportService`, typed `dataSync`, with a
  low-importance notification carrying the progress and a partial wake lock so the
  encode keeps the CPU with the screen off. The C++ side is
  `src/ui/android_foreground.hpp`: the controller starts the service before the
  export thread, updates it in 5% steps, and stops it on every exit path including
  its own destructor. Off Android every call is a no-op.
- **The manifest is generated, not copied.** A manifest checked into this
  repository would drift from the Qt version in use and could ship an app that
  cannot start, because the placeholders `androiddeployqt` fills in (app name, lib
  name, version) live in Qt's own template. So `CMakeLists.txt` reads
  `src/android/templates/AndroidManifest.xml` out of the Qt install, injects the
  service element and its four permissions, and hands the result over as
  `QT_ANDROID_PACKAGE_SOURCE_DIR` together with the java sources. A missing
  template, or one without an `<application>` element, fails the configure rather
  than producing an APK without the service.
- **Where the export goes.** Not where the dialog says, because on Android the
  dialog does not give a path: `QAndroidPlatformFileDialogHelper` answers with
  `QUrl(uri.toString())`, a `content://` URI, and FFmpeg cannot open one. So on
  Android the export is written into the app's cache and `MediaPublisher` copies
  the finished file into shared storage afterwards: a MediaStore insert under
  `Movies/ClipForge` with `IS_PENDING` from Android 10, where no permission is
  needed and the gallery lists it, and a direct copy into the same folder on
  Android 6 to 9, which needs `WRITE_EXTERNAL_STORAGE` (declared with
  `maxSdkVersion="28"`) plus a media scan. The completion message names the
  location, and a failed copy is reported as a failed copy, not as a failed
  export. The subtitle export and a project copy take the same route into
  `Documents/ClipForge`, and opening a project copies the picked `content://` URI
  into the app before the engine reads it, since the engine reads paths. Desktop
  is untouched: there the dialog's path is the path.
- **What the service cannot do.** Swiping the task away destroys the activity, Qt
  ends the application, and a service in the same process ends with it. Surviving
  that needs the export in a separate process, which is not built. Nor is any of
  this executed: CI proves the declaration and the compiled class are in the APK,
  which is packaging, not behaviour.

### 7.2 Windows

- **Toolchain.** MSVC 2022, `/utf-8` so Arabic string literals in the shell
  survive the compiler's default code page.
- **Paths.** The engine treats paths as UTF-8 `std::string` and its path
  helpers accept both `/` and `\` as separators, so a project written on
  Windows opens on Android and the other way round. `std::ifstream` on MSVC accepts a narrow path only in the active
  code page, which is a real limitation for Arabic file names; the fix, when it
  matters, is a wide-character path overload in the Windows platform layer, not
  a change in the engine.
- **Media stack.** CI installs an LGPL FFmpeg and libass through vcpkg, builds
  `clipforge_export.exe` against them, and runs the export in the job. vcpkg
  names libass's import library `ass.lib`, so CMake searches for the library
  instead of assuming a file name, and the configure step prints what it found.
- **Packaging.** Built: `windeployqt` plus the FFmpeg DLLs and libass's
  dependencies next to `ClipForge.exe`, uploaded as the
  `clipforge-windows-folder` artifact (1379 files, 286.7 MiB unpacked). The job
  proves the folder is complete by running `clipforge_export.exe` from it with
  nothing but Windows on `PATH`. One defect was found and fixed here: vcpkg's
  libass package brought a second FFmpeg generation (`avcodec-61` beside our
  `avcodec-63`), so the staging step now keeps exactly the DLL names the LGPL
  FFmpeg ships and drops any other `av*`/`sw*` library. What is left of the size
  is `opengl32sw.dll` and `vc_redist.x64.exe`.

## 8. Build and CI

One `CMakeLists.txt` at the root. Options: `CLIPFORGE_BUILD_TESTS`,
`CLIPFORGE_BUILD_CLI`, `CLIPFORGE_BUILD_APP`, `CLIPFORGE_WITH_MEDIA` (the
FFmpeg/libass layer, on by default and skipped when the libraries are missing),
`CLIPFORGE_ALLOW_GPL_ENCODERS` (off, and turning it on makes the binary GPL), and
the platform dependency prefixes `CLIPFORGE_ANDROID_DEPS`, `CLIPFORGE_WINDOWS_DEPS`
and `CLIPFORGE_WINDOWS_LIBASS`. The app is built only when a Qt 6.5+ kit is
found, so the engine never depends on Qt or FFmpeg being installed.

Four CI jobs, all in `.github/workflows/ci.yml`:

| Job | Runner | What it proves | Qt source |
| --- | --- | --- | --- |
| Linux - engine build and tests (no Qt) | `ubuntu-latest` | The engine builds and all 812 checks pass with only g++ and CMake. A grep fails the job if engine sources include a Qt or FFmpeg header. | none |
| Linux - headless export (FFmpeg + libass) | `ubuntu-latest` | A test clip is probed, exported with a burned subtitle, ffprobed, and compared against a reference burn made by ffmpeg's own libass. A three-clip project with two gaps and a subtitle across a cut is exported and every cut is checked one frame either side. A cancelled export exits 2 and leaves no file. | none |
| Windows - Qt application (MSVC 2022) | `windows-2022` | Qt 6.8.3 through `aqtinstall`, the application compiles with MSVC, the engine tests pass on a second compiler, `clipforge_export.exe` produces and verifies an MP4, the same three-clip timeline test runs on MSVC, and a staged folder runs that export with nothing but Windows on `PATH`. | `aqtinstall` |
| Android - APK (arm64-v8a) | `ubuntu-latest` | The media stack is cross-compiled for arm64, the APK is built with Qt for Android and the NDK, the media symbols and FFmpeg libraries are found inside it, its libavcodec is checked for the MediaCodec encoder, and the APK is signed and published. | `aqtinstall` |

`aqtinstall` is used rather than a third-party installer action so the exact
Qt version, architecture and modules are visible in the log and pinned in one
place. Desktop and Android pins differ (6.8.3 and 6.7.3) because the Qt online
repository stops publishing Android binaries for the host at 6.7.x; the split is
declared in the workflow's `env:` block.

Why GitHub builds and not the development machine: the development machine has
no Qt 6, no Android SDK/NDK and no Windows compiler. A build that only exists on
one laptop proves nothing to anyone else.

## 9. Testing

`tests/harness.hpp` is 29 lines: a counter, a `CHECK` macro that records the
failure with its file and line, and a summary line. No framework, no
dependency.

| Executable | Checks | Covers |
| --- | --- | --- |
| `test_core` | 26 | Cue model, time parsing and formatting, RTL detection |
| `test_timeline` | 214 | Tracks, clips, overlap refusal, trim, split, ripple, snapping, `visibleAt` |
| `test_subtitles` | 199 | SRT and ASS round trip, BOM/CRLF/decimal variants, split/merge/clamp, ASS field order |
| `test_project` | 90 | `.cfs` round trip, v1 upgrade, atomic save, `.bak`, autosave, recovery order, relink |
| `test_undo` | 283 | Undo/redo correctness across timeline and subtitles, failed edits leaving no trace, depth limit |

812 checks, all passing on g++ 11.4 (Linux CI) and on MSVC (Windows CI).

What the tests do **not** cover, and nothing else does yet:

- the Qt shell: no UI test, no `QTest`, no run on a device;
- the APK: built, signed, never installed and never executed;
- performance: no timing assertions, so NFR-3 is unmeasured, and no export
  speed figure exists on any platform;
- the media path on Android: linked and packaged, never run.

The media path on Linux and Windows is covered by CI in a different way from the
engine tests: it runs a real export and checks the file. `tools/timeline_selftest.py`
builds three solid-colour clips, writes a real `.cfs` with two gaps and two
subtitle cues (one of them Arabic, one crossing both cuts), exports the project
and then reads the file back: container, duration, packet count, last frame time,
the colour inside every clip and gap, the colour one frame either side of every
cut, and the subtitle band on both sides of a cut. `tools/verify_export.py`
asks ffprobe for the container, duration and stream codecs, then decodes a frame
at subtitle time and looks at the subtitle band's peak luma against a reference
burn of the same ASS at the same time. Peak, not mean: a subtitle covering a
small part of the frame moves the mean by less than one unit, which is how a
silently unburned export passed an earlier version of the check.

## 10. Failure handling

| Situation | Behaviour |
| --- | --- |
| Edit would create an overlap | Refused, model untouched, caller gets `false` and shows a message |
| Save interrupted | Written to `.tmp`, renamed only after the text is parsed back; previous file kept as `.bak` |
| Project file corrupted | `recover()` falls back to `.bak`, then `.autosave`, and says which was used |
| Unknown project version | Refused with an error, never guessed |
| Missing media | Listed, relinkable one by one or by unique file name |
| ASS file with unknown sections | Preserved verbatim on write |

## 11. Risks

| Risk | Effect | Mitigation |
| --- | --- | --- |
| Qt licence (LGPLv3) on a closed store app | Distribution obligation | Ship Qt as shared libraries (default), document the replacement path, or buy a commercial licence before release |
| FFmpeg licence and codec patents | Cannot ship a GPL build; H.264/AAC patent fees are the distributor's | Prefer platform encoders; keep the build LGPL; decide before writing the encoder |
| APK size with Qt + FFmpeg | NFR-8 may be missed | arm64 only, shared Qt, trimmed FFmpeg, stripped archives. Measured 2026-12-29 with the media stack inside: 28.6 MiB signed |
| The Android foreground service is declared and compiled, never run | The export may still stop when the app goes to the background on a real phone, or the notification may not appear where `POST_NOTIFICATIONS` was refused | The first device test: start an export, press Home, come back, and see whether it finished |
| Android binaries never executed | The export may fail on a phone for a reason CI cannot see | Installing the published APK and running one export on a real device is the first thing the next stage should do |
| fribidi (LGPL) linked statically into the Android app | LGPL static linking needs a relink path before distribution | Open item: either ship fribidi as a shared library or provide the object files, decided before any release |
| Qt shell never run on a device | Interface bugs found late | Next stage starts by installing the CI APK on a phone |
| Android storage rules change per API level | Import breaks on new devices | Keep the copy-into-app-folder path as the fallback; add a descriptor layer for large files |
| Two Qt versions pinned (desktop 6.8.3, Android 6.7.3) | Divergence | Both are built on every push, so divergence fails CI immediately |

## 12. Stage plan

| Stage | Content | State |
| --- | --- | --- |
| 1 | Repository, engine, SRS, architecture, CMake, CI | Done |
| 2 | `src/media` probing and decoding, `src/render` subtitle burn and export to MP4 on Linux, Windows and Android; fonts bundled; installable APK | Done, with the Android gaps listed in 7.1 |
| 3 | MediaCodec on Android (wired, unproven), the Windows folder with its DLLs (built), installing the APK on a real phone and running one export, Media Foundation on Windows | In progress |
| 4 | Multi-clip render plan: several clips in order and gaps (built); compositing several video tracks and mixing several audio clips (not started) | In progress |
| 5 | Audio gain, fades and mixing | Not started |
| 6 | Thumbnails and waveforms on the timeline | Not started |
| 7 | Effects, transitions, keyframes, `.cfs` schema 3 | Not started |

## 13. Decisions recorded

| # | Decision | Why |
| --- | --- | --- |
| D-1 | Engine has no Qt, FFmpeg or platform dependency | Testability, one rule set for two platforms; enforced in CI |
| D-2 | Milliseconds as the only time unit in the model | Integer arithmetic, no drift, matches SRT; frame conversion belongs to the display layer |
| D-3 | No overlap inside a track, ever | Keeps `visibleAt()` unambiguous and export simple; the cost is that the UI must explain refusals |
| D-4 | One undo stack shared by timeline and subtitles | The user's mental model is one history, not one per panel |
| D-5 | Project file is JSON, hand-written reader/writer | No dependency, diffable, and the schema is documented byte for byte |
| D-6 | Save validates by re-parsing before replacing | A bug in the writer can never destroy the user's project |
| D-7 | Qt 6 with QML, not Qt Widgets | Touch targets on Android, and Qt Quick is the supported mobile path |
| D-8 | GitHub Actions builds every platform | The development machine cannot build Qt, Android or Windows |
| D-9 | `aqtinstall` instead of a prebuilt Qt action | The version, arch and modules are visible and pinned in the log |
| D-10 | openh264 for H.264, not `libx264` | `libx264` is GPL and would make the whole binary GPL; openh264 is BSD and builds the same way on all three platforms |
| D-11 | FFmpeg shared on Android, static elsewhere | Its aarch64 assembly is PIC-only and will not link into a static archive the NDK accepts |
| D-12 | Fonts shipped as files and handed to libass by directory | Android has no fontconfig; libass needs real font files to draw Arabic |
| D-13 | CI signs the APK with a generated debug key and publishes it as a release asset | An unsigned APK cannot be installed, and a release asset is a link that needs no GitHub account |
| D-14 | Verify a subtitle burn by peak luma of the subtitle band against a reference burn | A mean-luma check cannot see a subtitle that covers a small part of the frame |
| D-15 | MediaCodec through FFmpeg's `h264_mediacodec`, not a hand-written `AMediaCodec` loop | FFmpeg already handles the surface and byte-buffer modes and the extradata; a hand-rolled loop would be hundreds of lines nothing here can execute |
| D-16 | The export tries encoders in order and names the one it used | A phone that refuses MediaCodec still exports, and the log never has to be guessed at |
| D-17 | Frame and sample counts come from the timeline clock, never from the sources | A cut lands on the frame the project says it does, whatever the source frame rates are |
| D-18 | The exporter writes each packet's timestamp itself | openh264 numbers packets with its own counter, so trusting it made every gap vanish and moved every later cut |
