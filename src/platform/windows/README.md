# src/platform/windows

Planned home of Windows-specific code: packaging with `windeployqt`, file
association for `.cfs`, and any Win32 call that cannot be expressed portably.

Status: **empty by design**. The current build needs nothing here: file dialogs
come from Qt, and paths are handled as UTF-8 `std::string` in the engine with
`/` separators. Windows CI compiles the same sources as Linux with no platform
branch.

Anything added here must keep the engine free of `#ifdef _WIN32`.
