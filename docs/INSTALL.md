# Install and first test on a Switch

## What you need

- A Switch that already runs homebrew: Atmosphère with the Homebrew Menu.
  This guide does not cover setting that up, and nothing here changes the
  system software of the console.
- A way to put a file on the SD card.
- Wi-Fi on the console if you want sounds from the
  [sound library](https://github.com/baktakt/switch-it-up-sounds). Everything
  else works without a network.
- `switch-it-up.nro`, from a release, from the latest green run of the
  [build workflow](https://github.com/baktakt/switch-it-up/actions/workflows/build.yml)
  (artifact `switch-it-up-nro`), or [built from source](../README.md#build-from-source).

## Copy the app to the SD card

The file goes here:

```
/switch/switch-it-up/switch-it-up.nro
```

Create the `switch-it-up` folder inside `/switch` if it is not there. Any of
these ways works:

- **Card reader.** Turn the console off, move the microSD card to a computer,
  copy the file, put the card back.
- **USB cable.** If you boot through Hekate, its USB mass storage tool
  (Tools, USB Tools, SD Card) shows the SD card on the computer as a drive
  while the card stays in the console. Eject the drive on the computer
  before you pull the cable.
- **FTP or MTP.** If you already use a homebrew file transfer app, copy the
  file with that while the console is running.

## Start it with full memory

Homebrew gets the full memory of the console only when the Homebrew Menu takes
the place of a game:

1. On the home screen, hold **R** and start any game. Keep R held until the
   Homebrew Menu opens.
2. Pick **Switch It Up**.

Opening the Homebrew Menu from the Album works too. The app then runs in
applet mode, says so when it starts, and keeps your own samples under 24 MB
instead of 128 MB. The built-in kits are not affected.

## First run

- The app opens on the pads with the first kit loaded. Touch a pad, or press
  the D-pad and the face buttons.
- Press **+** and the demo beat plays. Press **-** to see it in the sequencer.
- Touch **?** in the top bar for the list of controls.
- To leave, touch **?** and then **exit app**, or hold **+** and **-** together.

The app keeps everything in its own folder:

| Path | What it is |
| --- | --- |
| `/switch/switch-it-up/project.siu` | Your beat. Plain text, saved by itself a few seconds after a change and when you leave. |
| `/switch/switch-it-up/samples/` | Your WAV files. The first 32, in alphabetical order, load onto banks c and d. |
| `/switch/switch-it-up/settings.txt` | What you picked for yourself: the mascot, and the `motion` setting of the sway screen if you changed it. If the app ever had to enlarge its sound buffers, their size is here too. Plain text. Delete it and the app asks again. You can add the line `audio-output buffered` to it, see "The sound crackles" below, `quick-pads off`, see "A pad plays twice" below, or `rumble off`, see "Sway" below. |
| `/switch/switch-it-up/log.txt` | What the app did the last time it ran: how it started, what it loaded, how smoothly it drew. Attach it to bug reports. |
| `/switch/switch-it-up/pad-sounds.txt` | Which sound you chose for which pad in the sound browser. Plain text. Delete it and all pads play their own sounds again. |
| `/switch/switch-it-up/library/` | The sounds you tried from the sound library, and the list of what the library has. Safe to delete: the app downloads again what it needs. |

To uninstall, delete the `switch-it-up` folder.

## Sounds from the library

Hold a finger on a pad, or press the right stick in, to open the sound
browser. The first time, the app downloads the list of the
[sound library](https://github.com/baktakt/switch-it-up-sounds), a text file
of a few kilobytes. A sound is downloaded when you try it. Most are well
under a megabyte, the longest loops a few megabytes.

The app talks to one address only, `raw.githubusercontent.com`, where the
library's files are, over HTTPS. A download is a plain request for a file: it
carries the name and version of the app and nothing about you or your
console. The app does not go online at all until you open the sound browser,
unless a sound you chose earlier has gone missing from the card.

To have the sounds without Wi-Fi on the console, copy the `sounds` folder and
`index.txt` of the library into `/switch/switch-it-up/library/` with a
computer. The browser then lists them as sounds that are on your card.

### Sounds from another library

Anyone can run a library: it is a folder of WAV files and a list, served over
HTTPS. The [sound library](https://github.com/baktakt/switch-it-up-sounds)
explains the layout. To use another one, put its address in a text file
called `sound-source.txt` next to the app:

```
/switch/switch-it-up/sound-source.txt
```

```
https://raw.githubusercontent.com/your-name/your-sounds/main/
```

The app picks the address up the next time it starts and reads `index.txt`
from there when you open the sound browser. Delete the file to go back to
the library the app was built for. Only use libraries
you trust: the app checks every file it downloads before it plays it, but
what the sounds are is up to whoever runs the library.

## Checklist for a test on hardware

So far the app has been developed on its desktop build, so reports from real
consoles are the most useful thing you can give the project right now. Ten
minutes are enough:

1. **Start.** The app shows up in the Homebrew Menu with its icon and starts
   without an error, from a game with R held and from the Album. The first
   time it asks you to pick a mascot.
2. **Sound.** Pads make sound on the speakers and on headphones. Listen for
   crackles, dropouts and for a delay between touch and sound.
3. **Touch.** Two fingers on two pads play both. The middle of a pad is
   louder than its edge.
4. **Buttons.** D-pad and B, Y, X, A play pads 1 to 8. With ZL held they play
   pads 9 to 16. L and R change the bank.
5. **Play.** + starts the demo beat. The timing is steady, the lights above
   the pads follow the beat and the mascot nods and wags with it.
6. **Sequencer.** - opens the grid. A swipe paints steps, a drag up or down
   on a step changes its level, A turns the step under the cursor on or off.
7. **Record.** Hold ZR while the beat plays and hit pads. The hits stay in
   the pattern. ZL and - undoes the take.
8. **Docked.** The picture fills the TV and looks sharp. The buttons of
   detached Joy-Cons or a Pro Controller work.
9. **Interruptions.** Press HOME and come back, let the console sleep and wake
   it. The app keeps running and the sound comes back.
10. **Exit and return.** Hold + and - together to go back to the Homebrew
    Menu. Start the app again: your beat is still there.
11. **Your samples.** Put a few WAV files in the `samples` folder. They show
    up on bank c the next time the app starts.
12. **Sound library.** With Wi-Fi on, hold a pad until the sound browser
    opens. The list of kinds fills in after a moment. Try a sound with a
    ring at the end of its line: it downloads, plays, and the ring becomes a
    dot. Press keep, leave the app and start it again: the pad still plays
    the new sound. Then turn on flight mode and open the browser again: the
    sounds with a dot still play. Downloads have not been tried on a real
    console yet, so this is the report we need most.
13. **Drift sounds.** On the drift screen, start the drone and step through
    the drone sounds and the bell sounds. Listen for clicks when the drone
    changes and for crackles with all six fireflies flying.
14. **Sway, with the Joy-Cons on the console.** Touch `sway` in the top bar.
    Hold the D-pad to the left: a chord sounds and the moon turns full.
    Press B, Y, X and A: four reeds ring, and each one buzzes in your right
    hand. Now tilt the console like a steering wheel. The firefly should
    move along the reeds to the side that goes down. Tip the far edge of
    the console up: the firefly should rise and the notes get brighter.
    Hold R and tilt from side to side for a strum.
15. **Sway, with a Joy-Con in each hand.** Take the Joy-Cons off, hold them
    the way that is comfortable, and click the right stick. A note says
    "motion: this is the middle now". Turn your right wrist to the right, as
    if you turned a door handle: the firefly should go to the right. Raise
    the right hand: it should rise. Hold a chord and turn the left wrist:
    the moon should move to that side and the chord climb or sink. Raise
    the left hand: the moon rises and the chord swells. Shake a hand: the
    reeds tremble and the sound wobbles. Then start the beat with + and
    play along.

Sway is the newest part and the one that was written without a console at
hand, so for steps 14 and 15 every detail helps: whether a direction was the
wrong way round and which setting of the `motion` control put it right,
whether the firefly stands still when your hands do, whether it lags behind,
how far you had to turn your wrist, and how the buzz feels. The lines of
`log.txt` that start with `controllers:` and `motion:` say what the app saw.

When you [report what you found](https://github.com/baktakt/switch-it-up/issues/new/choose),
please include the console model (original, Lite or OLED), the firmware and
Atmosphère versions, whether you played handheld or docked, and how you
started the Homebrew Menu. Attach `/switch/switch-it-up/log.txt` from the SD
card as well. It is rewritten every time the app starts, so copy it right
after the run you are reporting.

## When something goes wrong

**The app is not in the Homebrew Menu.** Check the path and the spelling. The
file must be called `switch-it-up.nro` and sit in a folder of the same name
inside `/switch`.

**The app closes right after it starts, or the screen stays black.** Look at
`/switch/switch-it-up/log.txt` on the SD card. The last line says how far the
app got. Please open an issue and attach the file.

**The sound crackles, stutters or seems distorted.** The console is not
getting the sound fast enough. The app checks for that while it runs, and it
has two steps to take.

It starts by handing the sound to the console in very small pieces, because
that way a pad answers fastest. If that cannot be set up, or does not hold
up, a note that begins with "the quick way to play sound" says so, and for
the rest of that run the sound goes through larger buffers, with a slightly
longer delay between a press and its sound.

If those break up as well, within about ten seconds a note says "the sound
was breaking up: it now gets a larger buffer", and the sound should be clean
from then on. That size is kept as the line `audio-buffer` in
`settings.txt`; delete the line to go back.

If the sound is bad and no note shows, or there is no sound at all, add the
line `audio-output buffered` to `settings.txt`. The app then uses the steady
way from the start. Please also open an issue and attach `log.txt`. Its
lines starting with `audio:` say what the console did.

**A pad plays twice, does not play at all, or a button does the wrong thing
on the pads screen.** On the Switch a hit on the pads screen does not wait
for the next picture: the part of the app that feeds the sound reads the
buttons and the touch screen itself and starts the sound at once. If you see
anything like the above, add the line `quick-pads off` to `settings.txt`.
The pads are then read once per picture again, which costs about a hundredth
of a second. Please open an issue and attach `log.txt`. Its lines starting
with `pads:` say who read the buttons. One thing is as it should be: ZL, or
the button for another bank, has to go down before the pad. A pad that is a
moment early plays what showed before.

**Sway: leaning or raising a controller goes the wrong way, or does
nothing.** The `motion` control at the bottom right of the sway screen has
five settings. `flip lean` turns left and right around, `flip raise` turns
up and down around, `flip both` does both, and `off` leaves the playing to
the sticks: the right stick moves the hand over the reeds, the left stick
lifts and swells the chord. The setting is remembered. If the control reads
`motion: no sensor`, the app found no motion sensor in what you hold. If
the firefly sits off to one side while your hands are still, click the
right stick: the way you hold the controllers at that moment becomes the
middle. Please tell us which setting you needed, and attach `log.txt`.

**Sway: the buzz in the controllers is unpleasant, or the sound wobbles
with every note you pluck.** Add the line `rumble off` to `settings.txt`.
The wobble would mean that the app takes the buzz of the motor for a shake
of your hand, which it tries not to. Please report that too.

**"could not read your beat".** The project file was damaged. The app moved it
to `project.siu.broken` and started with the demo beat. The file is plain
text, so it can often be repaired by hand. Attach it to an issue if you would
like help.

**A note about applet mode when the app starts.** The Homebrew Menu was opened
from the Album. Everything works, with less memory for your own samples.
Start a game with R held for the full amount.

**My samples do not show up.** They need to be WAV files (PCM or float, not
compressed) directly inside `/switch/switch-it-up/samples/`, not in a
subfolder. Only the first 32 are loaded. Look on banks c and d.

**"could not reach the sound library".** The console is offline, the network
blocks GitHub, or the library is not there. The built-in kits, the files on
your card and every library sound you used before still work. `log.txt` has a
line that starts with `sound index:` and says what went wrong.

**A sound from the library does not load.** The line at the bottom of the
browser says why. "not downloaded yet" means the console is offline and the
sound was never on the card. "the download was incomplete" is worth a second
try.

**"the memory for sounds is full".** Every sound you try stays in memory until
the app closes. After a long session of trying long sounds, or in applet
mode, that memory runs out. The sounds on the pads keep working. Restart the
app to try more.

**"1 pad sound could not be loaded" when the app starts.** A sound you chose
is no longer on the card and could not be downloaded again, or a file was
removed from the `samples` folder. The pad plays its own sound until the
chosen one is back.

**"memory full: some samples were skipped".** The samples together are larger
than the memory the app may use for them. Use fewer or shorter files, mono
instead of stereo, or start the app with full memory.

**"could not save to the sd card".** The card is full, write protected or has
file system errors.

**The app crashes or freezes.** That is a bug, please report it. Atmosphère
writes a report for every crash to `/atmosphere/crash_reports/` on the SD
card. Attaching the newest file from there, together with the app's
`log.txt`, helps a lot.
