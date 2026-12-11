# Songs and the song starter

Press **ZL and +** (or touch `songs` on the help panel) to open the songs
panel. It saves the beat as a song, opens a song again, exports the beat as a
MIDI file and, if you add a Claude API key, starts a new song from a sentence.

![The songs panel](images/songs.png)

## Songs

| Input | Action |
| --- | --- |
| Up / down | Pick a row |
| A on `+ save` | Name the song with the system keyboard and save it. The same name saves over it |
| A on a song | Open it |
| X | Export the beat as a MIDI file |
| L | Show the sample prompt for this song (see [samples from Splice](#samples-from-splice)) |
| R | Use my samples: put WAV files named after parts, from the song's folder, on their pads |
| - | Put back the beat from before you opened a song or started one |
| + | Play / stop |
| B | Close |

Songs go to `/switch/sway/songs/` on the SD card as `<name>.txt`.

### The file format

There is no standard file format for a whole groovebox project: every app
keeps its own. A song is the app's own project file, which is plain text and
versioned (`switch-it-up project 1`), with a few more lines: the song's name,
the prompt it was started from, and the sound on each pad that does not play
its default sound.

```
switch-it-up project 1
song name night bus home
song prompt a jazzy drum and bass track
tempo 172
swing 0.54
...
step 1 1 1 120 0
...
pad 1 library sounds/kicks/808.wav
```

Older versions of the app open a song like a project and skip the lines they
do not know.

### MIDI export

To take a beat into a DAW such as Ableton Live, FL Studio, Logic or
GarageBand, use the Standard MIDI File, the one format they all read. X writes
`songs/<name>.mid`, a type 1 file:

- the patterns that have notes play one after the other, one bar each,
- every pad with notes is a track named after its sound,
- drums are on channel 10 with General MIDI drum notes (kick 36, snare 38,
  closed hat 42 and so on), so a GM drum kit plays them right away,
- bass, chords and other tonal pads get channels of their own with the note
  they play, so a bass line comes out as a bass line,
- tempo, swing and velocity are kept.

MIDI carries the notes, not the sounds. Put your own instruments on the
tracks.

## The song starter

![The song starter after a prompt](images/song-starter.png)

Tell it what you want to make today, such as "a jazzy drum and bass track",
and Claude writes a starting point: tempo, swing, key and scale, two patterns
of drums, a bass line, chords and sometimes a lead, and drum sounds picked
from the free [sound library](https://github.com/baktakt/switch-it-up-sounds).
The app loads it into the pads and the sequencer, so + plays it at once. The
drone of drift is tuned to the same key, and turned on when the style asks
for it.

While Claude works, your mascot writes the song: Morris the dog, Miso the
cat or Boomer the boombox, whichever you picked. The panel says "miso is
writing", and you see it at work: it nods, a pencil scribbles line after
line on a notepad and notes float up from the page.

![The cat writing a song while Claude works](images/song-writing.png)

The beat lands on fixed pads, so you know where to find every part:

| Part | Pad |
| --- | --- |
| kick, hat, perc | bank a, pads 1, 2, 3 |
| snare, clap, open hat, rim | bank a, pads 5, 6, 7, 8 |
| shaker, crash | bank a, pads 10 and 16 |
| bass, lead | bank a, pads 13 and 14 |
| chords (three voices) | bank b, pads 13, 14, 15 (`note c`, `note eb`, `note g`) |

Those pads get their built-in sound back, or the library sound Claude picked.
Your other pads keep what you put on them. All 8 patterns are replaced, so
save what you had first, or press - afterwards to put it back.

The song starter is off and hidden until you turn it on. It needs an internet
connection, and every request is billed to your own Anthropic account.

### Turn it on

1. Get an API key in the [Claude Console](https://platform.claude.com/) under
   API keys. The song starter uses Claude Opus 5.5 at medium effort; one song
   is one request of a few thousand tokens.
2. On a computer, create `/switch/sway/keys.txt` on the SD card:

   ```
   sway keys 1
   claude-key sk-ant-...
   ```

3. Start the app, press ZL and +, press Y and type your idea.

A `keys.txt` from before the new name, starting `switch-it-up keys 1`, works
too.

Optional lines:

```
claude-model claude-sonnet-5-5   <- another model than claude-opus-5-5
splice-token ...                 <- experimental, see below
```

The key stays on your card. It is sent only to `api.anthropic.com`, over
HTTPS with the console's own certificate check, and never written to the log
or shown on screen. Anyone who has your SD card can read it, so use a key you
can revoke, and delete `keys.txt` to turn the starter off again.

### Samples from Splice

With a Claude key in `keys.txt`, the app also writes the request for samples
for you, for each song. Without one, the sample prompt, `use my samples` and
the `.brief.md` files stay away like the song starter. Take the request to
an AI assistant on your phone or computer:

1. Every time you save a song, or the song starter makes one, the app makes
   a prompt for it. Press L in the songs panel (`sample prompt`) to read it.
   It is also on the card as `songs/<name>.brief.md`, to copy and paste. It
   says what the song is (tempo, key, scale, your idea), which parts the beat
   uses, and asks for one-shot samples with the file name to save each one
   as: `kick.wav`, `snare.wav`, `bass.wav`, `chord.wav` and so on.
2. Paste it into ChatGPT, Claude or another assistant.
   - **Claude** with the Splice connector turned on searches Splice itself
     and gives you links.
   - **ChatGPT** cannot search Splice: Splice's MCP server does not work with
     it yet. The prompt asks for the search words and filters to type into
     splice.com for each part instead.

   Download the ones you like (downloads use your Splice credits) and save
   them under the names the prompt gives.
3. Copy them into the song's own folder on the SD card,
   `/switch/sway/samples/<song name>/`. The app makes the folder when
   it writes the prompt, so every song keeps its own samples and nothing is
   overwritten. Start the app, open the song and press R (`use my samples`).

![The sample prompt of a song](images/sample-prompt.png)

Every file named after a part goes on that part's pad (the table above).
Tonal samples should be one note rooted on C: the sequencer plays the bass
line and the chords by pitching them. `chord.wav` goes on all three chord
pads, and their notes are moved so the chords stay right.

A file named after a part straight in `samples/`, outside any song's folder,
is a favourite for every song: R and the song starter use it when the song's
own folder has no file for that part.

#### Splice inside the app

[Splice](https://splice.com/tools/mcp-server) has an MCP server
(`https://mcp.splice.com/mcp`) that lets an AI search its sample catalogue.
With an API key, the song starter can also hand that server to Claude itself,
through the Messages API's MCP connector, so Claude searches Splice while it
writes the beat and lists the samples under the plan.

This is experimental and not something most players can turn on yet:

- **Sign-in.** Splice signs you in with OAuth in a browser, and has no API
  keys. The Switch has no way to finish that sign-in for the app, so the
  `splice-token` line needs an access token you got by signing in with an MCP
  client on a computer. Those tokens expire, and the app cannot renew them.
- **Downloads.** Searching is free, but downloading a sample takes a paid
  Splice plan and credits, and the sample goes to your computer, not the
  console. So the app only shows the names Claude found, as ideas. The drums
  it actually puts on the pads come from the free sound library.

If Splice ever offers API keys, or a sign-in for devices without a browser,
the token line is where it would go.
