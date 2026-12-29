# src/ui

The Qt 6 / QML shell: `main.cpp` (application entry), `controller.hpp` (the
only place where Qt meets the engine) and `Main.qml` (the interface).

Status: **compiles in CI on Windows and is packaged into an APK on Android**;
it has not yet been run by a person on a real device, so no UI behaviour is
claimed as verified. Every operation in `Controller` is a single call into
`cf::Project`, so the behaviour behind the interface is the tested engine.

Preview playback uses `QMediaPlayer` (Qt Multimedia). The engine does not
decode anything.
