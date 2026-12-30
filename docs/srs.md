# ClipForge Studio - Software Requirements Specification

Version 0.4.0 (stage 2). Written 2026-12-29, revised 2026-12-29 for the media
and export stage.
This document describes what the product must do. It does not describe how; the
architecture document does that, and `docs/cfs-schema.md` defines the project
file byte format.

**Read the status column as the truth about the code, not as a plan.** Three
words are used, and they mean exactly this:

| Status | Meaning |
| --- | --- |
| **Built** | Code exists and is covered by tests that pass in CI on a plain Linux runner. |
| **Compiled** | Code exists and is compiled by CI for that platform, but no person has run it there yet. No behaviour is claimed. |
| **Run in CI** | Code exists, CI executes it headlessly and asserts on a real output file. Stronger than Compiled, still short of a person running it on the target device. |
| **Designed** | Specified in this document, no code written. |
| **Out of scope** | Not planned for this product. |

Nothing in this document is marked Built unless a test proves it.

---

## 1. Purpose and scope

ClipForge Studio is a video editor for Android phones, with a Windows desktop
build for the same project files. Its user edits clips on a timeline, imports
and edits Arabic subtitles (SRT and ASS), saves the work in a single portable
project file, and exports the result.

The product is split in two halves:

1. **The engine** - a pure C++17 library with no Qt, no FFmpeg and no platform
   API. It owns the timeline, the subtitle document, the project file and the
   undo history. It is the part that decides what an edit means.
2. **The shell** - a Qt 6 / QML application that renders the interface, plays
   preview media and talks to the platform. It contains no editing rules.

This split exists so that the rules can be tested on any machine with a C++
compiler, and so that the same rules serve Android and Windows.

## 2. Definitions

| Term | Meaning |
| --- | --- |
| Project | One `.cfs` document: tracks, clips, marks, playhead and the subtitle document. |
| Track | A horizontal lane of clips, of kind video, audio or subtitle. |
| Clip | A reference to a media file plus a source in-point and a duration. |
| Timeline time | Milliseconds from the start of the project. |
| Source time | Milliseconds from the start of a media file. |
| Cue | One subtitle entry: start, end, text, optional style name. |
| Engine | The C++17 library in `src/core`, `src/timeline`, `src/project`, `src/subtitles`. |
| Shell | The Qt/QML application in `src/ui`. |

## 3. Users and use cases

Primary user: an Arabic-speaking editor working on a phone, cutting short
videos and adding Arabic subtitles, often offline.

| ID | Use case |
| --- | --- |
| UC-1 | Import several video files and arrange them on a timeline. |
| UC-2 | Trim and split clips, and close the gap left by a deletion. |
| UC-3 | Import an existing Arabic SRT, adjust timing, export it again unchanged in content. |
| UC-4 | Save the project, close the app, reopen it later and continue. |
| UC-5 | Move the project folder to another device and have it still open. |
| UC-6 | Undo a chain of edits across both the timeline and the subtitles. |
| UC-7 | Export the finished video with subtitles burned in. |
| UC-8 | Recover work after the app was killed mid-edit. |

UC-1 to UC-6 are served by the engine today. UC-7 is built: the first visible
video track exports in order, with the gaps between clips rendered as black
frames and silence and the subtitles burned at their timeline time, and it is
proven by CI on Linux and Windows with a colour check on the frame either side of
every cut. Compositing several video tracks and mixing several audio clips are
not built. UC-8 is built at the engine level and wired into the
shell, which has not been run on a device yet.

## 4. System context and platforms

| Platform | Role | Status |
| --- | --- | --- |
| Android 6.0+ (API 23), arm64-v8a | Primary target | A signed, installable APK is built and published by CI. The media stack is linked into it and the arm64 export tool is built, but neither the app nor the export has ever run on a phone or an emulator. |
| Windows 10/11 x64 | Desktop target for the same projects | The application compiles with MSVC, and the export runs headlessly in CI and produces a checked MP4. The window itself has never been opened. |
| Linux x64 | Development and CI | Engine and tests built and tested; the export runs headlessly in CI and is the reference platform for the media layer. |

