#!/usr/bin/env python3
"""End-to-end test of the timeline exporter, with nothing taken on trust.

It builds three solid-colour clips, writes a real .cfs project with a gap between
each pair, puts a subtitle across a cut and an Arabic cue after it, runs the
exporter, and then checks the file it produced:

  * the container, duration, codec, size and frame rate through ffprobe,
  * the frame count, so a dropped or duplicated frame fails,
  * the colour of the picture at points inside each clip and inside each gap,
  * the colour half a frame either side of every cut, so a cut that lands one
    frame late fails,
  * the subtitle band, at times before and after a cut, so a burn that stops at
    the cut fails.

Every check reads the exported file, never the exporter's own report.
"""
import argparse
import array
import json
import math
import os
import subprocess
import sys
import time

FPS = 25
WIDTH = 640
HEIGHT = 360
RED = (255, 0, 0)
GREEN = (0, 255, 0)
BLUE = (0, 0, 255)
BLACK = (0, 0, 0)

# The timeline under test, in milliseconds.
CLIPS = [
    {"name": "red", "start": 0, "in": 0, "dur": 2000, "colour": RED},
    {"name": "green", "start": 2400, "in": 400, "dur": 2000, "colour": GREEN},
    {"name": "blue", "start": 4900, "in": 0, "dur": 1500, "colour": BLUE},
]
TOTAL_MS = 6400
# Audio: two tones on two tracks, one of them quieter and faded out, so the mix
# can be measured rather than assumed.
TONE_A_HZ = 440
TONE_B_HZ = 880
AUDIO_CLIPS = [
    {"name": "tone_a", "track": 2, "start": 0, "in": 0, "dur": 3000, "gain": 1.0,
     "fadeIn": 0, "fadeOut": 500, "tone": TONE_A_HZ},
    {"name": "tone_b", "track": 3, "start": 1000, "in": 0, "dur": 2000, "gain": 0.5,
     "fadeIn": 0, "fadeOut": 0, "tone": TONE_B_HZ},
]
TRACK_A_GAIN = 1.0

# A second video track on top of the first: green from 5.0 s to 6.0 s, over the
# blue clip. Where it has a picture it wins; where it ends, blue shows through.
OVERLAY = {"name": "green", "track": 4, "start": 5000, "in": 0, "dur": 1000}

CUES = [
    (1500, 3500, "cut across the gap"),
    (5000, 6000, "\u0645\u0631\u062d\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644\u0645"),
]

failures = []


def run(cmd, quiet=False):
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0 and not quiet:
        raise RuntimeError("command failed: %s\n%s\n%s" % (" ".join(cmd), proc.stdout, proc.stderr))
    return proc


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)


def make_clip(ffmpeg, path, colour, seconds):
    """A silent colour clip. The audio comes from the two tone files, so a tone
    measured in the export can only have come from the clip that owns it."""
    rgb = "0x%02X%02X%02X" % colour
    run([ffmpeg, "-y", "-v", "error",
         "-f", "lavfi", "-i", "color=c=%s:size=%dx%d:rate=%d:duration=%s" % (rgb, WIDTH, HEIGHT, FPS, seconds),
         # mpeg4, not libx264: the Windows job uses an LGPL FFmpeg that has no
         # libx264, and the fixture has to build on every platform this runs on.
         "-c:v", "mpeg4", "-q:v", "3", "-pix_fmt", "yuv420p", "-an", path])


def make_tone(ffmpeg, path, hz, seconds):
    run([ffmpeg, "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=%d:duration=%s" % (hz, seconds),
         "-c:a", "aac", "-b:a", "128k", path])


