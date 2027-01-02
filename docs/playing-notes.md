# How written notes become strokes

Vision strikes every note that the score writes. This page says what it does where a note is small, decorated or very fast. All of it is in `Source/Vision/Performance/Strokes.cpp`, which Expressive, Straight and the performer for other instruments share.

## What counts as one strike

* Two notes that the page writes at the same moment on the same key of the same channel sound as one key. The performer lists each silent note with the one that sounds for it.
* Nothing else is ever joined. Two strokes on one key that come close together both sound, however fast they are. The key comes up between them. If expression has moved them closer than 30 ms, they keep at least 80% of their written distance.
* In a MIDI file, strikes of one key within 4 ms are still one strike. Such doubles come from layered tracks.

## Grace notes

Grace notes belong to the next main note of their own voice. The time they have runs from the last attack of that voice to the next one.

| What the score says | What is played |
| --- | --- |
| Nothing, or a stroke through the stem | Before the beat, 72 ms each at the normal ornament speed. If that takes more than 60% of the time since the last attack, they move closer together and the rest falls on the beat |
| `steal-time-following` in MusicXML | On the beat. They take that share of the main note |
| `steal-time-previous` in MusicXML | Before the beat. They take that share of the note before |
| `make-time` in MusicXML | Expressive puts that much time in before the beat. Straight keeps its beats and takes the time from the note before |
| A single small note without a stroke, a step from its main note, whose printed length fits twice into it | A long appoggiatura. It leans on the beat for its printed length, and the main note follows more softly. **Long appoggiaturas** sets how much, down to none |

A scanned page does not tell a stroke through the stem from a small note without one. Its grace notes are therefore always short.

Eight or more small notes in a row are a passage, not an ornament. They are played inside their own bar: after the last note of their hand, or from the start of the bar if there is none, and up to their main note or the bar line. Two such bars follow each other. Expressive lets the bar wait if the row would otherwise be faster than 48 ms a note. Straight keeps its beats and starts the row closer to the note before.

Where small notes of both staves are printed in turn, they are one row that passes from hand to hand. Where they stand above each other, both hands play together.

**Grace notes** moves short ones from before the beat onto it. Straight gives each an eighth of a quarter note, or half of the note before shared between them if that is less.

## Signs

| Sign | Strokes | Where there is little room |
| --- | --- | --- |
| Trill | Main and upper note in turn, ending on the main note | Three strokes: main, upper, main |
| Mordent, inverted mordent | Main, neighbour, main | The same, closer together |
| Turn | Upper, main, lower, main. After its note, the main note comes first | The same, closer together |
| Tremolo | Eighths and sixteenths are counted exactly. Faster ones are played as written down to 45 ms a stroke, and thinned out beyond that | |

The neighbour comes from the key signature. A short sign takes the whole written note, even if the note has a dot. The closest that strokes of a sign are played is 30 ms. A note with no room for that is struck once, and the performer lists it. Until January 2027 a trill on an eighth note at 120, a turn there, or a mordent on a sixteenth was struck once without a word.

An ornament ends where the grace notes after it begin.

## How fast a hand can go

A cadenza marked *ad libitum* has no tempo, and a reading of a page can put a passage into too little time. So both performers check every keyboard hand over eight steps in a row. Above 18 single notes a second, or 11 octaves or chords a second, the whole quarters of the bar that hold the passage take longer, until it can be played. The notes keep their beats, and everything else keeps its tempo. Two hands that take turns count as two hands.

A long row of small notes in a bar that leaves it far more time than it needs does not crawl either: it takes at most 140 ms a note, and the note before it is held.

Where the numbers come from:

| What was measured | Result |
| --- | --- |
| [Five-finger melodies, skilled pianists](https://pmc.ncbi.nlm.nih.gov/articles/PMC3536780) | All managed 11.7 notes a second, one managed 16 |
| [Two keys struck together again and again, 24 pianists](https://link.springer.com/10.1038/srep15750) | 6.0 to 7.8 a second at most |
| Liszt's *Mazeppa*, 11 recordings in the [ASAP collection](https://github.com/fosfrancesco/asap-dataset), the cadenza | 8.6 to 13.2 notes a second on average. The fastest ten in a row 14.3 to 21.0, the slowest ten 3.5 to 6.5 |
| The same recordings, octaves in bars 31 and 32 | 7.1 to 10.6 octaves a second in each hand. The fastest eight in a row 6.8 to 12.2 |

The limits lie near the fast end of what has been recorded, so that a tempo somebody chose is hardly ever touched. The recordings were only used to measure these speeds. Nothing was learned from them.

## Jumps and loops

At a bar line, playing begins just before the first strike that belongs to the bar. Grace notes before the beat and a melody that comes a little early are no longer cut off.

## Checking it

`python Tools/Performance/test_strokes.py` plays made-up passages and random busy music in every mode and preset, and follows each written note to its strokes. `-table` counts what a build loses. `python Tools/Performance/check_attacks.py` renders them and looks for every strike in the sound.
