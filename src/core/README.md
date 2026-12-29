# src/core

Cross-cutting engine services that every other module may use.

Status: **built**. `undo.hpp` holds `cf::CommandStack`, the single undo/redo
history shared by the timeline and the subtitle document (default depth 200
commands, configurable). It is header-only and covered by `tests/test_undo.cpp`
(283 checks).

Nothing in this directory may include Qt, FFmpeg or a platform header.
