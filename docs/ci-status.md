# CI status

Every build of this repository runs three GitHub Actions jobs. This file records
what actually happened, including the errors that were real, because a job that
has never failed has not told you anything yet.

Repository: <https://github.com/myfirstarabic/clipforge>
Workflow: `.github/workflows/ci.yml`

## Current state

Last recorded run: [run 52563392048](https://github.com/myfirstarabic/clipforge/actions/runs/52563392048)
on commit `eca932c`, 2026-12-29.

| Job | Result | What it proves |
| --- | --- | --- |
| `Linux - engine build and tests (no Qt)` | **pass** | g++ 11 + CMake build the engine, all 812 checks pass in 5 executables, and the engine sources include no Qt or FFmpeg header |
| `Windows - Qt application (MSVC 2022)` | **pass** | Qt 6.8.3 installed with aqtinstall, the Qt application compiles with MSVC 19.44, `ClipForge.exe` is produced, and all 812 checks pass on a second compiler |
| `Android - APK (arm64-v8a)` | **pass** | Qt 6.7.3 for Android + NDK 26.1.10909125 + JDK 17 build `ClipForge.apk`; the artifact `clipforge-apk` is 52,270,590 bytes (49.9 MiB) |

## How it got there

Four runs, three of them failures. Each failure was a real defect, not noise.

### Run 1 (`f559f05`) - two failures

**Windows, step `Configure`:**
```
CMake Error at CMakeLists.txt:2 (project):
  could not find any instance of Visual Studio.
```
The Visual Studio CMake generator found no installation on the hosted runner.
Fixed by pinning `windows-2022` and setting up the MSVC environment explicitly
with `ilammy/msvc-dev-cmd`, building with Ninja instead of the VS generator.

**Android, step `Run android-actions/setup-android@v3`:**
```
Warning: Failed to find package 'tools'
Error: The process '/usr/local/lib/android/sdk/cmdline-tools/16.0/bin/sdkmanager'
       failed with exit code 1
```
That action tries to install a `tools` package the SDK repository no longer
serves. Fixed by dropping the action and using the SDK already installed on the
runner image.

### Run 2 (`7c90282`) - two failures, both real code defects

**Windows, step `Build`:**
```
tests\test_project.cpp(17): error C2039: 'mkdir': is not a member of '`global namespace''
tests\test_project.cpp(17): error C3861: 'mkdir': identifier not found
```
`test_project.cpp` used POSIX `::mkdir` and a hard-coded `/tmp` path. Fixed with
`std::filesystem` and `std::filesystem::temp_directory_path()`.

**Android, step `Build the APK`:**
```
src/ui/controller.hpp:45:23: error: no viable overloaded '='
        project_.path = root_ + "/project.cfs";
src/ui/controller.hpp:112:35: error: 'this' argument to member function 'history'
        has type 'const cf::Project', but function is not marked const
```
A `QString` was assigned straight to `std::string` (libc++ has no such
conversion), and const accessors called the non-const `Project::history()`.
Fixed with an explicit `toStdString()` and a const overload of `history()`.

The same run also exposed a portability gap worth fixing rather than
documenting: the path helpers split only on `/`, so a project written on
Windows would not resolve its media elsewhere. `baseName`, `dirName`,
`stripTrailingSlashes` and the relative-path check now accept `\` as well, with
six new checks in `test_project` (84 -> 90 checks, 806 -> 812 in total).

### Run 3 (`c6e0c82`) - Windows green, Android failed in Gradle

**Android, step `Build the APK`:**
```
> Task :processReleaseResources FAILED
> Android resource linking failed
  aapt2 E ... ApkAssets.cpp:149] Failed to load resources table in APK
  '/usr/local/lib/android/sdk/platforms/android-36-ext19/android.jar'.
  error: failed to load include path .../platforms/android-36-ext19/android.jar
```
Gradle took the highest platform installed on the image - a preview platform,
`android-36-ext19` - as `compileSdk`, and aapt2 could not read its resource
table. Fixed by installing `platforms;android-34`, removing the other platform
directories in the job, and passing `-DANDROID_PLATFORM=android-34`.

### Run 4 (`eca932c`) - all three jobs pass

```
Linux   : pass
Windows : pass   ClipForge.exe produced, 5/5 test executables pass on MSVC
Android : pass   ClipForge.apk produced, artifact 52,270,590 bytes
```

## What is still not proven

- The APK has been built, never installed on a device. Nothing about how it
  behaves on a phone is known.
- The Windows executable has been built, never launched.
- No UI test exists; the QML interface is compiled, not exercised.
- No performance measurement. NFR-3 (200 clips + 500 cues under 200 ms) is
  unmeasured, and the APK size (49.9 MiB) is the only NFR-8 figure so far.
