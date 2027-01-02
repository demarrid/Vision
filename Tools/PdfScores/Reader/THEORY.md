# Music theory in Vision

Added 1 January 2027. One analysis of the notes does two jobs:

1. **The player reads it with the sheet.** Press **Shift+H** in the game, or select any combination under *Music theory* in Settings, Sheet music. It shows local keys, Roman numerals with inversion figures, secondary dominants and leading-tone chords, sevenths and extensions, cadences, chord symbols, the rhythmic habit of each section and hemiolas.
2. **The PDF reader uses it as a prior.** A section written in continuous triplets is triplets in every bar, and a right hand that plays one line does not suddenly strike two notes at once. Where a bar breaks such a habit and reads badly, the Clock reader reads it again with the habit in mind.

The brief that started this is in the maintainer's notes on music theory.

## Where it lives

| File | What it does |
|---|---|
| `theory.py` | The analysis in Python: keys, chords, numerals, non-chord tones, cadences, sections, figurations, hemiolas, and `findings()`, the places where a reading contradicts the piece's own habits |
| `theory_repair.py` | The prior in the Clock reader. Runs in `clockread.read` after every bar is decoded and named, before ties are joined. Pass `theory=0` in the cost dictionary to switch it off |
| `soundness.py` | Bar-by-bar report: is a reading musically and rhythmically sound, and where does it disagree with reference MIDI or MusicXML files |
| `Source/Vision/Notation/Harmony.cpp` | The same analysis in plain C++ for the game, and `Annotate`, which writes it into the engraved lines |
| `harmony_test.cpp`, `harmony_parity.py` | Build the C++ analysis outside Unreal and compare it with `theory.py`. `harmony_parity.py score.musicxml` adds a real score to the comparison |
| `test_theory.py`, `test_theory_repair.py`, `test_soundness.py` | Textbook passages, the triplet variation with a false head, and the report |

Nothing in either implementation reads a piece name, a reference or a bar number.

## The analysis

**Keys.** Each bar's pitch classes, weighted by length, the bass by 1.5, plus half of each neighbour's, are correlated with the Krumhansl–Kessler profiles of the 24 keys. A Viterbi path chooses one key a bar: staying costs nothing, moving to a closely related key (dominant, subdominant, relative, parallel) costs 2.5 and elsewhere 5, and the two keys of the printed signature are preferred by 0.35. So a tonicised chord stays a secondary dominant and a real modulation needs about three bars of evidence.

**Chords.** Each bar is cut at its counted beats (a dotted quarter in 6/8). A dynamic program chooses which neighbouring beats share one chord, up to four beats, so an Alberti bass over a bar is one chord and a new harmony every beat is several. A span's label is the best of 12 roots times 10 qualities (major, minor, diminished, augmented, dominant, major and minor seventh, half-diminished and diminished seventh, suspended fourth). Chord tones count for the label, other notes 1.1 times against it. The third and the seventh have to be heard, the fifth may be missing. The bass on the root adds, a bass outside the chord subtracts, a diatonic chord wins a tie. A suspended fourth needs its root in the bass, otherwise the fourth is a suspension. Each new span costs 0.3 beats, one starting off the beat 0.25 more. Spans with the same chord are joined across bar lines, but not across a section boundary.

**Extensions.** A ninth, eleventh or thirteenth above the chosen chord counts only if it is held through the whole span like a chord tone. Passing it through is a non-chord tone.

**Numerals.** In the local key: diatonic chords by degree and case, °, ø and +, figures 6 and 64, or 7, 65, 43 and 42. A chromatic major or dominant-seventh chord a fifth above a diatonic degree is V/that degree, and a diminished chord a semitone below is vii°/that degree. The Neapolitan is N. Chords borrowed from the parallel key are named from it (iv, bVI, bVII in major). I64 before V is marked cadential. A dominant seventh on the lowered sixth in the bass, before V or a cadential six-four, is a German sixth, or Italian without its fifth.

**Cadences.** Where a phrase closes: the last bar of a section, the bar before a repeat, and every fourth bar of sections that move in four-bar phrases. V–I in root position with the tonic on top is PAC, otherwise IAC. Ending on V is HC, V–vi DC, IV–I PC.

**Closes, certainty and tension.** What the performer needs besides labels, also in both languages: how sure a key and a chord are, how much a chord wants to go on, and where phrases close when the notes are asked instead of the bar count. [How harmony shapes a performance](../../../docs/playing-harmony.md) says how they are judged. The labels above do not depend on them.

**Non-chord tones**: passing, neighbour, suspension, retardation, appoggiatura, escape, anticipation, incomplete neighbour, and unexplained.

**Sections.** A new one after a double or final bar line, where the meter or key signature changes, and where a time signature is printed again, as at the head of a variation.

**Figurations.** For each section and staff, the onsets inside each counted beat, in 48ths of a quarter, and how many notes are struck together. The most common beat pattern is the habit when it covers at least 60 % of the beats of full bars. Continuous triplet eighths are `(0, 16, 32)` with texture 1.

**Hemiolas.** In 3/4, two bars whose long notes or harmonic changes fall on beats 1 and 3 of the first bar and 2 of the second, with a note tied across the bar line and nothing new on the downbeat between them. In 6/8, a bar that moves in three quarters.

## The prior in the reader

`theory.findings` lists bars where the reading contradicts a habit:

