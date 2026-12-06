# Install and first test on a Switch

## What you need

- A Switch that already runs homebrew: Atmosphère with the Homebrew Menu.
  This guide does not cover setting that up, and nothing here changes the
  system software of the console.
- A way to put a file on the SD card.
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
| `/switch/switch-it-up/settings.txt` | What you picked for yourself: the mascot. Plain text. Delete it and the app asks again. |
| `/switch/switch-it-up/log.txt` | What the app did the last time it ran: how it started, what it loaded, how smoothly it drew. Attach it to bug reports. |

To uninstall, delete the `switch-it-up` folder.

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

**"memory full: some samples were skipped".** The samples together are larger
than the memory the app may use for them. Use fewer or shorter files, mono
instead of stereo, or start the app with full memory.

**"could not save to the sd card".** The card is full, write protected or has
file system errors.

**The app crashes or freezes.** That is a bug, please report it. Atmosphère
writes a report for every crash to `/atmosphere/crash_reports/` on the SD
card. Attaching the newest file from there, together with the app's
`log.txt`, helps a lot.
