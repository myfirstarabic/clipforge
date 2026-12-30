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
# 430x880 is the size the layout is designed against, and it has to be 430x880 in
# density-independent pixels: with the emulator's 420 dpi, 430 physical pixels are a
# 164 dp wide screen, and the first attempt rendered a squeezed layout with the tab bar
# and the clip list pushed off the bottom. 160 dpi makes one pixel one dp.
adb shell wm size 430x880
adb shell wm density 160

# The emulator's own System UI times out under software emulation and puts an "isn't
# responding" dialog in front of the application, which then hides the interface from
# the screenshot and from the accessibility tree. That dialog belongs to the emulator,
# not to this application, so it is turned off rather than clicked through.
adb shell settings put global hide_error_dialogs 1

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
# Software emulation needs the time: the first run showed "Displayed ... +12s83ms" and
# the interface was still settling after that.
sleep 45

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
# The emulator's own System UI times out under software emulation and puts an "isn't
# responding" dialog in front of the application. hide_error_dialogs does not suppress
# it reliably. "Wait" dismisses it without killing anything, and the tree is read again
# afterwards so the tap still has something real to aim at.
if grep -qi "responding" ui.xml 2>/dev/null; then
    echo "an ANR dialog is in front; pressing Wait"
    python3 tools/pick_tap_target.py ui.xml "Wait" > dismiss.txt
    cat dismiss.txt
    if [ -s dismiss.txt ]; then
        read -r dx dy dlabel < dismiss.txt
        adb shell input tap "$dx" "$dy"
        sleep 6
        adb shell uiautomator dump /sdcard/ui.xml >/dev/null 2>&1
        adb pull /sdcard/ui.xml ui.xml >/dev/null 2>&1
        adb exec-out screencap -p > screen.png
        echo "screen.png replaced with the screen after dismissing the dialog"
    fi
fi

if [ ! -s ui.xml ]; then
    echo "no accessibility tree from the device; no tap performed"
else
    grep -o 'text="[^"]*"' ui.xml | head -40 > labels.txt
    echo "--- controls the system can see ---"
    cat labels.txt
    python3 tools/pick_tap_target.py ui.xml > tap-target.txt 2>&1
    # Qt Quick does not publish its labels to Android's accessibility tree, so the tree
    # came back with nothing but empty nodes and there was nothing to aim at. This
    # coordinate is not a guess: it is measured from the 430x880 render of this same
    # QML (ui-phone.png, tools/ui_snapshot.cpp), where the project tab sits at 363,654.
    if [ ! -s tap-target.txt ]; then
        echo "363 654 المشروع (measured from the 430x880 render)" > tap-target.txt
    fi
    echo "--- tap target ---"
    cat tap-target.txt
    if [ -s tap-target.txt ]; then
        read -r tapx tapy taplabel < tap-target.txt
        adb shell input tap "$tapx" "$tapy"
        echo "tapped '${taplabel}' at ${tapx},${tapy}"
        sleep 10
        adb exec-out screencap -p > screen-after-tap.png
        adb shell dumpsys window > windows-after-tap.txt
        adb logcat -d > logcat-after-tap.txt
        # A tap that changed nothing is not a working interface. The المشروع tab puts
        # "فتح مشروع" and the project counts on screen, so the tree is read again and
        # the two dumps are compared: if the panel did not switch, this says so instead
        # of reporting that a tap happened.
        adb shell uiautomator dump /sdcard/ui-after-tap.xml >/dev/null 2>&1
        adb pull /sdcard/ui-after-tap.xml ui-after-tap.xml >/dev/null 2>&1
        grep -o 'text="[^"]*"' ui-after-tap.xml 2>/dev/null | head -40 > labels-after-tap.txt
        echo "--- controls after the tap ---"
        cat labels-after-tap.txt 2>/dev/null
        if grep -q "فتح مشروع" labels-after-tap.txt 2>/dev/null; then
            echo "the tap changed the panel: the project tab is showing"
        elif [ "$(sha256sum < screen.png)" != "$(sha256sum < screen-after-tap.png)" ]; then
            echo "the screen changed after the tap (the tree has no labels to read, so the images are the evidence)"
        else
            echo "the screen is byte-identical after the tap: the tap changed nothing visible"
        fi
    fi
fi

echo "--- files ---"
ls -l *.png *.txt *.xml 2>/dev/null
