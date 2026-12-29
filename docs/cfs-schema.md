# ClipForge project file (.cfs) — schema version 3

A `.cfs` file is UTF-8 JSON, written with two-space indentation and a trailing
newline. It is produced by `cf::Project::serialise()` and read by
`cf::Project::loadText()`. Version 1 (ClipForge Studio 0.1) and version 2 files
are still read; the version 3 keys are absent there and load at their defaults.
A file with a higher version than the build knows is refused with an error
instead of being guessed at.

## Top level

| Key | Type | Meaning |
| --- | --- | --- |
| `format` | string | Always `"clipforge-project"`. |
| `version` | integer | `3`. |
| `app` | string | `"ClipForge Studio"`. |
| `appVersion` | string | Build that wrote the file, e.g. `"0.2.0"`. |
| `name` | string | Project name shown in the UI. |
| `mediaRoot` | string | Preferred folder for imported media, relative to the project. |
| `playhead` | integer | Playhead position in milliseconds. |
| `tracks` | array of Track | Timeline tracks, in display order. |
| `clips` | array of Clip | All clips on all tracks. |
| `marks` | array of integer | Timeline marks in milliseconds. |
| `subtitles` | object | Subtitle document (see below). |

### Track

| Key | Type | Meaning |
| --- | --- | --- |
| `id` | integer > 0 | Stable track id, referenced by `clips[].track`. |
| `kind` | string | `"video"`, `"audio"` or `"subtitle"`. |
| `name` | string | Display name, e.g. `"V1"`. |
| `locked` | bool | Locked tracks are skipped by "split at playhead". |
| `muted` | bool | Audio mute flag. |
| `visible` | bool | Hidden tracks are skipped by `visibleAt()`. |
| `gain` | number | Version 3. Linear gain applied to every clip on the track when the timeline is mixed, `1.0` unchanged, clamped to `[0, 4]`. Absent in versions 1 and 2, which load at `1.0`. |

### Clip

| Key | Type | Meaning |
| --- | --- | --- |
| `id` | integer > 0 | Stable clip id, unique across the project. |
| `track` | integer | Owning track id. |
| `start` | integer ≥ 0 | Position on the project timeline, ms. |
| `in` | integer ≥ 0 | Source in point, ms. |
| `dur` | integer > 0 | Duration, ms. The source range played is `[in, in+dur)`. |
| `source` | string | Media path, relative to the project file or absolute. |
| `name` | string | Optional display label. |
| `gain` | number | Version 3. Linear clip gain, `1.0` unchanged, clamped to `[0, 4]`. |
| `fadeIn` | integer ≥ 0 | Version 3. Fade in, in milliseconds, measured inwards from the clip's start. |
| `fadeOut` | integer ≥ 0 | Version 3. Fade out, in milliseconds, measured inwards from the clip's end. The two fades are clamped so they may meet but never cross. |

A clip occupies `[start, start+dur)` on its track. Within one track the writer
never produces overlapping clips; the reader accepts them (a hand-edited file
may contain them) and `Timeline::findOverlaps()` reports the pairs.

### Subtitles

| Key | Type | Meaning |
| --- | --- | --- |
| `format` | string | `"srt"` or `"ass"`. Chooses how `SubtitleList::text()` serialises. |
| `source` | string | Optional sidecar file (`.srt`/`.ass`) the cues came from. When it still exists next to the project, loading restores the ASS style block and header. |
| `srt` | object | `{"bom": bool, "eol": "\n" \| "\r\n"}` — writing style for SubRip. |
| `cues` | array of Cue | The subtitle cues. |

#### Cue

| Key | Type | Meaning |
| --- | --- | --- |
| `index` | integer | Cue number as read from the source, `0` when the format has none. |
| `start` | integer ≥ 0 | Cue start, ms. |
| `end` | integer > `start` | Cue end, ms (exclusive). |
| `text` | string | UTF-8 text, `\n` for hard line breaks. |
| `style` | string | ASS style name, empty for SubRip. |

## Example

```json
{
  "format": "clipforge-project",
  "version": 2,
  "app": "ClipForge Studio",
  "appVersion": "0.2.0",
  "name": "Demo",
  "mediaRoot": "media",
  "playhead": 1200,
  "tracks": [
    { "id": 1, "kind": "video", "name": "V1", "locked": false, "muted": false, "visible": true },
    { "id": 2, "kind": "audio", "name": "A1", "locked": false, "muted": false, "visible": true }
  ],
  "clips": [
    { "id": 1, "track": 1, "start": 0, "in": 0, "dur": 2000, "source": "media/clip.mp4", "name": "intro" },
    { "id": 2, "track": 2, "start": 0, "in": 0, "dur": 2000, "source": "media/clip.mp4", "name": "" }
  ],
  "marks": [500],
  "subtitles": {
    "format": "srt",
    "source": "",
    "srt": { "bom": false, "eol": "\n" },
    "cues": [
      { "index": 1, "start": 0, "end": 1000, "text": "مرحبا", "style": "" }
    ]
  }
}
```

## Rules the writer keeps

1. **Round trip.** `loadText(serialise())` followed by `serialise()` produces the
   same bytes for the same project.
2. **Relative media.** An absolute `source` under the project's own folder is
   stored relative to it; anything else is stored as given.
3. **Validated writes.** `Project::save()` parses the text it is about to write
   and refuses to replace a good file with something it cannot load.
4. **Atomic replace.** The file is written as `<path>.tmp` and renamed into
   place; the previous version is kept as `<path>.bak`.
5. **Recovery order.** `Project::recover()` tries `<path>`, then `<path>.bak`,
   then `<path>.autosave`, and reports which one it used.
6. **Ids.** `id` values are stable across save/load and are never reused after a
   delete, so undo history and external references stay valid.

## Version 1 (ClipForge Studio 0.1)

Version 1 had no `tracks` and stored subtitles as a bare array:

```json
{ "version": 1,
  "clips": [ { "id": 1, "track": 0, "start": 0, "in": 0, "dur": 1000, "source": "a.mp4" } ],
  "subtitles": [ { "start": 0, "end": 900, "text": "مرحبا" } ] }
```

On load, clips with `track` 0 or a track that does not exist are placed on the
first track, and the subtitle array becomes the cue list. Saving writes version
2.