def write_project(path, clip_files, tone_files):
    project = {
        "format": "clipforge-project",
        "version": 2,
        "app": "ClipForge Studio",
        "appVersion": "0.4.0",
        "name": "Timeline export test",
        "mediaRoot": "media",
        "playhead": 0,
        "tracks": [
            {"id": 1, "kind": "video", "name": "V1", "locked": False, "muted": False,
             "visible": True, "gain": 1.0},
            {"id": 2, "kind": "audio", "name": "A1", "locked": False, "muted": False,
             "visible": True, "gain": TRACK_A_GAIN},
            {"id": 3, "kind": "audio", "name": "A2", "locked": False, "muted": False,
             "visible": True, "gain": 1.0},
            {"id": 4, "kind": "video", "name": "V2", "locked": False, "muted": False,
             "visible": True, "gain": 1.0},
        ],
        "clips": [],
        "marks": [],
        "subtitles": {
            "format": "srt",
            "source": "",
            "srt": {"bom": False, "eol": "\n"},
            "cues": [],
        },
    }
    for i, clip in enumerate(CLIPS):
        project["clips"].append({
            "id": i + 1,
            "track": 1,
            "start": clip["start"],
            "in": clip["in"],
            "dur": clip["dur"],
            "source": clip_files[i],
            "name": clip["name"],
        })
    project["clips"].append({
        "id": 200,
        "track": OVERLAY["track"],
        "start": OVERLAY["start"],
        "in": OVERLAY["in"],
        "dur": OVERLAY["dur"],
        "source": clip_files[1],
        "name": "overlay",
    })
    for i, clip in enumerate(AUDIO_CLIPS):
        project["clips"].append({
            "id": 100 + i,
            "track": clip["track"],
            "start": clip["start"],
            "in": clip["in"],
            "dur": clip["dur"],
            "source": tone_files[i],
            "name": clip["name"],
            "gain": clip["gain"],
            "fadeIn": clip["fadeIn"],
            "fadeOut": clip["fadeOut"],
        })
    for i, (start, end, text) in enumerate(CUES):
        project["subtitles"]["cues"].append({
            "index": i + 1, "start": start, "end": end, "text": text, "style": "",
        })
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(project, handle, ensure_ascii=False, indent=2)
        handle.write("\n")


def probe(ffprobe, path):
    out = run([ffprobe, "-v", "error", "-show_entries",
               "format=duration,format_name:"
               "stream=codec_type,codec_name,width,height,r_frame_rate,nb_read_frames,nb_read_packets",
               "-count_frames", "-count_packets", "-of", "json", path]).stdout
    return json.loads(out)


def last_video_pts(ffprobe, path):
    out = run([ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries",
               "packet=pts_time", "-of", "csv=p=0", path]).stdout
    values = [line.strip() for line in out.splitlines() if line.strip() and line.strip() != "N/A"]
    if not values:
        raise RuntimeError("no video packets in %s" % path)
    return float(values[-1])


