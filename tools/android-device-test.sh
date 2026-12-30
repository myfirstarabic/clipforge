#!/usr/bin/env bash
# Start the built APK in the emulator the workflow has just booted, and leave behind
# what a person needs to judge it: the logcat, the pid, a screenshot and the window
# that holds focus.
#
# This is a file and not an inline `script:` on purpose. The emulator action runs every
# line of an inline script in its own shell, so a variable set on one line is gone on
# the next: the first two attempts both ended in "/aapt2: not found" after a
# successful install, because BT was empty by the time it was used.
set +e

apk="${1:?usage: android-device-test.sh <apk>}"
SDK="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-/usr/local/lib/android/sdk}}"
BT="$(ls -d "$SDK"/build-tools/* 2>/dev/null | sort -V | tail -1)"
echo "sdk: ${SDK:-<unset>}"
echo "build tools: ${BT:-<none>}"

adb install -r "$apk"

# The package name comes from the APK when aapt2 can be found, and from the device
# otherwise. It is never assumed: a wrong guess here would look like a crash.
pkg=""
if [ -n "$BT" ] && [ -x "$BT/aapt2" ]; then
    pkg=$("$BT/aapt2" dump badging "$apk" | sed -n "s/^package: name='\([^']*\)'.*/\1/p" | head -1)
fi
if [ -z "$pkg" ]; then
    pkg=$(adb shell pm list packages 2>/dev/null \
        | sed -n 's/^package:\(.*[Cc]lip[Ff]orge.*\)$/\1/p' | head -1 | tr -d '\r')
fi
echo "package: ${pkg:-<not found>}"
if [ -z "$pkg" ]; then
    echo "::error::the package name could not be determined from the APK or the device"
    adb logcat -d > logcat.txt 2>/dev/null
    exit 1
fi

adb logcat -c
# monkey with the launcher category starts the app's own launcher activity, so the
# activity name does not have to be parsed out of the manifest.
adb shell monkey -p "$pkg" -c android.intent.category.LAUNCHER 1
sleep 25

adb logcat -d > logcat.txt
adb shell pidof "$pkg" > pid.txt
adb exec-out screencap -p > screen.png
adb shell dumpsys window > windows.txt

echo "--- process ---"
echo "pid: $(cat pid.txt)"
echo "--- focused window ---"
grep -E "mCurrentFocus|mFocusedApp" windows.txt | head -5
echo "--- screenshot ---"
ls -l screen.png
echo "--- what the application said ---"
grep -E "clipforge|ClipForge|Qt|QML|FATAL|AndroidRuntime|linker|libc  |DEBUG" logcat.txt | tail -150
echo "--- crash check ---"
if grep -q "FATAL EXCEPTION" logcat.txt; then
    echo "::error::the application crashed; the stack trace is in the job log and the logcat artifact"
    exit 1
fi
if [ ! -s pid.txt ]; then
    echo "::error::the application is not running after 25 seconds"
    exit 1
fi
echo "the application started and stayed up"
