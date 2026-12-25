# SQRT machine — additive synthesis for pads, drones and glitch

## Download

Ready-to-install zips (macOS universal Intel + Apple Silicon, Windows 64-bit) are on this repository's
**Releases** page. Every push to `main` rebuilds everything (**Actions** tab); to publish a new version, create a
release on GitHub (**Releases > Draft a new release**, new tag `vX.Y.Z`) and the zips are built and attached to it
automatically. Alternatively: **Actions > Build > Run workflow** and type the new tag in *release_tag*.
Installation steps are in the README file inside the zip.

JUCE plugin (AU, VST3, Standalone) + dependency-free C++17 DSP engine.

## Building

On a Mac you need the Xcode Command Line Tools (`xcode-select --install`) and CMake (`brew install cmake`);
on Windows, Visual Studio 2022 and CMake.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j8
```

The first configure downloads JUCE 8.0.4 (internet needed). After the build the plugin is copied automatically to
`~/Library/Audio/Plug-Ins/Components` (AU) and `~/Library/Audio/Plug-Ins/VST3` (VST3) on a Mac, or
`C:\Program Files\Common Files\VST3` on Windows (`-DGRANA_COPY_PLUGIN=OFF` disables that); the Standalone is in
`build/SqrtMachine_artefacts/Release/Standalone/`. The binary targets the building machine's architecture; add
`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` for a universal Mac build.
To reuse an existing JUCE checkout: `-DJUCE_DIR=/path/to/JUCE`.

## How to use it

- **PARTIALS**: draw with the mouse to set the level of the partials (32, on an octave ruler).
  Alt (⌥) + horizontal drag on a partial = retune it (shift = fine). Double-click = mute/unmute.
  Right-click = reset tunings, reset detune, clear all.
- **SUB** (Spectrum panel) = a sine one or two octaves (**SUB OCT**) below the note. It sits exactly where a partial with
  ratio 1/2 or 1/4 would be, so it follows STRETCH (also from the LFO) and SHIFT like the rest of the spectrum, plus
  pitch, glide and bend. Below 12 Hz it switches off (no DC). It does not go into the grain buffer.
- **SHIMMER** (Colour panel) = every partial "glints" on its own: peaks up to +6 dB and a movement in the stereo
  field, at constant average power (the level does not drop). Upper partials glint more and faster;
  **SHM RATE** is the speed of the fundamental.
- **HARMONIC ARP** (top right, next to the partials) = an arpeggiator that "plays" the drawn partials,
  from the lowest to the highest. **MODE**: Up, Down, Up/Down, Random (WIDTH partials per step), Strum (every step
  runs through all of them like a harp; WIDTH = how slowly), Strike (all together like a mallet, the high ones ring
  shorter), Rain (random drops, about WIDTH per step), Sweep (a soft spotlight moving up and down, WIDTH wide).
  **RATE** = one step, synced to the DAW (1/64 … 2 bars, triplets too); **DECAY** = how long a struck partial rings;
  **BED** = level of the partials between hits (0 = arpeggio only, 1 = full sound); **HUMAN** = slightly random
  accents and timing. The display shows the partials lighting up. A struck partial keeps a third of its drawn level
  difference (in dB): the drawing matters, but weak partials are heard too; levels are scaled so that the loudest
  point of each step is as loud as the full sound.
- **LFO 1** and **LFO 2**: same destinations (CUTOFF, POS, PITCH, STRETCH, FFT), they add up. All amounts start
  at 0, presets included: the LFOs do nothing until you turn them up.
- **FFT//Artifacts MODE**: **Hold** (spectral sample & hold at RATE, as before), **Bloom** (every frequency keeps
  ringing from its peak and fades over 12 RATEs: notes bloom into a trail; never louder than the input),
  **Shuffle** (neighbouring bands swap places, a new shuffle at every RATE), **Echo** (every frequency has its own
  delay, up to RATE, with feedback: a spectral delay), **Rewind** (records RATE of spectrum and plays it backwards),
  **Whisper** (random phases: it becomes breath), **Robot** (locked phases: metallic buzz). OCTAVE, SMOOTH, CRUSH and
  LOSSY work in every mode; FREEZE freezes the input and the mode keeps working on it. With RATE Off the modes other
  than Hold use one beat.
- **SOURCE** shows the name of the starting spectrum (with * if you redrew it afterwards). The < > arrows (or the
  wheel) load the previous or next one, a click on the name opens the list: 77 sources in groups (Waves, Spectral,
  Organs & voices, Metal & glass, Chords). The project remembers the source by name;
  **MUTATE** varies it at random; **FREEZE** freezes the grain buffer and the artifacts spectrum.
- **Program < 01 >**: 61 presets sorted by type in the list (click the number): Pads, Impacts (a dry attack on a full,
  dark chord that then fades, like a cinematic hit), Plucks, Bells & metal, Arps & glitch. The state (parameters and
  drawn partials) is saved with the project. Projects saved with the older 4-scene version reopen with scene 1.
- Values: drag up/down (shift = fine), mouse wheel, double-click = default value. The window resizes from the corner.
- **Filter**: Low 12, Low 24, Band, High, Notch, with DRIVE (saturation before the filter), envelope and key tracking.
- **Pitch > VOICES**: Poly (8 voices), Mono (one voice, every note retriggers), Legato (one voice, legato notes glide
  with no new attack). In Mono and Legato releasing a key goes back to the last one still held. **GLIDE** is the glide
  time (ms); in Poly every new voice starts from the last note.
- **EFFECTS** (the bar at the bottom): a click opens or closes the drawer with all the effects; when closed, the bar
  says which ones are on. Chain: ST (stutter) > CR (bitcrush) > **Phaser** > **Flanger** > CHR > DLY > RVB > OUT.
  **Phaser** (analog pedal style): STAGES 4/6/8/12, RATE, SWEEP (± 3 octaves), FREQ (centre), RES (feedback with soft
  saturation), MIX. **Flanger** (bucket-brigade style): TIME 0.3-12 ms (short = jet, long = chorus), RATE, SWEEP,
  FEEDBK positive (metallic) or negative (hollow), MIX; the feedback goes through a low-pass and a soft saturation, like
  analog delays. The window gets taller when the drawer is open, and its state is saved with the project.
- Sustain pedal supported.

## Structure

```
   drawn partials (32) ─► stretch, tilt, odd/even, sieve, shimmer, arp ─► per voice
                                                                     │
                                                                     ▼
     additive bank (≤ 32 oscillators/voice) ─┬───────────────────► mix ─► SVF ─► amp env ─┐
     SUB (sine, follows stretch/shift) ──────┼───────────────────►─┘                      │
                                             └─► live buffer ─► granular ─┘               │
                                                                                          ▼
                                                                                  Σ 8 voices
                                                                                          ▼
   artifacts (STFT) ─► ST stutter ─► CR bitcrush ─► CHR chorus ─► DLY delay ─► RVB reverb ─► OUT width ─► volume
