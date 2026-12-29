# ClipForge Studio - Architecture

Version 0.3.0 (stage 1). Written 2026-12-29.
Companion documents: `docs/srs.md` (what the product must do) and
`docs/cfs-schema.md` (the project file byte format).

The same status words are used here as in the SRS: **Built** (code exists and
tests pass in CI), **Compiled** (CI builds it for that platform, nobody has run
it), **Designed** (specified, no code), **Out of scope**.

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
|  Media layer (planned)    src/media  src/audio  src/render    |  Designed
|  demux, decode, mix, encode                                   |
+---------------------------------------------------------------+
|  Platform layer (planned) src/platform/windows, .../android   |  Designed
+---------------------------------------------------------------+
```

Dependencies point downward only. The engine includes nothing from the layers
below it because it does not use them; the shell includes the engine and never
the reverse. CI enforces the first half of that with a grep that fails the build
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
| `src/media` | Demux, decode, probe, caches | Designed |
| `src/audio` | Gain, fades, mixing | Designed |
| `src/effects` | Effect graph, transitions, keyframes | Designed |
| `src/render` | Render graph, export plan, encoder driver | Designed |
| `src/platform/windows` | Windows-only packaging and integration | Designed |
| `src/platform/android` | `content://`, storage, foreground export | Designed |
| `tests` | 5 executables, 812 checks, no framework | Built |
| `tools` | `clipforge_cli`, the engine from a terminal | Built |
| `assets` | Icon, Arabic font, images | Empty |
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
open and save, and a relink button when media is missing. There is no graphical
timeline strip yet.

## 6. Media and render pipeline (designed, not built)

Nothing in this section exists. It is written down so the next stage has a
target and so the licence question is answered before code is written.

### 6.1 Layers

```
timeline query  ->  render plan  ->  decoder(s)  ->  frame stage  ->  encoder
(subtitles too)     (src/render)     (src/media)     (effects)        (platform)
```

1. **Render plan.** For an output time range, ask the timeline which clip is
   visible on each track and which source range is needed. This is arithmetic
   over data the engine already holds, and it belongs in `src/render` so it can
   be unit-tested without a decoder.
2. **Decode.** A `Decoder` interface returns frames by source timestamp, with a
   small LRU cache keyed by `(file, timestamp)`. Backed by FFmpeg's
   `libavformat`/`libavcodec` on both platforms.
3. **Frame stage.** Compositing, scaling and the effect graph. Straight
   `libswscale` and CPU work first; GPU paths only if measurement demands it.
4. **Subtitles.** Two routes, and the project should support both: write the
   cues to a temporary ASS file and let `libass` render them into the frame
   (accurate, needs libass), or mux a soft subtitle track into the container
   (cheap, but not burned in).
5. **Encode.** Either FFmpeg's encoders or the platform encoder (MediaCodec on
   Android, Media Foundation on Windows). See 6.3.

### 6.2 Threading

Designed model: one UI thread, one decode thread per active track with a bounded
queue, one encode thread, and a preview path that drops frames rather than
blocking. The engine stays single-threaded and is only ever called from the UI
thread; it holds no locks and no thread state, which is exactly what makes that
possible.

### 6.3 Encoder and licence position

FFmpeg is not a dependency today. When it becomes one, the build must stay
LGPL: that excludes GPL-only components such as `libx264`. Practical options, in
the order they will be tried:

1. Platform encoder: MediaCodec (Android) and Media Foundation (Windows). No
   extra licence obligation beyond the codec patent question, no APK size cost,
   hardware accelerated. Quality and available settings vary by device.
2. FFmpeg with a hardware encoder wrapper (`h264_mediacodec`, `h264_mf`), which
   gives FFmpeg's pipeline with the platform encoder underneath.
3. A licensed software encoder, if the first two cannot hit the quality target.

### 6.4 What the engine already provides for this

`Timeline::visibleAt(t)`, clip `{start, in, dur}`, `SubtitleList::textAtTime(t)`
and `SubtitleList::textAs(Format)` are the whole query surface a renderer needs.
Export is therefore a new consumer of existing, tested queries, not a rewrite of
the model.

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
- **Packaging.** Qt builds the APK through `androiddeployqt`, which
  `qt_add_executable` wires up. ABI: arm64-v8a only for now, because each extra
  ABI multiplies the Qt and FFmpeg payload.
- **Long exports.** A render that outlives the activity needs a foreground
  service. Designed.

### 7.2 Windows

- **Toolchain.** MSVC 2022, `/utf-8` so Arabic string literals in the shell
  survive the compiler's default code page.
- **Paths.** The engine treats paths as UTF-8 `std::string` and its path
  helpers accept both `/` and `\` as separators, so a project written on
  Windows opens on Android and the other way round. `std::ifstream` on MSVC accepts a narrow path only in the active
  code page, which is a real limitation for Arabic file names; the fix, when it
  matters, is a wide-character path overload in the Windows platform layer, not
  a change in the engine.
- **Packaging.** `windeployqt` for a distributable folder. Designed.

## 8. Build and CI

One `CMakeLists.txt` at the root. Three options: `CLIPFORGE_BUILD_TESTS`,
`CLIPFORGE_BUILD_CLI`, `CLIPFORGE_BUILD_APP`. The app is built only when a
Qt 6.5+ kit is found, so the engine never depends on Qt being installed.

Three CI jobs, all in `.github/workflows/ci.yml`:

| Job | Runner | What it proves | Qt source |
| --- | --- | --- | --- |
| Linux - engine build and tests | `ubuntu-latest` | The engine builds and all 812 checks pass with only g++ and CMake. A grep fails the job if engine sources include a Qt or FFmpeg header. | none |
| Windows - Qt application | `windows-latest` | The Qt application compiles with MSVC 2022 against a real Qt 6.8.3, and the engine tests pass on a second compiler. | `aqtinstall` |
| Android - APK | `ubuntu-latest` | An arm64-v8a APK is produced with Qt for Android, the NDK and JDK 17. | `aqtinstall` |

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
- the APK: built, never installed;
- performance: no timing assertions, so NFR-3 is unmeasured;
- the media path: it does not exist yet.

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
| APK size with Qt + FFmpeg | NFR-8 may be missed | arm64 only, shared Qt, trimmed FFmpeg build, measure early. First measurement: 49.9 MiB without FFmpeg |
| Qt shell never run on a device | Interface bugs found late | Next stage starts by installing the CI APK on a phone |
| Android storage rules change per API level | Import breaks on new devices | Keep the copy-into-app-folder path as the fallback; add a descriptor layer for large files |
| Two Qt versions pinned (desktop 6.8.3, Android 6.7.3) | Divergence | Both are built on every push, so divergence fails CI immediately |

## 12. Stage plan

| Stage | Content | State |
| --- | --- | --- |
| 1 | Repository, engine, SRS, architecture, CMake, three CI jobs | This stage |
| 2 | Install the CI APK on a real phone; fix what the first real run exposes; graphical timeline strip | Not started |
| 3 | `src/media`: FFmpeg demux and decode, real duration probing, thumbnails and waveforms | Not started |
| 4 | Export: render plan, encode, subtitle burn-in | Not started |
| 5 | Audio gain, fades and mixing | Not started |
| 6 | Effects, transitions, keyframes, `.cfs` schema 3 | Not started |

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
