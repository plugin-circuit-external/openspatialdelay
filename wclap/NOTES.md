# OpenSpatialDelay

A WCLAP port of [OpenSpatialDelay](https://github.com/Spatial-Media-Lab/OpenSpatialDelay) by Andrew Rahman and the Spatial Media Lab
(GPL-3.0, tag `v1.0.0`). It is not an official build.

Build: `scripts/build-port.sh ../openspatialdelay` in `circuit-forge`. It needs neither JUCE nor libmysofa from elsewhere.

## What works

Tried by script in the kit's test page, in Chromium, WebKit and Firefox:

- all kinds of controls, dragging taps in the map, trajectories, the drawer for all taps, undo and redo
- the output formats, the algorithms and the binaural profiles, also changed while playing
- presets: loading, saving, importing, also after reopening
- loading a state with the editor open, also while the host runs no audio

All six binaural profiles are in it. The plugin loads the set while it is activated, so the right one plays from the first block. That
took up to 0.3 s at 44.1 kHz, 0.15 s at 48 kHz, 0.55 s at 96 kHz and 1 s at 192 kHz.

After a switch while playing, the previous profile plays until the new set is ready. The main thread loads it in at most half of the time
that passes, since in a page that isn't isolated it is the audio thread. The new profile was heard after 0.1 to 1 s at 44.1 kHz, 0.15 to
0.5 s at 48 kHz and 0.6 to 1.4 s at 96 kHz, with blocks of 128 and 1024 frames. On a busy machine a few blocks of 128 frames were late
meanwhile, mostly at 96 kHz: up to 14 of 1500, and up to 3 without a switch. If the host renders faster than real time, one block waits
until the set is complete, after the first 0.25 s that the audio is ahead.

These sources, built natively, sound identical to the original to the bit in 430 renders at 48 kHz. `module.wasm` differs from the
original by a median of -87 dB in 215 renders of all formats, algorithms, profiles and presets, and in 34 of them by more than -60 dB.
The cause is denormal numbers: the original flushes them to zero, WebAssembly can't, and the pitch shifter amplifies the difference.
Against the original with the maths functions of WebAssembly's C library and with denormals kept, all 215 are below -60 dB and 203 are
identical to the bit.

## What doesn't

- OSC needs a network, which a WCLAP doesn't have. Its controls are dimmed, its settings stay in the state.
- The output has 50 channels, as in the original. A host that offers only stereo plays the first two channels of a surround or Ambisonics
  format, so choose "Binaural" or a stereo format there.
- Presets are kept as long as the plugin is loaded, and beyond that only if the host gives the plugin a folder.
- Too much load at 96 kHz with blocks of 128 frames, where 1.33 ms are available: with "Studio Ref", Doppler and trajectories, 8 taps
  took 1.8 ms on average, 2.1 ms with pitch shifting, and 12 taps 2.8 ms. At 48 kHz, 12 pitch-shifted taps work, but 1 to 5 % of the
  blocks were late.

Not tested: a host that plays more than two channels, the page in a native host, long sessions, touch.

## What was changed

- `PluginProcessor`: HRTF sets come from `wclap/hrtf` and are read in small steps with `OSD_WCLAP`. No editor with `OSD_HEADLESS`:
  `module.wasm` plays and has no editor, `ui.wasm` holds a second processor that is only edited and shown.
- The sets are resampled with a matrix made by libmysofa's resampler instead of response by response. The result is within -137 dB of
  libmysofa's, and the same to the bit without resampling.
- `PluginProcessor`: `reset()` clears the renderer that plays. The other one belongs to the main thread, which may be preparing it.
- `PluginProcessor`, `PresetData`: a preset may have any name, also one with `/` or a `~` at its start, and never overwrites another's
  file. Values outside of the limits in a preset file are limited.
- `PluginEditor`: the dropdowns and the drawer follow a loaded state, a preset and an undo; a choice in a dropdown can't be taken back
  by the timer. "Import..." in the preset menu, the dimmed OSC controls and menus that open below their box are only here (`OSD_WCLAP`).

## Licences

The README calls the HRTF sets MIT, Apache-2.0, CC BY and public domain. Their sources say:

- Immersive: SADIE II, subject D2, Apache-2.0, University of York
- Spatial: Neumann KU 100 by Benjamin Bernschütz, CC BY 3.0 at Zenodo, while the file itself says "CC 3.0 BY-SA"
- Precise: HUTUBS, subject pp2, CC BY 4.0
- Studio Ref: MIT KEMAR by Bill Gardner and Keith Martin, free with a citation, not under the MIT licence
- Natural: CIPIC, subject 003, any use with the copyright notice of the University of California, not public domain

libmysofa contains the resampler of Speex and kdtree, both BSD-3-Clause.

`wclap/hrtf/pack.sh` repacks the sets from the original's `HRTF` folder without a change to their values. DM Sans, JetBrains Mono and
Roboto are under the OFL.
