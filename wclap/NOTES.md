# OpenSpatialDelay

A WCLAP port of [OpenSpatialDelay](https://github.com/Spatial-Media-Lab/OpenSpatialDelay) by Andrew Rahman and the Spatial Media Lab
(GPL-3.0, release 1.0.0). It is not an official build.

Build: `scripts/build-port.sh ../openspatialdelay` in `circuit-forge`. It needs neither JUCE nor libmysofa from elsewhere.

## What works

Tried by script in the kit's test page, in Chromium, WebKit and Firefox:

- all kinds of controls, dragging taps in the map, trajectories, the drawer for all taps, undo and redo
- the output formats, the algorithms and the binaural profiles, also changed while playing
- presets: loading, saving, importing, also after reopening
- loading a state with the editor open, also while the host runs no audio

All six binaural profiles are in it. A set is read in steps of 1 ms on the main thread, never on the audio thread, and the previous
profile plays until the new one is ready: with the large sets this took up to 3.2 s at 44.1 kHz, where they are resampled, and less than
a second at 48 kHz.

These sources, built natively, sound identical to the original to the bit in 430 renders. `module.wasm` differs from the original with the
same arithmetic by a median of -87 dB in 215 renders of all formats, algorithms, profiles and presets. In 8 of them the difference is
above -30 dB for a moment: the pitch shifter and the choice of the nearest speakers decide ties by the last bit. The original differs
from itself by as much if its sine and cosine are off by the last bit.

## What doesn't

- OSC needs a network, which a WCLAP doesn't have. Its controls are dimmed, its settings stay in the state.
- The output has 50 channels, as in the original. A host that offers only stereo plays the first two channels of a surround or Ambisonics
  format, so choose "Binaural" or a stereo format there.
- Presets are kept as long as the plugin is loaded, and beyond that only if the host gives the plugin a folder.
- High load at high sample rates: single blocks of 128 frames took up to 1.7 ms at 96 kHz, once 4.9 ms on a busy machine, where
  1.33 ms are available. At 48 kHz, twelve moving and pitch-shifted taps with "Studio Ref" took 1.6 ms on average and 2.9 ms at
  most of 2.67 ms.

Not tested: a host that plays more than two channels, the page in a native host, long sessions, touch.

## What was changed

- `PluginProcessor`: HRTF sets come from `wclap/hrtf` and are read in steps with `OSD_WCLAP`. No editor with `OSD_HEADLESS`:
  `module.wasm` plays and has no editor, `ui.wasm` holds a second processor that is only edited and shown.
- `PluginProcessor`, `PresetData`: a preset may have any name, also one with `/` or a `~` at its start, and never overwrites another's
  file. Values outside of the limits in a preset file are limited.
- `PluginEditor`: the dropdowns and the drawer follow a loaded state, a preset and an undo; a choice in a dropdown can't be taken back
  by the timer. "Import..." in the preset menu, the dimmed OSC controls and the place of low menus are only here (`OSD_WCLAP`).

## Licences

The README calls the HRTF sets MIT, Apache-2.0, CC BY and public domain. Their sources say:

- Immersive: SADIE II, subject D2, Apache-2.0, University of York
- Spatial: Neumann KU 100 by Benjamin Bernschütz, CC BY 3.0 at Zenodo, while the file itself says "CC 3.0 BY-SA"
- Precise: HUTUBS, subject pp2, CC BY 4.0
- Studio Ref: MIT KEMAR by Bill Gardner and Keith Martin, free with a citation, not under the MIT licence
- Natural: CIPIC, subject 003, any use with the copyright notice of the University of California, not public domain

`wclap/hrtf/pack.sh` repacks the sets from the original's `HRTF` folder without a change to their values. DM Sans, JetBrains Mono and
Roboto are under the OFL.
