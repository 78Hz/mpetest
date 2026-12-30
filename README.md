# MPETEST

A one-oscillator synth for the M-VAVE FM-1 that shows what an MPE or MPE+ controller, such as the Expressive E Osmose, really sends.

| On the Osmose | MIDI | What you hear | Colour |
| --- | --- | --- | --- |
| Press | channel pressure | volume | orange |
| Push deeper (aftertouch) | CC74 | sine to sawtooth | blue |
| Wiggle sideways | pitch bend | pitch | purple |

Each MIDI channel is one voice. There is no filter, envelope or effect, so a fault you hear is in the MIDI. The lower MPE zone only: channel 1 is the master, 2 to 16 the notes.

## Test

1. Play a key on the FM-1 itself. If it sounds, the synth and speaker are fine.
2. Connect the Osmose and set it to Ext MIDI > config > mpe.
3. Press SEL for CHECK. Press a key slowly, push deep, wiggle it, then hold two keys at once and let go. The screen says what to do next.

| CHECK says | Meaning |
| --- | --- |
| MPE WORKS | notes, bend, press and CC74 all arrive, each note on its own channel |
| MPE+ WORKS | the same, and CC87 fine bits arrive too |
| NOT MPE: ALL ON CH 1 | the Osmose is in a classic keyboard mode |
| EACH NOTE COMES TWICE | two Osmose ports reach the FM-1 at once |
| NOTES SHARE A CHANNEL | two different notes arrived on one channel |

## Controls

| Control | Does |
| --- | --- |
| SEL, SELECT knob | next page: KEY, CHECK, LOG (raw messages) |
| HOME | the KEY page |
| PLAY | start the test again |
| REC | hold the log |
| K1 BEND | range: AUTO (from the controller, else 48), 1, 2, 12, 24, 48, 96 semitones |
| K2 CC87 | use or ignore MPE+'s fine bits, to compare by ear |
| K3 SMOOTH | 0 to 50 ms; OFF makes 7-bit steps easiest to hear |
| K4 USB | DEVICE, or HOST for an Osmose plugged into the FM-1 through a powered hub |

In CHECK, `B 12 P 340 A 95` counts the CC87s used by bend, press and aftertouch. `?` counts any that refined nothing.

MPETEST saves no settings.

## Build

Push this folder to a GitHub repository. The workflow builds `mpetest.fwsc`; download it from the run's `firmware` artifact and install it with FM-1 Manager. Take a whole-flash backup first.

On a computer, for the simulator only:

    sh get_base.sh
    python3 fm1-base/tools/build.py . --host
    build/host/mpetest_host tests/host/osmose.txt build/host

The package identity is `FM-1_78`. Change `id_prefix` in `fm1.toml` if another firmware uses it.

MPL-2.0, as fm1-base.
