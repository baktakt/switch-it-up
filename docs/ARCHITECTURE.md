# Architecture

Switch It Up is one C++17 program in three layers. Each layer only knows the
ones below it.

```
 platform                    app                                   core
+------------------+   +----------------------------------+   +------------------+
| Switch: libnx    |   | Input    presses, touch, motion  |   | Engine           |
| pad and touch    |-->| App      state and actions       |-->|  pads, voices,   |
| Desktop: keys,   |   | screens  pads seq drift sway mix |   |  sequencer clock |
| mouse, gamepad   |   | Canvas   one texture, one batch  |   | kits, wav, files |
+------------------+   +----------------------------------+   +------------------+
   fills RawInput          sends commands, reads state           render() runs on
   once per frame                                                the audio thread
```

| Folder | What lives there | May use |
| --- | --- | --- |
| `src/core` | Audio engine, sequencer, the two synthesisers (drift and sway), built-in kits, WAV and project files | The C++ standard library only |
| `src/app` | The app: input handling, what the hands do with the motion sensors, screens, drawing, downloads from the sound library | `core`, SDL2, SDL2_ttf, libcurl (`http.cpp` only) |
| `src/platform` | Buttons, touch, motion sensors, the buzz in the controllers, data folder, memory mode and the console's own way to take sound, once for the Switch and once for the desktop | `app/input.h`, `core`, SDL2, libnx (Switch file only) |

Keeping `core` free of SDL and libnx is what lets the unit tests and the
offline renderer run anywhere, and it keeps the door open for other front
ends.

## Threads

