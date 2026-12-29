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


# The tools can be pointed at explicitly: a Windows folder that ships its own
# FFmpeg has no reason for ffprobe to be on PATH, and the check has to work there.
FFPROBE = "ffprobe"
FFMPEG = "ffmpeg"


def run(cmd):
    proc = subprocess.run(cmd, capture_output=True, text=True)
    return proc.returncode, proc.stdout, proc.stderr


def fail(message):
    print("FAIL: " + message)
    sys.exit(1)


def probe(path):
    code, out, err = run([
        FFPROBE, "-v", "error", "-show_entries",
        "format=duration,format_name:stream=codec_type,codec_name,width,height",
        "-of", "json", path,
    ])
    if code != 0:
        fail("ffprobe cannot read %s: %s" % (path, err.strip()))
    return json.loads(out)


def band_stats(path, seconds, width, height):
    """(mean, max) luma of the subtitle band at a given time, via signalstats.

    The maximum matters more than the mean: subtitle text covers a small share of
    the band, so white glyphs move the average by a fraction of a unit but push
    the maximum close to 235. A mean-only check would pass an unburned export.
    """
    band_h = int(height * 0.28)
    band_y = int(height * 0.70)
    vf = "crop=%d:%d:0:%d,signalstats,metadata=mode=print:file=-" % (width, band_h, band_y)
    code, out, err = run([
        FFMPEG, "-v", "error", "-ss", "%.3f" % seconds, "-i", path, "-frames:v", "1",
        "-vf", vf, "-f", "null", "-",
    ])
    stats = {}
    for line in (out + "\n" + err).splitlines():
        if "signalstats." in line and "=" in line:
            key, _, value = line.partition("=")
            try:
                stats[key.rsplit(".", 1)[-1]] = float(value)
            except ValueError:
                continue
    if "YAVG" not in stats or "YMAX" not in stats:
        fail("could not read the luma of %s at %.3fs (ffmpeg said: %s)" % (path, seconds, err.strip()))
    return stats["YAVG"], stats["YMAX"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--output", required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--expect-duration", type=float, required=True)
    ap.add_argument("--width", type=int, required=True)
    ap.add_argument("--height", type=int, required=True)
    ap.add_argument("--sub-time", type=float, required=True, help="subtitle time in source seconds")
    ap.add_argument("--in-ms", type=int, required=True, help="export in point, milliseconds")
    ap.add_argument("--reference", help="optional burn of the same ASS made by ffmpeg's own "
                                        "subtitles filter, used to compare our compositing")
    ap.add_argument("--min-max-rise", type=float, default=80.0)
    ap.add_argument("--min-max-luma", type=float, default=150.0)
    ap.add_argument("--ffprobe", default="ffprobe", help="path to ffprobe")
    ap.add_argument("--ffmpeg", default="ffmpeg", help="path to ffmpeg")
    args = ap.parse_args()

    global FFPROBE, FFMPEG
    FFPROBE = args.ffprobe
    FFMPEG = args.ffmpeg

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
    src_avg, src_max = band_stats(args.source, args.sub_time, args.width, args.height)
    out_avg, out_max = band_stats(args.output, exported_time, args.width, args.height)
    print("subtitle band: source avg %.1f max %.0f -> export avg %.1f max %.0f"
          % (src_avg, src_max, out_avg, out_max))
    if out_max < args.min_max_luma:
        fail("the brightest pixel in the subtitle band is %.0f; nothing bright was drawn there" % out_max)
    if out_max - src_max < args.min_max_rise:
        fail("the subtitle band has no bright pixels (max %.0f -> %.0f): the subtitle was not burned in"
             % (src_max, out_max))
    if args.reference:
        # The reference burn uses the same (already shifted) ASS against the whole
        # source, so its subtitle sits at the exported time, not the source time.
        ref_avg, ref_max = band_stats(args.reference, exported_time, args.width, args.height)
        print("reference burn (ffmpeg subtitles filter): avg %.1f max %.0f" % (ref_avg, ref_max))
        if abs(ref_max - out_max) > 30 or abs(ref_avg - out_avg) > 6:
            fail("our compositing differs from ffmpeg's own libass burn "
                 "(avg %.1f/%.1f, max %.0f/%.0f)" % (out_avg, ref_avg, out_max, ref_max))

    print("PASS: MP4 %.2fs, %s %dx%d, audio %s, subtitle burned in" % (
        duration, video[0].get("codec_name"), args.width, args.height, audio[0].get("codec_name")))


if __name__ == "__main__":
    main()
