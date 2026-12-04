# SQRT machine (motore "grana") — synth additivo per pad, drone e glitch

## Download

Gli zip pronti da installare (macOS universale Intel + Apple Silicon, Windows 64 bit) sono nella pagina
**Releases** di questa repo. Ogni push su `main` ricompila tutto (tab **Actions**); per una nuova release basta
creare un tag `vX.Y.Z` (es. `git tag v1.0.0 && git push --tags`). Istruzioni di installazione nel file LEGGIMI dentro lo zip.


Plugin JUCE (AU, VST3, Standalone) + motore DSP in C++17 senza dipendenze.

## Compilare e installare (Mac)

Servono gli Xcode Command Line Tools (`xcode-select --install`) e CMake (`brew install cmake`).

```
cd ~/Desktop/VST_artifacts
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j8
```

La prima volta scarica JUCE 8.0.4 (serve internet). A fine build il plugin viene copiato da solo in
`~/Library/Audio/Plug-Ins/Components` (AU) e `~/Library/Audio/Plug-Ins/VST3` (VST3); la versione Standalone è in
`build/SqrtMachine_artefacts/Release/Standalone/` ("SQRT machine.app"). Il binario è per l'architettura del Mac che compila.
Per usare una copia di JUCE già presente: `-DJUCE_DIR=/percorso/JUCE`.

## Come si usa

- **PARTIALS**: disegna col mouse per dare il livello alle parziali (32, su un righello in ottave).
  Alt (⌥) + trascina orizzontale su una parziale = la riaccordi (shift = fine). Doppio click = muta/riattiva.
  Click destro = reset intonazioni, reset detune, svuota tutto.
