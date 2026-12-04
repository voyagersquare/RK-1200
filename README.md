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
- **Channel filters:** on channels 1–2, 4-pole filters (in the style of the SSM2044) that follow the
  playback pitch; fixed filters on 3–6; and no filter on 7–8.
- **Decay** per sound (0–31, 31 = no decay).
- **Sequencer:** 100 segments and 100 songs, 96 PPQN, auto-correct (1/8 … 1/32T), swing 50–71 %,
  time signature, segment length, metronome, tap tempo, note repeat, erase while playing, and step
  programming. Songs contain segment steps plus repeat, sub-song, trigger, tempo-change,
  mix-change and end steps.
- **Audio drivers:** ASIO (Steinberg's ASIO SDK under its GPLv3 option, fetched at build time),
  WASAPI and DirectSound.
- **Sampling from the audio input or from the computer itself** (Windows WASAPI loopback of the
  default playback device): VU meter on the LCD, the Gain knob, a threshold, arm and force
  sampling, and sample length, all through the same 12-bit / 26.04 kHz conversion.
- **Sync:** internal, MIDI clock (start / stop / continue), SMPTE (LTC timecode on the audio input,
  24/25/30 fps, with a start point), and a click track on the audio input.
- **MIDI:** notes trigger pads; velocity applies to dynamic pads.
- **Export:** songs or segments rendered offline to WAV (16/24-bit), FLAC, Ogg Vorbis or MP3
  (shine encoder, LGPL-2), from the File menu or the command line:
  `RK-1200 --render project.rk12 out.mp3 --song 0`.

- **Console:** a mixer window patched like a studio: each individual output feeds a channel strip in
  the style of a British large-format console (trim, phase, transformer drive, 18/12 dB filters,
  compressor, expander/gate, E/G-character four-band EQ with PRE DYN, SPLIT and DYN S-C), two aux
  sends to a reverb and a tempo-synced delay, a stereo bus compressor and VU meters. Unplugging an
  output returns it to the mono Mix Out, which has a strip of its own.

The front panel is a photographic 3D render made in Blender (see [`assets/blender`](assets/blender)).
Its look follows the original hardware, but it carries its own branding.

> Not affiliated with or endorsed by E-mu Systems or its successors. "SP-1200" is used only to describe
> what is being emulated.

## Using it

Everything is done from the front panel, as on the original. The menu buttons (**Set-up**,
**Disk**, **Sync**, **Sample**, **Tempo**) and the Programming buttons ask their questions on the
2×16 LCD. You answer with the keypad: digits, ◀ ▶, **Enter**, and **9 = Yes / 7 = No**. All Set-up
functions 11–23 work, as do Disk 0–8 (files replace the floppy) and every Programming function in
both segment mode and song mode (repeats, sub-songs, trigger, tempo and mix changes).

A complete user guide, in Croatian, is in [`docs/UPUTE.md`](docs/UPUTE.md).

Computer keyboard: `A S D F G H J K` play pads 1–8, `0–9` / `Enter` / arrow keys work the keypad,
`Space` runs and stops, `Z` records, `X` is Tap/Repeat, `B` changes bank, `M` opens the mixer.

## Building

Requirements: CMake ≥ 3.22 and a C++17 compiler (Visual Studio 2022 or newer on Windows). CMake downloads JUCE
8.0.17 automatically.

```bash
cmake -S . -B build -A x64
```

```bash
cmake --build build --config Release
```

The program is written to `build/src/app/RK1200_artefacts/Release/RK-1200.exe`. CI also builds a
Windows installer (`RK-1200-Setup-x.y.z.exe`, Inno Setup script in `packaging/windows`) that
installs the program, Start-menu shortcuts and the `.rk12` file association. User files go to
`Documents\RK-1200` (Projects, Sounds, Sequences, Exports, Samples). It is a single file
with the C runtime linked statically. GitHub Actions builds it on every push; download it from the
*Artifacts* section of the latest run.

To use a local JUCE checkout instead, pass `-DRK1200_JUCE_DIR=path/to/JUCE`. On Windows the
ASIO SDK is downloaded from Steinberg during configuration. Pass `-DRK1200_ASIO_SDK_DIR=path`
to use a local copy, or `-DRK1200_ASIO=OFF` to build without ASIO. On Linux, install the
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

The console graphics (plates, knobs, buttons, fader cap) come from
[`assets/blender/build_mixer.py`](assets/blender/build_mixer.py) and
[`assets/mixer/mixer_layout.json`](assets/mixer/mixer_layout.json):

```bash
blender -b -P assets/blender/build_mixer.py -- --layout assets/mixer/mixer_layout.json --out assets/mixer/render --samples 48
```

Add `--denoise` with an official Blender build (with OpenImageDenoise) for a cleaner result at fewer
samples, or `--preview` for a quick look at the base layer only.

## Layout of the source

See [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Licence

GNU Affero General Public License v3. JUCE 8 is used under its AGPLv3 option, and the
Steinberg ASIO SDK under its GPLv3 option, and the shine MP3 encoder under the LGPL v2. ASIO is a trademark and software of Steinberg Media
Technologies GmbH.
