# Magic 8 Ball

A Magic 8 Ball for the Shanling Q2 running [Q2 Pod](https://github.com/DiamondBond/q2-pod).
It shows up in **Library → Games**.

<p align="center">
  <img src="docs/screenshot.png" alt="The start screen: the Magic 8 Ball title over a rainbow sunburst, and the ball's blue pyramid saying Press centre button to shake" width="375">
  <img src="docs/answer.png" alt="After 20 shakes: the pyramid says Without a doubt, with ribbons of colour and twinkles in the liquid" width="375">
</p>

| To | Do this |
| --- | --- |
| Ask it something | Think of a question, then press **Centre** |
| Close it | Press **Return** (holding Return also works) |

Each press shakes the ball. The pyramid sinks into the liquid, turns over and floats back up
with one of the 20 classic answers. Keep shaking: at 5 shakes four ribbons of colour start to
shimmer in the liquid, at 10 and 15 they shimmer more, at 15 a couple of twinkles join them and
from 20 there are lots. No sound. Left untouched for 5 minutes it closes by itself.

## Installing

[Download `magic8.zip`](https://github.com/causeburn/q2-magic8/releases/latest/download/magic8.zip) from the
[latest release](https://github.com/causeburn/q2-magic8/releases/latest).

1. Unzip `magic8.zip`. It holds one folder, `.magic8` (hidden on a Mac: Cmd+Shift+. in Finder shows it).
2. Plug the Q2 into your computer and copy `.magic8` to the root of the microSD card.
3. Eject, unplug, and open **Library → Games → Magic 8 Ball**.

## Building

`./build.sh` makes `dist/magic8.zip` (needs `clang` and `ld.lld`). `tools/assets.py` cuts
`assets/reference.png` into the layers in `assets/` (needs Pillow and numpy): run it after changing the
picture. `cc -DHOST magic8.c -o /tmp/m8 && /tmp/m8 /tmp/frames` renders a scripted 40-second session to
PPM frames for a preview.

The game is one C file with no libraries, after [Buddy](https://github.com/DiamondBond/q2-fidget)'s
approach: its own syscalls, drawing straight on `/dev/fb0`, and Q2 Pod's input on
`/tmp/q2-magic8.input.sock`. The pixel font is Liberation Sans Bold (SIL Open Font License 1.1).
