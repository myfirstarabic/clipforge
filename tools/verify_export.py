#!/usr/bin/env python3
"""Independent check that an export is a real MP4 with the subtitle burned in.

Uses ffprobe and ffmpeg only, so it never trusts the code under test. It fails
the build when:
  * the container is not MP4,
  * the duration is not what was asked for,
  * the video is not H.264 at the requested size,
  * there is no audio stream,
  * the subtitle band did not get brighter than the same band in the source,
    which is what a burned-in subtitle does and an unburned one does not.
"""
import argparse
import json
import subprocess
import sys


def run(cmd):
    proc = subprocess.run(cmd, capture_output=True, text=True)
    return proc.returncode, proc.stdout, proc.stderr


def fail(message):
    print("FAIL: " + message)
    sys.exit(1)


def probe(path):
    code, out, err = run([
        "ffprobe", "-v", "error", "-show_entries",
        "format=duration,format_name:stream=codec_type,codec_name,width,height",
        "-of", "json", path,
    ])
    if code != 0:
        fail("ffprobe cannot read %s: %s" % (path, err.strip()))
    return json.loads(out)


def band_luma(path, seconds, width, height):
    """Mean luma of the subtitle band at a given time, via signalstats."""
    band_h = int(height * 0.28)
    band_y = int(height * 0.70)
    vf = "crop=%d:%d:0:%d,signalstats,metadata=mode=print:file=-" % (width, band_h, band_y)
    code, out, err = run([
        "ffmpeg", "-v", "error", "-ss", "%.3f" % seconds, "-i", path, "-frames:v", "1",
        "-vf", vf, "-f", "null", "-",
    ])
    for line in (out + "\n" + err).splitlines():
        if "signalstats.YAVG" in line and "=" in line:
            try:
                return float(line.split("=", 1)[1])
            except ValueError:
                continue
    fail("could not read the luma of %s at %.3fs (ffmpeg said: %s)" % (path, seconds, err.strip()))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--output", required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--expect-duration", type=float, required=True)
    ap.add_argument("--width", type=int, required=True)
    ap.add_argument("--height", type=int, required=True)
    ap.add_argument("--sub-time", type=float, required=True, help="subtitle time in source seconds")
    ap.add_argument("--in-ms", type=int, required=True, help="export in point, milliseconds")
    ap.add_argument("--min-luma-rise", type=float, default=12.0)
    args = ap.parse_args()

    info = probe(args.output)
    fmt = info.get("format", {})
    streams = info.get("streams", [])

    if "mp4" not in (fmt.get("format_name") or ""):
        fail("container is %r, expected MP4" % fmt.get("format_name"))
    duration = float(fmt.get("duration", 0))
    if abs(duration - args.expect_duration) > 0.2:
        fail("duration is %.3fs, expected %.3fs" % (duration, args.expect_duration))

    video = [s for s in streams if s.get("codec_type") == "video"]
    audio = [s for s in streams if s.get("codec_type") == "audio"]
    if not video:
        fail("no video stream in the export")
    if video[0].get("codec_name") != "h264":
        fail("video codec is %r, expected h264" % video[0].get("codec_name"))
    if video[0].get("width") != args.width or video[0].get("height") != args.height:
        fail("frame size is %sx%s, expected %dx%d" % (
            video[0].get("width"), video[0].get("height"), args.width, args.height))
    if not audio:
        fail("no audio stream in the export")

    exported_time = args.sub_time - args.in_ms / 1000.0
    source_luma = band_luma(args.source, args.sub_time, args.width, args.height)
    export_luma = band_luma(args.output, exported_time, args.width, args.height)
    print("subtitle band luma: source %.1f -> export %.1f" % (source_luma, export_luma))
    if export_luma - source_luma < args.min_luma_rise:
        fail("the subtitle band did not brighten (%.1f -> %.1f); the subtitle was probably not burned in"
             % (source_luma, export_luma))

    print("PASS: MP4 %.2fs, %s %dx%d, audio %s, subtitle burned in" % (
        duration, video[0].get("codec_name"), args.width, args.height, audio[0].get("codec_name")))


if __name__ == "__main__":
    main()