The engine is platform-neutral and carries the deepest tests. The media and
export layer is proven by CI on Linux and Windows and only compiled on Android.

## 5. Functional requirements

### 5.1 Project file (FR-P)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-P1 | The project is one UTF-8 JSON file with the format name `clipforge-project` and a schema version. | Built |
| FR-P2 | The writer produces byte-identical output for the same project (round trip). | Built |
| FR-P3 | Media paths under the project folder are stored relative to it, so the folder can be moved. | Built |
| FR-P4 | Saving validates the text before replacing the file, keeps the previous version as `.bak`, and writes through a temporary file so a crash cannot leave a half file. | Built |
| FR-P5 | Opening tries the project, then `.bak`, then `.autosave`, and reports which one was used. | Built |
| FR-P6 | A schema version newer than the build knows is refused with an error instead of guessed at. | Built |
| FR-P7 | Version 1 files (0.1) are read and upgraded in memory. | Built |
| FR-P8 | Missing media files are detected and can be relinked individually or automatically by unique file name. | Built |
| FR-P9 | One project open at a time. | Built (by design of the document model) |
| FR-P10 | Cloud sync of projects. | Out of scope |

### 5.2 Timeline (FR-T)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-T1 | Tracks of kind video, audio or subtitle; add, remove, rename, lock, mute, hide. | Built |
| FR-T2 | A clip has a timeline start, a source in-point and a duration; it plays `[in, in+dur)` of its file. | Built |
| FR-T3 | Within one track no two clips overlap. Every mutator refuses an edit that would overlap and changes nothing. | Built |
| FR-T4 | Add, remove, remove-and-close-gap (ripple), move within and across tracks, trim from the head (moving the source in-point with it), trim from the tail, split at a time. | Built |
| FR-T5 | Split every unlocked track at the playhead in one action. | Built |
| FR-T6 | Snapping to clip edges, the playhead and marks, with a configurable threshold in milliseconds. | Built |
| FR-T7 | Query what is visible on every track at a given time, honouring hidden tracks and track order. | Built |
| FR-T8 | Report overlapping clips in a loaded file. | Built |
| FR-T9 | Marks on the timeline. | Built |
| FR-T10 | Frame-accurate editing. | Out of scope for the engine: all times are integer milliseconds and the display layer converts. |
| FR-T11 | Nested sequences, multicam, or more than one timeline in a project. | Out of scope |

### 5.3 Subtitles (FR-S)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-S1 | Read and write SubRip with BOM and without, CRLF and LF, comma or dot decimals, one- or two-digit hours, position data after the arrow, and multi-line cues. | Built |
| FR-S2 | Read and write ASS/SSA including `[Script Info]`, `[V4+ Styles]`, `[V4 Styles]`, `Dialogue:` and `Comment:` events, field order taken from the file's own `Format:` line, and unknown sections preserved. | Built |
| FR-S3 | Reading then writing a valid file reproduces it byte for byte. | Built |
| FR-S4 | Arabic text is stored as UTF-8 and never reordered; the document reports whether a cue contains right-to-left text so the UI can align it. | Built |
| FR-S5 | Operations: shift all, stretch to a new end, split at a time (preferring a line break, then a space, never inside an override tag such as `{\an8}`), merge adjacent cues within a maximum gap, clamp to a range, detect overlaps, detect gaps, renumber. | Built |
| FR-S6 | The subtitle document shares the project's single undo history. | Built |
| FR-S7 | Cue-level style, position and karaoke editing beyond the stored style name. | Designed |
| FR-S8 | Automatic transcription of speech to subtitles. | Out of scope |