| Thread | Runs | Talks to the others through |
| --- | --- | --- |
| UI (main) | Input, update, draw, 60 times a second | Engine commands and atomics |
| Audio (started by SDL) | `AudioOutput::callback`, or `AudioOutput::feedLoop` when sound is fed to the Switch directly. Both call `Engine::render`, and only one of them exists at a time. The second also reads the buttons and the touch screen, for the [pads that do not wait for the picture](#pads-that-do-not-wait-for-the-picture) | Atomics it publishes |
| Loader (short-lived) | Reads your WAV files when the app starts | A locked list the UI thread empties in `SoundBank::poll` |
| Song starter (short-lived) | Sends one request to the Claude API and reads the answer | A locked result the songs panel takes in `SongsPanel::update` |
| Library worker | Downloads the list of the sound library and single sounds, and reads sounds from the card | A locked queue of jobs and a locked list of results the UI thread empties in `SoundLibrary::poll` |

## The rules of the audio thread

`Engine::render` decides when every sound starts, so it has to finish on time,
every time. Inside it and everything it calls:

- no memory allocation and no freeing,
- no locks,
- no file access and no logging,
- no work that can take longer on one block than on another, such as a loop
  over a list that can grow.

The UI thread reaches the engine in two ways:

- **Commands** for things that must happen in order: a pad hit, play, stop.
  They travel through a lock-free queue (`core/spsc_queue.h`) and are applied
  at the start of the next audio block.
- **Atomics** for everything that is a value: tempo, swing, pad settings and
  the pattern itself. Every step of every pattern is one `std::atomic<uint16_t>`
  holding velocity and pitch, so the UI can paint steps while the sequencer
  reads them.

Where the audio thread finds a pad hit itself (see
[Pads that do not wait for the picture](#pads-that-do-not-wait-for-the-picture)),
it starts the sound with `Engine::playPad`, between two blocks. That call
applies the commands that are waiting first, so a hit and whatever the UI
asked for before it keep their order.

In the other direction the engine publishes what the screen needs (current
step, position in the bar, trigger counters per pad, peak level) as atomics.
The UI never waits for the audio thread and the audio thread never waits for
the UI.

A sample handed to `Engine::setPadSample` must stay alive for as long as the
engine could play it. The app never frees a sample while it runs.

## The clock and the sequencer

The engine counts time in steps (sixteenths). For every audio block it works
out how many frames are left until the next step. If a step falls inside the
block, the block is split there: mix up to the step, fire it, mix on. A hit
therefore starts on its exact sample no matter how large the audio buffer is.
The unit test `block size does not change timing` guards this.

- **Swing** delays every second sixteenth. 50 % is straight, 66 % is a triplet
  feel.
- **Tempo** is read again for every block, so it can change while playing.
- **Pattern changes** wait for the bar line when the transport runs.
- **Live recording** writes a hit to the nearest step. If that step is still
  ahead, the engine remembers not to play it a second time when the playhead
  gets there.

## Voices

There are 16 voices, plus 8 spare slots that only hold fade-outs. Hitting a
pad that is still sounding restarts it, and a pad can silence others through a
choke group (the closed hat cuts the open hat). In both cases, and when the
oldest voice has to make room, the old sound fades over 3 ms in a spare slot
instead of stopping dead, which would click.

Each voice reads its sample with linear interpolation, so pitch is just a
playback rate.

## The mixer

Every pad has a fader, and five group faders (`Bus` in `core/engine.h`) sit
on top: drums (all voices), drift (the ambient machine), sway (the
instrument for two hands), click (the metronome) and main. A fader is a whole number from 0 to 10, stored as an
atomic, and `mixGain` turns it into a gain on a square curve: 8 plays a
sound as it is, 4 is about -12 dB, 10 about +4 dB, 0 is silent. The main
fader at 8 is a gain of 0.8, which leaves room before the limiter: one sound
alone never reaches it.

`Engine::render` mixes each bus in chunks of up to 256 frames into a scratch
buffer of its own, then adds it to the output through the bus fader, so
nothing allocates. Faders never jump: each voice and each bus glides towards
its new gain over about 10 ms, frame by frame, so pulling a fader while a
sound plays does not click (the test `fader glides` checks this). After its
fader every bus publishes its peak, which the meters on the mixer screen
show.

## The limiter

Several sounds at once are often louder than a sound card can play: a beat
with a bass under it easily peaks at twice the ceiling. The last thing in
`Engine::render` is therefore a limiter (`core/limiter.h`) that keeps every
frame under 0.92, whatever comes in.

It must not do that by turning each frame down as it arrives. That cuts the
top off every wave that is too loud, and on a bass note about 1.5 % of what
you then hear was never played. The limiter knows what is coming instead: it
holds the mix back by 96 frames (2 ms) and uses that time.

- The gain goes down in a smooth curve that is complete when the loud frame
  is played.
- It stays down for 20 ms after a peak. The wave tops of a bass note are
  closer together than that, so the gain stands still from one to the next
  instead of following every wave.
- Then it comes back over a few tenths of a second.

What comes out is always what went in, times a gain that moves gently. The
tests `limiter holds every stream` and `loud bass keeps its shape` check
that, and that no frame ever passes the ceiling. The price is that
everything `Engine::render` hands out is `Engine::kLatencyFrames` late.

With the faders at 8 a full beat is 7 to 9 dB over the ceiling on its
loudest hits, so the limiter works on every one of them and the beat sounds
pressed together. That is a choice of level, not a fault: with the main
fader at 6 the same beat barely touches the limiter.

## From the engine to the sound card

There are two ways from `Engine::render` to the sound card. Both are in
`app/audio_output.cpp`, and both play 48 kHz, 16 bit stereo.

### Through SDL

The way every device has. The app opens an SDL audio device, SDL's audio
thread calls back for every buffer, and the callback has the engine render
it.

How many frames a buffer holds is the platform's choice
(`platform::audioBufferFrames`): 512 on the desktop, 1024 on the Switch.
Small buffers mean little delay between a press and its sound. But a sound
card that is handed buffers too small for it runs dry between them and plays
gaps, many times a second, and that does not sound like gaps: it sounds
distorted.

So the app measures (`core/audio_health.h`). Every callback notes when it
was asked and how many frames the engine had rendered by then. Once a frame
the UI thread compares the two, over windows of two seconds. A healthy sound
card takes 48000 frames a second. One that takes less than 98.5 % of that,
three windows in a row, is running dry: the app then opens the device again
with buffers twice as large, says so on the screen, and keeps the size in
`settings.txt` (`audio-buffer 2048`) so the next start begins there. The
log has a line for each of these steps, all starting with `audio:`.

### Directly, on the Switch

SDL's audio driver for the Switch hands the console's audio renderer one
buffer at a time, and waits for the news that this buffer plays before it
fetches the next. That is why its buffers have to be long (see
[Switch specifics](#switch-specifics)), and a long buffer is a long wait: a
hit that comes just after a buffer was rendered sits out the 21 ms until the
next one.

The renderer itself works in ticks of 5 ms. In every tick it plays 240
frames: a *piece*. So on the Switch the app feeds it piece by piece. A
thread of `AudioOutput` wakes up at every tick, asks the renderer how many
pieces it has played, and hands over just enough new ones. How many that is,
`core/audio_feed.h` decides. It has no libnx in it, so it is tested on the
desktop like the rest of `core`.

- **How old is the news?** A piece the renderer reports as waiting may have
  been played already. How late its reports are is written down nowhere, so
  the feed measures it when the output opens: four times it hands over one
  silent piece on its own and counts the ticks until the renderer reports
  that piece as played. Two, by what is known about the renderer.
- **How many pieces?** As many as the news hides, plus one to spare. With
  news two ticks old that is three. The spare piece keeps the sound whole
  when the thread wakes up a tick late. Every piece then plays 10 ms after
  it was rendered.
- **Holes.** The renderer does not say when it ran out of pieces. So the
  feed keeps books: what it handed over, when, and how many ticks went by
  since. From those it works out when the renderer had nothing to play.
  Three holes within ten seconds, and it keeps one more piece on the way,
  which costs 5 ms. The renderer holds four pieces for a voice. If the sound
  has holes even then, the feed gives up.
- **Are the books right?** They rest on a model of the renderer. At every
  wake-up the feed holds them against the renderer's own count of played
  pieces. A renderer that has played fewer than the books say went without
  sound on a tick the books did not see coming, and that is a hole like the
  others. One piece of difference is let go: news that is a tick older for
  once looks the same, and takes itself back at the next wake-up.
- **Giving up.** It also gives up when a piece it handed over is never
  played, when the renderer stops, when the renderer takes pieces faster
  than it can play them (which is what it does with pieces it cannot read),
  and when its reports cannot be about these pieces. `AudioHealth` watches
  this way too, as a second opinion that knows nothing about pieces. In all
  these cases the app closes the direct way and opens SDL's for the rest of
  the run, with a note on the screen. The next start tries again.

The log tells what happened, in lines starting with `audio:`: the delay
that was measured, every change in the number of pieces, the reason for
giving up, and at the end of a run how many holes, late wake-ups and pauses
were counted, and how far the renderer's count was from the books: 0 behind
and 0 ahead on a console that works the way the model says. The line
`audio-output buffered` in `settings.txt` keeps the app on SDL's way.

By the model of the renderer that all of this is built on, the wait between
a hit reaching the engine and the renderer playing it is 11 to 38 ms on
SDL's way with 1024 frames, and 10 to 15 ms on the direct way. Those numbers
come from the model, not from a measurement on a console.

`core/pretend_renderer.h` is that model as code. The tests run the feed
against it. On the desktop, `SIU_DIRECT_AUDIO=pretend` puts it in the place
of the console's renderer (see [Desktop specifics](#desktop-specifics)), so
everything except the few libnx calls in `platform_switch.cpp` can be run on
a computer.

## Drift, the ambient machine

`core/drift.h` is a small synthesiser that the engine owns and mixes in at
the end of every block, before the limiter. It follows the same rules as the
rest of the audio thread: settings are atomics, notes played by hand travel
through their own lock-free queue, and what the screen draws (where the
fireflies are, which notes just rang, how far the drone has faded in) is
published as atomics.

- **Drone.** Four voices hold the root, the fifth, the octave and the third
  (or whatever the scale has there) of the chosen key and scale. Each voice
  is two slightly detuned oscillators, and the root adds a sine below,
  through a state variable low-pass. Every voice has its own slow LFO, which
  moves its brightness, volume and detune, so the chord never repeats
  exactly. A change of key glides over about a second.
- **Drone sounds.** The oscillators are what the drone sound setting swaps:
  band-limited saws (warm), squares made of two saws (hollow), stacked sines
  (organ), a sine bent by another an octave up (shimmer) or plain sines
  (pure). A filter cannot brighten a sine, so in organ and pure the tone
  setting also adds high partials. Each sound has a gain that makes it about
  as loud as the others. When the setting changes, the drone dips to silence
  over 30 ms, swaps and comes back, which is shorter than a click is loud.
- **Fireflies.** Up to six points that wander over the pond with a random
  push and soft walls. Each one glows on its own slow cycle and then rings
  the rung of the ladder it floats over. The simulation runs on the audio
  thread, once per chunk of 128 frames, so it costs nothing on the UI thread
  and is the same on every run.
- **Bells.** Ten voices, used by the fireflies and by notes played by hand.
  Three of the five bell sounds are two-operator FM with a sine table (bell,
  glass, mallet: they differ in the ratio of the two waves and in how fast
  the bend fades), one is a saw behind a low-pass that closes (pluck) and one
  a sine that falls onto its note (drop). A voice keeps the sound it started
  with, so a change of the setting never cuts a ringing note.
- **Haze.** A reverb made of three all-pass filters and four delay lines that
  feed each other through a Hadamard matrix, damped so the tail darkens. The
  delay lines are allocated once, when the engine is created.

The ladder is two octaves of the scale plus the top root, starting an octave
above the drone. `drift::rungNote` turns a rung into a MIDI note and is what
the tests check against the scales.

When the drone is off, no bell rings and the haze has had twelve seconds to
die away, `Drift::render` returns at once. Rendering drift with drums on top
takes about 0.3 % of real time on a desktop computer
(`siu-render --drift drift.wav` prints the figure). The Switch is several
times slower and has not been measured yet.

## Sway, the instrument for two hands

`core/sway.h` is the second synthesiser the engine owns. It has a bus of its
own and is rendered between two steps of the sequencer, like the drums, so
its arpeggio starts on the same sample as a kick. It reads its key and scale
from drift and follows the rules of the audio thread in the same way:
settings and what the hands do are atomics, plucked notes travel through a
lock-free queue, and which reeds rang and how far the chord has faded in are
published as atomics for the screen.

- **Chords.** `sway::chord` builds eight chords from the scale: four that
  stand on the notes most songs in that scale use, and behind each a shade
  that shares two of its three notes with it. A chord is stacked from the
  notes the scale has, so it never leaves the key: a third and a fifth
  (plain), a seventh on top (rich), or a second or fourth in place of the
  third (open). The same function names it. The tests check for every key,
  scale and shape that a chord stays in the scale and has a name of its
  own.
- **Reeds.** The ten reeds are the notes of the chord from the key note
  upwards (`sway::stringNote`). Every chord is laid out from that same
  note, so when the chord changes a reed moves by a few semitones at most
  and never leaps: a strum over a chord change sounds like one instrument.
  Notes that still ring and have no place in the new chord fade out over
  200 ms.
- **Strings.** Harp, pick and felt are plucked strings: a burst of filtered
  noise goes round a delay line that is one turn of the note long, and a
  small filter in the loop takes some of the top away on every turn. An
  all-pass filter holds the part of a frame the delay line cannot, so the
  notes are in tune up to the top, and the loss per turn is worked out from
  how long the note should ring. Fourteen voices, each with a delay line of
  1024 frames that is allocated once.
- **Keys and glow.** Sine waves from the table: one bent by another for the
  keys, a sine with its octave that swells in for glow.
- **The chord.** Up to five voices hold the chord and a bass note under it,
  each two slightly detuned oscillators, all through one low-pass. The
  oscillators are what the chord sound swaps, in the way drift's drone does.
  When the chord changes, the notes both chords share ring on.
- **The hands.** `setBloom` opens and closes the two filters and makes the
  chord louder or softer, `setLift` lets the chord climb or sink through its
  inversions, one note at a time, and `setShimmer` reads everything from a
  short delay line at a point that swings, which bends the pitch. All three
  are smoothed on the audio thread, so a jittery sensor cannot make the
  sound jump.
- **Echo.** Two delay lines that feed each other, three 16th notes long, so
  the repeats bounce from side to side and fall between the notes of a beat.
  Its length glides when the tempo changes while it sounds, and jumps when
  nothing sounds.
- **Arp.** `Engine::fireStep` tells sway about every step, and sway plucks
  one of the four reeds under the hand on every quarter, 8th or 16th. So
  the arp has the swing of the beat for free. While the beat is stopped,
  sway counts steps by itself at the same tempo.

When nothing sounds and the echo has died away, `Sway::render` returns at
once. A piece with chords, strums and an arp over the demo beat renders in
about 0.5 % of real time on a desktop computer (`siu-render --sway sway.wav`
prints the figure). The Switch is several times slower and has not been
measured yet.

## Built-in kits

`core/kits.cpp` builds both kits from scratch when the app starts: sine
bodies with a falling pitch, band-limited saw and square waves, filtered
noise, a little FM and formant filtering for the voices. The result is 32
mono samples, about 3 MB of memory. No audio files are shipped.

Building the kits takes about 50 ms on a desktop computer. The Switch is
several times slower, and the time has not been measured on hardware yet.

`siu-render --kits <dir>` writes every sound to a WAV file so you can listen
to a change without starting the app, `siu-render --demo <file.wav>`
renders the demo beat and `siu-render --drift <file.wav>` renders the ambient
machine with a key change and the demo beat on top. Add a length and the
names of a drone sound and a bell sound to hear those:
`siu-render --drift organ.wav 40 organ glass`.

## The sound library

The sound browser can put three kinds of sound on a pad: a sound of a
built-in kit, a WAV file from the samples folder, or a sound from the
[sound library](https://github.com/baktakt/switch-it-up-sounds), a
repository of free samples that the app reads over HTTPS. `PadSource` in
`core/library.h` names one of those, and `SoundBank::applySource` puts it on
a pad.

- **The list.** The library has one text file, `index.txt`, with a line per
  sound: path, size, length, author and licence, separated by tabs.
  `parseLibraryIndex` reads it and drops every line it does not like. A path
  has to look exactly like `sounds/<folder>/<name>.wav` in lowercase letters,
  digits, `-` and `_` (`isSafeLibraryPath`), because the path becomes a file
  name on the SD card. The folder is the kind of sound the browser shows.
- **The worker.** `SoundLibrary` (`app/sound_library.h`) owns one thread. The
  UI thread queues jobs (get the list, get a sound for a pad) and collects
  the results once per frame in `App::pollLibrary`. The worker never touches
  the engine or the screen.
- **The card is the cache.** A downloaded sound is saved under `library/` in
  the data folder, in the layout of the repository, and the list as
  `library/index.txt`. A sound that is on the card at the size the list
  promises is read from there. Without a network the browser shows the list
  from last time, and everything that was used once still plays.
- **Nothing from the network is trusted.** A download has a size limit (8 MB
  for a sound, 1 MB for the list), must be the size the list promised, and
  has to get through the WAV parser before it is written to the card. Files
  are written like projects: to a temporary file first.
- **HTTP** is in `app/http.cpp`, the only file that includes libcurl: HTTPS
  with certificate checks on, redirects only to HTTPS, timeouts, and a flag
  the worker uses to cut a download short when the app closes. A build
  without libcurl (`-DSIU_NETWORK=OFF`, or a desktop without the library)
  gets a stub, and the browser then shows what is on the card.
- **Memory.** A sample the engine may still be playing is never freed, so
  every sound that was tried stays in memory until the app closes. There is a
  budget for them (96 MB, 16 MB in applet mode). When it is used up the
  browser says so, and the sounds that are loaded keep working.
- **Remembering.** `pad-sounds.txt` in the data folder has a line for every
  pad that got another sound (`serializePadSources`). It is a file of its
  own, not part of the project, because it describes the kit and not the
  beat. At the start kit sounds go back on their pads at once, library
  sounds when the worker has read (or downloaded) them, and card sounds
  when the loader is done.

The address of the library is `kDefaultSoundSource`. A file called
`sound-source.txt` in the data folder with another address in it wins, which
is how a fork of the library is tried out. `siu-sounds <data-dir> [sound ...]`
(desktop, needs libcurl) downloads the list and the sounds you name the way
the app does. CI runs it against a small library served from the same
machine, since the unit tests run without a network.

The worker is joined when the app closes. An `.nro` runs inside the process
of the Homebrew Menu, so a thread left behind would keep running in memory
that is no longer ours. The price is that leaving the app can take a moment
when a download hangs in a part that cannot be interrupted, such as the name
lookup. The connect timeout is 10 seconds.

## Drawing

The Switch GPU is small, and every change of texture or shader is a separate
draw call. `Canvas` therefore draws everything from **one texture**:

- The top of a 1024 x 1024 atlas holds white discs in four sizes, a triangle
  and a solid block. Rounded rectangles are four disc quarters and three
  bars. Colour comes from tinting.
- Text is rendered once per string with SDL2_ttf and packed onto shelves in
  the rest of the atlas. When the atlas is full the strings are wiped and
  come back as they are drawn again.

Because every shape and every letter comes from the same texture, SDL merges a
whole frame into a single draw call. When you add something to draw, build it
from `Canvas` calls. Do not call `SDL_RenderFillRect`, `SDL_RenderDrawLine` or
bind another texture in the middle of a frame, because each of those splits
the batch.

The UI is laid out for 1280 x 720, the size of the Switch screen. SDL scales
it for the TV when docked and for the window on a desktop.

## Input

The platform layer fills a `RawInput` once per frame: held buttons, sticks,
up to ten touch points in screen coordinates, and what the motion sensors
measured since the last frame. `Input` turns that into presses, releases,
auto-repeat for the D-pad and the life of each touch.

A touch belongs to the widget that claims it on the frame it lands
(`Touch::zone`), and stays with that widget until the finger lifts. That is
what keeps a swipe that started on the step grid from pressing a button in the
top bar on its way.

Every pad hit that the UI finds, whatever its source, goes through
`App::hitPad`. The screens never call the engine's trigger directly, so
recording, erasing and the animations behave the same for touch, buttons and
keyboard. On the Switch most hits on the pads screen are found by another
thread first, and that is the next section.

### Pads that do not wait for the picture

Reading the input once per frame means that a hit waits for the next frame
before its sound can start: 8 ms on average at 60 frames a second, 17 at
most, and longer when a frame takes long to draw. For everything but a pad
that does not matter. For a pad it is most of what is left of the delay once
the sound is fed directly (see
[Directly, on the Switch](#directly-on-the-switch)).

The thread that feeds the sound wakes up every 5 ms anyway. So on the Switch
it reads the buttons and the touch screen too, at every tick, and starts a
pad's sound itself, in the piece it renders next. `app/quick_pads.h` is the
agreement between that thread and the UI thread about who does what. It has
no SDL and no libnx in it, and its header explains it in full. In short:

- **One reader at a time.** If both threads looked at the buttons, each at
  its own moments, both would find the same press, and it would sound
  twice. So the UI thread offers the reading to the feeding thread, together
  with what it has seen itself. From the turn that takes the offer on, the
  feeding thread reads and the UI goes by its reports: `RawInput` is filled
  from the latest one, with the presses that were answered already marked
  (`RawInput::answeredButtons`, `RawInput::Point::quickPad`). `Input` does
  not report those as pressed, so nothing answers them a second time. Whose
  turn it is to read is one atomic number that changes by compare and swap,
  and each thread looks at the device only after it has made sure of that
  number. So all looks are in one line, each later than the one before, and
  nothing depends on a thread being on time.
- **Only hits.** The feeding thread answers one of the eight pad buttons
  going down and a finger landing on a pad, and only while the UI says that
  the pads show with nothing over them. ZL, ZR and the bank mean what they
  mean in `App::update`. Clearing a track, with ZL and ZR held, is passed to
  the UI as a note and makes no sound. Everything else is the UI's,
  untouched.
- **First things first.** Other presses change what a hit means: the next
  bank, another screen, a panel that opens. So after any press that is not a
  hit, and after any hit that it left to the UI, the feeding thread answers
  nothing until the UI says that it has caught up. That is
  `QuickPads::caughtUp`, the last thing `App::update` does, and it has to
  stay the last. A hit that comes right after `r` plays the new bank, as it
  did when the UI read everything, and two hits never swap places.
- **A way back.** When the feeding thread stops reporting, the UI takes the
  reading back between two of its turns, reads for itself as before, and
  offers again later. The same happens when the direct way to play sound
  closes. The line `quick-pads off` in `settings.txt` keeps the reading with
  the UI for good.

With this the order of two presses counts to 5 ms, where it used to count to
a frame. A pad that goes down a moment before ZL or `r` plays what showed
before it. The frame used to forgive that whenever both fell into it. And
the order is the one in which the console reports the presses. It looks at
its buttons and at its touch screen at moments of their own (see
[Switch specifics](#switch-specifics)), so a finger and a button that are a
few milliseconds apart can be reported the other way round, whoever reads.

What is gained is the wait for the frame, and only for hits on the pads
screen. A hit in the sequencer, a note on sway or drift and a tap in the
sound browser go the old way. The log says at the end of a run how many hits
each thread started, and for the hits that the feeding thread found first,
how much sooner than the next frame it found them.

`platform::readQuickInput` is the feeding thread's look at the device. It
may be called from an audio thread because libnx (4.12 at the time of
writing) reads buttons and touches out of memory that the console shares
with the app: no call into the system and no lock. The feeding thread has a
`PadState` of its own for it.

### Motion

Sway is played by leaning, raising and shaking the controllers. The readings
go through four small steps, and only the first knows the hardware:

1. **The platform** copies the readings of each sensor into
   `RawInput::motion` as they are: the pull on the sensor in g and how fast
   it turns, up to eight readings a frame, the oldest first. Sensor 0 is the
   left Joy-Con, sensor 1 the right one, or the only one there is.
   `app/input.h` says which way the three directions point.
2. **`Motion`** (`app/motion.h`) works out what a hand does. The gyro is
   quick but wanders off, the accelerometer is right but only while the hand
   is still, so the turning is followed from reading to reading and the pull
   of the earth corrects it slowly. From that come two angles, counted from
   a rest position that `center()` sets: lean, a roll of the wrist, and
   raise. A pull much stronger or weaker than the earth's is a shake.
3. **`handMotion`** (`app/sway_player.h`) applies what the player set up:
   motion off, or a direction turned around. It also takes the first few
   degrees away, so that a hand that holds still plays the same notes.
4. **`SwayPlayer`** turns hands, sticks and buttons into music: where the
   hand is over the reeds, which four are under it, what a strum plucks, how
   far each hand opens the sound. It calls `core/sway.h`.

`Motion` and `SwayPlayer` have no SDL and no libnx in them, and the tests
drive them with a simulated hand.

Nobody has held a console while this was written, so `Motion` does not
trust what it was told about the sensors. It compares what the gyro says
with how the accelerometer's "down" really moves. If the two agree it uses
the gyro, if they agree with the sign turned around it uses the gyro turned
around, and if they have nothing to do with each other it leaves the gyro
out and works from the accelerometer alone. The log says what it found.
What it cannot find out by itself, which way is left and which is up, the
player can turn around with the `motion` control.

`platform::buzz` is the way back to the hands: a short buzz at the pitch of
the plucked note. The motors sit next to the sensors, so `Motion::hush`
keeps their buzz from being read as a shake.

### Adding another way to play

More motion, more rumble or a MIDI keyboard fit into this without changes to
the screens. Sway shows the way:

1. Read the device in `platform_switch.cpp` and add what you read to
   `RawInput`, as it is.
2. Turn the raw data into musical events in `src/app`, in a class with no
   SDL or libnx in it, so it can be unit tested with recorded or simulated
   data.
3. Call `App::hitPad` for hits. Effects get their own action on `App`.

For air drums, step 1 is done: `Motion` already knows where a hand points
and how hard it is jolted.

## Files

**Projects** are plain text (`core/project.h`), one line per step, one per
setting of drift and of sway and one per mixer fader (pads only when they are not at 8), so they can be read, compared and repaired by hand. Saving writes a temporary file first
and replaces the old file only when the new one is complete, so a full card
never leaves half a project behind. If the app is cut off between those two
steps, the next start finishes the job.

**Songs** (`core/songs.h`) are project files with a name, a prompt and the
pad sounds added, in `songs/`. The autosaved project is written the same
way without the pad sounds, so the app remembers which song is open. MIDI
export (`core/midi.h`) writes a Standard MIDI File, type 1, from the
patterns that have notes.

**Keys** (`core/keys.h`) live in `keys.txt`, written by hand on a computer.
Without a Claude key the song starter is not shown at all. The song starter
(`core/song_starter.h`) builds the Messages API request and reads the answer,
which a JSON schema keeps to a fixed shape; `core/json.h` is the small JSON
reader for it. The request itself runs on a thread of its own in
`app/songs_panel.cpp`, through `httpPost` in `app/http.cpp`, so the beat keeps
playing while Claude writes.

**Settings** (`core/settings.h`) hold what belongs to the player and the
device and not to a beat: the mascot they picked and, if the app had to
enlarge them, the size of the sound buffers. They live in `settings.txt`
next to the project, are written the same safe way, and are read once at
the start. A file without a mascot means a first start: the app asks for
one. Some lines are only ever written by hand, and the app keeps them when
it writes the file again: `audio-output buffered`, for a console on which
the direct way to play sound does not work out, `quick-pads off`, for one on
which the pads should be read by the UI alone, and `rumble off`. The
`motion` setting of the sway screen is kept here as well. All of these lines
are only there when they differ from the usual. A
changed setting is written once the buttons have been still for a second,
because a write to the card can hold a frame up.

**WAV files** go through a parser of our own (`core/wav.cpp`) that accepts
8, 16, 24 and 32 bit PCM and 32 and 64 bit float, checks every size it reads
and never trusts the lengths in the header. It is covered by tests with
broken and truncated files. A file from the internet must not be able to
crash the app. The same goes for numbers: the engine ignores a tempo or a
level that is not a finite number, because a NaN in the clock would stall
it.

**Pad sounds** chosen in the browser are in `pad-sounds.txt`, one line per
pad, written the same careful way as a project. A file that cannot be read
is kept as `pad-sounds.txt.broken` and the pads keep their own sounds.

## Tests and the tour

- `siu-tests` covers the engine, the file formats, the input handling, the
  motion sensors, the way sway is played and the sound library without a
  network. It has no dependencies and runs in about two seconds:
  `ctest --preset desktop`.
- The feed for the Switch's audio renderer is tested against a model of that
  renderer (`core/pretend_renderer.h`): with news of every age, with a
  thread that wakes up late or is held up halfway, and with a renderer that
  stops, plays nothing or throws pieces away. The feed's count of the ticks
  without sound has to be the model's own count at every single wake-up.
  Two more renderers do not follow the model: one plays nothing on a tick
  now and then, and one has news that is a tick older at some wake-ups. The
  feed has to find the first out and must not mind the second.
- The agreement about who reads the pads (`app/quick_pads.h`) is tested in
  three ways. Cases written by hand say who does what when. A model of a
  player, a UI thread and a feeding thread lets the two take their steps in
  an order that chance picks, for two minutes of playing at a time, with
  threads that stand still and a reading that goes back and forth. And two
  real threads run flat out against buttons that change under them. In all
  of them every press has to have exactly one thing come of it, and a hit
  that comes after the button for the next bank has to play that bank.
- `switch-it-up --tour <dir>` drives the real app with scripted input and
  saves a picture of every screen. With `SDL_VIDEODRIVER=dummy` and
  `SDL_AUDIODRIVER=dummy` it needs neither a display nor a sound card. CI
  runs it on every change and keeps the pictures, and the screenshots in the
  README come from it.

## Desktop specifics

- There are no Joy-Cons, so the mouse can stand in for a hand: with the right
  or the middle button held, `platform_desktop.cpp` makes up the readings a
  sensor would deliver while a hand leans and rises, gyro included. The code
  that follows the hands is the same as on the console. A game controller
  with motion sensors is read through SDL and turned into the directions the
  console uses.
- On Linux the app first lets a copy of itself try to draw with the graphics
  card (`platform_desktop.cpp`). Where the graphics driver cannot start, SDL
  gets no error back: the X library prints `X Error of failed request` and
  ends the program. If the copy ends like that, the app draws in software
  and keeps SDL away from the driver. That is slower, but everything works.
- A computer plays through SDL only. To try the code that feeds the Switch
  directly, and the app's way back to SDL when that fails, start the app
  with `SIU_DIRECT_AUDIO=pretend`: a model of the console's audio renderer
  takes the place of the real one, in real time. Nothing is heard, the model
  throws the sound away, but the log shows what the console's log would.
  `pretend:stale`, `pretend:staler`, `pretend:deaf`, `pretend:stops`,
  `pretend:swallows`, `pretend:skips`, `pretend:wavers`, `pretend:hiccups`,
  `pretend:stutters` and `pretend:refuses` make the model misbehave in the
  ways listed in `platform_desktop.cpp`.
- With that, `SIU_PRETEND_HANDS=100` adds a pretend player who hits pads a
  hundred times: by button and by finger, with and without ZL, and now and
  then with the button for the next bank just before a hit. The thread that
  feeds the pretend renderer reads those hands the way it reads the buttons
  on a console, and the log says at the end how many hits each thread
  started. Together they have to be as many as were played. The keyboard
  and the mouse are not read while those hands play.

## Switch specifics

- Buttons and touch are read straight from libnx (`padUpdate`,
  `hidGetTouchScreenStates`). SDL's joystick subsystem is not started. The
  thread that feeds the sound reads them as well, see
  [Pads that do not wait for the picture](#pads-that-do-not-wait-for-the-picture).
  The console itself looks at its buttons and its touch screen only so many
  times a second, and no thread of the app can know of a press before that.
  The log says once how often that is, in a line starting with
  `controllers: the console looks at`. It counts how often the console
  writes down what its controllers say. A controller may tell the console
  something new less often than that.
- The motion sensors are read from libnx as well. There are three ways to
  hold the controllers, and each has its own sensor handles: the console
  with the Joy-Cons on it (one sensor), a controller in one piece (one), and
  a pair of Joy-Cons held apart (two, the left one first). All are started
  when the app starts, and every frame the ones that belong to the way the
  controllers are held right now are read. `hidGetSixAxisSensorStates`
  returns the newest reading first and numbers them, which is how the app
  takes each reading once. The motors are driven the same way, with
  `hidSendVibrationValues`. The log has a line when the controllers change
  and one when a sensor is found, with the direction it reports as down.
- Sound is handed to the system's audio renderer directly, 240 frames per
  tick (see [From the engine to the sound card](#from-the-engine-to-the-sound-card)).
  `platform_switch.cpp` sets the renderer up exactly as SDL's audio driver
  does, with the same configuration, one voice and one block of memory,
  because that is known to work on real consoles. What differs is what
  happens afterwards.
- When the direct way gives up, or `settings.txt` asks for it, sound goes
  through SDL's audio device instead, which sits on the same renderer, with
  1024 frames per buffer. SDL's driver hands the renderer one buffer at a
  time and waits until it is told that the buffer plays. The renderer works
  in ticks of 240 frames and that news arrives two ticks late, so a buffer
  has to last longer than three ticks, 720 frames, or the renderer runs dry
  before the next one is there. With 512 frames the sound broke up on real
  consoles.
- SDL gives the threads it starts the lowest priority there is on this
  platform. The audio thread raises its own when it first runs
  (`platform::audioThreadStarted`), so that drawing and downloads cannot
  hold the sound up.
- `appletGetAppletType` tells the app whether it has the full memory of the
  console. In applet mode it loads fewer of your samples.
- The network is libcurl from devkitPro (`switch-curl`), which uses the
  console's own TLS and its list of trusted certificates. `socketInitializeDefault`
  runs once at the start. The app only ever talks to the address of the
  sound library, and only when the sound browser is opened or a sound you
  chose earlier is missing on the card.
- While a beat plays, `appletSetMediaPlaybackState` keeps the screen from
  dimming.
- Nobody sees `stderr` on a console, so `logLine` (`core/log.h`) also writes
  to `log.txt` in the app's folder: how the app started, what it loaded and
  how many frames were late. Log events, not frames, and never from the
  audio thread.
- Configure with `-DSIU_NXLINK=ON` to send that output to a computer that
  runs `nxlink -s` as well.
