# RK-1200

Standalone Windows program that emulates the E-mu SP-1200, the classic 12-bit sampling drum machine.

![RK-1200 front panel](docs/screenshot.jpg)

RK-1200 is a **behavioural** emulation. It does not run the original firmware. It re-implements the
instrument and models the parts that give it its sound:

- **12-bit, 26.04 kHz sample memory.** Sounds are converted and stored exactly that way. With the input
  filter switched off (Set-up 23), high frequencies fold back as aliasing.
- **Pitch by clock.** Tuning (−8 … +7 semitones) changes the playback clock. Playback has no
  interpolation (zero-order hold), so the familiar grit and pitch-dependent aliasing are there.
- **Eight output channels, one voice each.** Pad *n* of every bank plays on channel *n*, so a new hit cuts
  the previous one on that channel.
- **Channel filters:** dynamic 4-pole filters (in the style of the SSM2044) on channels 1–2, fixed filters
  on 3–6, and no filter on 7–8.
- **Decay** per sound (0–31, 31 = no decay).
- **Sequencer:** 99 segments, 96 PPQN, auto-correct (1/8 … 1/32T), swing 50–71 %, time signature,
  segment length, song mode with repeats, metronome, tap tempo, and step programming.
- **MIDI:** notes trigger pads (velocity applies to dynamic pads), and the sequencer can follow MIDI
  clock / start / stop / continue.

The front panel is a photographic 3D render made in Blender (see [`assets/blender`](assets/blender)).
Its look follows the original hardware, but it carries its own branding.

> Not affiliated with or endorsed by E-mu Systems or its successors. "SP-1200" is used only to describe
> what is being emulated.

## Using it

| Control | Function |
|---|---|
| Pads 1–8 / keys `A S D F G H J K` | Play the pad in the current bank. Where you click on a pad sets the velocity when dynamic buttons are on (Set-up 14). |
| **Bank** / `B` | Bank A → B → C → D |
| **Run/Stop** / `Space`, **Record/Edit** / `Z` | Transport. Hits are recorded quantised to the segment's auto-correct setting. |
| **Tap/Repeat** / `X` | Tap tempo |
| Faders + **Performance** button / `V` | Mix volume → tune → decay for the 8 pads of the current bank |
| **Programming** button | Segment ⇄ song mode. In segment mode the buttons do what their lower label says, in song mode what their upper label says. |
| **Tempo**, ◀ ▶, keypad, **Enter** | Enter values. With no mode active, the keypad selects a segment and ◀ ▶ step through segments. |
| **Disk** then 1 / 3 / 5 | Save project / open project / load a sound into the selected pad |
| **Sync** then 1 / 2 | Internal / MIDI clock |
| **Sample**, then **Enter** | Load an audio file into the selected pad. The **Gain** knob sets the sampling gain. |
| **Set-up** then 14 / 18 / 20 / 22 / 23 | Dynamic buttons / fader tune⇄decay / delete sound / MIDI base note / input filter |

You can drag WAV/AIFF/FLAC files onto pads; several files fill consecutive pads. Right-click a pad for
load, export and clear. **File** menu → *Audio / MIDI Settings* picks the output device and MIDI inputs.
Projects are saved as `.rk12` files, with all sounds embedded.

## Building

Requirements: CMake ≥ 3.22 and a C++17 compiler (Visual Studio 2022 or newer on Windows). CMake downloads JUCE
8.0.17 automatically.

```bash
cmake -S . -B build -A x64
```

```bash
cmake --build build --config Release
```

The program is written to `build/src/app/RK1200_artefacts/Release/RK-1200.exe`. It is a single file
with the C runtime linked statically. GitHub Actions builds it on every push; download it from the
*Artifacts* section of the latest run.

To use a local JUCE checkout instead, pass `-DRK1200_JUCE_DIR=path/to/JUCE`. On Linux, install the
JUCE dependencies listed in `.github/workflows/build.yml`.

Core tests (DSP, sampling and the sequencer, no JUCE needed):

```bash
ctest --test-dir build -C Release --output-on-failure
```

### Re-rendering the panel

The rendered layers are committed in `assets/panel/render`, so Blender is not needed to build. To change
the panel, edit [`assets/panel/layout.json`](assets/panel/layout.json), which defines the positions of
all controls for both the 3D model and the hit areas in the app. Then run:

```bash
blender -b -P assets/blender/build_panel.py -- --layout assets/panel/layout.json --out assets/panel/render --scale 1.5 --samples 96
```

Add `--denoise` with an official Blender build (with OpenImageDenoise) for a cleaner result at fewer
samples, or `--preview` for a quick look at the base layer only.

## Layout of the source

See [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Licence

GNU Affero General Public License v3. JUCE 8 is used under its AGPLv3 option.
