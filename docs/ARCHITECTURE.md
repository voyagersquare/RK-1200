# Architecture

```
src/core/      Plain C++17, no JUCE. Unit-tested by tests/CoreTests.cpp.
  Constants.h    Hardware figures being modelled (26.04 kHz, 12 bit, 8 channels, 32 pads…)
  Lockfree.h     SPSC command queue and a small spin lock
  Sample.*       12-bit sound storage; band-limited / point-sampling conversion from any rate
  Dsp.*          Ladder (SSM2044-style) filter, one-pole, FIR decimator
  Sequence.*     Segments (patterns), song steps, quantise and swing
  Input.*        SMPTE/LTC decoder (and encoder for tests), click detector
  Mixer.*        The outboard console: channel strips (filters, dynamics, E/G EQ), aux
                 reverb and delay, bus compressor. Parameters are one flat float array
  Engine.*       Voices, channel filters, output stage, oversampling, sequencer clock, song
                 state machine, note repeat, MIDI clock
  ProjectState.h Pads, channels and settings saved with a project
  Firmware.*     The front-panel "operating system": menus, LCD, LEDs, keypad, faders.
                 Unit-tested by tests/FirmwareTests.cpp, which presses buttons and reads the LCD
src/app/       JUCE desktop application
  AudioHost.*    Audio device + MIDI input → Engine
  Controller.*   Connects Firmware to the desktop: file dialogs, audio import, MIDI settings
  Project.*      .rk12 project files (XML, sounds embedded), audio file import/export
  ui/PanelLayout.*     Reads assets/panel/layout.json and the rendered layers
  ui/PanelComponent.*  Draws the photographic panel, handles mouse/keyboard/drag & drop
  ui/LcdFont.h         5×7 dot-matrix character set for the LCD
  ui/StepEditor.*      Step programming grid
  ui/MixerComponent.*  The console window (drawn from assets/mixer renders)
assets/panel/layout.json   Geometry of every control (design units, 1382 × 1073)
assets/blender/            Procedural Blender model + renderer for the panel
assets/panel/render/       Rendered layers embedded in the executable
assets/mixer/              Console geometry (mixer_layout.json) and its Blender renders
```

## Threads

| Thread | Owns | Talks to the engine via |
|---|---|---|
| Message (UI) | `ProjectState`, panel state | `Engine::postFromUi` (SPSC queue) |
| MIDI input | nothing | `Engine::postFromMidi` (second SPSC queue) |
| Audio | voices, transport | publishes `EngineStatus` atomics |

Console settings are a bank of atomic floats (`Engine::setMixerParam`); the audio thread copies the
bank and recalculates the strips only when a version counter has moved, at the start of a block.
Meters come back through `MixerMeters` atomics.

The sequence data (`SequenceStore`) is shared under a spin lock. Critical sections are short, and storage
is fixed-size (2048 events per segment), so recording on the audio thread never allocates.

Sounds are immutable (`std::shared_ptr<const SampleData>`). When a pad's sound is replaced, the
controller keeps the old one alive until `EngineStatus::uiCommandsProcessed` shows the engine has seen the
replacement. This means the audio thread never frees memory and never reads freed memory.

## Signal path

```
pad trigger ─► voice (ZOH read of 12-bit data at 26.04 kHz × 2^(tune/12))
            ─► decay envelope
            ─► channel filter  [1-2 pitch-tracking ladder · 3-6 fixed ladder · 7-8 open]
            ─► fader ─► output stage (soft saturation when pushed)
   (all of the above at 4× the host rate)
            ─► one 128-tap FIR decimator per individual output
            ─► console: IND OUT plugged → own strip, else Mix Out strip
                 strip: trim/Ø/XFMR ─► [SPLIT filters] ─► dynamics ⇄ EQ (PRE DYN / DYN S-C) ─► fader, pan, aux
            ─► + reverb / delay returns ─► bus compressor ─► master ─► output
```

Because the voices and filters run oversampled, the aliasing and imaging from zero-order-hold playback
come through the way an analogue output stage would pass them, not folded a second time by the host rate.

The filter cutoffs and resonances in `Engine.cpp` (`kChannelFilters`) and the decay curve
(`decaySeconds`) are first approximations. They should be calibrated against recordings of real hardware.

## Front panel rendering

`assets/blender/build_panel.py` builds the whole instrument from `layout.json`: case, faceplate,
screen-printed legends, buttons, pads, faders, knobs, LCD and LEDs. It renders these layers:

* `panel_base.jpg`: everything at rest, LEDs off, without fader caps and knob caps
* `panel_pressed.jpg`: every button and pad pushed in
* `panel_leds.jpg`: every LED lit
* `fader_cap.png`, `knob_*.png`: sprites with their own shadows, from a shadow catcher; the knobs are
  64-frame film strips

The panel is weathered procedurally in its materials: patina and yellowing, dirt collecting in
corners (ambient occlusion), chipped paint on edges (bevel-normal mask), scratches, peeled patches
on the light strips, rubbed legends, yellowed caps and pads polished in the middle. Every
button differs, because the noise is seeded per object. `"wear"` in `layout.json` sets the amount
(0 = factory new, 1 = well used).

At run time `PanelComponent` draws the base layer. It then copies the region of each pressed control from
the pressed layer and each lit LED from the LED layer, and draws the sprites at their current positions.
The LCD text is drawn live. Every layer is rendered from the same orthographic camera, so the regions
line up exactly.

## Roadmap

* Individual channel outputs to multi-output audio interfaces
* Calibrating the filters and the output stage against recordings of the hardware
