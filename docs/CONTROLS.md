# Controls

The touch screen is the instrument, the buttons are the shortcuts. ZL is the
shift key: hold it to reach the second meaning of a button.

On the console, touch `?` in the top bar to see this list in the app.

## Everywhere

| Input | Action | With ZL held |
| --- | --- | --- |
| + | Play / stop | Open the [songs panel](SONGS.md): save, open, export MIDI, song starter |
| - | Next screen: pads, sequencer, drift, mixer | Undo |
| L / R | Previous / next bank (a to d) | Previous / next pattern (1 to 8) |
| ZR | Hold to record your hits while the beat plays | Hold and hit a pad to erase that pad from the pattern |
| ZR and right stick click | Pick your mascot: dog, cat or neither | |
| Left stick click | Tap the tempo | Metronome on / off |
| Right stick click | Open the [sound browser](#sound-browser) for the selected pad (not on the drift screen, and not while ZR is held) | Next swing amount (50, 54, 58 ... 70 %, then back to 50) |
| + and - held together | Exit the app | |

Good to know:

- A pattern change while the beat plays waits for the next bar line. The
  pattern number shows where you are going.
- Undo takes back the last recording take or the last clear. A second undo
  brings the change back.
- The project saves itself a few seconds after you stop changing it and when
  you leave the app. ZL and + saves right away and opens the songs panel.

## Top bar (touch)

| Touch | Action |
| --- | --- |
| `pads`, `seq`, `drift`, `mix` | Switch screen. A dot on `drift` means the drone is playing |
| Triangle or square | Play / stop |
| Dot | Arm recording. Stays armed until you touch it again, so both hands are free |
| Arrows next to bpm, swing, pattern, bank | One step down or up. Hold the bpm or swing arrows to keep counting |
| `?` | Help, the songs panel, and the way out of the app |
| The mascot | Poke it. Keep your finger on it to pick another one |

## The mascot

The first time the app starts it asks whether you are a dog person or a cat
person. Dog people get a black Griffon Belge, cat people a Siamese, and
everybody else a little boombox in the colour of the screen. Your pick sits in
the top right corner and is remembered for the next start.

To change it, hold ZR and click the right stick, or keep a finger on the
mascot. ZR is also the record button, but nothing is recorded as long as you
play no pad, and undo keeps what it had.

| Input | Action |
| --- | --- |
| D-pad left / right | Move between the three cards |
| A | Take the card under the cursor |
| B or right stick click | Close without changing anything |
| Touch a card | Take it |
| Touch beside the panel | Close without changing anything |

The first time there is nothing to go back to, so the panel stays until you
pick one.

What the mascot does:

| When | Dog and cat | Boombox |
| --- | --- | --- |
| A pad plays | Nods, perks up its ears and wags. Blinks on hats, opens its mouth on snares and voices, looks towards the pad | Speakers thump, the handle jumps, the antenna wags |
| The beat plays | Nods on every beat and wags its tail once per beat | Thumps on every beat, the tape reels turn, the antenna swings |
| Recording | Puts on red headphones and wags twice as fast | The tape window goes dark with red reels, a lamp blinks, everything turns twice as fast |

## Pads screen

| Input | Action | With ZL held |
| --- | --- | --- |
| D-pad down, left, up, right | Pads 1, 2, 3, 4 | Pads 9, 10, 11, 12 |
| B, Y, X, A | Pads 5, 6, 7, 8 | Pads 13, 14, 15, 16 |
| Touch a pad | Play it. The middle is loud, the edge is soft | |
| Hold a pad | Open the [sound browser](#sound-browser) for it | |

Pad 1 is at the bottom left, pad 16 at the top right. The small symbol in the
corner of a pad shows the button that plays it. The strip of lights above the
pads shows the sixteen steps of the pattern and where the beat is.

A pad plays the moment you touch it, as always. When the finger stays, a bar
fills along the bottom of the pad, and after a good half second the sound
browser opens. Fast playing never opens it by accident, and it stays shut
while you record or erase.

## Sound browser

The sound browser puts another sound on a pad. It opens for one pad at a
time, and the pad plays every sound you try, so you hear it where it will be
used. The beat can keep playing underneath.

On the left are the kinds of sound:

- the folders of the [sound library](https://github.com/baktakt/switch-it-up-sounds):
  kicks, snares, claps, hats, cymbals, toms, percussion, bass, tones, voices,
  fx, ambient and loops,
- `your card`: the WAV files in your `samples` folder,
- the two built-in kits. Any of their sounds can go on any pad.

The browser opens where the sound of the pad is. For a pad you never changed
that is the kind that fits it: the kicks for a pad that plays a kick.

| Input | Action |
| --- | --- |
| D-pad up / down | Move through the list. With ZL held: a page at a time |
| D-pad left / right, L / R | Previous / next kind of sound |
| A | Try the sound: it goes on the pad and plays |
| X | Keep the sound and close |
| B | Cancel: the pad gets its old sound back |
| + | Play / stop the beat |

| Touch | Action |
| --- | --- |
| Tap a sound | Try it |
| Drag the list | Scroll |
| Tap a kind | Show its sounds |
| `keep` / `cancel` | Keep the sound, or put the old one back |

Each line shows the name of the sound, who made it, its licence and its
length. A dot at the end means the sound is on your card. A ring means it is
still online only: it is downloaded when you try it, which takes a moment the
first time, and stays on the card after that. Without a network the browser
shows the list from last time, and the sounds with a dot still work.

Good to know:

- A sound from the library or from your card plays in the middle of the
  stereo picture. Hats from the library cut each other off, like the closed
  and open hat of the built-in kits.
- Steps in the sequencer belong to the pad, not to the sound: a new sound
  plays the pattern the old one had.
- Your choices are saved as soon as you press keep, in `pad-sounds.txt`, and
  come back when the app starts. To get a pad's own sound back, open the
  browser on it and pick that sound from the kit or from `your card`. To get
  all pads back at once, delete `pad-sounds.txt`.
- While the browser is open nothing is recorded.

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
| Hold a pad name | Open the [sound browser](#sound-browser) for that pad |
| `pads 1-8` / `pads 9-16` | Show the other eight pads of the bank |

The height of the fill in a step shows its level. A small number on a step is
its pitch in semitones.

## Drift screen

Drift is the ambient machine: a drone in the key and scale you pick, and
fireflies that ring notes of the same scale. On the left is the pond, a
ladder of the scale's notes over two octaves with the root at the bottom, in
the middle and at the top. The drone keeps playing when you switch to the
pads or the sequencer.

| Input | Action | With ZL held |
| --- | --- | --- |
| A | Drone on / off. It fades in and out over a few seconds | Play note 8 |
| D-pad | Pick a control | Down, left, up, right: notes 1 to 4 of the scale |
| X / Y | Turn the picked control up / down, or pick the next / previous sound | X: note 7. Y: note 6 |
| B | Ring the root note | Note 5 |

| Touch | Action |
| --- | --- |
| Tap the pond | Ring the note of the line under your finger. Left and right set the pan |
| Slide up or down the pond | Strum through the notes you cross |
| The `drone` chip | Drone on / off |
| Arrows of a control | One step down or up. Hold to keep going |

| Control | What it does |
| --- | --- |
| key | The root note, c to b |
| scale | major, minor, dorian, lydian, mixolydian, phrygian, penta major, penta minor |
| octave | Moves the drone and the notes down or up by an octave |
| drone level | Volume of the drone. The notes and fireflies are not affected |
| drone sound | What the drone is made of: warm, hollow, organ, shimmer or pure |
| tone | How bright the drone is |
| motion | How much the drone breathes, drifts in tune and moves in brightness |
| haze | The reverb on everything drift plays: more haze, a longer, softer tail |
| fireflies | How many fireflies fly, 0 to 6. They only fly while the drone is on |
| wander | How fast the fireflies move and how often they glow |
| bell sound | What a firefly or your finger rings: bell, glass, mallet, pluck or drop |
| sparkle | Volume of the fireflies' bells |

| Drone sound | What you hear |
| --- | --- |
| warm | Two saw waves slightly out of tune, behind a filter. The sound drift started with |
| hollow | Square waves: woody and a little nasal, like a clarinet choir |
| organ | Sine waves stacked like organ pipes. Tone pulls out the high pipes |
| shimmer | One wave bends another, so the colour keeps turning. Tone sets how much |
| pure | Sine waves only. Tone adds the octaves above |

| Bell sound | What you hear |
| --- | --- |
| bell | A soft bell with a long tail. The sound drift started with |
| glass | Thinner and a little out of tune with itself, like a struck glass |
| mallet | A knock of wood, then an almost pure tone |
| pluck | A string: bright when it is picked, dull soon after |
| drop | A drop of water that falls onto its note and is gone |

The two sounds go round in a circle. The drone changes sound with a short dip
in volume instead of a click. A new bell sound rings once when you pick it,
and notes that already ring keep the sound they were struck with. Both are
saved with the project.

A firefly rings the line it floats over when it glows. A change of key or
scale makes the drone glide to the new chord instead of jumping.

## Mixer screen

The mixer sets how loud things are. On the left are the sixteen pads of the
current bank, pads 1 to 8 on top and 9 to 16 below; L and R show another
bank. On the right are the group faders:

| Fader | What it turns up or down |
| --- | --- |
| drums | All pads together, played by hand or by the sequencer |
| drift | Everything the ambient machine plays: drone, bells and haze |
| click | The metronome |
| main | Everything, just before the limiter |

Faders go from 0 (silent) to 10. At 8, marked with a small tick, a sound
plays as it is; 9 and 10 make it louder. A pad strip lights up in the colour
of its sound when it plays, and the group faders have a meter next to them.
The levels are saved with the project.

| Input | Action |
| --- | --- |
| D-pad left / right | Pick a fader |
| D-pad up / down, X / Y | Louder / softer |
| A | Play the pad of the picked strip. On `drift`: drone on / off. On `click`: metronome on / off |
| Right stick click | Open the [sound browser](#sound-browser) for the pad of the picked strip. Nothing happens on a group fader |

| Touch | Action |
| --- | --- |
| Touch or drag a fader | Set its level: the knob jumps to your finger and follows it |
| Tap the name of a pad | Hear the pad and pick its strip |

The drone level and sparkle on the drift screen balance the drone against the
fireflies' bells; the `drift` fader sets how loud all of drift sits under the
beat.

## Desktop build

The desktop build is for development. The keyboard stands in for the buttons
and the mouse for one finger. A game controller works too, with the buttons in
the same positions as on a Switch.

| Keys | Stands in for |
| --- | --- |
| `Z X C V`, `A S D F`, `Q W E R`, `1 2 3 4` | Pads 1 to 16, bottom row first. On the drift screen, the notes of the pond from the bottom up. On the mixer, they play the pads too |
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
