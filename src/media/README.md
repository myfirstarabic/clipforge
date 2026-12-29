# src/media

Planned home of the media layer: container demuxing, packet reading, a decoder
interface, frame and audio-sample caches, and duration/stream probing done by
our own code instead of a player object.

Status: **not implemented**. In the current build, duration probing and preview
decoding are done by `QMediaPlayer` inside the Qt shell, and the engine only
receives the resulting numbers. `docs/architecture.md` (section "Media and
render pipeline") describes the design and the FFmpeg interface it will sit on.

Until this layer exists, nothing in this repository decodes, re-encodes or
exports video.
