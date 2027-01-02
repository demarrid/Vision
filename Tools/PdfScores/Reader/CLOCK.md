# Clock PDF reader

The default PDF reader of the game since 30 December 2026, by the player's decision. When a PDF is opened the player can choose Audiveris instead, and it is offered when Clock fails. The Audiveris, `-VisualScore`, `-PulseScore` and `-JointScore` readers are unchanged.

## Game release and verification

The current release is `round-trip-6`. The game runs `clock_score.py` directly. `clockread.read` enables the second look by default. The release name in `clock-release.txt` controls reuse of published scores, independently of the geometry cache. Avoid enabling experiments in the live reader. Change this name only when promoting a verified improvement that changes published scores.

The normal PDF path and reader card call `USheetMusicParser::HasClockReading`. A saved score needs `count.txt` and a matching `release.txt`. On the next Clock open an old or unmarked reading is prepared again. The publisher writes a complete replacement in a temporary directory, preserves the previous folder under `Saved/Omr/clock/previous-readings` and restores it if the final rename fails. An explicit `-ClockScore` diagnostic still reads the specified cache directly.

`round-trip-6` (January 2027) lets the surroundings of a place count for more. It came from listening to *Mazeppa* and K. 265, see [what listening found](#what-listening-to-mazeppa-and-k-265-found).

`round-trip-3` (January 2027) knows small notes by their size. The detector takes many notes of a long small-note passage for full ones, and the clock then stacks them on one moment because the bar is full. `small_heads` compares the measured heads of the whole piece. Only where they fall into two clear sizes, and only for three or more small heads in a bar, does it call them small. `long_runs` keeps the printed length of a bar that such a passage fills. In one modern engraving with 260 small notes (`v331`) the reading went from 74 of them to 258, and everything else stayed the same. It has not been tried on the benchmark pages or in the built game.

`round-trip-2` was built into the game on 31 December 2026 at 20:15 ("Result: Succeeded"). It adds the signs of old editions, see below. Notes are read as before.

| Check | Result |
|---|---|
| Exact bars against `round-trip-1` | The same: 4,251, 446 and 4,779. No bar lost |
| Reader unit tests, with the new `test_signs`, and `route_test.py` | Passed |
| `witnesses.py`, `drift.py`, `bach.py` | Unchanged |
| Normal opening without a reader override, twice, of k265uber, k265 and op13no8 | Identical notes and events each time |
| Whole `s139.pdf` through the importer, `test_sections.py`, `test_pages.py`, `test_interpreter.py` | Passed |
| Playing order of ten scores whose lines changed | Only the old K.265 changed |
| Changed bar styles in the library | Looked up in the print where they stand in the historical works and both K.265. In op. 35 a sample was looked up |

The library was prepared again with this release, and the studied recordings were matched again. Publish S.139 by name too, `clock_score.py s139`. Read afresh from the PDF, 19 of its bars have other notes than the tested reading.

The files that were replaced are in `Saved/Omr/clock/round-trip/before-landing-2-2012`. Unreal compiles files that are clean in Git together. `Interpretation.cpp` and `InterpretationScore.cpp` both had a constant `Eps` and no longer built that way, and `ScoreRoute.cpp` and `ScorePerformer.cpp` would have been next. The constants in `Interpretation.cpp` and `ScoreRoute.cpp` have other names now, with the same values.


### Probabilistic interpretation diagnostics (Round 3)

Normal output still exports one deterministic reading, on the same pages32 geometry. Round 3 promotes two evidence-backed ranking rules after full-corpus no-loss verification: cross-hand quarter suffix timing and a competing two-ended slur interpretation. Experimental presence and staff/pitch candidate switches are off by default. They did not improve their development diagnostics. See CENSUS.md for the baseline, acceptance gates and actual recovered bars.

```
python explain.py RUN SCORE READ_INDEX trace.json --overlay scan.png --k 5
python candidate_recall.py RUN --workers 4
python nbest_audit.py RUN --set learn --workers 2 --k 5
python nbest_audit.py RUN --set held --workers 2 --k 5
python calibration.py RUN
python explain.py RUN SCORE READ_INDEX trace.json --k 5 --calibration RUN/calibration-model.json
```

The last command optionally predicts empirical **reference agreement**, not a calibrated optical probability of each head or a posterior over candidate readings. A model must first be fitted with the supplied evaluator; it never alters output. Confidence scores and search costs are uncalibrated otherwise. Full historical pre-fusion detector boxes/logits are not in the existing cache. No new detection model or training data was acquired. The candidate explanation is optional and does not write to cached geometry.

The diagnostic census reader supports `--disable-experiment joint_rhythm` and `--disable-experiment joint_curves` to isolate either accepted rule, without changing the release stamp or the normal entrypoint. Do not enable unverified experimental switches in the live reader.

### The release before, `round-trip-1`

It was built into the game on 31 December 2026 in the morning. Everything in the table ran in the main project with the final files.

| Check | Result |
|---|---|
| Reader unit tests (`test_clock` 61, `test_joint`, `test_reader`, `test_pulse`, `expand_test`) | 74 passed |
| `route_test.py` | Passed |
| Normal opening without a reader override, twice, of k265uber, k265 and op13no8 | Identical notes and events each time |
| `drift.py` | Unchanged, 41 of 1,108 bars with another length |
| Pitches of the older readers against the committed code | 12,178 heads, 0 different |
| `-JointScore` and `-PulseScore` on op. 25 no. 5 and op. 13 no. 8 | The same keys, at most .0001 quarter apart. `leg3.py` compares bytes and says False, because the notes are now written in another order and rounded once more |
| Whole `s139.pdf`, no page selection, through the importer and the game | Opens. Pages 1 and 2 are skipped as text, 114 pages load |
| Sheet of K.265 page 1 and op. 13 PDF page 5 from the game | Same picture as the tested capture, line for line, in Straight and ML |
| Game probes: controls, switching with `check_wire.py`, book | Passed |
| Performer, matching, section and instrument tests | Passed |

`Instrument/Tests/Verify.py` used to ask for 33 attacks in its MusicXML example in Straight playback, because ornaments were silent there. They now sound in both kinds of playback, so it asks for each of their 34 extra strokes. The files that were replaced are in `Saved/Omr/clock/round-trip/before-landing-0938`.

Eighteen readings of the library were prepared again with this release, S.139 among them. Its first reading takes about 12 minutes for 116 pages, on one CPU core for most of the time. `bwv847`, `liebesleid` and `s244no12ham` are still to be read again and will be at their next opening. A new release changes bars and notes, so recordings studied for a score must be matched again with `Tools/Performance/study.py -stale`.

The module was built again at 10:27 on the same day with a change to the pedal in ML playback. On that build the notes and the sheet of k265uber, k265 and op13no8 are identical to the tested ones, and the book probe passes, including following a recording.

The study files of ML playback in `Saved/Performance/scores` carry the release name of the reading. A new release makes them stale. The game makes them again in the background when a score is opened. The import commandlet does not, so run `../../Performance/pages.py PDF` before comparing ML playback there.

**A first opening can read some pages a little differently from the tested reading.** The test pages of the historical works carry detector passes stored earlier (`*.multi.json`). On some pages these were made at a slightly different image size than `evidence.Engine` chooses now, although the page images are the same to the pixel. Read afresh from the PDF, op. 25 no. 5 and op. 13 no. 8 are identical. S.141 no. 6 differs in 31 of 219 bars and equals the edition in 154 instead of 165. S.144 no. 3 differs in 28 of 81 bars and equals the edition in 13 instead of 11. The game holds the tested readings. Publish with `clock_score.py s141no6`, by name, to get them. A PDF path reads the pages afresh.

### An earlier release, `second-look-1`

The game module build succeeded on 30 December 2026. See `Saved/Omr/clock/second/release-build.log`. All 45 unit tests passed including replacement and failure recovery. Using `../verify.py --repeat` without a reader override, k265uber and op13no8 reopened with identical notes and events. The latter also matched the explicit Clock run byte for byte. A previous unversioned one-page regression score refreshed once and reopened with 220 notes and 441 events. Its archived MusicXML matched the original byte for byte. Logs are in `Saved/PdfChecks/verify-xdx0skc4` and `verify-ne7vzhkg`. These are headless import checks. They do not test the visible sheet.

## The printed page, set again

Since `round-trip-1` a reading keeps what the page shows, not only its notes, and the game sets it again bar for bar as it is printed. The scan is used for reading alone. It is never shown and never traced.

| Step | Where | What it does |
|---|---|---|
| Signs | `marks.py`, `sweep.py`, `turns.npz` | Ties every sign to its bar, chord or moment: bar lines, repeats, endings, clefs, beams, stems, slurs, articulations, ornaments, arpeggios, tremolos, grace notes, dynamics, hairpins, pedal, octave lines, tuplet numbers, and staves left empty. No sign changes a pitch or a rhythm |
| Words | `words.py`, `words.ps1` | Headings, tempo and expression. Windows reads the text on this computer. Only words that musicians write are kept, so lyrics and page numbers stay out |
| File | `clock_score.py` | MusicXML, one file per page, with the page's lines and bar widths. `pages.json` says which pages hold music, which are covers or text, and which failed |
| Order | `ScoreRoute.cpp` | `Route` follows repeats, endings, D.C., D.S., Fine and Coda and gives the visits in order. It always ends, also when signs do not match. `Unfold` writes out the score as it is played, with key, meter, dynamics and pedal restored at every jump |
| Page | `Engraver.cpp` | Sets each printed bar once, with the printed line breaks, beams, stems and signs |
| Playback | `PreparedPlayback.cpp`, `NoteManagerSubsystem.cpp` | Keyboard and roll follow the played order. The sheet stays on the printed page, also in ML playback, and the playhead goes back with the music |

Notation and performance stay apart. A tremolo between two chords is two hollow chords with a stroke on the page and eight strokes on the keyboard. A turn is a sign on the page and four notes in both kinds of playback.

A page without music is skipped and named. Choosing only such pages gives an error. A page with music that could not be read stops the import and names the page. The physical page numbers are kept.

### How close is it?

`round_trip.py` puts the page beside what the game draws. It aligns the systems by staff lines and bar lines, and marks printed ink that has no drawn ink near it, and the other way round. Every bar counts. Ink is measured in square staff spaces. A slur with another curve, a beam with another slope and a word in another typeface count as differences, so the numbers do not go to zero.

| Page | Bars aligned | Ink | Missing | Extra |
|---|---:|---:|---:|---:|
| K.265, page 1 | 49 of 49 | 1,462 | 119 | 61 |
| Op. 13, PDF page 5 | 41 of 41 | 1,501 | 238 | 126 |
| K.265, old edition (`k265.pdf`), PDF page 4, with `round-trip-2` | 41 of 54 | 1,486 | 253 | 124 |

Compared by eye, line by line, K.265 page 1 differs in lettering, in the composer's note and the publisher's footer that are left out, and in the shape of curves. No musical difference was found.

The old hand-engraved edition is far from that. Its jumps are played since `round-trip-2`, see "Signs of old editions". Bar 36 lacks the C sharp, other bars have wrong or missing notes, several beams fall apart, and the ornamental lettering is left out.

Op. 13 page 5 still has musical ones:

- Wrong pitch: the first note of bar 164 is D4, and the page has G3.
- Missing notes: the second half note of the first tremolo in bar 144, and the top E of the six left-hand chords in bars 145 and 146.
- Beams: the second group of bar 149 falls apart, and the first note of the group that begins in bar 175 stands alone.
- Slurs: the tie G to G from bar 173 to 174 and the long slur under it are missing. The slur that begins in bar 167 stops at the end of the line, and that of bars 175 to 177 begins a note late and ends too early.
- Two staccato dots of the left hand in bar 159 stand under the right hand.
- The grace notes in bar 174 have a flat that the page does not have, and no brackets.
- The numbers in circles at the start of each line are left out.

### Signs

Signs on the development songs, found (recall) and right (precision). No other set was used for tuning.

| Sign | Recall | Precision | | Sign | Recall | Precision |
|---|---:|---:|---|---|---:|---:|
| Clef | .99 | .99 | | Dynamics | .75 | .80 |
| Note | .95 | .96 | | Turn, trill, mordent | .73 | .94 |
| Note value | .94 | .95 | | Grace note | .71 | .77 |
| Accidental | .94 | .95 | | Arpeggio | .68 | .91 |
| Stem | .93 | .94 | | Hairpin | .57 | .61 |
| Tremolo single | .90 | .76 | | Tremolo pair | .57 | .93 |
| Repeat | .89 | .91 | | Grace slash | .53 | .91 |
| Staccato | .88 | .96 | | Empty staff | .53 | .53 |
| Beam | .87 | .94 | | Strong accent | .52 | .97 |
| Tenuto | .85 | .81 | | Octave line | .51 | .55 |
| Accent | .84 | .90 | | Words | .46 | .53 |
| Fermata | .84 | .79 | | Pedal | .31 | .94 |
| Slur | .81 | .84 | | Tuplet number | .28 | .96 |
| Grace beam | .81 | .92 | | Ending | .25 | 1.00 |
| Double or final bar | .79 | .85 | | Tuplet bracket | .13 | .53 |
| Staccatissimo | .79 | .96 | | Detached legato | 0 | 0 |

The transcriptions are not a picture of the page. They hold some signs and rests that are not printed, so a low recall is partly theirs. How much was only looked at for empty staves: 23 bars where the transcription has a rest and the reading has nothing were looked at, and in all of them the staff was empty on the page.

### Signs of old editions

Since `round-trip-2` the reader knows Fine, D.C., D.S., the segno, thick double bars and endings that have only a number. The detector knows none of the words, and the labelled songs have almost none of these signs. So they were drawn into real scanned lines of the development songs, worn like the print around them (`old_signs.py`). The same lines without the signs show what is found where nothing is printed.

| Set | What is drawn |
|---|---|
| plain | Signs in the typefaces of the 19th century, 200 pages |
| `plate` | As on engraved plates: thick strokes on each staff alone, script and engraved italics, 100 pages |
| `punch` | The same with letters struck one by one, so that no two stand alike, 100 pages |
| `small` | The same with "fin" in small letters, 100 pages |

`old_signs.py make test` draws other signs into the test songs. Those pages are for checking only.

How it reads them:

- **Words** (`jumps.py`, `jumps.npz`). A small network looks at every word beside a bar line, and Windows reads its letters. Both have to agree unless the look is certain. At a double or repeat bar line, where such words belong, less is enough. Ink that is already known as a note, rest or clef is no lettering, and a dynamic read from the ink of an accepted word is taken back. "al Fine" is no Fine. "fin" in small letters counts only at the end of a section and below the upper staff, where no lyrics stand, and not where the detector is certain of a dynamic and surer than the network: hand-cut "mf" looks much the same.
- **Segno** (`segno.py`, `segno.npz`). A network of its own, together with the detector.
- **Thick bar lines** (`marks.strokes`, `drawn_style`). The width of the strokes is measured in the ink. Two thick strokes may stand on each staff alone if they are solid blocks with straight edges. The figures of a time signature are not. The wavy line of an arpeggio beside a bar line is no second stroke, and thick before thin belongs to a repeat.
- **Endings** (`marks.numbered_endings`). "1." and "2." on both sides of a repeat sign confirm each other.

`train_jumps.py` and `train_segno.py` train the networks on worn prints of 75 typefaces and on counterexamples from the development songs and S.139.

Signs found, of those drawn. Before this release none of the first five was read, and endings only with a bracket.

| Sign | Plain | `plate` | `punch` | Test, plain | Test, `plate` |
|---|---:|---:|---:|---:|---:|
| D.C. | 84 of 87 | 25 of 36 | 38 of 43 | 50 of 56 | 38 of 45 |
| D.S. | 25 of 26 | 14 of 14 | 17 of 21 | 24 of 27 | 11 of 12 |
| Fine | 101 of 108 | 46 of 57 | 31 of 41 | 66 of 72 | 39 of 50 |
| Segno | 99 of 101 | 45 of 46 | 46 of 47 | 66 of 68 | 50 of 50 |
| Thick double bar | 52 of 61 | 26 of 28 | 14 of 14 | 25 of 25 | 10 of 15 |
| Ending | 84 of 104 | 25 of 42 | 36 of 42 | 82 of 86 | 37 of 42 |

"fin" in small letters: 50 of 61. Found where nothing was drawn: 8 on the plain development pages (5 of them are repeat signs whose dots were missed), 8 on the plain test pages.

On real pages, 1,554 of the development songs and S.139, five such signs are read. All five are printed: three Fine and two segnos. On 1,493 pages of the test songs there are four "FIN" and nine segnos. One of these segnos, 6621051 page 4, is doubtful.

Bar styles on the development songs rose from .79 to .83 recall and from .85 to .91 precision, on the test songs from .84 to .95 and from .80 to .85. All other signs and all bars are as before. Of ten of the player's own scores whose lines or signs could change, only the old K.265 is played in another order than before.

### What the acceptance pages taught

Four faults were noticed on K.265 and op. 13, which are not for tuning. Each was solved with a rule of notation or in the engraver, and was measured on the development songs where they have such a case.

| Fault | Rule | Development songs |
|---|---|---|
| A stub beam pointed at a neighbour with the same stroke | The stroke goes on | 61 beams more right, 23 more wrong |
| A rest was seen but not used by the clock | It is written if it is alone in the silence and fills it exactly | 14 rests right, 2 where notes are missing |
| A brace was taken for a start repeat | No start sign before the clef | No sign changes, there is no such case |
| Beams across the staves were split by the importer | The beam goes on in the voice of the other staff, and its stems do not push the staves apart | Drawing only |

### Order of play

K.265 (Uber) page 1 has 49 printed bars and plays 96: 1 to 8 twice, 9 to 24 twice, 25 to 31 then 32, 25 to 31 then 33, 34 to 49 twice. The importer's `-Sheet` diagnostic lists the visits.

A repeat goes back to the last start sign, to the end of the last repeat, or to the head of the piece. A final bar line starts a new piece, and so does a line that prints the time signature in force once more, as at the head of a variation. A start sign never stands before the clef of a line. What the detector sees there is the thick edge of a brace.

D.C. leads back to the opening of the section that has the word Fine, or else to the dance before the trio. Old editions put the sign at the head of a variation and write D.C. for the way back to it, so a sign that no D.S. asks for is such a head. Behind an earlier D.C. a new variation begins. If its sign and its Fine were not read, A :||: B D.C. is still played A, A, B, A. Repeats are not taken again on the way back. Where the music has been played to the jump, it goes on behind it.

The old edition of K.265 (`k265.pdf`) prints seven variations this way. The reader finds six D.C., three signs and one Fine there. Bars 25 to 40 used to be played 25 to 32, 25 to 40 and then on. Now 25 to 32 follow once more, as printed. One D.C., on the last line of PDF page 8, is still missed, as are most of the small "fin" (one is shown as "fz"), several signs and most thick bar lines at the ends of lines.

 `route_test.py` checks this order, jumps, endings and notes held over a jump, and plays 20,000 short scores with random signs that mostly do not match: play always ends, and every key comes up.

### Bars

| Set | `second-look-1` | `round-trip-1` | Lost |
|---|---:|---:|---:|
| OLiMPiC development songs | 4,240 | 4,251 / 5,475 | 0 |
| S.139 studies | 446 | 446 / 916 | 0 |
| OLiMPiC test songs | 4,775 | 4,779 / 6,040 | 0 |
| Historical, matches at least one edition | 881 | 881 / 1,117 | 0 |
| Bach | 242, 158 | 242 / 246, 158 / 158 | 0 |
| Beethoven, second engraving | 542 | 542 / 596 | 0 |

Import equals reading in every bar that has a new note: S.137 1,685, op. 13 596, op. 25 no. 5 138, S.141 no. 6 219, S.144 no. 3 81 and S.541 no. 3 88. The seven bars once listed as import differences (op. 25 no. 5 bar 126, op. 13 bar 313, S.137 bars 238, 660, 784, 948 and 1060) hold only rests or tied notes, on the page as in the reading.

`bench.load(files, played=True)` writes out the strokes of a tremolo before a reading is compared with a MIDI file or an import. Grace notes in a reading are left out, as those of the reference already were.

    python round_trip.py HASH|NAME CAPTURE OUT page=1      page beside game sheet
    python marks_audit.py [show=slur]                      signs on the development songs
    python route_test.py                                   order of play
    python old_signs.py make|audit [test] [plate|punch|small]    signs of old editions
    python test_signs.py                                   rules for these signs
    python engrave_view.py in.sheet out.png                the engraver without the game

The game draws the pages for the first command with `-game -RenderOffscreen -ProbeScore=PDF -ProbeSheet=FOLDER -SheetWidth=130 -SheetSpace=16 -SheetSystems=0-5 -SheetTimes=0,20,60`.

## Engraving rules added on 1 January 2027

These are in the working reader. `clock-release.txt` has not been changed for them.

- Ledger lines as thick as a third of a space count if they have two clear edges and no thin line is found.
- Heads in one column are at least a third apart. A second is printed side by side with the lower head on the left, except between two voices.
- A ledger head that alone sits a step away from what its neighbours show is moved to their step.
- A head between the staves belongs to the staff of the chord on its stem. A faint solid head on a proven beamed stem is restored.
- A curve that ends nearer to a note struck in between is a slur, not a tie. A fingering shaped unlike a sharp is not one.

Exact bars against the archived references, before and after all changes of this round including `beam_sums.py`:

| Set | Before | After |
|---|---:|---:|
| OLiMPiC development songs | 4,255 | 4,377 |
| S.139 studies | 446 | 469 |
| Other piano works, evaluation only | 784 | 802 |
| All 7,508 bars | 5,485 | 5,648 |

173 bars were won and 10 lost. Lost: op. 25 no. 5 0.119, and songs 5079378 12.1, 6474359 6.1, 5001716 19.0 and 2.1, 5986599 0.0, 5935864 23.2, 4985973 2.3, 8.0 and 8.2.

### Second pass over Porro

- Naturals that cancel a key are told from flats by their strokes: a natural has two of 2.1 spaces or more, a flat one. This applies only if the detector's confidence is below .9 and the box is no wider than the naturals alone. Of 2,470 flat signatures in the references and K. 265, four change, all plain naturals on the scans.
- Old plates print the quarter rest as a short bar on a thin stroke. A flat, doubtful quarter head inside the staff with a short stem or none is read as that rest.
- `beam_sums.py` gained the checks listed in `THEORY.md`.

With only these rules switched off, the working reader has 5,662 exact bars of 7,508. With them it has 5,687: 25 won, none lost. The rest of the change from 5,648 comes from `beam_groups.py` and the work around it, not from this pass.

### Copies on the same page

A plate repeats its own punches. `twins.py` compares the page with its certain heads and accidentals and adds what the detector passed over: a solid head that hangs on a stem, and a sign directly beside its head. It needs 20 certain heads, or five certain signs of a kind, and never looks at another bar. The foot of a thick repeat line is not a head, and only a natural may stand before another sign. A doubtful double sharp is compared with a double sharp and with the digits 1 to 5, and goes if it is nearer to a digit.

On the 112 reference scores, run on the PC on 1 January 2027, the branch with these rules reads 5,732 of 7,508 bars exactly. `main`, which held the first untested version of them, reads 5,720. 13 bars were won and one lost (S. 141 no. 6, 139).

    python exact_bars.py new.json                          exact bars of the 112 scores, by name and bar
    python exact_bars.py plain.json --no-copies            the same without the copies
    python exact_bars.py --compare plain.json new.json     what was won and lost

## Corrections from a census of wrong bars

`census.py` sorts every wrong bar of the labelled scores by the mistake behind it. [CENSUS.md](CENSUS.md) has the ranking, the cause and the measured gain of each family corrected so far, the bars lost, the bars whose reference differs from the print, and what is left. Page geometry is now stored in `pages31`, so the first reading after this measures every page again. The release name has not changed, so a saved reading stays as it is until it is cleared or the name is changed.

## What listening to Mazeppa and K. 265 found

January 2027. Faults that were heard, where they came from, and what the reader does now. None of the rules knows a piece, an edition or a bar number. `test_context.py` holds a case for each.

| Heard | Cause | Now |
|---|---|---|
| Cadenzas absurdly fast or slow | The bar was forced into the meter in force. Its first notes were squeezed together | `clockread.unmeasured` gives a run that overruns its bar by far the time that its printed values ask for. The player has a limit of its own, see [how fast a hand can go](../../../docs/playing-notes.md#how-fast-a-hand-can-go) |
| A block chord of up to eleven neighbouring notes | The same fault. What did not fit landed together on the last moment of the bar. On these pages accidentals had no part in it | The same |
| The same, and broken rhythm, where small notes lead into chords | Grace notes printed larger than two thirds of a full head were taken for full ones | `clockread.leaning_heads` takes the piece's own two sizes as the measure |
| A steady section breaks its flow | Every bar was read alone | `alike.py` lays a strained bar beside the bars that look the same. A short pickup ends on its beat |
| Octaves of both hands in turn sound together or limp | Each staff was given a time of its own | `turns.py` reads a row that both hands share as one line |
| An octave loses a finger | The detector passed over a head, mostly on far ledger lines | `doubling.complete` looks again where the run says the head must stand |
| Silence at the head of a variation, repeats one bar late | The gap between two repeat signs, with a new key or meter in it, was read as an empty bar | `clockread.tidy` closes it, and `marks.bar_lines` still finds the second sign |
| A note struck twice | A doubtful curve was taken for a slur | `curves.link` ties a note that the curve leads back to, if no other note stands near its ends |
| A lost sharp or natural | The detector half saw it | `pitch.traces` and `doubling.unowned`, see [THEORY.md](THEORY.md#how-much-the-surroundings-may-say) |

Exact bars, as `bench.compare` counts them:

| Pages | Before | Now | Lost |
|---|---:|---:|---:|
| *Mazeppa*, set afresh from an open transcription | 40 | 76 / 206 | 0 |
| The same, made to look like a worn scan | 33 | 53 / 206 | 0 |
| K. 265, set afresh | 322 | 323 / 325 | 0 |
| The same, worn | 306 | 311 / 325 | 0 |
| 13 OLiMPiC development songs, real scans | 515 | 519 / 579 | 0 |
| 11 OLiMPiC test songs, real scans, used to correct two of the rules | 557 | 559 / 646 | 0 |
| 11 other test songs, read once at the end | 584 | 584 / 663 | 0 |

The gain is in piano music of this kind. Songs are hardly touched, and none of their bars got worse. K. 265 set afresh also had three empty bars too many before, and the repeat signs behind them stood one to three bars late.

False chords of nine or more notes in *Mazeppa* went from 8 to none, clean and worn. In `v331` the reading gained four low octave notes that the print has, and nothing else changed.

The pages set afresh were engraved by Verovio. They have collisions that no printed edition has, and the transcription of bars 24 to 31 and 57 to 60 has lengths of its own, so those bars cannot be judged there. The evidence was made without a graphics card, and `scipy` was replaced by two small filters. The benchmark of 7,508 bars and a build of the game have not been run with these rules.

Still wrong: notes that left no ink, inner voices that move on behind a held chord, and a cadenza on a worn scan, where one bar of three comes out 1.4 times too long. The false third at the cadence of variation 1 did not appear on any page here.

## Meter-guided second look

The default Clock path now revisits strained bars before naming pitches or linking ties. It never consults an edition, reference notes, a piece identifier or a bar number. The page cache is `Saved/Omr/clock/pages26` (`pages20` before 1 January 2027, `pages21` to `pages25` for the readings measured that day). The original geometry in `pages19` and the frozen reader in `frozen-b` are still available.

### How the decision works

1. Clock measures the first reading as before. A separate reserve keeps faint detections above 0.08. A reserve head may share an existing stem but cannot turn it or displace the stronger head. Selecting the piano staves also filters and renumbers the reserve and the alternate staff positions.
2. After decoding the meter sequence and checking for short bars, consider a bar only if its cost exceeds 6. Its inferred length must agree with the signature in force, if present. Look up to five bars in either direction within the run. Neighbours with a clear fit vote for or against the length. Require a net vote of one with a sign or two without. The disputed bar cannot vote for itself.
3. `second_look.py` rebuilds the chords, rests and beams of just that bar from the measured evidence. A move to another staff costs 2.5 plus three times the difference in staff placement cost. A shared chord stem cannot be split. A faint head needs a stem. Removing a head requires confidence below 0.55, no stem and a competing rest over the same ink. Rests below 0.7 can be removed, and faint rests can be restored.
4. A hollow pair may meet a beam partway down a stem when the tracing went too far. The other end must already meet its partner. A filled head using that stroke on the same staff blocks the reading. Establishing a new tremolo costs 2. Unbeamed halves can instead be read as quarters for a price of 5 when an opposing voice prints aligned quarters filling the bar.
5. Keep the lowest new cost plus its price only if the sum is strictly less than the current cost. Try at most three edits. A proposed edit that still needs the wide search is rejected. The original bar still gets the full search. The native searches for long scores can run concurrently, with results collected in print order.
6. Only the selected heads enter the accidental, octave and tie passes. `bars.json` records each accepted edit as kind, horizontal position, old cost, new cost and price. Its tremolo records preserve the written positions and the number and unit of the played strokes.

### Exact bars

A recovery or loss is measured against the same reference bar, including bars that became unaligned. Exact means every attack agrees under the existing `bench.compare` rules. Duration is scored separately. The test songs were already seen. The five historical works and the listening examples were used for evaluation only. General faults found on those scans were checked on the two development sets. No historical score was used to pick a threshold.

| Set | Previous | Current | Recovered | Lost |
|---|---:|---:|---:|---:|
| OLiMPiC development songs | 4,223 | 4,240 / 5,475 | 17 | 0 |
| S.139 studies | 444 | 446 / 916 | 2 | 0 |
| OLiMPiC test songs | 4,753 | 4,775 / 6,040 | 22 | 0 |
| Historical, matches at least one edition | 876 | 881 / 1,117 | 5 | 0 |
| Bach clean set | 241 | 242 / 246 | 1 | 0 |
| Bach validation | 155 | 158 / 158 | 3 | 0 |
| Beethoven, second engraving | 540 | 542 / 596 | 2 | 0 |

The last three rows compare against the last saved runs, which predate some earlier changes. With identical new geometry and the second look disabled, Bach already scores 242 and 158, and Beethoven scores 541. The second look itself adds bar 139 of the second Beethoven engraving. The earlier changes account for its bar 257 and the Bach gains. On the test songs strict attack F1 is 96.2 and full F1 is 93.6.

Six already incorrect bars each lost one correctly timed attack. These were one development song bar, one S.139 bar and four test song bars. Five involved staff changes and one involved a restored rest. The full-precision checks are in `Saved/Omr/clock/second/unresolved-check.json`. Zero losses in the table refers only to previously exact bars.

The first deletion rule cost 41 net development song bars. Protecting stems helped. All three remaining uncorroborated deletions removed actual notes from already incorrect development bars, so a competing rest is now required. The final 17 song recoveries came from ten staff corrections, three faint notes and four rest edits. The two study recoveries were a staff correction and a faint note. The synthetic quarter override passes a unit test but contributed no development recovery.

### Print and listening checks

In the Pathétique, PDF page 5, printed bar 151 is Clock measure 154 after alignment. The cut-time bar holds four quarters. The lower staff has E4, F♯4, G4 and a quarter rest. The two plausible upper readings both fill it.

| Reading | Right hand |
|---|---|
| One quarter at each hollow position | B♭4, B♭5, B♭4, B♭5 |
| Measured tremolo, selected by Clock | B♭4 and B♭5 alternating four times in eighths |

The meter rules out four literal half notes. The paired beams and the written-out eighths in bar 149 distinguish the two remaining readings. Clock moves the filled head near (700, 1275) to the lower staff and reconnects the second beam. The cost drops from 20.21 to 3.54, plus 5.09 for the change. The imported attacks agree with both editions. In bar 210 the lower staff uses the same shorthand.

Examples 1, 2, 3, 4, 6, 7, 8 and 10 now match at least one edition. Examples 5 and 9 retain the differences the player accepted. The original verdicts remain in their ledger. Held notes in the videos use written bar lengths so a tie cannot be hidden by the duration of the note it prolongs. The audio plays attacks within the excerpt.

The five new historical matches are Chopin Op. 25 No. 5 bar 36, Beethoven Op. 13 bars 151 and 277, and Liszt S.141 No. 6 bars 71 and 132. Among the 730 bars with multiple editions, 658 match one or more, 58 disagree with every agreeing edition (61 before) and 14 are unresolved. Of the rest, 223 match their only witness, 155 differ and nine are unaligned.

The deletion experiment briefly lost Beethoven bar 178 in the scan and bar 269 in the other engraving. Both recover with the rest requirement. That requirement also gives up a tentative gain at S.541 No. 3 bar 23. The final reader keeps the baseline reading there.

### Limits and verification

A consistently wrong meter can still win. The search is greedy and cannot recover a note with no detection. A bar can improve in cost and remain wrong. In the development songs 1,235 bars still fail. Among one-to-one mismatches with at most one extra and one missing attack, 56 missing attacks were tied away, 69 extras repeated a pitch at its previous release, 113 substitutions were a semitone off and 12 extras coincided with rest detections. These are clues for a print audit. A repeated pitch can be a real attack. Multi-note clef failures are outside that sample. See `Saved/Omr/clock/second/isolated.py`.

With cached evidence and geometry, S.137 took 211.3 seconds through score publication. The subsequent Unreal import produced 57,334 notes and 114,525 playback events from 116 pages. The import matched Clock in 1,685 of 1,690 measures. Clock measures 238, 660, 784, 948 and 1060 differ. None had a second-look edit. This compares the import to the reading and says nothing about transcription accuracy.

The five shorter import checks matched in 138/139 (op25no5), 596/597 (op13no8), 219/219 (s141no6), 81/81 (s144no3) and 88/88 (s541no3). The two differences are Clock measures 126 and 313 respectively. Neither had a second-look edit.

43 tests passed across `test_clock` (30), `test_joint`, `test_reader`, `test_pulse` and `expand_test`. On op. 25 no. 5 and op. 13 no. 8, Joint, Pulse and Audiveris matched the pinned notes and playback events byte for byte. Visual was byte-identical across three runs with the same caches. Its older pinned files differ and predate the current Visual page files, so historical byte identity for Visual remains unverified. The legacy pitch comparison found zero differences in 12,178 heads. Direct imports passed for marks.musicxml, replay.mid and the first movement MIDI. Those recognition measurements predate the C++ cache release check above.

Audit files are under `Saved/Omr/clock/second`. The source snapshot and its checksums are in `frozen-reader` and `reader.sha256` there. The paired rows are `before-*.json` and `guarded-*.json`. The final videos are under `Saved/Omr/clock/listening/Second-look`. From this directory, use the project virtual environment.

    python second_audit.py before old=1 second=0
    python second_audit.py guarded
    python second_audit.py before old=1 second=0 test=1
    python second_audit.py guarded test=1
    python check_clock.py op13no8 s541no3 op25no5 s141no6 s144no3
    python witnesses.py clock
    python check_clock.py s137
    python compare_video.py Bar-151.mp4 --rhythm op13no8:151
    python compare_video.py Bar-178.mp4 op13no8:178
    python compare_video.py Reviewed-examples.mp4
    python compare_video.py Remaining-problems.mp4 op25no5:3 op25no5:127 op13no8:182 op13no8:384 op13no8:439 s141no6:50 s144no3:20 s541no3:43

## Earlier phase reports

The following sections preserve the earlier measurements and their outstanding problems at the time. Use the table above for the current reader.

<details>
<summary>Earlier experiments and results</summary>


## Second phase: wrong and missing notes

Most wrong notes were not missed by the symbol detector. They were lost or moved afterwards, so the detector was not retrained. The tables further down are from the first phase, before these changes:

- Small scans are enlarged before anything is measured on them.
- Lines that run along most of a staff are another staff, not ledger lines.
- A tie that ends at the first note of a line is found from its short stub.
- A dashed line needs stronger evidence to be an octave sign, unless it looks like the certain ones in the same document.
- In songs, only the piano staves are read. This is also a change in what is scored.

| Exact bars | Before | Now |
|---|---:|---:|
| OLiMPiC dev songs (development) | 4,037 of 5,475 | 4,223 (77.1%) |
| S.139 etudes (development) | 445 of 916 | 444 (48.5%) |
| OLiMPiC test songs, third look, so not blind | 4,598 of 6,040 | 4,753 (78.7%) |
| Historical, equal to at least one edition | 874 of 1,117 | 876 (78.4%) |
| Historical, against every edition | 62 of 730 | 61 |

The whole of S.137 was read and imported again: 116 pages, 1,690 bars, 57,334 notes, import equal to the reading in 1,685 bars. It took 6.3 minutes with its symbols already found.

Part of the gain in songs comes from no longer scoring the vocal staff. How much was not measured on the test songs. The Bach and second Beethoven sets were not run again.

Tried and rejected: new weights for heads beyond the staff. They name more single heads right, but give fewer exact bars (`train_heights.py`).

The player's corrections: example 6 was a reader error (an octave sign was missed) and now equals the reference. Example 7 now equals the reference. In example 10 (op. 13 no. 8, bar 151) the right hand is printed as four half notes against four quarters. The meter rules that out, and the reader still gets it wrong. Example 4 shows four half notes, beamed in pairs as tremolo shorthand.

Next: when a bar does not fill its meter, try the next best explanation of its doubtful symbols, each at a price, and keep one only if the whole bar then explains itself better.

The reader meets every clean-engraving target on the Bach set. On difficult nineteenth-century scans it is much better than Joint, but it is not yet reliable enough to be trusted unattended, and it cannot tell you with certainty which bars are right.

## How it reads

1. **Symbols.** The existing detector at four scales, plus learned evidence per symbol for tuplet, onset, voice, tie and dots.
2. **Ink.** Stems and beams are followed in the scan itself (`stemlines.py`). Beam strokes are counted from ink, independently of the detector. Faint stems are found by contrast with their direct neighbours.
3. **Clocks.** Each voice is a thread with its own end time (`ClockSearch.h`). Every note, chord and rest must start where some voice ran out and then takes its written length. Holes, late entries, broken tuplets and overfull bars are possible but priced. The cheapest explanation wins.
4. **Arithmetic check.** When a bar fits badly it is also read from its written values alone. If those fill the bar cleanly, they outweigh the learned guess at its timing.
5. **Meter.** One meter per run of bars. A signature on a single staff must stand before the first note of its bar.
6. **Ties.** The drawn curve comes first, and only then its two notes, including across bars, lines and pages. A curve over a beamed figure that returns to its first note is a slur.
7. **Tremolos.** Two hollow chords under beams of their own are written out as strokes.

No reference, piece name or edition enters recognition.

## How it is judged

- **Development** (tuning allowed): S.139 studies, OLiMPiC dev songs.
- **Unseen, scored once:** OLiMPiC test, 100 songs, with frozen code. That first score is the honest estimate. Later scores on the same songs are second looks.
- **Clean Bach and second Beethoven engravings:** never tuned on.
- **Five historical works:** never tuned on. Several faults were *found* by looking at them, then fixed with general rules that were accepted or rejected on development data only. Their scores are therefore not independent evidence.

`witnesses.py` prefers no edition. A bar is one of: agrees with all editions, editions differ and the reading equals one, editions differ and it equals none, against all editions, or only one edition exists. Listening verdicts stay in their own ledger, tied to the evidence they were given on.

## Results

Exact means every attack in the bar is right. Strict and full are F1 for attack time, and for attack time with duration.

| Set | Bars | Joint or older | Clock, first | Clock, now | Strict now | Full now |
|---|---:|---:|---:|---:|---:|---:|
| OLiMPiC test, first and only blind score | 6,040 | 45.4% (columns) | **74.7%** | | 94.8 | 92.0 |
| OLiMPiC test, second look | 6,040 | | 74.7% | 76.1% (4,598) | 95.7 | 93.1 |
| Clean Bach, blind set | 246 | 92.3% (227) | 98.0% | 98.0% (241) | 99.9 | 99.8 |
| Clean Bach, validation | 158 | 89.9% (142) | 98.1% | 98.1% (155) | 99.9 | 99.8 |
| Beethoven op. 13, second engraving | 596 | 66.1% (394) | 87.4% (521) | 90.6% (540) | | |
| S.139 studies (development) | 916 | | 42.7% (391) | 48.6% (445) | 82.9 | 79.9 |
| OLiMPiC dev (development) | 5,475 | 48.1% (columns) | 72.8% (3,986) | 73.7% (4,037) | 94.8 | 92.4 |

The strict and full figures in the first row belong to that first score. Two S.139 references (nos. 4 and 9) are out of step with the print and hold that row down.

In a random sample of 12 blind mismatches checked against the print, 10 were clear reader errors and 2 undecidable. For that set the exact rate is close to the true rate.

### Historical works, imported through Unreal

| | Bars | Joint | Clock |
|---|---:|---:|---:|
| Equal to at least one edition | 1,117 | 543 (48.6%) | **874 (78.2%)** |
| Bars with two or more editions | | 725 | 730 |
| of those, equal to at least one | | 393 (54.2%) | 655 (89.7%) |
| of those, against every edition (probable errors) | | 305 (42.1%) | 62 (8.5%) |
| of those, unresolved | | 27 | 13 |
| Only one edition, equal | | 150 | 219 |
| Only one edition, different (proves nothing) | | 228 | 159 |
| Not aligned | | 14 | 9 |

No independent second source was found for S.141 no. 6, S.144 no. 3 or S.541 no. 3. The S.144 no. 3 reference is a performed MIDI: attacks sit up to 0.05 quarter off the written time, and in bars 46-49 it plays a different chord from the print, where the reader follows the print. Its exact score (11 of 76) says little.

18 bars that Joint read like an edition are now different: op25no5 3, 38, 60, 107; op13no8 384; s141no6 47, 50, 52, 53, 66, 74; s144no3 21, 76; s541no3 35, 43, 44, 49, 64.

### Listening ledger

| Example | Your verdict on the earlier reading | Clock now |
|---|---|---|
| 1, 2, 3, 4, 8 | reader error | equals the reference in all five |
| 5, 6, 9 | accepted | the same differences you accepted |
| 7 | accepted | differs, one held note fewer: needs a new listen |
| 10 | accepted | a different reading, 2 unmatched attacks: needs a new listen |

### Bar lengths and drift

`drift.py` uses written bar lengths. Measuring from the last sounding note, as before, mistakes ties and closing rests for drift. Of 1,108 bars aligned one to one, 41 have another length than the reference (55 before the meter fix). Many of these are the reference's fault: the op. 13 file drops closing rests, and long cadenza bars are counted in full. The cadenza bars of S.144 no. 3 and S.541 no. 3 are genuinely not solved.

### Calibration

Fitted on dev, tested on the test songs. Stated 0.86 is truly 0.85, so the numbers are honest, but the surest fifth of bars is only 85% exact. The reader can point at bad bars. It cannot certify good ones.

### Runtime

About 3.4 seconds a page on one CPU core after detection: S.137 (116 pages) took 6.5 minutes. Before the wider search it took 36 seconds, so this is the price of looking harder at difficult bars. Bars are independent and could run in parallel. Detection needs the GPU and is not included. Memory was not measured.

## Regressions checked

- Import equals reading: op25no5 138/139, op13no8 596/597, s141no6 219/219, s144no3 81/81, s541no3 88/88 bars.
- S.137: 116 pages, 1,690 bars, 57,358 notes, 114,565 events; import equals reading in 1,685. Joint had 1,701 bars; the 11 fewer are empty strips it counted as bars, each checked by eye. The later stem changes did not alter the bar count.
- Joint, Pulse and Audiveris imports were byte-identical after the first C++ change. After Clock became the default this was checked again on op. 25 no. 5 (all three) and op. 13 no. 8 (Joint and Pulse). The shared pitch code gives the same 12,174 notes as the committed version.
- Direct MIDI and MusicXML import run and give notes (`Instrument/Tests`, op. 13/i MIDI). There was no earlier output to compare with.
- Tests: `test_clock` 21, plus `test_joint`, `test_reader`, `test_pulse` and `expand_test`, all pass.

## What did not help

- A gradient-boosted tie model, a head-height network and separate calibration of bar lengths gave no gain.
- Lowering the accidental threshold made things worse.
- Closing gaps in all stems made things worse. It is used only for notes that still have no stem.
- Fining ratios that leave a beam at an odd total made the studies worse.

## Known limits

- Cadenzas in full-size notes that do not fill the meter were squeezed into it until `round-trip-6`. Passages in small notes are read since `round-trip-3`, but a scan whose heads come in every size keeps the detector's word.
- Beams whose tuplet is unmarked, when one note under them is misread (S.144 no. 3 bars 14-20, S.541 no. 3 bar 43).
- Single "8" marks, and "8" under bass notes.
- At that stage repeats and jumps were not played. Since `round-trip-1` they are.
- Preparing a PDF still needs Python and the GPU. Vision starts it and shows its progress.
- The first opening reads the whole PDF, even for one section of a book.
- At this stage a kept reading needed a manual refresh. The current release check above supersedes that behavior.

## Next experiment, as seen after the first phase

Rhythm is no longer the main limit. In the test songs 1,153 of the wrong bars have a wrong, missing or extra note, 216 have the right notes at a wrong time, and 30 have a bar line fault. Improve the symbols first: retrain the detector on noisy synthetic scans, with accidentals, ledger-line notes and faint heads as the measured targets. Report false notes as well as recovered ones.

Second, the learned timing guess is often confidently wrong on piano textures it never saw. Retrain it on synthetic pages with septuplets, rests under beams and cross-staff beams.

## Commands

From this folder, with `../../../Saved/Omr/env/Scripts/python.exe`:

    build_clock.py                        compile the search
    clock_score.py PDF|PIECE              prepare a PDF, as the game does
    check_clock.py PIECE ...              prepare, import through Unreal, compare
    clockread.py dev | ol 100 quiet       development scores
    clockread.py blind quiet              test songs (already seen)
    bach.py ; engravings.py               clean sets
    witnesses.py joint clock              all editions and the listening ledger
    drift.py ; confidence.py              bar lengths, calibration
    compare_video.py OUT.mp4 [work:bar]   listening comparison
    -m unittest test_clock

Hashes: `Saved/Omr/clock/frozen-blind.sha256` for the blind score, `Saved/Omr/clock/final.sha256` for these results.

</details>


## 2027-01-02 Round 4

Round 4 advances publication to round-trip-6, distinguishes true native offer exhaustion from ordinary pruning, and keeps a narrow visible paired-octave free-span repair; see [ROUND4.md](ROUND4.md). Other experimental paths stay opt-in.

Integration: the new section-context rules are opt-in via `cost={"section_context": True}` while their effect on the frozen and source-adjudicated full census is validated. Round 7 repairs remain the default.


## Severe physical-column rescue

The decoded meter is never an excuse to play separate engraved columns as one
block chord. A guarded second pass checks the original measured stems, beam
groups, octave shapes and printed tuplet signs. It distinguishes an aligned
octave run, an alternating cross-staff beam and a nested triplet subdivision
from a genuinely simultaneous large chord. A free-length retry is allowed
only for a severe collapsed arrangement without a printed meter change.
No source heads are manufactured or removed. The wide two-counter octave
digit retry requires a long dotted span on a page with a severe collapse and
does not treat a contradictory terminal hook as permission to attach an ossia
sign to the wrong staff. All rules are independent of score identity.
