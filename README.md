# Nichoir

Nichoir is a modular synthesizer and audio processor for [Enaga](https://github.com/seawaffle/enaga), the
replacement firmware for the Sonicware SmplTrek. Patches are built on the unit in the style of the ER-301: chains
of units, with a sub-chain behind every parameter instead of cables. A separate performance mode puts pinned
parameters on knobs A-D.

*Nichoir* is French for a nest box.

**Status: not started.** The code is still the Enaga SDK's template app (a one-voice synth). The first step is a
thin slice: the chain tree, five units (oscillator, filter, VCA, envelope, LFO), the editor's navigation and one
performance page.

## Building

Nichoir is an ordinary Enaga app, built with the Enaga SDK of the version `enaga-app.json` names
([getting started](https://github.com/seawaffle/enaga/blob/main/docs/getting-started.md)):

```sh
enaga build .            # writes build/APP.ENA
enaga install . NICHOIR  # builds, writes it to the card over USB and starts it
```