```

## CPU budget

| | before | now |
|---|---|---|
| voices | 10 | 8 |
| partials per voice | 64 | 32 |
| max oscillators | 640 | 256 |
| grains per voice | 32 | 16 |
| spectra computed | 1 per block | 1, only when it changes, shared by all voices |

Zero-gain partials, idle voices and effects with mix 0 cost nothing.
Optimisations: SIMD rotating-phasor oscillator bank (4 partials at a time, no per-sample tables),
only audible partials are computed, spectrum recomputed only when it changes, envelope coefficients
once per block, grain-by-grain granular, FFT with fast atan2/sine, effects skipped when their mix is 0.

`render_demo` measurements (48 kHz, one core):

| scenario | version 1 | now |
|---|---|---|
| 8 voices × 32 partials + shimmer, chorus, delay, reverb | n/a | ≈ 3% |
| worst case (dense granular, FFT 4096 with all artifacts, + stutter and crush) | ≈ 20% (no effects) | ≈ 7.5% (all effects) |

## Modules

| file | what it does |
|---|---|
| `spectrum.*` | drawable partial tables; init sine/saw/square/bell/chord; `mutate` (MUTATE button); render with stretch, tilt, odd/even, sieve, count |
| `granular.*` | per-voice grain cloud: **live** source (the voice itself, freezable) or **sample** |
| `artifacts.*` | STFT with 7 modes (hold, bloom, shuffle, echo, rewind, whisper, robot), freeze, octave (±4 octaves), smooth, spectral crush, scramble, lossy |
| `fx.*` | **ST** tempo-synced stutter (size, chance, reverse), **CR** bitcrush (bits, down, mix), **PHASER** (4-12 all-passes with resonance), **FLANGER** (modulated delay with ± feedback), **CHR** chorus (one knob + rate), **DLY** tempo-synced ping-pong (time, feedback, tone, mix), **RVB** modulated 8-line FDN (size up to ~40 s, damp, mix), **OUT** width |
| `fft.*` | iterative radix-2 FFT |
| `engine.*` | 8 voices, SIMD oscillator bank, harmonic arpeggiator, glide, bend, amp and filter ADSR, SVF filter Low 12/Low 24/Band/High/Notch with drive and key tracking, 2 LFOs, effects chain |

The parameters in `engine_params` are grouped like the panels of the prototype
(Spectrum, Colour, GRN, Filter, Pitch, Amp Env, Filter Env, LFO 1-2, ARP, FFT//Artifacts, ST, CR, CHR, DLY, RVB, OUT).

## Threads

- **audio**: `engine_set_params`, `engine_set_transport`, `engine_note_on/off`, `engine_all_notes_off`, `engine_pitch_bend`, `engine_process`.
- **message/UI**: `engine_publish_table` (spin lock on the UI side, try-lock on the audio side), `engine_publish_sample` (triple buffer),
  `engine_read_partials` (atomics: the partials playing right now).

No allocations and no blocking locks on the audio thread.

## Plugin (`plugin/` folder)

| file | what it does |
|---|---|
| `Params.*` | all parameters (APVTS, automatable) and the lock-free read into `engine_params` |
| `Presets.*` | the 61 programs (sorted by type) and the 77 SOURCE menu sources |
| `PluginProcessor.*` | MIDI voices and sustain, BPM and song position from the DAW, saved state (parameters + drawn partials) |
| `PluginEditor.*` | the window: prototype layout (1280×626, 1280×822 with the effects drawer open), scalable |
| `Widgets.*` | "classic Mac" look: striped panels, value boxes, menus, partial editor, arpeggiator display |

The font is ChicagoFLF (`resources/ChicagoFLF.ttf`, public domain, by Robin Casady). To use another font just
replace that file with one of the same name.
The latency reported to the DAW is fixed (1024 samples, the artifacts FFT), so the DAW always compensates it.
States saved before LFO 2 / ARP / MODE reopen with these controls at their default values.

## Build and test

```
cmake -B build -DGRANA_BUILD_PLUGIN=OFF && cmake --build build && ./build/render_demo
```

With `-DGRANA_BUILD_PLUGIN_CHECK=ON` it also builds `PluginCheck`, which plays every preset without a DAW,
checks the state round trip and saves a PNG of the window.

`sound_check` writes to `out/` a WAV for every arpeggiator and artifacts mode, plus mode changes
during a note (to listen to them and check levels and clicks).
`render_demo` checks the STFT, the drawn table and the reverb decay, looks for NaNs and peaks,
measures CPU and writes `grana_demo.wav` (28 s: a pad with shimmer, chorus and reverb, then a glitch
part on a bell with stutter, bitcrush and spectral hold).

## Next steps

- artifacts hold locked to the DAW grid (now it counts from play)
- MPE
- loading a sample for the granular (the engine already supports it: `engine_publish_sample`)