### 5.4 Undo and redo (FR-U)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-U1 | One history for the timeline and the subtitles, so undo walks back through both in the order the edits happened. | Built |
| FR-U2 | Undo restores the exact previous state, including identifiers. | Built |
| FR-U3 | A failed edit records nothing. | Built |
| FR-U4 | Configurable maximum depth, default 200 commands. | Built |
| FR-U5 | History survives saving and reopening. | Out of scope for 0.x: the history is in memory only. |

### 5.5 Media import and preview (FR-M)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-M1 | Import a picked video or audio file into the project's media folder and store a relative path. | Compiled (Qt shell) |
| FR-M2 | Probe the duration of an imported file so the clip can be created with the right length. | Compiled (Qt shell, `QMediaPlayer`) |
| FR-M3 | Play the clip under the playhead in the preview. | Compiled (Qt shell, `QMediaPlayer`) |
| FR-M4 | Read duration and streams with our own demuxer instead of a player object. | Built in `src/media` on libavformat: duration, frame size, frame rate, codecs, sample rate and channels. The export path uses it; the preview in the Qt shell still asks `QMediaPlayer`. |
| FR-M5 | Waveform and thumbnail strips on the timeline. | Designed |
| FR-M6 | Import from an Android `content://` URI directly. | Designed; the shell copies the file into app storage first, which is why the engine only sees real paths. |

### 5.6 Export and rendering (FR-E)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-E1 | Export the timeline to a video file with the clips in order and the gaps and cuts preserved. | Built: `exportTimeline` walks the timeline frame by frame, fills the gaps, and composites every visible video track. Proven in CI on Linux and Windows by a project with three clips, two gaps, a second video track on top, and a colour check one frame either side of every cut. |
| FR-E9 | A gap in the timeline exports as black frames and silence of the right length. | Built and proven: the frame inside each gap is black, and the total duration matches the timeline to the frame. |
| FR-E10 | The exported frame numbering follows the timeline, not the encoder's own counter. | Built: the exporter overrides every packet's timestamp with the frame index it sent, because openh264 numbers packets itself. |
| FR-E12 | Export the whole timeline or a range of it. | Built: `cf::ExportOptions` carries the range, `planTimelineExport()` cuts the clips to it and keeps each piece's place inside its clip so the fades stay where the user put them. Proven in CI by exporting 1.0-3.0 s of the test project and checking the duration, the frame count and the pictures the range lands on. |
| FR-E11 | Two visible video tracks composite with a rule the user can see. | Built: the later track in the project's track list is drawn on top, and a lower track shows through wherever the higher one has no clip. No blending and no per-clip opacity. Proven in CI: 5.5 s is the upper track's picture, 6.2 s is the lower one again. |
| FR-E2 | Burn the subtitle document into the exported video. | Built and run in CI on Linux and Windows: libass draws the cues into every frame before encoding, and CI extracts a frame at subtitle time and fails if the pixels did not change. |
| FR-E3 | Export subtitles as a sidecar SRT or ASS file. | Built |
| FR-E4 | Choose resolution, bitrate, frame rate and codec at export. | Built for resolution (source or a preset), frame rate, video bitrate and audio bitrate, in the command line and in the interface's export panel. The codec is fixed to H.264 in MP4. |
| FR-E5 | Hardware-accelerated encode on Android (MediaCodec). | Wired, not proven: the Android FFmpeg is built with `--enable-mediacodec`, the export asks for `h264_mediacodec` before openh264, and CI checks that the encoder is inside the APK's libavcodec. No Android binary has been executed, so how fast it is on a phone is unmeasured. |
| FR-E13 | Hardware-accelerated encode on Windows (Media Foundation). | Built and run in CI: the Windows export asks for `h264_mf` first and the job's log shows the encoder it used ("video: 640x360 at 25 fps, encoder h264_mf", MFT name "H264 Encoder MFT"), with the same MP4 and subtitle checks passing. Whether the MFT that answered was hardware or software is the machine's choice, not something the log can promise. |
| FR-E14 | An export keeps running when the user leaves the app (Android). | Built and packaged, not run: a foreground service in the app's own process holds the export through another app or a locked screen, with a progress notification and a wake lock, started before the export thread and stopped on every exit path. CI reads the packaged manifest and the dex out of the built APK and fails if the service, its `dataSync` type or its permissions are missing. Swiping the task away still ends the application, and no Android binary has been executed. |
| FR-E15 | The exported file, and the other files the app writes, can be found on the phone. | Built and packaged, not run: Qt's Android save dialog returns a `content://` URI (`QAndroidPlatformFileDialogHelper` answers with `QUrl(uri.toString())`), which FFmpeg cannot open, so on Android the export is written inside the app and then copied to `Movies/ClipForge` — through MediaStore from Android 10, directly with `WRITE_EXTERNAL_STORAGE` below that — and the completion message names the location. The same route covers the subtitle export and a project copy (into `Documents/ClipForge`), and opening a project copies the picked `content://` URI into the app before the engine reads it. CI checks the permission in the packaged manifest, both java classes in `classes.dex`, and their methods. |
| FR-E6 | The engine supplies the export decisions (which source range is needed at which output time, the subtitle text at each time) without doing any encoding itself. | Built |
| FR-E7 | Cancelling an export stops it and leaves no output file. | Built and run in CI: the process exits with code 2 and CI asserts the file is absent. |
| FR-E8 | Export progress that reflects real frames written. | Built: the callback reports encoded frames over the expected count, and the Qt shell shows it while the export runs on its own thread. |