- **SUB** (pannello Spectrum) = una sinusoide un'ottava o due (**SUB OCT**) sotto la nota. Sta esattamente dove starebbe
  una parziale di ratio 1/2 o 1/4, quindi segue STRETCH (anche dall'LFO) e SHIFT come il resto dello spettro, più
  pitch, glide e bend. Sotto i 12 Hz si spegne (niente DC). Non entra nel buffer dei grani.
- **SHIMMER** (pannello Colour) = ogni parziale "luccica" per conto suo: picchi fino a +6 dB e uno spostamento nello
  stereo, a potenza media costante (il volume non cala). Le parziali alte luccicano di più e più veloci;
  **SHM RATE** è la velocità della fondamentale.
- **SOURCE** carica uno spettro di partenza (36 sorgenti in gruppi: Waves, Organs & voices,
  Metal & glass, Spectral, Chords);
  **MUTATE** la varia a caso; **FREEZE** congela il buffer dei grani e lo spettro degli artifacts.
- **Program < 01 >**: 24 preset (pad, drone, campane, glitch; click sul numero per la lista). Lo stato (parametri e
  parziali disegnate) si salva col progetto. I progetti salvati con la versione a 4 scene riaprono con la scena 1.
- Valori: trascina su/giù (shift = fine), rotellina, doppio click = valore di default. La finestra si ridimensiona dall'angolo.
- **Filter**: Low 12, Low 24, Band, High, Notch, con DRIVE (saturazione prima del filtro), inviluppo e key tracking.
- Sustain pedal supportato.

## Struttura

```
   parziali disegnate (32) ─► stretch, tilt, odd/even, sieve, shimmer ─► per voce
                                                                         │
                                                                         ▼
     banco additivo (≤ 32 oscillatori/voce) ─┬───────────────────► mix ─► SVF ─► amp env ─┐
     SUB (sinusoide, segue stretch/shift) ───┼───────────────────►─┘                      │
                                             └─► buffer live ─► granulare ─┘              │
                                                                                          ▼
                                                                                  Σ 8 voci
                                                                                          ▼
   artifacts (STFT) ─► ST stutter ─► CR bitcrush ─► CHR chorus ─► DLY delay ─► RVB reverb ─► OUT width ─► volume
```

## Budget CPU

| | prima | ora |
|---|---|---|
| voci | 10 | 8 |
| parziali per voce | 64 | 32 |
| oscillatori max | 640 | 256 |
| grani per voce | 32 | 16 |
| spettri calcolati | 1 per blocco | 1, solo quando cambia, condiviso da tutte le voci |

Parziali a guadagno zero, voci ferme ed effetti con mix 0 non costano niente.
Ottimizzazioni: banco oscillatori a fasori rotanti in SIMD (4 parziali alla volta, niente tabelle per campione),
solo le parziali udibili vengono calcolate, spettro ricalcolato solo quando cambia, coefficienti degli inviluppi
una volta per blocco, granulare grano per grano, FFT con atan2/seno veloci, effetti saltati quando il mix è 0.

Misure di `render_demo` (48 kHz, un core):

| scenario | versione 1 | ora |
|---|---|---|
| 8 voci × 32 parziali + shimmer, chorus, delay, reverb | n/d | ≈ 3% |
| caso peggiore (granulare denso, FFT 4096 con tutti gli artifacts, + stutter e crush) | ≈ 20% (senza effetti) | ≈ 7.5% (con tutti gli effetti) |

## Moduli

| file | cosa fa |
|---|---|
| `spectrum.*` | tabelle di parziali disegnabili; init sine/saw/square/bell/chord; `mutate` (bottone MUTATE); render con stretch, tilt, odd/even, sieve, count |
| `granular.*` | nuvola di grani per voce: sorgente **live** (la voce stessa, congelabile) o **sample** |
| `artifacts.*` | STFT: **hold** a tempo (RATE 1/16…), freeze, octave (±4 ottave), smooth, crush spettrale, scramble, lossy |
| `fx.*` | **ST** stutter a tempo (size, chance, reverse), **CR** bitcrush (bits, down, mix), **CHR** chorus (una manopola + rate), **DLY** ping-pong a tempo (time, feedback, tone, mix), **RVB** FDN 8 linee modulato (size fino a ~40 s, damp, mix), **OUT** width |
| `fft.*` | FFT radix-2 iterativa |
| `engine.*` | 8 voci, banco oscillatori SIMD, glide, bend, ADSR ampiezza e filtro, filtro SVF Low 12/Low 24/Band/High/Notch con drive e key track, LFO, catena effetti |

I parametri in `engine_params` sono raggruppati come i pannelli del prototipo
(Spectrum, Colour, GRN, Filter, Pitch, Amp Env, Filter Env, LFO, FFT//Artifacts, ST, CR, CHR, DLY, RVB, OUT).

## Thread

- **audio**: `engine_set_params`, `engine_set_transport`, `engine_note_on/off`, `engine_all_notes_off`, `engine_pitch_bend`, `engine_process`.
- **message/UI**: `engine_publish_table` (spin lock lato UI, try-lock lato audio), `engine_publish_sample` (triple buffer),
  `engine_read_partials` (atomics: le parziali che suonano ora).

Nessuna allocazione e nessun lock bloccante sul thread audio.

## Plugin (cartella `plugin/`)

| file | cosa fa |
|---|---|
| `Params.*` | tutti i parametri (APVTS, automatizzabili) e la lettura lock-free verso `engine_params` |
| `Presets.*` | i 24 programmi e le sorgenti del menu SOURCE |
| `PluginProcessor.*` | voci MIDI e sustain, BPM e posizione della song dal DAW, stato salvato (parametri + parziali disegnate) |
| `PluginEditor.*` | la finestra: layout del prototipo, scalabile |
| `Widgets.*` | look "vecchio Mac": pannelli a righe, caselle valore, menu, editor delle parziali |

Il font è ChicagoFLF (`resources/ChicagoFLF.ttf`, pubblico dominio, di Robin Casady). Per usare un altro font basta
sostituire quel file con uno con lo stesso nome.
La latenza riportata al DAW è fissa (1024 campioni, la FFT degli artifacts), così il DAW la compensa sempre.

## Build e test

```
cmake -B build -DGRANA_BUILD_PLUGIN=OFF && cmake --build build && ./build/render_demo
```

Con `-DGRANA_BUILD_PLUGIN_CHECK=ON` si compila anche `PluginCheck`, che suona tutti i preset senza DAW,
verifica il salvataggio dello stato e salva un PNG della finestra.

`render_demo` verifica lo STFT, la tabella disegnata, il decadimento del reverb, controlla NaN e picchi,
misura la CPU e scrive `grana_demo.wav` (28 s: pad con shimmer, chorus e reverb, poi una parte
glitch su una campana con stutter, bitcrush e hold spettrale).

## Prossimi passi

- hold degli artifacts agganciato alla griglia del DAW (ora conta dal play)
- MPE
- caricamento di un sample per il granulare (il motore lo supporta già: `engine_publish_sample`)
