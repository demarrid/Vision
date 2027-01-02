# Checks

`python Tools/Release/run_tests.py` runs every test that needs no Unreal, graphics card or private file. GitHub runs the same on each pull request. The rest need a Windows build.

## Checking PDF imports

After building VisionEditor, run the headless checks from the project directory with Python 3. The scripts use the standard library. Supply local score files and, for accuracy measurements, matching partwise MusicXML.

```powershell
python Tools\PdfScores\verify.py --repeat "C:\Scores\example.pdf"
python Tools\PdfScores\score.py "Saved\PdfChecks\verify-EXAMPLE\01-example.notes" "C:\Scores\reference.musicxml"
```

Use the output directory printed by `verify.py`. It checks for failed pages, invalid events and unreleased keys or pedals. With `--repeat` it checks that the second import reuses the cache and writes identical notes and events. The commandlet's optional `-Notes=` file contains the zero-based bar number, offset and duration in quarter notes, and MIDI pitch.

`python Tools\PdfScores\Reader\route_test.py` checks the order in which repeats, endings and jumps are played. `-ProbeScore=<file> -ProbeSheet=<folder>` in an offscreen game run draws the sheet for `round_trip.py`, which compares it with the scanned page.

`python Tools\PdfScores\test_sections.py` checks that sections of generated MIDI and MusicXML files play exactly what those bars of the whole file hold. The commandlet takes a section as `-Pages=29-39`, with `-From=` and `-To=` as shares of the page height, or as `-Bars=9-24`.

`score.py` accepts one or more reference movements in order. It aligns bars by pitch content, then measures pitch and onset F1 within each aligned bar. Each onset matches at most once, within one step on a 16-step-per-quarter grid. Simultaneous unisons count once. Grace notes and tied continuations are excluded from the reference. Unmatched notes count against the score. This measures written pitch and beat placement. It does not assess duration, expression, tempo or audio quality.

## Checking that every note is played

`python Tools/Performance/test_strokes.py` follows every written note of some hundred made-up passages to the keys that go down, in every mode and preset. It needs a C++ compiler and nothing else. `python Tools/Performance/check_attacks.py` looks for each strike in the sound. `python Tools/Performance/test_piano.py` checks touch, pedals and crowded passages of the piano with a made-up bank. `python Tools/Performance/test_harmony.py` checks what [harmony](playing-harmony.md) does to a performance, and `python Tools/PdfScores/Reader/test_cadences.py` where phrases close. [How good the piano and its playing are](performance-quality.md) keeps the results. [How written notes become strokes](playing-notes.md) has the rules they check.

`python Tools/PdfScores/Reader/test_context.py` checks what the PDF reader takes from the bars and notes around a place: cadenzas, rows shared by both hands, octave runs, bars that look alike, grace notes by their size, and the gap between two repeat signs.

## Checking the drawn sheet

`python Tools/PdfScores/Reader/test_clutter.py` lays out passages after K. 265 and Mazeppa with the game's own engraver, without the game. It fails if a tuplet number, bracket, beam, sign or word lies over something else, if one group is numbered twice, or if bars with the same rhythm are beamed or numbered differently. The passages are in `notation_cases.py`. They were written by hand to carry the figures of the pieces, and are not copied from an edition.

`python Tools/PdfScores/Reader/clutter.py a.sheet b.sheet show` counts the same things in any score written by the importer's `-Sheet` diagnostic. `beams_differ` is not always a fault: a slur, a change of clef or a turn of the stems may part a beam. `engrave_test in.sheet out.sheet 0 played` writes the notes down afresh, as the game does with a performance or a MIDI file.

## Studio regression checks

In a silent offscreen game run with the editor closed, use `-game -RenderOffscreen -PreviewFrame -nosound -NoMIDI` and one of the following combinations. The game captures the frame at five seconds and exits at nine. Studio writes go to `Saved/Tests/VisionStudio`.

- `-ProbeActions` runs the check of the table of actions and quits. Look for `Action table check passed`. The check also runs at the start of every non-shipping game.
- `-ProbeToasts` shows one message of each kind under the transport, and `-ProbeEmpty` shows the card that offers three ways to start in live mode, for screenshots.
- `-ProbeControls` exercises F4, the computer keyboard, Ctrl+S, the preset panel, guided practice and MIDI reimport. Look for the Studio check results in the log.
- `-ProbeSaveStudio -ProbePreset=4 -ProbeSettings=4` saves a test workspace and opens the preset browser. In a second run use `-ProbeLoadStudio` and check the restart result.
- Add `-ProbeReader` with a PDF as `-ProbeScore` to show the reader card, or `-ProbeReaderOpen` to answer it and show the progress bar. `-PreviewAt=<seconds>` moves the capture.
- Add `-ProbeScore="<local test file>" -ProbePlayback` and optionally `-ProbeLoop` or `-ProbeGuided` to check playback. With `-ProbeSaveStudio` the loaded performance is exported to the test Takes folder.
- `-ProbeSounds -ProbeSaveStudio` checks choosing, blending, saving and deleting sounds, and `-ProbeSounds -ProbeLoadStudio` in a second run that they survived. `-ProbeSoundPanel` opens the panel, `-ProbeSound=church` or `-ProbeSound="1 age=1"` sets a sound and `-ProbeUseML=1` chooses Expressive.
- `-ProbeInterpretation=0` to `3` opens a tab of the interpretation panel, with `-ProbeAdvanced` for every control.
- `-ProbeLook="(Room=1,ScoreNotes=1,bScoreLine=True,bFullGlow=True)"` sets any preference. `-ProbeCinema` opens the score view. With `-ProbeMedia=<file>`, and `-ProbeMatch` for a performance, `-ProbeSync` logs how far the file and the notes are apart. `-ProbeResume` pauses, scrubs, resumes and jumps on the way.
- `-ProbeSwitching` changes presets, sliders, mode, speed and position while a score plays, and `-ProbeBook` checks presets, corrections, single pieces and following a recording. It wants a collection, for example `-ProbeSections="<S.139 PDF>" -ProbePages=3-115 -ProbeTitle=S139 -ProbeOpen -ProbeSaveStudio -ProbeLoadStudio`. Look for `Switching` and `Book` in the log.
- `-ProbeWire=<file>` writes down what the instrument was told. Check it with `Tools/Performance/check_wire.py`. `-ProbeCapture=<file.wav>` has the real instrument play into a file. Leave out `-nosound` to test following a recording. It stays silent offscreen.
