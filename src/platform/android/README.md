# src/platform/android

Planned home of Android-specific code: `content://` URI import through the
storage access framework, scoped-storage handling, share intents, and keeping a
long export alive with a foreground service.

Status: **partly handled by the Qt shell, not by this directory**. Today the
Controller copies a picked file into the app's private media folder and stores a
relative path in the project (`Controller::importMedia`), which is why the engine
never needs a `content://` URI. The directory itself has no code yet.
