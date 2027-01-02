# Song to piano: the theory check

The first piece of turning a song into a piano cover. A listener writes down the notes it hears in a recording, and some are wrong. This asks Vision's music theory, the same that checks PDF scores, where the bars start, what the chords are and which bars a player should look at first. Nothing in the game uses it yet, and there is no listener here.

```
python Tools/SongToPiano/theory_check.py song.json checked.json
```

It needs numpy and nothing else. It never adds, moves or removes a note.

## When the theory layer changes

`theory_check.py` calls [`theory.py`](../PdfScores/Reader/THEORY.md) and holds no copy of it, so better chords there are better chords here with nothing to do. All calls go through the small class `Layer` at the top of the file. If a name or a field that it uses changes, `test_theory_check.py` fails and says to bring `Layer` in line. The tests check names, shapes and plain textbook chords, not the layer's own scores. So tuning the layer does not break them unless it gets simple chords wrong.

## What goes in

| In `song.json` | |
|---|---|
| `beats` | Time of every beat in seconds. Needed |
| `notes` | Each with `start` and `end` in seconds, `pitch` as a MIDI number and, if known, `sure` from 0 to 1 |
| `meter` | Such as `[3, 4]`. Left out, it is 4/4 |
| `first_beat` | Beats before the first bar line, if the listener heard it. It is kept, and only questioned |
| `fifths` | Sharps, or flats as a negative number. Left out, it is worked out from the notes |
| `chords` | The listener's own, if it has any: `start`, `end`, `root` from 0 for C, `minor` true or false |

## What comes out

The same song with a part called `theory`. Bars count from 0, and a pickup is bar 0.

| In `theory` | |
|---|---|
| `first_beat`, `bars` | The bar line used, and the time of every bar |
| `ask_first_beat`, `suggested_first_beat` | Ask the player, because the music does not say clearly, or says something else than the listener |
| `fifths`, `keys` | The signature, and the key of each bar |
| `chords` | Symbol, numeral, pitches, times, and how sure the theory layer is |
| `check_first` | The least sure quarter of the bars, the least sure first |
| `odd_notes` | Notes that leap out of their line or fit neither chord nor key, by their place in `notes`. Mark them, never delete them unasked |
| `other_chords` | Where the listener's chords say something else |

## How far to trust it

Measured on 2 January 2027 with notes heard by Basic Pitch in six short made-up songs, and on printed scores with made-up hearing mistakes: a fifth of the notes missing, one in twenty an octave off and one invented for every six.

* **First beat of the bar.** Right in 42 of 45 piano pieces and quartets, given the right beats. It asked about 15 of them, and was right about all 30 others. Hymns change chord on every beat, which hides the bar: right in 114 of 207, and of the 46 where it did not ask, 39 were right.
* **Bars to check first.** About half of the bars it listed had a wrong chord, against three in ten of all bars. That is a better place to start than bar 1, not a list of every fault.
* **Odd notes.** It pointed at 67 of 2,632 heard notes, and 48 of those were wrong. About 1,000 were wrong in all. Most wrong notes repeat or double a note that is there, so they fit the harmony and theory cannot see them.
* **Wrong beats.** It trusts the beats it is given. On the dance song, where the heard beats lay between the real ones, it was sure of a bar line that was wrong.

It has not been tried with the notes of a modern listener.
