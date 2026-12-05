# Controls

The touch screen is the instrument, the buttons are the shortcuts. ZL is the
shift key: hold it to reach the second meaning of a button.

On the console, touch `?` in the top bar to see this list in the app.

## Everywhere

| Input | Action | With ZL held |
| --- | --- | --- |
| + | Play / stop | Save the project |
| - | Switch between pads and sequencer | Undo |
| L / R | Previous / next bank (a to d) | Previous / next pattern (1 to 8) |
| ZR | Hold to record your hits while the beat plays | Hold and hit a pad to erase that pad from the pattern |
| Left stick click | Tap the tempo | Metronome on / off |
| Right stick click | | Next swing amount (50, 54, 58 ... 70 %, then back to 50) |
| + and - held together | Exit the app | |

Good to know:

- A pattern change while the beat plays waits for the next bar line. The
  pattern number shows where you are going.
- Undo takes back the last recording take or the last clear. A second undo
  brings the change back.
- The project saves itself a few seconds after you stop changing it and when
  you leave the app. ZL and + saves right away.

## Top bar (touch)

| Touch | Action |
| --- | --- |
| `pads`, `seq` | Switch screen |
| Triangle or square | Play / stop |
| Dot | Arm recording. Stays armed until you touch it again, so both hands are free |
| Arrows next to bpm, swing, pattern, bank | One step down or up. Hold the bpm or swing arrows to keep counting |
| `?` | Help, and the way out of the app |
| The mascot | Poke it |

## Pads screen

| Input | Action | With ZL held |
| --- | --- | --- |
| D-pad down, left, up, right | Pads 1, 2, 3, 4 | Pads 9, 10, 11, 12 |
| B, Y, X, A | Pads 5, 6, 7, 8 | Pads 13, 14, 15, 16 |
| Touch a pad | Play it. The middle is loud, the edge is soft | |

Pad 1 is at the bottom left, pad 16 at the top right. The small symbol in the
corner of a pad shows the button that plays it. The strip of lights above the
pads shows the sixteen steps of the pattern and where the beat is.

## Sequencer screen

Each row is a pad, each column one of the sixteen steps.

| Input | Action | With ZL held |
| --- | --- | --- |
| D-pad or left stick | Move the cursor | Up / down: pitch of the step, one semitone at a time |
| A | Turn the step on or off | |
| B | Hear the pad of the current row | |
| X / Y | Make the step louder / softer | X: clear the whole pattern. Y: clear the current row |

| Touch | Action |
| --- | --- |
| Tap an empty step | Turn it on |
| Tap a step that is on | Turn it off |
| Swipe along a row | Paint steps, or wipe them when you start on a step that is on |
| Drag up or down on a step | Set its level |
| Tap a pad name | Select the row and hear the pad |
| `pads 1-8` / `pads 9-16` | Show the other eight pads of the bank |

The height of the fill in a step shows its level. A small number on a step is
its pitch in semitones.

## Desktop build

The desktop build is for development. The keyboard stands in for the buttons
and the mouse for one finger. A game controller works too, with the buttons in
the same positions as on a Switch.

| Keys | Stands in for |
| --- | --- |
| `Z X C V`, `A S D F`, `Q W E R`, `1 2 3 4` | Pads 1 to 16, bottom row first |
| Arrow keys | D-pad |
| `L K I J` | A, B, X, Y |
| `U` / `O` | L / R |
| Left shift / right shift | ZL / ZR |
| Space or return | + |
| Tab or backspace | - |
| `T` / `Y` | Left / right stick click |
| Escape | Quit |

Command line options:

| Option | What it does |
| --- | --- |
| `--data <dir>` | Keep the project and the `samples` folder in `<dir>`. The environment variable `SIU_DATA_DIR` does the same |
| `--tour <dir>` | Play a scripted tour of the app and save a picture of every screen as BMP files in `<dir>` |
