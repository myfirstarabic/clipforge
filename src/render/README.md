# src/render

Planned home of the render side: turning the timeline into a render graph,
deciding which source ranges are needed at which output times, generating the
subtitle burn-in input, and driving an encoder.

Status: **not implemented**. The engine already answers the questions a renderer
needs (`Timeline::visibleAt(t)`, clip source ranges, `SubtitleList::textAtTime`)
and the design for the encoder stage is in `docs/architecture.md`. No encoding
happens in this repository today.
