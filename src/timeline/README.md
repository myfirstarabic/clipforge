# src/timeline

The timeline model: tracks, clips, marks, playhead, snapping and every
destructive edit (add, remove, ripple delete, move, trim start/end, split).

Status: **built and tested** (`tests/test_timeline.cpp`, 214 checks).

Core invariant: within one track no two clips overlap. Every mutator returns
`false` and changes nothing rather than create an overlap. Files loaded from
disk may still contain overlaps; `Timeline::findOverlaps()` reports them.

All times are integer milliseconds. A clip occupies `[start, start+dur)` on the
timeline and plays `[in, in+dur)` of its source file.
