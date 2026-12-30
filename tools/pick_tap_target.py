#!/usr/bin/env python3
"""Pick one control to press from an Android accessibility dump.

Reads the XML written by `uiautomator dump` and prints "x y label" for the control
the device test should press: the first preferred control if one is on screen,
otherwise the first node that has a label at all. Printing nothing means there was
nothing to press, and the test says so instead of tapping a guessed coordinate.
"""
import re
import sys

PREFERRED = ["المشروع", "المقاطع", "الترجمة", "فتح", "حفظ", "تشغيل", "تصدير"]


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: pick_tap_target.py <ui.xml> [exact label]", file=sys.stderr)
        return 2
    wanted = sys.argv[2] if len(sys.argv) > 2 else None
    xml = open(sys.argv[1], encoding="utf-8", errors="replace").read()

    found = []
    for tag in re.findall(r"<node[^>]*>", xml):
        text = re.search(r'text="([^"]*)"', tag)
        bounds = re.search(r'bounds="\[(-?\d+),(-?\d+)\]\[(-?\d+),(-?\d+)\]"', tag)
        if not text or not bounds or not text.group(1).strip():
            continue
        x1, y1, x2, y2 = (int(bounds.group(i)) for i in range(1, 5))
        found.append((text.group(1).strip(), (x1 + x2) // 2, (y1 + y2) // 2))

    if wanted is not None:
        for label, cx, cy in found:
            if label == wanted:
                print(cx, cy, label)
                return 0
        return 0

    for want in PREFERRED:
        for label, cx, cy in found:
            if label == want:
                print(cx, cy, label)
                return 0
    if found:
        label, cx, cy = found[0]
        print(cx, cy, label)
    return 0


if __name__ == "__main__":
    sys.exit(main())
