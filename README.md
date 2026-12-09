# Tagsmith

A fast, standalone Linux music tag editor, organizer, and metadata workstation built with **C++17**, **Qt6**, and **TagLib 2**.

Originally extracted and evolved from the built-in music tagging engine of **Amifiles**, Tagsmith brings a modern, TagScanner-inspired workflow to Linux—with first-class **Honeycomb** compatibility.

## Features

- **Multi-Format Tagging**: Read & write tags and embedded cover art across **MP3, FLAC, M4A/MP4, AAC, OGG, Opus, WAV, AIFF, WMA, APE, WavPack, and MPC** via TagLib 2.
- **Collapsible Folder Grouping (`CD1` / `CD2`)**: Automatically groups tracks under collapsible directory headers with track counts and total durations. Click a folder header to select all tracks in that disc/folder, or collapse/expand discs at will.
- **Honeycomb Album Types**: Full support for all 17 Honeycomb album types (`Studio`, `Live`, `EP`, `Single`, `Compilation`, `Box Set`, `Bootleg`, `Soundtrack`, `Singles Chart`, `Greatest Hits`, `Remix`, `Mixtape`, `DJ-Mix`, `Demo`, `Broadcast`, `Spoken Word`, `Audiobook`), including multi-value semicolon-separated `RELEASETYPE` tags.
- **4-Tab TagScanner-Style Workstation**:
  - **🏷️ Tags**: Full tag inspector, per-field lock toggles (`🔓`/`🔒`), bulk-write checkboxes, cover art manager (browse, paste, extract, optimize, clear), online lyrics fetcher, and custom tags table.
  - **📝 Rename & Organize (`Ctrl+2`)**: Live Before → After preview for renaming or restructuring folders (e.g., `%albumartist%/[%albumtype%] %year% - %album%/CD%disc%/%track% - %title%`) with track padding and empty-folder cleanup.
  - **⚡ Generate (`Ctrl+3`)**: Live Filename / Folder Path → Tag preview before applying.
  - **🛠️ Transform (`Ctrl+4`)**: Regex Find & Replace across chosen or all fields, Auto-Set Disc # from Folder (`CD1`/`CD2`), Auto-Number Per Folder, casing tools, Swap Artist ↔ Title, Strip Track Prefixes, and more—with full Undo/Redo.
- **Online Metadata & Audio Tools**:
  - Search and map releases from **MusicBrainz** and **Discogs** with Cover Art Archive downloads.
  - Built-in **Audio Preview Player** (`Qt6::Multimedia`)—double-click any track to audition.
  - ReplayGain scanning, AcoustID fingerprinting, and **M3U8 / CSV** export.
- **Standalone Desktop UX**: Collapsible folder browser sidebar, drag-and-drop folders/files (`Ctrl+Drop` to append), live search/filter bar, and CLI path arguments (`Tagsmith ~/Music/Album`).

## Dependencies

- **C++17** compiler (GCC or Clang)
- **CMake** >= 3.16
- **Qt6** (`Core`, `Gui`, `Widgets`, `Multimedia`, `Network`, `Svg`)
- **TagLib 2** (`taglib`)
- Optional runtime tools: `ffmpeg` (ReplayGain), `fpcalc` (AcoustID)

## Building & Installing

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/Tagsmith
```

To install system-wide (including the desktop entry):

```bash
sudo cmake --install build
```
