# Nichoir

Nichoir is a modular synthesizer and audio processor for [Enaga](https://github.com/seawaffle/enaga), the
replacement firmware for the Sonicware SmplTrek. Patches are built on the unit in the style of the ER-301: chains
of units, with a sub-chain behind every parameter instead of cables. A separate performance mode puts pinned
parameters on knobs A-D.

*Nichoir* is French for a nest box.

**Status: a thin slice.** Enough of the whole app to judge the editor on the unit's screen: the chain tree and its
engine, five units (OSC, FILTER, VCA, ENV, LFO), the editor's navigation, one performance page of four pins, and
the patch kept as text on the card. It has run on Enaga's emulator, not yet on a unit. One mono chain feeds both
outputs.

## Playing and patching

The pads and MIDI notes play the patch; the octave buttons shift the pads. The unit starts on the performance
page, where knobs A-D turn the four pinned parameters. **F8** switches between it and the editor.

In the editor the top line says where you are in the tree, the second line shows the chain (its source, then its
units), and the focused unit's parameters sit in four columns above knobs A-D.

| Control | Action |
| --- | --- |
| Knob A-D, turn | the parameter's value |
| F1 + knob A-D, turn | the gain of the parameter's chain (shown as `*2.0` under the value) |
| Knob A-D, push | open the parameter's chain |
| F1 + knob A-D, push | pin the parameter to the performance page, or unpin it |
| VALUE, turn | move along the chain |
| VALUE, push | add a unit after the one in focus |
| UP | leave the chain, back to its parameter |
| LEFT, RIGHT | the unit's other parameters, four a page |
| CLR, twice | delete the unit in focus |
| F2 | choose the chain's source |
| F4 | the top of the tree |
| STEP 1-16 | focus that unit of the chain |

A parameter's value is its own value plus its gain times its chain's output. The sources are the audio inputs,
the note's pitch (1.0 an octave), gate and pressure, and LOCAL, the signal entering the unit the chain belongs to.

## Building

Nichoir is an ordinary Enaga app, built with the Enaga SDK of the version `enaga-app.json` names
([getting started](https://github.com/seawaffle/enaga/blob/main/docs/getting-started.md)):

```sh
enaga build .            # writes build/APP.ENA
enaga install . NICHOIR  # builds, writes it to the card over USB and starts it
enaga test .             # the engine's tests, on this PC (tests/engine.cpp)
```

`tests/unit/slice.py` walks the app on a unit or the emulator with Enaga's `tools/unit_test.py` and saves the
screens.