| Kind | Meaning |
|---|---|
| extra onset | a beat of a figuration staff has an onset the habit does not |
| missing onset | and the other way round |
| division | the onsets are duplets where the habit is triplets, or the reverse |
| rhythm | other onsets |
| extra note | more notes struck together than a one-line staff ever plays (texture share at least 85 %) |
| spike | a note a ninth or more away from the notes on both sides, which are close to each other |
| harmony | a chromatic note that neither the chord nor any non-chord pattern explains |
| overfull | a note starting after the bar has ended |

A cadence bar may stop a figuration: deviations in the last two beats of a phrase-ending bar weigh 0.3.

`theory_repair.revisit` takes the bars with rhythm or texture findings that also read badly (clock cost above 6), or that have a doubled head, an extra onset or a wrong division, and decodes variants of the bar:

- the same notes with the habit's onsets offered to the decoder as a prior, and the tuplet the habit implies;
- without a doubled head in a one-line staff;
- without each of the three likeliest intruders in a figuration that has exactly one event too many.

Every variant gets the same prior wherever the habit's onsets fit its notes, so no variant wins by the prior alone. A variant's score is the decoder's cost, plus its price, plus 4 for each beat that still breaks the habit (times the habit's share) and 10 for each onset still crowded. Dropping a head costs 3 + 6 × its detector confidence, a little less if the harmony cannot explain it. A head of confidence 0.92 or more is never dropped. An edit is kept only if it beats the same notes read with the same help by 0.5. A retiming by the habit alone is kept only if the bar then obeys the habit and its cost is no more than 4 above its first reading. Edits go to `bars.json` as `habit`.

The previous rule of this reader, pitch from the image and never from what is plausible, still holds for pitch: the prior never moves a head to another staff position. It only removes heads the detector was unsure of, and only where the piece's own habit and the meter both say they do not belong, and it chooses onsets among those the printed values allow.

## Checks

```
python build_clock.py             # the clock search library, once
python test_theory.py             # 36 textbook checks
python test_theory_repair.py      # 14 checks of the prior
python test_engraving.py          # 43 checks of the engraving rules and the beam arithmetic
python test_twins.py              # 15 checks of heads and signs found as copies, on drawn pages
python test_beam_groups.py        # 6 checks of groups under repeated beams
python test_reflow.py             # 10 checks of the game's engraver and the PDF export
python test_soundness.py
python test_exact_bars.py
python harmony_parity.py          # C++ against Python, 44 passages, 0 differences
python test_clock.py              # the Clock reader's own 62 tests
```

`build_clock.py` and `clock.py` now also build and load the search library on Linux and macOS (`libclocksearch.so`), so the reader's tests and these run there. `engrave_view.py` and `route_test.py` build there too.

### What was verified, and what was not

- Verified on 1 January 2027 on Linux: all the checks above pass. The reader's own `test_clock`, `test_signs`, `test_reader` and `expand_test` pass with the prior in place. `test_joint` and `test_pulse` need local files under `Saved` and `C:/Real`, and fail without them exactly as before the change.
- The C++ analysis and `Annotate` compile with `g++ -Wall -Wextra` without a warning, agree with Python on every test passage, and were drawn with `engrave_view.py` on a short score to check placement.
- Verified later that day on Windows: five editions of K. 265 were read from PDF (results in K265-ledger.md), the commandlet drew the Breitkopf reading with `-Analysis`, and C++ and Python agree on all five whole scores. The H key and the settings row were not tried in the game.
- `clock-release.txt` is unchanged, so readings published before this change are not read again. The Porro edition still has known misreadings. Change the name, for example to `theory-1`, when that is acceptable (see CLOCK.md, "Game release and verification").

## Arithmetic under the beam

`beam_sums.py` runs before the habits. It compares where the decoder put the notes of a beam with their written values, and proposes another reading where the two cannot both hold: a missed dot, likely values that fill the beat exactly, one odd value in an even beam, a beam read in two divisions, a note as long as the bar that does not start with it, a triplet without its 3 in a passage beamed in threes, a lost dot supported by the number of beams on either side, values of one staff that fill the bar exactly, four sixteenths under a beam that starts between its own steps, dotted pairs that together fill the bar, and a rest read twice too long beside a beam. The bar is decoded again with the proposal. It is kept only if the decoder follows it and the cost falls by at least 3. Edits go to `bars.json` as `beam arithmetic`.

`passages` splits a section where its figuration changes. The repair and `soundness.py` use it. `analyse`, which the game's C++ mirrors, does not.

## How much the surroundings may say

Theory ranks readings that the ink supports, and never invents a note. A player reads further than that: they know what a passage is doing and expect it to go on. Since January 2027 the surroundings decide more than they did, inside that rule:

| What the surroundings decide | What the ink has to show | Where |
|---|---|---|
| When a printed symbol sounds, from the bars that look the same | The same columns of hands, stems, rests and values | `alike.py` |
| That a row shared by both hands runs evenly | A column for every stem, one value, no rest in between | `turns.py` |
| That a run of octaves has lost a finger | A faint detection or a head's shape at that one place | `doubling.complete` |
| That a sign has lost its note | The shape of a head right behind the sign | `doubling.unowned` |
| That a half-seen sign is one | The faint sign itself. The same note has it close by, or moves on by a half step as a leading note does | `pitch.traces` |
| That a doubtful curve is a tie | The curve. It leads from a note to itself without a gap, and to no other note | `curves.link` |

Where the two pull apart, the ink still wins. A beat whose notes the page really prints otherwise stays otherwise, even in the middle of a steady passage. A lost note that left no ink stays lost, even where the pattern says which one it must be. Where a composer breaks the pattern, a note filled in would be wrong, and nothing in the reading would show it.
