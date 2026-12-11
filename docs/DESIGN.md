# Design guide

Sway should look and sound like a bright toy with a grown-up engine
underneath. This page keeps new screens, sounds and words in the same family.
The values live in [`src/app/theme.h`](../src/app/theme.h).

## Look

**Flat and simple.** Circles, rounded squares and thick lines. No gradients,
no drop shadows, no glossy knobs. Depth comes from one trick only: a pad has a
darker side below it and sinks onto it when pressed.

**Colour means something.** The body is off-white, the type is near black, and
a few loud colours carry meaning. They are never decoration.

| Colour | Hex | Module | Sound |
| --- | --- | --- | --- |
| Paper | `#F3EEE3` | The body of every screen | |
| Putty | `#DED6C4` | Idle pads and steps | |
| Ink | `#1C1B19` | Type and outlines | |
| Tomato | `#FF5B3A` | Pads | Kicks |
| Sky | `#2FA8F5` | Sequencer | Snares and claps |
| Mustard | `#F2B822` | Sampler (planned) | Hats and cymbals |
| Mint | `#2FCF9A` | Mixer, and the sound page per pad (planned) | Percussion |
| Violet | `#8B5CF6` | Effects and tape (planned) | Tones and bass |
| Pink | `#FF7EB6` | Drift, the ambient machine | Voices |
| Lime | `#A3D93A` | Sway, the instrument for two hands | |

The frame around the screen takes the colour of the module you are in, so you
always know where you are. A pad lights up in the colour of its sound.

**The night pond.** Drift and sway are the two screens with a dark surface:
a pond in night blue (`#24223A`, lines `#3A3756`) where fireflies (`#FFE27A`)
glow. It keeps the flat rules: the drone is drawn as stacked bands of the
module colour, see-through, that breathe with the sound.

**The reeds.** Sway stands at the same pond. Ten reeds (`#5E7A4E`, their
heads `#8E8672`) are its strings: tall ones for low notes, and one that is
plucked lights up in firefly yellow and swings. The moon (`#F6EFD9`) is the
chord, a thin sickle while it is quiet and full, with the name of the chord
on it, while one sounds. One firefly is the playing hand. What the picture
shows is what the hands do: the firefly goes where the right hand leans and
rises with it, the moon follows the left hand, and the mist over the water
is as high as the chord is loud. Lime is too light for type on paper, so
where sway needs coloured type there it uses a darker green of the same
family.

**Type.** Labels are set in Quicksand Bold and always lowercase. Numbers are
set in JetBrains Mono ExtraBold so they do not jump around when they change.
The word of the logo is Fredoka SemiBold, with its letters placed by hand so
the gaps look even; `tools/make_logo.py` draws the logo pictures and
`src/app/splash.cpp` uses the same numbers.
Nothing is smaller than 20 px: the screen is held at arm's length.

**Touch.** Aim for touch targets of about 72 px. Where a grid needs smaller
cells, make the gesture forgiving instead, like the swipe that paints steps.
A touch belongs to the thing it landed on until the finger lifts.

**Movement has a reason.** Pads pop and settle, steps light up as the playhead
passes, the mascot nods on the beat. Animations follow the beat clock or
answer a touch. Nothing moves just to look busy, and nothing may delay a
sound.

**The mascot.** The one place with pixel art: a small 8-bit character in the
corner of the top bar, 22 by 20 pixels drawn four times their size. The
player picks it on the first start: a black Griffon Belge for dog people, a
Siamese for cat people, a boombox in the module colour for everybody else. It
keeps the flat rules (few colours, ink outlines, no gradients) and moves in
whole pixels: it nods and wags with the beat, answers every pad, and puts on
headphones to record. The art is rows of letters in `src/app/pet_sprites.h`,
one letter per pixel, so a new mascot or a new move needs no image editor. It
is the face of the project.

## Words

- Short and lowercase: `pads`, `seq`, `bank`, `got it`.
- Say what happens, not how it is built: "hold to record your hits", not
  "record arm modifier".
- Empty states are friendly and tell you what to do next: "no sounds here
  yet. put wav files in /switch/sway/samples".
- Messages that report a problem say what you can do about it.

## Sound

- Punchy and a little lo-fi, with character. A kit should make you smile
  before it makes you nod.
- Every built-in sound is synthesised by the code in `src/core/kits.cpp` or
  recorded for this project by the person who contributes it.
- Listen on small speakers. The console's own speakers have next to no bass,
  so a kick needs a click and some mid range to be heard at all.

## Keep it original

The project borrows ideas from the long history of grooveboxes and pocket
samplers. It does not borrow their names, layouts, graphics or sounds.

- No samples from sample packs, records, games or other instruments, unless
  their licence clearly allows redistribution under the terms of this
  project and the source is credited.
- No names, logos, screen layouts or artwork of other products.
- No Nintendo artwork, sounds, fonts or code.
