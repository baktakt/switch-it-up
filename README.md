# Sway

A pocket groovebox for Nintendo Switch homebrew. Sixteen pads, a step sequencer
and your own samples, in an app that looks like a toy and works like an
instrument.

![The pads screen while a beat plays](docs/images/pads.png)

> **Status: early.** This is the first playable slice, on its way to version
> 0.1.0. It was developed on the desktop build and still needs testing on
> real consoles. If you try it, please
> [open an issue](https://github.com/baktakt/switch-it-up/issues/new/choose)
> and tell us what works and what does not.

## What it does today

- **Pads.** A 4x4 grid you play with your fingers or with the buttons. Where
  you touch a pad sets how loud it hits: loud in the middle, soft at the edge.
- **Two built-in kits.** 32 sounds, all made by the app itself when it starts.
  There are no sample files in this repository, so there is nothing to license.
- **Step sequencer.** 16 steps, 8 patterns, level and pitch for every step,
  swing, and a pattern switch that waits for the bar line. Swipe to paint
  steps, drag a step up or down to set its level.
- **Live recording.** Hold ZR while the beat plays and your hits land on the
  grid. Hold ZL and ZR and hit a pad to erase it.
- **Your own samples.** Drop WAV files in a folder on the SD card and they
  show up on banks c and d.
- **A library of free sounds.** Hold a pad and a list opens with kicks,
  snares, hats, basses, voices, loops and more, sorted by kind. Tap a sound
  to hear it on the pad, press keep and it stays there. Sounds come from the
  [sound library](https://github.com/baktakt/switch-it-up-sounds) over the
  internet and are kept on the SD card, so they work offline from then on.
- **Drift, the ambient machine.** Pick a key and a scale and start a drone
  that breathes and slowly changes, while fireflies wander over a night pond
  and ring soft bells in the same scale. The drone and the bells have five
  sounds each to choose from. Touch the pond to play notes on top,
  then go back to the pads: the drone keeps playing under your beat.
- **Sway, an instrument for two hands.** One hand holds a chord on the
  D-pad, the other plucks and strums ten reeds that are always tuned to that
  chord, so every note fits. It plays in the key and scale of drift. With a
  Joy-Con in each hand you lean the right one along the reeds, raise a hand
  to open the sound up and shake it for a shimmer, and a plucked note buzzes
  in the hand that played it. An echo follows the tempo and an arpeggiator
  plucks in time with the beat. The sticks and the touch screen play it
  too.
- **Mixer.** A fader for every pad, plus faders for all the drums, the
  ambient machine, sway, the metronome and the main output. Pull the drone
  down under the beat, or the hats down under the kick, while it plays.
- **Songs.** Save the beat as a song on the SD card, open it again, and
  export it as a MIDI file to finish it in a DAW. ZL and + opens the list.
- **Song starter (optional).** Type what you want to make today, such as "a
  jazzy drum and bass track", and Claude writes a first beat into the pads
  and the sequencer: tempo, key, drums, bass and chords. It stays hidden
  until you put your own Claude API key in `keys.txt`. See
  [songs and the song starter](docs/SONGS.md).
- **The small things.** Tap tempo, metronome, undo, autosave, and a pixel
  mascot that nods and wags to your beat and puts on headphones to record.
  Dog person or cat person? The app asks on the first start.

| Sequencer | Drift |
| --- | --- |
| ![Step sequencer](docs/images/sequencer.png) | ![The drift screen with a drone in a minor](docs/images/drift.png) |
| **Sway** | **Mixer** |
| ![The sway screen: a chord sounds and a hand strums the reeds](docs/images/sway.png) | ![The mixer with the drone pulled down under the beat](docs/images/mixer.png) |
| **Recording** | **The first start** |
| ![Recording a kick](docs/images/recording.png) | ![The question of the first start: a dog, a cat or a boombox](docs/images/mascots.png) |

What comes next is in the [roadmap](docs/ROADMAP.md): perform effects, a
pattern chain with WAV export, a sample chopper, and playing the pads by
swinging detached Joy-Cons.

## Install on a Switch

You need a console that already runs homebrew through the Homebrew Menu.
Setting that up is outside the scope of this project.

1. Get `sway.nro`. Until the first release is published, take it from
   the latest green run of the [build workflow](https://github.com/baktakt/switch-it-up/actions/workflows/build.yml)
   (artifact `sway-nro`, you need to be signed in to GitHub), or
   [build it yourself](#build-from-source).
2. Copy it to `/switch/sway/sway.nro` on the SD card. If you had the app
   when it was called Switch It Up, your beats and samples move over from
   `/switch/switch-it-up/` by themselves on the first start (see the
   [install guide](docs/INSTALL.md#coming-from-switch-it-up)).
3. Open the Homebrew Menu **by holding R while you start any game**. That gives
   the app the full memory of the console. Opened from the Album it still
   runs, with less room for your own samples.
4. Start **Sway**. It boots straight into a kit that plays.

The [install guide](docs/INSTALL.md) has the details, a checklist for a first
test on hardware and help when something goes wrong.

## Controls

| Input | Action | With ZL held |
| --- | --- | --- |
| D-pad and B, Y, X, A | Pads 1 to 8 | Pads 9 to 16 |
| L / R | Previous / next bank | Previous / next pattern |
| ZR | Hold to record your hits | Hold and hit a pad to erase it |
| ZR and right stick click | Pick your mascot | |
| Left stick click | Tap the tempo | Metronome |
| Right stick click | Pick another sound for the pad | Step through swing amounts |
| + | Play / stop | Songs: save, open, export MIDI |
| - | Pads, sequencer, drift, sway, mixer | Undo |
| + and - held together | Exit | |

Hold a finger on a pad for a moment and the sound browser opens for that pad.

In the sequencer the D-pad moves the cursor, A turns a step on or off, X and Y
make it louder or softer. In drift, A starts and stops the drone, the D-pad
picks a control and X and Y turn it up or down; with ZL held the D-pad and
face buttons play the first eight notes of the scale. In the mixer, left and
right pick a fader and up and down move it.

Sway is played with both hands. The D-pad holds a chord, and with L held it
holds four more. B, Y, X and A pluck the four reeds under your hand. Lean the
right Joy-Con, or push the right stick, to move the hand along the reeds, and
hold R while you do it to strum. ZR hushes the reeds. On that screen L, R and
ZR play, so they do not change the bank or record.

Everything is listed in [docs/CONTROLS.md](docs/CONTROLS.md),
including the keyboard layout of the desktop build. On the console, touch the
`?` in the top bar for the same list.

## Your own samples

Put WAV files in `/switch/sway/samples/` on the SD card. The app
creates the folder the first time it runs.

- The first 32 files, in alphabetical order, land on the pads of banks c and d.
- Mono or stereo, 8 to 32 bit PCM or float, any sample rate.
- A file is cut after 20 seconds. Files larger than 64 MB are skipped.
- The file name becomes the pad label, so `01-fat_kick.wav` shows as
  `01 fat kick`.

## Sounds from the library

![The sound browser with the kicks of the library](docs/images/sounds.png)

Hold a finger on a pad for a moment, or press the right stick in, and the
sound browser opens for that pad. The pad still plays when you touch it: the
browser only opens when the finger stays.

- On the left are the kinds of sound: the folders of the
  [sound library](https://github.com/baktakt/switch-it-up-sounds), the WAV
  files on your card and the two built-in kits. Any sound can go on any pad.
- Tap a sound, or press A, and it goes on the pad and plays. Start the beat
  with + to hear it in place.
- `keep` (or X) keeps it. `cancel` (or B) puts the old sound back.

A sound is downloaded the first time you try it, so the console has to be
online for that. It is then kept in `/switch/sway/library/` and works
without a network. A dot marks the sounds that are on your card, a ring the
ones that are still online only. What you chose comes back the next time the
app starts.

Every sound in the library is free to use, in your own music too. Its licence
is CC0, or CC BY 4.0, which asks you to credit the author. The browser shows
the author and the licence of each sound. The
[sound library](https://github.com/baktakt/switch-it-up-sounds) has its own
repository, where you can add sounds or start a library of your own and
[point the app at it](docs/INSTALL.md#sounds-from-another-library).

## Build from source

The app is plain C++17 with SDL2. The same code builds for the Switch and for
the desktop, which is where most development happens.

### Desktop

```sh
# Debian or Ubuntu: sudo apt install build-essential cmake ninja-build libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev
# macOS:            brew install cmake ninja sdl2 sdl2_ttf pkg-config
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
./build/desktop/sway
```

libcurl is what downloads from the sound library. Without it the desktop
build still works and plays what is on the disk; `cmake` then says that
libcurl was not found, which is not an error.

On Linux the app draws with the graphics card when it can. Where the
graphics driver does not start (some virtual machines and remote desktops,
or a driver that was updated without a restart), other programs stop with
`X Error of failed request: BadValue ... GLX`. The app notices, says so in
its first lines, and draws in software instead: slower, but all there.

Linux is what CI builds and tests. macOS should work the same way but is not
checked automatically. On Windows the simplest route is WSL with the Linux
steps.

### Switch, with Docker

No toolchain to install. The official devkitPro image has everything:

```sh
docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 \
  sh -c "cmake --preset switch && cmake --build --preset switch"
```

The result is `build/switch/sway.nro`.

### Switch, with devkitPro installed

Install [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the
`switch-dev`, `switch-sdl2`, `switch-sdl2_ttf` and `switch-curl` packages, then:

```sh
cmake --preset switch
cmake --build --preset switch
```

## How the code is organised

```
src/core      audio engine, sequencer, kits, WAV and project files (no SDL, no libnx)
src/app       screens, widgets, drawing, input handling, the sound library
src/platform  the two places that know the hardware: Switch and desktop
tests         unit tests for the core, the input handling, motion and the sound library
tools         offline renderer for the kits, the demo, drift and sway, a sound library client, icon generator
docs          guides, roadmap, architecture
```

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the parts talk to
each other and the rules of the audio thread.

## Contributing

Bug reports, test reports from real hardware, sounds, code and ideas are all
welcome. Start with [CONTRIBUTING.md](CONTRIBUTING.md). Everyone taking part
is expected to follow the [code of conduct](CODE_OF_CONDUCT.md).

## Licence and credits

The code is released under the [MIT licence](LICENSE).

The app embeds three typefaces, all under the SIL Open Font License 1.1:
[Quicksand](https://github.com/andrew-paglinawan/QuicksandFamily) by the
Quicksand Project Authors, [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono)
by the JetBrains Mono Project Authors and, for the logo,
[Fredoka](https://github.com/hafontia/Fredoka-One) by the Fredoka Project
Authors (the SemiBold instance of the variable font). Their licence texts are in
[assets/fonts](assets/fonts).

Built with [devkitPro](https://devkitpro.org), [libnx](https://github.com/switchbrew/libnx),
[SDL2](https://www.libsdl.org) and [curl](https://curl.se).

The sounds of the [sound library](https://github.com/baktakt/switch-it-up-sounds)
are not part of this repository. Each one has its own author and licence,
listed in the credits of that repository.

## Disclaimer

Sway is an independent, non-commercial homebrew project. It is not
affiliated with, endorsed by or sponsored by Nintendo. Nintendo Switch is a
trademark of Nintendo. The project contains no Nintendo code or assets, and it
does not help with piracy in any way.
