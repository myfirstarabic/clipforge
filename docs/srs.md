# ClipForge Studio - Software Requirements Specification

Version 0.3.0 (stage 1). Written 2026-12-29.
This document describes what the product must do. It does not describe how; the
architecture document does that, and `docs/cfs-schema.md` defines the project
file byte format.

**Read the status column as the truth about the code, not as a plan.** Three
words are used, and they mean exactly this:

| Status | Meaning |
| --- | --- |
| **Built** | Code exists and is covered by tests that pass in CI on a plain Linux runner. |
| **Compiled** | Code exists and is compiled by CI for that platform, but no person has run it there yet. No behaviour is claimed. |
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

UC-1 to UC-6 are served by the engine today. UC-7 is designed and not built.
UC-8 is built at the engine level and wired into the shell, which has not been
run on a device yet.

## 4. System context and platforms

| Platform | Role | Status |
| --- | --- | --- |
| Android 6.0+ (API 23), arm64-v8a | Primary target | APK built by CI. Never installed on a device. |
| Windows 10/11 x64 | Desktop target for the same projects | Application compiled by CI. Never run. |
| Linux x64 | Development and CI only, engine and tests | Built and tested. |

The engine is platform-neutral and is the only part that is proven.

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
| FR-M4 | Read duration and streams with our own demuxer instead of a player object. | Designed (FR-M2/M3 move to `src/media` once it exists) |
| FR-M5 | Waveform and thumbnail strips on the timeline. | Designed |
| FR-M6 | Import from an Android `content://` URI directly. | Designed; the shell copies the file into app storage first, which is why the engine only sees real paths. |

### 5.6 Export and rendering (FR-E)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-E1 | Export the timeline to a video file with the clips in order and the gaps and cuts preserved. | Designed |
| FR-E2 | Burn the subtitle document into the exported video. | Designed |
| FR-E3 | Export subtitles as a sidecar SRT or ASS file. | Built |
| FR-E4 | Choose resolution, bitrate, frame rate and codec at export. | Designed |
| FR-E5 | Hardware-accelerated encode on Android (MediaCodec). | Designed |
| FR-E6 | The engine supplies the export decisions (which source range is needed at which output time, the subtitle text at each time) without doing any encoding itself. | Built (the queries); the encoder does not exist yet |

### 5.7 Audio (FR-A)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-A1 | Audio tracks and clips on the timeline. | Built (model only) |
| FR-A2 | Per-clip gain, fades in and out. | Designed |
| FR-A3 | Mix several audio clips into one stream for export. | Designed |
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
| FR-PL3 | An installable APK is produced for arm64-v8a. | Produced by CI |
| FR-PL4 | The application runs, plays video and edits a project on a real Android device. | Not verified. No person has run it. |
| FR-PL5 | The application runs on Windows. | Not verified. |
| FR-PL6 | A function that cannot work on a platform is documented with the reason and an alternative. | Required of every change; the platform READMEs record the current ones |

### 5.10 Interface (FR-UI)

| ID | Requirement | Status |
| --- | --- | --- |
| FR-UI1 | Arabic interface, right-to-left layout, Arabic subtitles aligned to the right. | Compiled: the QML uses Arabic labels and reads `hasRtl()` per cue. The layout itself has never been seen on a device. |
| FR-UI2 | Timeline view with tracks, clips, playhead, zoom and scroll. | Partly compiled: the QML shows a track selector, a clip list and a slider for the playhead. There is no graphical timeline strip yet. Designed. |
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
| NFR-7 | Arabic renders with a chosen, bundled font so the interface looks the same on every device. | Designed. Today the platform default font is used. |
| NFR-8 | The APK stays under 60 MB for arm64-v8a. | Measured on 2026-12-29: the arm64-v8a Release APK is 52,270,590 bytes (49.9 MiB), so the budget holds with Qt and Qt Multimedia in it. FFmpeg is not linked yet and will add to this. |
| NFR-9 | Text in the repository is UTF-8; the Windows build passes `/utf-8` to MSVC so Arabic string literals survive. | Built |

## 7. Licensing and compliance

| Item | Position |
| --- | --- |
| Qt 6 | Used under LGPLv3 for the open-source build. This forces dynamic linking of Qt and a way for the user to replace the Qt libraries; on Android that means shipping Qt as shared libraries in the APK, which Qt's own packaging does by default. A commercial Qt licence would remove that obligation. |
| FFmpeg (planned) | Not yet a dependency. If linked as LGPL, the build must avoid GPL-only components (for example `libx264`). H.264 encoding would then go through the platform encoder (MediaCodec on Android, Media Foundation on Windows) or through a licensed encoder. This decision is recorded in `docs/architecture.md` before any encoder code is written. |
| Codecs | Patent licensing for H.264/AAC is the distributor's responsibility and is not solved by an open-source licence. |

## 8. Acceptance criteria for this stage

This stage is complete when all of the following are true, and each one is
either proven by a CI run or reported as failing with its real error:

1. The engine builds and its tests pass on a plain Linux runner with no Qt.
   Proof: the `Linux - engine build and tests (no Qt)` job, 5 test executables,
   812 checks.
2. The Qt application compiles on Windows against a real Qt 6 installation.
   Proof: the `Windows - Qt application (MSVC 2022)` job producing `ClipForge.exe`.
3. An APK is produced for Android arm64-v8a.
   Proof: the `Android - APK (arm64-v8a)` job and its uploaded artifact.
4. The repository contains this specification, the architecture document and the
   project file schema.
5. Nothing in the repository claims a capability that the criteria above do not
   demonstrate.

All three criteria are met, with the run IDs and the errors that had to be fixed
to get there recorded in `docs/ci-status.md`. Criteria 2 and 3 prove that the
code compiles and packages; they say nothing about how the application behaves
when it runs, which is not claimed anywhere.

## 9. Open questions

| ID | Question | Why it matters |
| --- | --- | --- |
| Q-1 | Does the product need frame-accurate cuts at a project frame rate, or is millisecond editing enough? | It decides whether the model grows a frame rate field, and it changes trim and split behaviour. |
| Q-2 | Should export use the platform encoder (MediaCodec / Media Foundation) or FFmpeg? | It decides the licence position, the APK size and the quality ceiling. |
| Q-3 | Is the Windows build a real target with its own release, or a development convenience? | It decides how much platform code is worth writing. |
| Q-4 | Does the editor need to open more than one project at a time? | The document model and the recovery path both assume one. |