### 5.7 Audio (FR-A)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-A1 | Audio tracks and clips on the timeline. | Built, and now heard: the clips on those tracks reach the exported file. |
| FR-A2 | Per-clip gain, fades in and out. | Built: `Clip::gain`, `fadeInMs` and `fadeOutMs` in the model and in `.cfs` schema 3, applied sample by sample by the mixer. Proven in CI by measuring the amplitude of each tone in the exported file. |
| FR-A5 | Per-track gain. | Built: `Track::gain`, clamped to `[0, 4]` like the clip gain, multiplied into every clip on the track. |
| FR-A3 | Mix several audio clips into one stream for export. | Built: every visible, unmuted track's clips are decoded and summed into one stereo stream at 48 kHz, clipped at full scale. Proven in CI by two tones on two tracks, one at half gain, measured out of the exported file. |
| FR-A4 | Several audio channels inside one clip. | Out of scope for 0.x |

### 5.8 Effects and transitions (FR-F)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-F1 | Per-clip colour and geometry effects stored in the project file. | Designed |
| FR-F2 | Transitions between adjacent clips. | Designed |
| FR-F3 | A keyframe model for effect parameters. | Designed |
| FR-F4 | Any effect in the current build. | None exist. `.cfs` schema 2 has no place for them, and the loader refuses what it does not know rather than dropping it. |

### 5.9 Platform behaviour (FR-PL)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-PL1 | The engine builds and its tests pass with no Qt, no FFmpeg and no platform SDK. | Built, enforced by a CI check that greps the engine for such headers |
| FR-PL2 | The Qt application compiles on Windows with MSVC. | Compiled by CI |
| FR-PL3 | An installable APK is produced for arm64-v8a. | Built: CI zipaligns it, signs it with a generated debug key, verifies the signature, and publishes it as a release asset. |
| FR-PL4 | The application runs, plays video and edits a project on a real Android device. | Not verified. No person has run it. |
| FR-PL5 | The application runs on Windows. | Not verified. |
| FR-PL6 | A function that cannot work on a platform is documented with the reason and an alternative. | Required of every change; the platform READMEs record the current ones |
| FR-PL7 | The export produces a valid MP4 with a burned subtitle, proven without a person watching. | Built and run in CI on Linux and Windows: ffprobe checks the container, duration, H.264 and AAC, and a pixel check proves the subtitle is on the frame. |
| FR-PL8 | The same export works on Android. | Compiled only: the arm64 export tool, the media libraries and FFmpeg's MediaCodec wrapper are built and linked into the APK, but no Android binary has ever been executed. |
| FR-PL9 | The Windows application ships as a folder that runs on a machine without the build tools. | Built: CI stages `windeployqt`'s output plus the FFmpeg DLLs and libass's dependencies, drops the second FFmpeg generation that vcpkg's libass brought, and runs the export from that folder with nothing but Windows on `PATH`. 1379 files, 286.7 MiB. |