def frame_rgb(ffmpeg, path, seconds):
    """Mean colour of the top half of the frame: the subtitles live at the bottom."""
    proc = subprocess.run([ffmpeg, "-v", "error", "-i", path, "-ss", "%.4f" % seconds,
                           "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                          capture_output=True)
    data = proc.stdout
    if len(data) < WIDTH * HEIGHT * 3:
        raise RuntimeError("could not read a frame at %.3f s (got %d bytes)" % (seconds, len(data)))
    rows = HEIGHT // 2
    total = [0, 0, 0]
    for y in range(rows):
        base = y * WIDTH * 3
        for x in range(0, WIDTH * 3, 3):
            total[0] += data[base + x]
            total[1] += data[base + x + 1]
            total[2] += data[base + x + 2]
    count = rows * WIDTH
    return tuple(v / count for v in total)


def band_peak(ffmpeg, path, seconds):
    """Peak luma of the bottom third: a burned subtitle makes it jump."""
    proc = subprocess.run([ffmpeg, "-v", "error", "-i", path, "-ss", "%.4f" % seconds,
                           "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                          capture_output=True)
    data = proc.stdout
    if len(data) < WIDTH * HEIGHT * 3:
        raise RuntimeError("could not read a frame at %.3f s" % seconds)
    peak = 0.0
    for y in range(int(HEIGHT * 0.7), HEIGHT):
        base = y * WIDTH * 3
        for x in range(0, WIDTH * 3, 3):
            luma = 0.299 * data[base + x] + 0.587 * data[base + x + 1] + 0.114 * data[base + x + 2]
            if luma > peak:
                peak = luma
    return peak


def decode_pcm(ffmpeg, path, channels=1, rate=48000):
    """Float samples of a file. The channel count is fixed on purpose: ffmpeg's
    stereo-to-mono down-mix is energy preserving (0.707 per channel), which would
    put a 1.41 factor into every measurement of the export and hide a real gain
    error. The export is read as stereo and only its left channel is measured."""
    proc = subprocess.run([ffmpeg, "-v", "error", "-i", path, "-ac", str(channels), "-ar", str(rate),
                           "-f", "f32le", "-"], capture_output=True)
    data = proc.stdout
    if len(data) < 4:
        raise RuntimeError("no audio in %s" % path)
    samples = array.array("f")
    samples.frombytes(data[: len(data) // 4 * 4])
    return samples, rate


def tone_amplitude(samples, rate, hz, start_s, dur_s, stride=1):
    """Amplitude of one frequency in one window, by the Goertzel algorithm.
    `stride` is the channel count of the buffer; only channel 0 is measured."""
    first = int(start_s * rate) * stride
    count = int(dur_s * rate)
    if first + count * stride > len(samples):
        count = max(0, (len(samples) - first) // stride)
    if count <= 0:
        return 0.0
    omega = 2.0 * math.pi * hz / rate
    coeff = 2.0 * math.cos(omega)
    s1 = s2 = 0.0
    for i in range(count):
        s0 = samples[first + i * stride] + coeff * s1 - s2
        s2, s1 = s1, s0
    power = s1 * s1 + s2 * s2 - coeff * s1 * s2
    return 2.0 * math.sqrt(max(power, 0.0)) / count


def near(actual, expected, tolerance):
    return all(abs(a - e) <= tolerance for a, e in zip(actual, expected))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--export-tool", required=True)
    parser.add_argument("--workdir", required=True)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--ffprobe", default="ffprobe")
    parser.add_argument("--font-dir", default="")
    parser.add_argument("--tolerance", type=float, default=26.0)
    args = parser.parse_args()

    os.makedirs(args.workdir, exist_ok=True)
    clip_files = []
    for clip in CLIPS:
        path = os.path.join(args.workdir, "%s.mp4" % clip["name"])
        make_clip(args.ffmpeg, path, clip["colour"], "3")
        # Absolute, because the project resolves a relative source against its own
        # folder and this test writes the project beside the clips, not around them.
        clip_files.append(os.path.abspath(path))

    tone_files = []
    for clip in AUDIO_CLIPS:
        path = os.path.join(args.workdir, "%s.m4a" % clip["name"])
        make_tone(args.ffmpeg, path, clip["tone"], "4")
        tone_files.append(os.path.abspath(path))

    project = os.path.join(args.workdir, "project.cfs")
    write_project(project, clip_files, tone_files)

    output = os.path.join(args.workdir, "timeline.mp4")
    if os.path.exists(output):
        os.remove(output)
    cmd = [args.export_tool, "timeline", "--project", project, "--output", output,
           "--size", "%dx%d" % (WIDTH, HEIGHT), "--fps", str(FPS)]
    if args.font_dir:
        cmd += ["--font-dir", args.font_dir]
    started = time.monotonic()
    export = run(cmd)
    export_seconds = time.monotonic() - started
    print(export.stdout.strip())
    # A number, not a threshold: a shared CI runner is not a phone, and a timing
    # assertion on it would be flaky. What this gives is a real figure to compare
    # later instead of a guess about speed.
    print("timing: %.2f s of video exported in %.2f s (%.2fx realtime)"
          % (TOTAL_MS / 1000.0, export_seconds, (TOTAL_MS / 1000.0) / max(export_seconds, 0.001)))

    info = probe(args.ffprobe, output)
    streams = info["streams"]
    video = [s for s in streams if s["codec_type"] == "video"]
    audio = [s for s in streams if s["codec_type"] == "audio"]
    duration = float(info["format"]["duration"])

    check(info["format"]["format_name"].startswith("mov") or "mp4" in info["format"]["format_name"],
          "container is MP4 (%s)" % info["format"]["format_name"])
    check(abs(duration - TOTAL_MS / 1000.0) <= 0.06,
          "duration is %.2f s, expected %.2f s" % (duration, TOTAL_MS / 1000.0))
    check(len(video) == 1, "exactly one video stream")
    check(len(audio) == 1, "exactly one audio stream")
    if video:
        check(video[0]["codec_name"] == "h264", "video is h264 (%s)" % video[0]["codec_name"])
        check((video[0]["width"], video[0]["height"]) == (WIDTH, HEIGHT),
              "video is %dx%d (%dx%d)" % (WIDTH, HEIGHT, video[0]["width"], video[0]["height"]))
        # Packets are what the muxer wrote; frames are what the decoder could read
        # back. A dropped or duplicated frame shows up in the packet count, which
        # is the number the timeline decided on.
        expected_frames = round(TOTAL_MS * FPS / 1000.0)
        packets = int(video[0].get("nb_read_packets") or 0)
        check(packets == expected_frames,
              "packet count is %d, expected %d" % (packets, expected_frames))
        last = last_video_pts(args.ffprobe, output)
        check(abs(last - (expected_frames - 1) / float(FPS)) <= 0.002,
              "last frame is at %.3f s, expected %.3f s" % (last, (expected_frames - 1) / float(FPS)))
    if audio:
        check(audio[0]["codec_name"] == "aac", "audio is aac (%s)" % audio[0]["codec_name"])

    # Inside each clip and inside each gap.
    samples = [
        (1.0, RED, "red clip"),
        (2.2, BLACK, "gap after the first clip"),
        (3.0, GREEN, "green clip (starts 400 ms into its source)"),
        (4.6, BLACK, "gap after the second clip"),
        (5.5, GREEN, "the overlay clip on the upper video track"),
        (6.2, BLUE, "blue again after the overlay ends"),
    ]
    for seconds, expected, label in samples:
        actual = frame_rgb(args.ffmpeg, output, seconds)
        check(near(actual, expected, args.tolerance),
              "%.2f s shows %s: got rgb(%d,%d,%d)" % (seconds, label, *[round(v) for v in actual]))

    # One frame either side of every cut: this is what a one-frame slip breaks.
    # ffmpeg's -ss returns the first frame at or after the timestamp, so the sample
    # before a cut is taken a whole frame earlier, not half of one.
    before_gap = 1.0 / FPS
    after_gap = 0.5 / FPS
    boundaries = [
        (CLIPS[0]["start"] + CLIPS[0]["dur"], RED, BLACK, "red to gap"),
        (CLIPS[1]["start"], BLACK, GREEN, "gap to green"),
        (CLIPS[1]["start"] + CLIPS[1]["dur"], GREEN, BLACK, "green to gap"),
        (CLIPS[2]["start"], BLACK, BLUE, "gap to blue"),
    ]
    for cut, before, after, label in boundaries:
        cut_s = cut / 1000.0
        got_before = frame_rgb(args.ffmpeg, output, cut_s - before_gap)
        got_after = frame_rgb(args.ffmpeg, output, cut_s + after_gap)
        check(near(got_before, before, args.tolerance),
              "%.3f s (the frame before the cut at %d ms) is %s: got rgb(%d,%d,%d)"
              % (cut_s - before_gap, cut, label.split(" to ")[0], *[round(v) for v in got_before]))
        check(near(got_after, after, args.tolerance),
              "%.3f s (the frame after the cut at %d ms) is %s: got rgb(%d,%d,%d)"
              % (cut_s + after_gap, cut, label.split(" to ")[1], *[round(v) for v in got_after]))

    # The subtitle crosses two cuts, so it has to be drawn on both sides of them.
    for seconds, label in ((1.8, "before the first cut"), (2.6, "over the gap"), (5.5, "after the second gap")):
        peak = band_peak(args.ffmpeg, output, seconds)
        check(peak >= 150.0, "subtitle band at %.2f s (%s) peaks at %.0f" % (seconds, label, peak))

    # ---- the mix ---------------------------------------------------------
    # Tone A is on its own until 1 s, tone B joins at 1 s at half the gain, and
    # tone A fades out over the last 500 ms of its clip. Measuring each frequency
    # in a window says whether the gains, the fade and the mixing are real.
    # The reference is the source tone itself, measured the same way: that takes
    # the codec and the down-mix out of the comparison, so what is left is the
    # gain the timeline asked for.
    pcm, rate = decode_pcm(args.ffmpeg, output, channels=2)
    ref_a, ref_rate = decode_pcm(args.ffmpeg, tone_files[0])
    ref_b, _ = decode_pcm(args.ffmpeg, tone_files[1])
    ref_a_amp = tone_amplitude(ref_a, ref_rate, TONE_A_HZ, 0.2, 0.6)
    ref_b_amp = tone_amplitude(ref_b, ref_rate, TONE_B_HZ, 0.2, 0.6)
    # ffmpeg's sine is quiet (about -18 dBFS), so the guard only has to prove the
    # reference was found at all: the comparisons below are ratios against it.
    check(ref_a_amp > 0.05 and ref_b_amp > 0.05,
          "the source tones measure %.2f and %.2f" % (ref_a_amp, ref_b_amp))

    a_alone = tone_amplitude(pcm, rate, TONE_A_HZ, 0.2, 0.6, 2)
    b_early = tone_amplitude(pcm, rate, TONE_B_HZ, 0.2, 0.6, 2)
    check(abs(a_alone - ref_a_amp) <= 0.15 * ref_a_amp + 0.02,
          "tone A alone is %.2f, the source is %.2f (gain 1.0)" % (a_alone, ref_a_amp))
    check(b_early <= 0.06, "tone B is silent before its clip: %.3f" % b_early)

    a_mixed = tone_amplitude(pcm, rate, TONE_A_HZ, 1.2, 0.6, 2)
    b_mixed = tone_amplitude(pcm, rate, TONE_B_HZ, 1.2, 0.6, 2)
    check(abs(a_mixed - ref_a_amp) <= 0.15 * ref_a_amp + 0.02,
          "tone A is still at full gain while mixed: %.2f" % a_mixed)
    check(abs(b_mixed - 0.5 * ref_b_amp) <= 0.15 * ref_b_amp + 0.02,
          "tone B is %.2f, half of its source's %.2f (clip gain 0.5)" % (b_mixed, ref_b_amp))

    a_before_fade = tone_amplitude(pcm, rate, TONE_A_HZ, 2.0, 0.4, 2)
    a_in_fade = tone_amplitude(pcm, rate, TONE_A_HZ, 2.85, 0.1, 2)
    check(a_before_fade >= 0.85 * ref_a_amp,
          "tone A before its fade is %.2f" % a_before_fade)
    check(a_in_fade <= 0.4 * ref_a_amp,
          "tone A inside its fade is %.2f, well under the unfaded level" % a_in_fade)

    after = max(tone_amplitude(pcm, rate, TONE_A_HZ, 3.2, 0.6, 2),
                tone_amplitude(pcm, rate, TONE_B_HZ, 3.2, 0.6, 2))
    check(after <= 0.06, "silence after both audio clips end: %.3f" % after)


    # ---- the export settings: size, frame rate and range -------------------
    # The same project exported twice more, to prove the settings reach the file
    # rather than the log: a different size and frame rate, and a range that starts
    # and ends in the middle of a clip.
    hd = os.path.join(args.workdir, "timeline_hd.mp4")
    if os.path.exists(hd):
        os.remove(hd)
    started_hd = time.monotonic()
    run([args.export_tool, "timeline", "--project", project, "--output", hd,
         "--size", "1280x720", "--fps", "30"])
    hd_seconds = time.monotonic() - started_hd
    print("timing: 720p/30 export took %.2f s (%.2fx realtime)"
          % (hd_seconds, (TOTAL_MS / 1000.0) / max(hd_seconds, 0.001)))
    hd_info = probe(args.ffprobe, hd)
    hd_video = [s for s in hd_info["streams"] if s["codec_type"] == "video"][0]
    check((hd_video["width"], hd_video["height"]) == (1280, 720),
          "the 720p export is %dx%d" % (hd_video["width"], hd_video["height"]))
    hd_duration = float(hd_info["format"]["duration"])
    check(abs(hd_duration - TOTAL_MS / 1000.0) <= 0.06,
          "the 720p export is %.2f s long" % hd_duration)
    hd_packets = int(hd_video.get("nb_read_packets") or 0)
    check(hd_packets == round(TOTAL_MS * 30 / 1000.0),
          "the 720p export has %d frames at 30 fps, expected %d"
          % (hd_packets, round(TOTAL_MS * 30 / 1000.0)))

    cut = os.path.join(args.workdir, "timeline_cut.mp4")
    if os.path.exists(cut):
        os.remove(cut)
    run([args.export_tool, "timeline", "--project", project, "--output", cut,
         "--start", "1000", "--end", "3000"])
    cut_info = probe(args.ffprobe, cut)
    cut_duration = float(cut_info["format"]["duration"])
    check(abs(cut_duration - 2.0) <= 0.06, "the cut export is %.2f s long, expected 2.00" % cut_duration)
    cut_video = [s for s in cut_info["streams"] if s["codec_type"] == "video"][0]
    check(int(cut_video.get("nb_read_packets") or 0) == round(2.0 * FPS),
          "the cut export has %s frames, expected %d"
          % (cut_video.get("nb_read_packets"), round(2.0 * FPS)))
    # The range starts inside the red clip, crosses the first gap and lands in the
    # green one: the pictures prove the range moved the timeline, not just the file.
    cut_checks = [
        (0.2, RED, "the red clip, 200 ms into the export"),
        (1.2, BLACK, "the gap, at 1200 ms into the export"),
        (1.6, GREEN, "the green clip, at 1600 ms into the export"),
    ]
    for seconds, expected, label in cut_checks:
        actual = frame_rgb(args.ffmpeg, cut, seconds)
        check(near(actual, expected, args.tolerance),
              "cut export at %.1f s shows %s: got rgb(%d,%d,%d)"
              % (seconds, label, *[round(v) for v in actual]))

    if failures:
        print("\n%d check(s) failed" % len(failures))
        return 1
    print("\ntimeline export passed every check")
    return 0


if __name__ == "__main__":
    sys.exit(main())
