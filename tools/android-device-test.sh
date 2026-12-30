#!/usr/bin/env bash
# Start the built APK in the emulator the workflow has just booted, press one real
# control in it, and leave behind what a person needs to judge it: the logcat, the
# pid, screenshots and the window that holds focus.
#
# This is a file and not an inline `script:` on purpose. The emulator action runs every
# line of an inline script in its own shell, so a variable set on one line is gone on
# the next: two attempts both ended in "/aapt2: not found" after a successful install.
set +e

apk="${1:?usage: android-device-test.sh <apk>}"
SDK="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-/usr/local/lib/android/sdk}}"
BT="$(ls -d "$SDK"/build-tools/* 2>/dev/null | sort -V | tail -1)"
echo "sdk: ${SDK:-<unset>}"
echo "build tools: ${BT:-<none>}"

# The layout this application is built for: the phone size the interface was designed
# against. The emulator's own screen is smaller, and a screenshot of a squeezed layout
# would answer a different question than the one being asked.
adb shell wm size 430x880
adb shell wm density 420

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
sleep 30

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
grep -E "clipforge|ClipForge|Qt|QML|qml|FATAL|AndroidRuntime|linker|libc  |DEBUG" logcat.txt | tail -150
echo "--- crash check ---"
if grep -q "FATAL EXCEPTION" logcat.txt; then
    echo "::error::the application crashed; the stack trace is in the job log and the logcat artifact"
    exit 1
fi
if [ ! -s pid.txt ]; then
    echo "::error::the application is not running after 30 seconds"
    exit 1
fi
echo "the application started and stayed up"

# --- one real interaction -----------------------------------------------------------
# Driven by what Android's accessibility tree says is on screen, not by a guessed
# coordinate: a tap at a coordinate nobody verified proves nothing. An "isn't
# responding" dialog belongs to another app, and a tap inside it can kill this one,
# so the tap is skipped while one is in the way.
adb shell uiautomator dump /sdcard/ui.xml >/dev/null 2>&1
adb pull /sdcard/ui.xml ui.xml >/dev/null 2>&1
if [ ! -s ui.xml ]; then
    echo "no accessibility tree from the device; no tap performed"
elif grep -qi "responding" ui.xml; then
    echo "an ANR dialog is on screen; no tap performed"
    grep -o 'text="[^"]*"' ui.xml | head -10
else
    grep -o 'text="[^"]*"' ui.xml | head -40 > labels.txt
    echo "--- controls the system can see ---"
    cat labels.txt
    python3 tools/pick_tap_target.py ui.xml > tap-target.txt 2>&1
    echo "--- tap target ---"
    cat tap-target.txt
    if [ -s tap-target.txt ]; then
        read -r tapx tapy taplabel < tap-target.txt
        adb shell input tap "$tapx" "$tapy"
        echo "tapped '${taplabel}' at ${tapx},${tapy}"
        sleep 8
        adb exec-out screencap -p > screen-after-tap.png
        adb shell dumpsys window > windows-after-tap.txt
        adb logcat -d > logcat-after-tap.txt
    fi
fi

echo "--- files ---"
ls -l *.png *.txt *.xml 2>/dev/null