### 5.10 Interface (FR-UI)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-UI1 | Arabic interface, right-to-left layout, Arabic subtitles aligned to the right. | Built and seen: the interface is rendered offscreen in CI on every push and the images are inspected. Arabic shapes and joins correctly, the labels read right to left, and the cues align per `hasRtl()`. Seen in an image, still not on a device. |
| FR-UI6 | A layout where every control is reachable on a 430x880 phone without scrolling the page. | Built and seen in the offscreen render: a fixed bar at the top with the project, a fixed bar at the bottom with the export, the preview, the strip at about a third of the height with the cut tools under it, and one of three tabs for the clips, the subtitles and the project. Only the list inside a tab scrolls. |
| FR-UI2 | Timeline view with tracks, clips, playhead, zoom and scroll. | Built and seen: `src/ui/TimelineView.qml` draws one row per track, each clip as a block with its name and length, a playhead, drag to move, edge drag to trim, a zoom slider, horizontal scrolling and the export range. The offscreen render shows four tracks with their clips. Until this stage it drew nothing at all: its model was connected with `app: app`, which assigned the property to itself. |
| FR-UI3 | Preview area with the current frame. | Compiled (`VideoOutput` fed by `QMediaPlayer`). |
| FR-UI4 | Subtitle list editor with in-place text editing. | Designed. The current QML lists cues and can jump to one; it does not edit text. |
| FR-UI5 | Every action reachable without a keyboard. | Designed |

## 6. Non-functional requirements

| ID | Requirement | Status |
| --- | --- | --- |
| NFR-1 | The engine has no third-party dependency: C++17 standard library only. | Built and checked in CI |
| NFR-2 | All engine times are integer milliseconds; no floating-point time arithmetic in the model. | Built |
| NFR-3 | A project with 200 clips and 500 cues loads in under 200 ms on a mid-range phone. | Not measured. No performance test exists. |
| NFR-4 | A save is atomic: a crash never leaves a truncated project. | Built |
| NFR-5 | The application works fully offline. | Built at engine level; the app makes no network call. |
| NFR-6 | No user data leaves the device. No analytics, no crash reporting, no account. | Built by absence |
| NFR-7 | Arabic renders with a chosen, bundled font so the interface looks the same on every device. | Built for burned subtitles: `assets/fonts` ships DejaVu Sans and Noto Sans Arabic, they are compiled into the binary as Qt resources, unpacked to the cache folder on Android, and handed to libass as a font directory. The interface itself still uses the platform default font. |
| NFR-8 | The APK stays under 60 MB for arm64-v8a. | Measured on 2026-12-29 with the media stack inside: the signed arm64-v8a APK is 29,945,059 bytes (28.6 MiB). The 49.9 MiB in the stage-1 record was the unsigned build before the ARM libraries were stripped with `llvm-strip`. |
| NFR-9 | Text in the repository is UTF-8; the Windows build passes `/utf-8` to MSVC so Arabic string literals survive. | Built |

## 7. Licensing and compliance

