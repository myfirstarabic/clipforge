# src/subtitles

The subtitle document: cue model, SubRip (SRT) and ASS/SSA readers and writers,
and the editing operations (shift, stretch, split, merge, clamp, renumber,
overlap and gap detection).

Status: **built and tested** (`tests/test_subtitles.cpp`, 199 checks plus the
cue model checks in `tests/test_core.cpp`).

Arabic and RTL: text is stored as UTF-8 and never reordered; `hasRtl()` tells
the UI which alignment to use; ASS `\N` maps to a hard line break and back.
ASS timing has 10 ms resolution, so values that are not a multiple of 10 ms are
rounded on write and the tests record that.
