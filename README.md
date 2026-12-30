# Chameleon Console Rack

A cross-platform **VST3 & Standalone console rack host** built with **JUCE** that loads up to
**32 native Chameleon Console CLAP channel strips** and locks them side-by-side
(`90×852` each) inside a single, non-movable console desk — like a real hardware
SSL/Neve-style mixing console.

## Features

- **Native CLAP Hosting:** Loads `ChameleonConsole.clap` directly via `clap_entry` and the
  CLAP plugin factory — no VST3 wrapper of the strips needed.
- **Locked Hardware-Style Console Layout:** Embeds each strip's native OS window
  (`HWND` / `NSView` / X11 `Window`) directly into the rack so strips can never be
  dragged apart, with horizontal scrolling and bank buttons (`1–16` / `17–32`).
- **Per-Strip Console Controls:** Bypass (`B`), Mute (`M`) and Solo (`S`) buttons on a
  24 px header bar above every channel strip, plus `LNK` stereo-pair link buttons
  that mirror all parameter moves between neighbouring odd/even strips.
- **Master Desk Era Switcher ("Lasso"):** Instantly flip the entire desk between the 17
  console eras (Neve 1073, API 500, SSL 4000G, … MCI JH Series).
- **Full Project State Recall:** Saves and restores all strip settings, links and
  B/M/S states via the plugin's native CLAP state extension.
- **Cross-Platform:** Builds natively for **Windows (x64)**, **macOS (Universal)** and
  **Linux (x64)**, with a GitHub Actions pipeline that publishes releases.

## Prerequisites

Make sure **Chameleon Console (`.clap`)** is installed in your system's standard CLAP
locations — the rack scans them automatically at startup:

| OS | Standard CLAP Paths Scanned Automatically |
| :--- | :--- |
| **Windows** | `%LOCALAPPDATA%\Programs\Common\CLAP\`<br>`C:\Program Files\Common Files\CLAP\` |
| **macOS** | `~/Library/Audio/Plug-Ins/CLAP/`<br>`/Library/Audio/Plug-Ins/CLAP/` |
| **Linux** | `~/.clap/`<br>`/usr/lib/clap/` or `/usr/local/lib/clap/` |

*(Note: Keep Chameleon Console's `Assets/` folder next to the `.clap` binary.)*

## Installation

1. Download the latest archive for your OS from the **Releases** page:
   - `ChameleonConsoleRack-win64-vX.Y.Z.zip`
   - `ChameleonConsoleRack-macos-universal-vX.Y.Z.zip`
   - `ChameleonConsoleRack-linux-x64-vX.Y.Z.zip`
2. Copy `Chameleon Console Rack.vst3` into your OS VST3 folder:
   - **Windows:** `C:\Program Files\Common Files\VST3\`
   - **macOS:** `/Library/Audio/Plug-Ins/VST3/`
   - **Linux:** `~/.vst3/`
3. *(Optional)* Run the included **Standalone** app (`Chameleon Console Rack`) directly
   as a hardware-style mixing desk with your audio interface.

## DAW Routing Setup

Because **Chameleon Console Rack** processes up to **32 discrete mono channels** on one
plugin instance, route your tracks into a multi-channel bus:

### Reaper
1. Create a folder/bus track and click its **Route** button.
2. Set **Track Channels** to the strip count you use (`8`, `16`, `24` or `32`).
3. Load **Chameleon Console Rack (VST3)** on the bus track.
4. Route each audio track's output to mono channel `1`, `2`, `3`, etc. of that bus.

### Cubase / Nuendo
1. Create a **Group Channel** with a multi-channel configuration (e.g., `24` or `32`).
2. Insert **Chameleon Console Rack** on the Group Channel.
3. Route individual mono tracks to specific channels of that group.

### Bitwig Studio
1. Create a **Group Track** or **Audio Track** and insert **Chameleon Console Rack**.
2. Use **Audio Receivers** or multi-out routing to feed individual tracks into the
   rack's channels.

## Building from Source

### Requirements
- **CMake 3.22+** and a C++17 compiler (MSVC 2022, Xcode Clang, or GCC/Clang)
- **Linux dependencies:**
  ```bash
  sudo apt-get update && sudo apt-get install -y \
    libasound2-dev libfreetype6-dev libx11-dev libxrandr-dev \
    libxinerama-dev libxcursor-dev libxcomposite-dev libgl1-mesa-dev \
    libcurl4-openssl-dev pkg-config
  ```

### Build Commands
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

Compiled binaries appear in `build/ChameleonConsoleRack_artefacts/Release/`
(JUCE and the CLAP headers are downloaded automatically via CMake FetchContent).

## License

**AGPL-3.0** — this project uses [JUCE 8](https://github.com/juce-framework/JUCE),
which is licensed under the GNU Affero General Public License v3 (or a commercial
license). To comply with JUCE's licensing terms, this rack host is released under
the **GNU AGPL-3.0** (see [LICENSE](LICENSE)).

Alternatively, if you hold a valid JUCE commercial license, you may use this code
under the terms of that license instead.

Built as a companion rack host for
[smallbutfine/ChameleonConsole](https://github.com/smallbutfine/ChameleonConsole)
(MIT).
