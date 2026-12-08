# Contributing to Switch It Up

Thank you for wanting to help. This is a small hobby project, and every kind
of contribution counts: a test on your console, a bug report, a better snare,
a fix or a new feature.

Everyone taking part is expected to follow the [code of conduct](CODE_OF_CONDUCT.md).

## Ways to help

- **Test on real hardware.** The most valuable help right now. The
  [install guide](docs/INSTALL.md#checklist-for-a-test-on-hardware) has a
  ten-minute checklist. Report what you find, also when everything works.
- **Report bugs and share ideas.** Use the [issue forms](https://github.com/baktakt/switch-it-up/issues/new/choose).
- **Make sounds.** The built-in kits are synthesised in
  [`src/core/kits.cpp`](src/core/kits.cpp). Better drums and whole new kits are
  welcome. Samples you recorded or made yourself go to the
  [sound library](https://github.com/baktakt/switch-it-up-sounds), which has
  its own guide.
- **Write code.** The [roadmap](docs/ROADMAP.md) lists what is planned. For
  anything larger than a fix, open an issue first so we can agree on the
  direction before you spend your time.

Please keep issues about the app. Questions about modifying consoles, and
anything to do with piracy, do not belong here.

## Getting set up

You do not need a Switch to work on the app. The desktop build runs the same
code with the keyboard and mouse standing in for buttons and touch.

```sh
# Debian or Ubuntu: sudo apt install build-essential cmake ninja-build libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev
# macOS:            brew install cmake ninja sdl2 sdl2_ttf pkg-config
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
./build/desktop/switch-it-up
```

The keys are listed in [docs/CONTROLS.md](docs/CONTROLS.md#desktop-build).

To build the `.nro` you need Docker, or devkitPro with the `switch-dev`,
`switch-sdl2`, `switch-sdl2_ttf` and `switch-curl` packages:

```sh
docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 \
  sh -c "cmake --preset switch && cmake --build --preset switch"
```

Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) before a larger change. It is
short and explains how the parts fit together.

## Making a change

1. Fork the repository and create a branch from `main`.
2. Keep the change focused. Two small pull requests are easier to review
   than one large one.
3. Add or update tests when you touch `src/core` or the input handling.
   Run them with `ctest --preset desktop`.
4. If you changed anything on screen, look at it. The scripted tour saves a
   picture of every screen without needing a window:

   ```sh
   SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
     ./build/desktop/switch-it-up --tour tour --data tour-data
   ```

   Start with an empty `tour-data` folder so the tour begins from the demo
   beat. `python3 tools/screenshots.py` refreshes the pictures the README
   uses, and `python3 tools/film.py` makes a video of sway being played.
5. If you changed a sound, listen to it:
   `./build/desktop/siu-render --kits out` writes every sound as a WAV file,
   and `./build/desktop/siu-render --drift out.wav 40 organ glass` renders
   drift with the drone and bell sound you name.
   If you changed how sounds are downloaded, try it against a library:
   `./build/desktop/siu-sounds data sounds/kicks/808.wav` fetches the list
   and that sound into the folder `data`, the way the app would.
6. Format the files you touched with `clang-format -i`.
7. Open a pull request. Say what changed and why, and whether you tried it on
   a console. CI builds the desktop version, runs the tests and the tour,
   and builds the `.nro`.

## Code guidelines

- **C++17, no exceptions, no RTTI.** The code has to build without warnings
  under `-Wall -Wextra -Wshadow`.
- **`src/core` stays independent.** No SDL and no libnx in there. Hardware
  access belongs in `src/platform`.
- **Respect the audio thread.** Nothing that `Engine::render` calls may
  allocate, lock, touch a file or log. The
  [rules](docs/ARCHITECTURE.md#the-rules-of-the-audio-thread) explain why.
- **Draw through `Canvas`.** It keeps a whole frame in one draw call, which
  matters on the Switch.
- **All pad hits go through `App::hitPad`,** whatever their source.
- **Never trust a file.** Samples and projects come from SD cards and from the
  internet. Check every size and every index you read from one. A name that
  comes from the network must be checked before it becomes a path on the
  card (`isSafeLibraryPath`).
- **Nothing waits for the network.** Downloads run on the library's worker
  thread. The screen and the sound never do.
- **Names.** Types are `UpperCamelCase`, functions and variables
  `lowerCamelCase`, constants `kLikeThis`, private members end in an
  underscore. Everything lives in the namespace `siu`.
- **Comments say why,** not what. Write them for someone who is new to the
  file.
- **Text on screen** is short and lowercase. See the [design guide](docs/DESIGN.md).

## Sounds, fonts and pictures

Everything in this repository must be free to share under its licence.

- Sounds are synthesised by the code or recorded by you for this project. No
  samples from sample packs, records, games or other instruments. Sample
  files do not go into this repository at all: they live in the
  [sound library](https://github.com/baktakt/switch-it-up-sounds), where
  every file has a licence and a source on record.
- A new third-party asset, such as a font, needs a licence that allows
  redistribution, its licence text next to it, and a credit in the README.
- No names, logos, layouts or artwork from other products, and nothing that
  belongs to Nintendo.

The [design guide](docs/DESIGN.md) describes the look and the tone.

## Debugging on a console

Configure with `-DSIU_NXLINK=ON` and the app sends its `printf` output to a
computer on the same network:

```sh
cmake --preset switch -DSIU_NXLINK=ON
cmake --build --preset switch
nxlink -s build/switch/switch-it-up.nro
```

`nxlink` comes with devkitPro. Open the Homebrew Menu on the console and press
Y to make it wait for the upload. The computer and the console must be able to
reach each other over the network. The option stays on in that build folder
until you configure again with `-DSIU_NXLINK=OFF`.

Without a network, read `/switch/switch-it-up/log.txt` on the SD card after a
run. Add a `logLine` (`src/core/log.h`) where you need to see more, but never
in code the audio thread runs. When the app crashes, Atmosphère writes a
report to `/atmosphere/crash_reports/`.

## Releases (maintainers)

1. Set the version in the `project()` line of `CMakeLists.txt` and move the
   entries under "Unreleased" in `CHANGELOG.md` to the new version.
2. Tag the commit: `git tag v0.2.0 && git push origin v0.2.0`.
3. CI builds the `.nro` and creates a draft release with it. Check the notes
   and publish the draft.

## Licence

By contributing you agree that your contribution is released under the
[MIT licence](LICENSE) of the project.
