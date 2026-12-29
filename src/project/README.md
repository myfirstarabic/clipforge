# src/project

The project document: `.cfs` file format (schema version 2, documented in
`docs/cfs-schema.md`), a small dependency-free JSON reader/writer, atomic save
with a `.bak` copy, autosave and recovery, media relinking.

Status: **built and tested** (`tests/test_project.cpp`, 84 checks). Byte-exact
round trip, version 1 upgrade, validation before write, recovery order
`project` -> `.bak` -> `.autosave`.
