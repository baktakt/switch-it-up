# Changelog

Notable changes to Switch It Up. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[semantic versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

The first playable slice. It will become 0.1.0 once it has been through a
round of testing on real consoles.

### Added

- Audio engine with 16 voices at 48 kHz: pitch, volume, pan and decay per
  pad, choke groups and a master limiter.
- Pads screen: a 4x4 touch grid with velocity from the touch position, the
  D-pad and face buttons as pads, four banks.
- Step sequencer: 16 steps, 8 patterns, level and pitch per step, swing,
  pattern changes on the bar line, steps painted by touch.
- Live recording with quantise, erase by pad, one level of undo.
- Two built-in kits with 32 sounds, synthesised when the app starts.
- Loading of up to 32 WAV files from `/switch/switch-it-up/samples/`.
- Sound browser: hold a pad, or press the right stick in, to put another
  sound on it. It lists the free sounds of the
  [sound library](https://github.com/baktakt/switch-it-up-sounds) by kind,
  the WAV files on the card and the built-in kits. A sound goes on the pad
  when you try it, `keep` saves the choice and `cancel` puts the old sound
  back. Library sounds are downloaded over HTTPS when they are first tried
  and kept on the SD card, so they work offline afterwards.
- Five sounds for the drone of drift (warm, hollow, organ, shimmer, pure) and
  five for its bells (bell, glass, mallet, pluck, drop), picked on the drift
  screen and saved with the project. `siu-render --drift` takes their names
  to render them.
- `siu-sounds`, a desktop tool that downloads from a sound library the way
  the app does, for trying out a library of your own.
- Tap tempo, metronome, autosave of the project to the SD card.
- Help panel with all controls, and a mascot that follows the beat.
- Pixel mascots: the first start asks whether you are a dog person (a black
  Griffon Belge), a cat person (a Siamese) or neither (a boombox). The pick
  is kept in `settings.txt`; ZR with a click of the right stick, or a long
  touch on the mascot, changes it. The mascot nods and wags in time with the
  pads and the beat and wears headphones while recording.
- A log file in the app's folder that records how each run started and how
  smoothly it drew, for bug reports from real consoles.
- Desktop build for development, unit tests, a scripted screenshot tour and
  CI that builds the `.nro`.
- Drift, an ambient machine on its own screen: a drone in a chosen key and
  scale that keeps playing under the pads and the sequencer, fireflies that
  ring notes of the scale, a reverb called haze, and a pond to play notes on
  by touch or with ZL and the buttons. Its settings are saved with the
  project. `siu-render --drift` renders it to a WAV file.
- Songs panel (ZL and +): save the beat as a named song in
  `/switch/switch-it-up/songs/`, open it again with its pad sounds, put back
  the beat from before, and export the beat as a Standard MIDI File with a
  track per pad, General MIDI drum notes and the tempo and swing.
- Song starter, off unless `keys.txt` holds a Claude API key: a sentence goes
  to the Claude API and a first beat comes back, with tempo, swing, key and
  scale, two patterns of drums, bass, chords and a lead, and drums from the
  sound library. An experimental `splice-token` lets Claude search Splice
  for matching samples through the MCP connector.
- Mixer screen (`mix` in the top bar): a fader for each pad of the bank,
  group faders for the drums, drift, the metronome and the main output, and
  meters. Faders glide, so moving one never clicks. Levels are saved with
  the project.
- Sway, an instrument for two hands on its own screen (`sway` in the top
  bar). The D-pad holds one of eight chords of drift's key and scale, and
  B, Y, X and A pluck ten reeds that are always tuned to that chord. R is a
  finger on the reeds for strumming and ZR hushes them. There are five note
  sounds (harp, pick, felt, keys, glow), four chord sounds (warm, hollow,
  organ, glass), three kinds of chords (plain, rich, open), an echo that
  follows the tempo, an arpeggiator that plucks in time with the beat, and
  a hold switch that keeps a chord sounding while you play or go to
  another screen. Its settings are saved with the project, and it has a
  group fader in the mixer. `siu-render --sway` renders a short piece on it
  to a WAV file.
- Motion: with a Joy-Con in each hand, leaning the right one moves the hand
  along the reeds of sway and raising it brightens the notes, leaning the
  left one lifts the chord through its inversions and raising it swells
  the chord, and a shake of either makes everything shimmer. With one
  sensor (Joy-Cons on the console, or a controller in one piece) it is the
  right hand. The sticks do the same, and the touch screen plucks, strums
  and holds chords too. A click of the right stick sets the middle. The
  `motion` control on the sway screen switches motion off or turns a
  direction around, and is kept in `settings.txt`. This has not been tried
  on a real console yet.
- A plucked note of sway is felt as a short buzz at its own pitch in the
  hand that played it, and a chord as a soft knock in the other hand. The
  line `rumble off` in `settings.txt` switches that off.
- The desktop build can play sway without Joy-Cons: the keyboard plucks the
  reeds, and the mouse stands in for a hand that leans, rises and shakes.
  A game controller with motion sensors is read like a Joy-Con.
- The log says which controllers are held, where each motion sensor reports
  "down", and whether its gyro agrees with its accelerometer.

### Fixed

- Distorted sound on the console. The app handed the console's sound system
  buffers of 512 frames, which is less than it can take without running dry,
  so it played many short gaps a second. The buffers are 1024 frames now,
  the audio thread no longer has the lowest priority, and the app measures
  whether the sound card keeps up: if it does not, it enlarges the buffers
  by itself, says so, and remembers the size in `settings.txt`.
- The limiter cut the top off every wave that was too loud. That added
  about 1.5 % of distortion to a loud bass note and flattened the loudest
  hits of a full beat. It now looks 2 ms ahead and turns the volume down
  smoothly before a loud moment, holds it there for 20 ms and lets it come
  back gently. A loud note comes out as the same note, only quieter.
- The desktop build stopped with `X Error of failed request: BadValue ...
  GLX` on Linux computers whose graphics driver cannot start. The app now
  finds that out before it draws and draws in software there.
- `cmake` no longer prints a line that looks like an error when libcurl is
  not installed. It says what is missing, what that means and how to get it.

### Changed

- On the Switch a pad answers sooner. The app now hands its sound to the
  console's sound system directly, in pieces of 5 ms, instead of through
  SDL's buffers of 21 ms. By what is known about that sound system, the
  wait between a hit and the moment the console starts to play it goes
  from 11 to 38 ms down to 10 to 15 ms. The app measures the console when
  it starts, keeps count of any holes in the sound, and goes back to the
  buffers by itself, with a note on the screen, if the new way does not
  hold up. The line `audio-output buffered` in `settings.txt` keeps it on
  the buffers.
- On the Switch a hit on the pads screen no longer waits for the next
  picture. The app used to read its buttons and its touch screen once per
  picture, so a hit waited 8 ms on average and up to 17 before its sound
  even started, and longer when a picture took long to draw. Now the part
  of the app that feeds the sound, which wakes up every 5 ms, reads them as
  well and starts a pad's sound right away. Every hit still sounds exactly
  once, and a hit right after a bank change still plays the new bank. The
  order of two presses counts to 5 ms now: ZL or the button for another
  bank has to be down before the pad, where a pad that was a moment early
  used to be forgiven if both fell into the same picture. If that part ever
  stops, the app reads the pads the old way by itself. The line
  `quick-pads off` in `settings.txt` keeps it on the old way. This has not
  been tried on a console yet.
- The sound of the engine arrives 2 ms later than before: the time the
  limiter needs to see a loud moment coming.
- `-` now walks through five screens: pads, sequencer, drift, sway and
  mixer.
- The chips of the top bar are a little narrower, to make room for `sway`.
  In the mixer the pad strips are a little narrower too, to make room for a
  fifth group fader, and the `drift` strip reads `on` or `off` instead of
  `drone on` or `drone off`.
- `Engine::setPadGain` and `Engine::setMasterGain` are replaced by fader
  levels: `setPadLevel` and `setBusLevel`.
