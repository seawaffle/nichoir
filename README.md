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

In the editor the top line says where you are in the tree. Under it is the chain as a row of tiles on a wire:
its source, then its units. The cursor stops on the source, on each unit and on the wire between units, where a
plus shows that a unit can be added. The focused unit's parameters sit in four columns above knobs A-D, each
with a fader that shows the value as it sounds, and the name of what modulates it. The bottom line cycles
through hints for whatever the cursor is on, and **F3** shows a page on how it works.

| Control | Action |
| --- | --- |
| VALUE, turn | move the cursor along the chain |
| VALUE, push (or OK) | on the wire: add a unit there; on a unit: move or delete it; on the source: choose it |
| Knob A-D, turn | the parameter's value |
| Knob A-D, push | open the parameter's chain |
| F1 + knob A-D, turn | the depth of the parameter's chain (its gain) |
| F1 + knob A-D, push | pin the parameter to the performance page, or unpin it (pinned names are underlined) |
| UP | leave the chain, back to its parameter |
| LEFT, RIGHT | the unit's other parameters, four a page |
| CLR | on a unit: its menu, at DELETE |
| F2 | choose the chain's source |
| F3 | help |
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