| Item | Position |
| --- | --- |
| Qt 6 | Used under LGPLv3 for the open-source build. This forces dynamic linking of Qt and a way for the user to replace the Qt libraries; on Android that means shipping Qt as shared libraries in the APK, which Qt's own packaging does by default. A commercial Qt licence would remove that obligation. |
| FFmpeg 6.1.2 | A dependency now, built by CI as LGPL (`--disable-gpl --enable-libopenh264`) and shipped as shared libraries on Android and as DLLs on Windows. No GPL-only component is linked: `libx264` exists only behind `-DCLIPFORGE_ALLOW_GPL_ENCODERS=ON`, which no build in this repository sets. |
| openh264 2.4.1 | Cisco's BSD-licensed H.264 encoder, and the software encoder every build uses today. Cisco's binary distribution carries its own patent-royalty arrangement; a distributor shipping it should read that notice. |
| libass 0.17.2 (ISC), freetype (FTL), harfbuzz (MIT) | Subtitle shaping and drawing. Permissive licences, linked into the application. |
| fribidi 1.0.13 (LGPL) | Linked statically into the app library on Android. LGPL static linking needs a relink path or a shared build before any distribution; this is an open item, recorded in `docs/architecture.md`, not resolved. |
| Codecs | Patent licensing for H.264/AAC is the distributor's responsibility and is not solved by an open-source licence. |

## 8. Acceptance criteria for this stage

The media and export stage is complete when all of the following are true, and
each one is either proven by a CI run or reported as failing with its real
error:

1. The engine still builds and its tests still pass with no Qt, no FFmpeg and no
   platform SDK. Proof: the `Linux - engine build and tests (no Qt)` job, 812
   checks in 5 executables.
2. A source file is probed through our own demuxer, not a player object. Proof:
   `clipforge_export probe` prints duration, size, frame rate and codecs.
3. A clip is cut and exported to an MP4 that opens, with the subtitle burned in.
   Proof: the `Linux - headless export` job and the Windows export step. ffprobe
   confirms the container, the duration, an H.264 video stream and an AAC audio
   stream; a frame is extracted at subtitle time and compared with a reference
   burn made by ffmpeg's own libass, so a silently unburned subtitle fails.
4. Cancelling an export leaves no file. Proof: the same job asserts exit code 2
   and the absence of the output path.
5. The Android build carries the same media stack. Proof: the `Android - APK`
   job finds libass, freetype and libavcodec symbols referenced by the app
   library, finds the arm64 `clipforge_export` binary, and finds the FFmpeg
   shared libraries inside the APK.
6. The APK can be installed by a person. Proof: it is zipaligned and signed, the
   signature is verified, and the file is published as a release asset.
7. A timeline of several clips exports with its gaps and its cuts on the frame
   the project says. Proof: `tools/timeline_selftest.py`, run on Linux and
   Windows, builds three clips and two gaps, exports the project, and checks the
   container, the duration, the packet count, the last frame time, the colour
   inside every clip and gap, the colour one frame either side of every cut, and
   the subtitle band on both sides of a cut.
7. Nothing in the repository claims a capability these criteria do not
   demonstrate.

Criteria 1 to 7 are met; the run IDs and the errors that had to be fixed are in
`docs/ci-status.md`. Criteria 3 to 5 prove the code runs and produces a correct
file on Linux and Windows. They do not prove anything about a phone: no Android
binary in this project has been executed, and that is stated wherever the
Android build is mentioned.

## 9. Open questions

| ID | Question | Why it matters |
| --- | --- | --- |
| Q-1 | Does the product need frame-accurate cuts at a project frame rate, or is millisecond editing enough? | It decides whether the model grows a frame rate field, and it changes trim and split behaviour. |
| Q-2 | Should export use the platform encoder (MediaCodec / Media Foundation) or a software encoder? | Partly answered: openh264 on the CPU is what ships, because it builds the same way on both platforms and keeps the licence clean. MediaCodec is the next step for speed on a phone; the measurement that would justify it does not exist yet. |
| Q-3 | Is the Windows build a real target with its own release, or a development convenience? | It decides how much platform code is worth writing. |
| Q-4 | Does the editor need to open more than one project at a time? | The document model and the recovery path both assume one. |
