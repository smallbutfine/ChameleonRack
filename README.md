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

## REAPER: 16-Channel Console Template

The repo ships a ReaScript that wires up the rack as a real 16-channel console
in a REAPER project: `reaper/Setup Chameleon Rack 16ch Console.lua`.

```
IN 01 ─ mono ch 1 ─┐
IN 02 ─ mono ch 2 ─┤
   ...             ├─► CHAMELEON RACK (16 discrete channels, VST3)
IN 16 ─ mono ch 16─┘        strip 1..16 process 1:1
                            │  post-FX, 8 stereo-pair sends
                            ▼
                        2BUS SUM ──► Master
```

Each `IN` track feeds exactly one console strip (0 dB mono send), its raw
signal stays off the master, and the processed 16 channels are summed back to
stereo on the `2BUS SUM` track. By default the script also assigns hardware
record inputs 1–16 to the `IN` tracks, arms them and enables input monitoring,
so the desk is live — all of that can be switched off with flags at the top of
the script.

### Setup

1. Install `Chameleon Console Rack.vst3` (e.g. into
   `%LOCALAPPDATA%\Programs\Common\VST3`) and restart REAPER once so it is
   scanned.
2. Open a **new, empty project**.
3. **Actions → Show action list → New action… → Load ReaScript** → load
   `Setup Chameleon Rack 16ch Console.lua` → run it.
4. Open the FX on the `CHAMELEON RACK` track — all 16 strips appear.
5. **Save** the project as your console template (e.g. `Console-16.rpp`).

The console width can be changed via `NCH` at the top of the script (up to
32 strips); sends, bus channels and summing pairs scale automatically.

### Insert Console Variant

`reaper/Setup Chameleon Rack 16ch Insert Console.lua` builds the inline-insert
topology instead: every track keeps its own fader/pan as the mixer, and the
strip is inserted directly into each track's signal flow via the shared rack.

```
IN i  raw ch 1 ── pre-receive send ──►  CHAMELEON INSERT RACK (VST3), strip i
                                            │  post-FX mono return
IN i  ch 2    ◄─────────────────────────────┘
  └─ ch 2 → track FX / fader / pan → Master   (parent send limited to ch 2)
```

* The send to the rack uses `I_SENDMODE=8` ("pre-receive"), so it taps only
  the track's own items/live input — no feedback loop
* The track's parent send is limited to channel 2
  (`C_MAINSEND_OFFS=1` / `C_MAINSEND_NCH=1`), so the raw signal never
  doubles the processed return on the master
* Result: each `IN` track is a real console channel —
  input → strip insert → channel fader → mix bus

Keep the material on the `IN` tracks mono (mono record input / mono items);
for stereo material use the mix-console script above.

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
