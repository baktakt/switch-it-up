# Roadmap

Switch It Up wants to be a pocket groovebox you cannot put down: 16 pads, a
step sequencer and a sampler you can play on the couch, on a train, or docked
on a TV with friends. A toy on the surface, deep enough underneath to finish a
whole beat on the console.

Five ideas steer every decision:

- **Sound in one second.** The app boots straight into a kit that plays. No
  menus before the first hit.
- **Hands, not menus.** Every core action lives on a button chord or a touch
  gesture. Screens are for seeing, not for digging.
- **Playful but serious.** Bold shapes, a little character and silly
  animations on top of a real sequencer and real sampling.
- **Made for the Switch.** Detachable controllers, a touch screen, motion
  sensors, rumble and a TV dock are features to design around.
- **Finish on the device.** From an empty project to an exported WAV without
  touching a computer.

This page is a plan, not a promise. Order and scope change with what we learn
from people playing it.

## Where we are: 0.1.0, the first playable slice

- [x] Audio engine: 16 voices, 48 kHz stereo, pitch, volume, pan and decay per pad
- [x] Pads: 4x4 touch grid, D-pad and face buttons, 4 banks, velocity from touch position
- [x] Sequencer: 16 steps, 8 patterns, level and pitch per step, swing, live recording with quantise
- [x] Two built-in kits, synthesised by the app
- [x] Your own WAV files from the SD card
- [x] A sound browser on every pad, with a library of free sounds that are
  downloaded when you try them and kept on the SD card
- [x] Master limiter, metronome, tap tempo
- [x] One project with autosave and undo
- [x] Visual style, first version: module colours, pad animations, one mascot
- [x] Desktop build, unit tests and CI that builds the `.nro`
- [x] A pixel mascot to pick on the first start: dog, cat or boombox. It
  dances to the beat and wears headphones while recording
- [x] Drift, an ambient machine: a drone in a chosen key and scale, fireflies
  that ring notes of the scale, a reverb, and notes to play on top
- [x] Mixer: a fader for every pad, group faders for the drums, drift, sway,
  the metronome and the main output, with meters
- [x] Sway, an instrument for two hands: chords of drift's key and scale on
  the D-pad, ten reeds to pluck and strum that are tuned to the chord, an
  echo and an arpeggiator in time with the beat. With a Joy-Con in each hand
  it is played by leaning, raising and shaking them, and a plucked note
  buzzes in the hand

## Next: a complete first version

The first complete version is done when you can start the app, make a beat of
four patterns from the built-in kits or your own samples, and export it as a
WAV, all in handheld mode.

- [ ] **Hardware pass.** Measure latency and CPU load on real consoles, tune the
  audio buffer, check the picture when docked, and find out whether the
  motion sensors and the rumble of sway feel right in the hands. See the
  [test checklist](INSTALL.md#checklist-for-a-test-on-hardware).
- [ ] **Perform effects.** A strip on the screen edge with four effects you hold
  to play: filter, stutter, tape stop and bitcrush. The right stick sweeps the
  filter.
- [ ] **Pattern chain.** Line patterns up into a song.
- [ ] **WAV export** of the chain to the SD card.
- [ ] **Two more kits,** with a character each.
- [ ] **Projects.** More than one, with names, and a recovery copy of the last one.
- [ ] **First-run tour.** Sixty seconds that end with your first beat.
- [ ] **Crash log** written to the SD card, to make bug reports useful.

## Later

1. **Sampler and sound.** Chop a sample into slices and spread them over the
   pads, resample the output to a new pad, a sound page per pad (pitch,
   start, attack, decay, filter, drive, pan, volume), patterns of up to 64
   steps, chance and nudge per step, note repeat.
2. **Switch features.** More motion play with detached Joy-Cons (see below),
   rumble as a metronome and on pad hits, shake to roll a variation of a
   pattern, a TV view with a larger grid for docked play.
3. **Tape and performance.** A four-track tape that records performances, more
   perform effects, export of separate stems, a jam mode for two players with
   one Joy-Con each.
4. **Connect.** USB MIDI controllers and MIDI clock. Audio input over USB is
   uncertain on this platform and needs an experiment first.

Ideas for drift: record notes from the pond into the sequencer, let the
fireflies follow the tempo of the beat, fireflies that ring a sound from the
sound library instead of a bell, a granular layer built from your own
samples, and pads that play tones in the drone's scale.

Ideas for sway: record what the hands play into a loop that follows the
pattern, a flick of the wrist that plucks a reed, a rumble switch on the
screen, chords of your own choice on the eight cards, and a second player
on one Joy-Con.

Ideas for the sound browser: whole kits to load in one go, a search by name,
favourites, and a way to tune a sound to the key of the beat.

Not planned for now: online sharing, synthesiser engines beyond the drum
synthesis, drift and sway, plugin formats.

## Motion play with detached Joy-Cons

Each Joy-Con has an accelerometer and a gyroscope, and libnx can read them.
Sway is the first screen that does: it is played by leaning, raising and
shaking the controllers, and the part that works out what a hand does from
the readings of its sensor (`src/app/motion.h`) is there for everything
below to build on. It has not been tried on a real console yet, which is the
first thing to do.

The next idea is to use the controllers as drumsticks and effect wands:

- **Air drums.** Swing a Joy-Con down and the app fires a pad when it sees the
  sharp stop at the end of the swing. The strength of the swing sets the
  velocity.
- **Direction picks the pad.** The angle at the moment of the hit chooses the
  sound: left Joy-Con flat for the kick, tilted up for the snare, right
  Joy-Con for hats and clap. A shoulder button switches to a second set.
- **Twist and tilt for effects.** Roll the right Joy-Con to sweep the filter,
  tilt it up for more delay, point it down to duck the volume. Effects only
  respond while a button is held, so nothing moves by accident.
- **Gestures as triggers.** A quick flick for a stutter, a shake for a new
  variation.
- **Rumble as feedback.** Each detected hit pulses the Joy-Con that played it.

The open question is timing. Wireless polling and hit detection add latency,
probably somewhere around 15 to 30 ms. That number is an estimate and has to
be measured. It is fine for effects and loose drumming, and recorded air drums
will snap to the grid by default. A small prototype early on will show whether
it feels tight enough.

The code is ready for it: every pad hit already goes through one function, and
the readings of the sensors already arrive in the input layer. See
[ARCHITECTURE.md](ARCHITECTURE.md#motion).

## Want to help?

Pick anything from the lists above, or look at the
[open issues](https://github.com/baktakt/switch-it-up/issues). Reports from
real hardware and new sounds are as welcome as code.
[CONTRIBUTING.md](../CONTRIBUTING.md) explains how to get started.
