"""A second look at notes that were heard, not read: where the bars start, which chords they make, and which bars a
player should check first. The music theory is that of the PDF reader (Tools/PdfScores/Reader/theory.py), called and
never copied, so whatever is improved there is improved here. Layer below is the only place that touches it.

python theory_check.py song.json [checked.json]

It never adds, moves or removes a note. A note that fits the harmony may still be wrong, and one that does not may be
the best note of the song, so all it does is choose a bar line, name chords and point. See README.md.
"""
import json, sys
from bisect import bisect_right
from dataclasses import dataclass
from pathlib import Path

READER = Path(__file__).resolve().parents[1]/'PdfScores'/'Reader'

STEP = 4                                      # positions a beat that heard onsets are moved to
LOW = 60                                      # notes below middle C count as the left hand
CLEAR = .15                                   # a bar line that leads the next best by less is a guess
SHARE = .25                                   # how many of the bars to check first: the least sure quarter


class Layer:
    """Everything this file asks of the theory layer. When theory.py changes a name or a field, change it here and
    nowhere else. test_theory_check.py fails with that advice when it happens."""
    def __init__(self, reader=READER):
        if str(reader) not in sys.path:
            sys.path.insert(0, str(reader))
        import theory
        self.T = theory

    def measure(self, start, length, meter, fifths):
        return self.T.Measure(start=start, length=length, fifths=fifths, meter=meter)

    def tone(self, on, dur, pitch, bar, sure, index):
        return self.T.Tone(on=on, dur=dur, pitch=pitch, staff=int(pitch < LOW), bar=bar, conf=sure, ref=index)

    def harmony(self, tones, measures):
        """The chords alone, which is all that choosing a bar line needs."""
        return [self.chord(c) for c in self.T.chords(tones, measures)]

    def chord(self, c):
        third = self.T.QUALITY[c.quality][0] if c.root >= 0 else ()
        return dict(start=c.start, end=c.end, bar=c.bar, root=c.root, minor=3 in third, pitches=sorted((c.root+i) % 12 for i in third),
                    bass=c.bass, symbol=c.symbol, numeral=c.numeral, sure=c.sure)

    def signature(self, tones, measures):
        """Sharps, or flats as a negative number, of the key that most bars are in. A recording has no printed signature,
        and the theory layer leans a little towards the one it is told."""
        keys = self.T.keys(tones, measures)
        most = max(keys, key=keys.count)
        return next(f for f in (0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6) if most in self.T.signature_keys(f))

    def study(self, tones, measures):
        """Key of every bar, chords with how sure each is, and the notes that stand alone against the harmony or leap
        out of their line. The layer's other findings are about the habits of a printed page. Heard rhythm is too
        rough for those."""
        an = self.T.analyse(tones, measures)
        odd = [dict(bar=f.bar, kind=f.kind, notes=[t.ref for t in f.tones]) for f in self.T.findings(tones, measures, an) if f.kind in ('spike', 'harmony')]
        return [self.T.key_name(k) for k in an.keys], [self.chord(c) for c in an.chords], odd


@dataclass
class Grid:
    """Heard beats, in seconds, as the ruler that notes are measured on."""
    beats: list

    def at(self, second):
        b = self.beats
        i = min(max(bisect_right(b, second)-1, 0), len(b)-2)
        return i+(second-b[i])/(b[i+1]-b[i])

    def second(self, beat):
        b = self.beats
        i = min(max(int(beat), 0), len(b)-2)
        return b[i]+(beat-i)*(b[i+1]-b[i])


def read(song):
    """Checks a song and returns its parts. Says what is wrong in words, because a listener is written by others."""
    beats, notes, meter = [float(b) for b in song.get('beats', ())], song.get('notes', ()), song.get('meter') or [4, 4]
    if len(beats) < 2 or any(b <= a for a, b in zip(beats, beats[1:])):
        raise ValueError('"beats" needs at least two times in seconds, each later than the one before')
    if len(meter) != 2 or meter[0] < 2 or meter[1] not in (2, 4, 8):
        raise ValueError('"meter" is two numbers, such as [4, 4]')
    for i, n in enumerate(notes):
        if not (n['end'] > n['start'] and 0 <= n['pitch'] <= 127 and 0 <= n.get('sure', 1) <= 1):
            raise ValueError(f'note {i}: "end" comes after "start", "pitch" is 0 to 127 and "sure" is 0 to 1')
    first = song.get('first_beat')
    if first is not None and not 0 <= first < meter[0]:
        raise ValueError('"first_beat" counts beats from 0 to the first bar line, and is less than a bar')
    return Grid(beats), notes, tuple(meter), first


def lay(layer, grid, notes, meter, first, fifths=0):
    """Bars from the given first beat on, and the notes in them. Times are in quarters, one beat of the meter each 4/meter[1].
    A beginning shorter than a bar is a bar of its own."""
    unit, n = 4/meter[1], len(grid.beats)-1
    starts = ([0] if first else [])+list(range(first, n, meter[0]))
    bars = [layer.measure(a*unit, (b-a)*unit, meter, fifths) for a, b in zip(starts, starts[1:]+[n])]
    tones = []
    for i, x in enumerate(notes):
        on = round(grid.at(x['start'])*STEP)/STEP
        if not 0 <= on < n:
            continue                          # before the first beat or after the last there is no bar to put it in
        long = max(1/STEP, round((grid.at(x['end'])-grid.at(x['start']))*STEP)/STEP)
        tones.append(layer.tone(on*unit, long*unit, x['pitch'], bisect_right(starts, on)-1, x.get('sure', 1.), i))
    return bars, tones, [s*unit for s in starts]


def bar_line(layer, grid, notes, meter):
    """Which beat starts the bar, asked of the music: chords change, and long basses are struck, where bars begin.
    Returns the beat, and by how much it leads the next best. Only the places of changes count, not the layer's own
    scores, so a retuned theory layer does not shift the scale."""
    score = []
    for first in range(meter[0]):
        bars, tones, starts = lay(layer, grid, notes, meter, first)
        seq = [c for c in layer.harmony(tones, bars) if c['root'] >= 0]
        at = {round(s*48) for s in starts}
        turns = [c for p, c in zip(seq, seq[1:]) if p['root'] != c['root'] or p['minor'] != c['minor']]
        bass = {}
        for t in tones:
            if t.pitch < LOW:
                bass[round(t.on*48)] = max(bass.get(round(t.on*48), 0), t.dur)
        score.append(sum(round(c['start']*48) in at for c in turns)/max(1, len(turns)) + sum(d for k, d in bass.items() if k in at)/max(1e-6, sum(bass.values())))
    best = max(range(len(score)), key=score.__getitem__)
    return best, score[best]-max(s for i, s in enumerate(score) if i != best)


def check(song, layer=None):
    """The song with a "theory" part added. What the listener wrote stays as it is."""
    layer = layer or Layer()
    grid, notes, meter, told = read(song)
    found, lead = bar_line(layer, grid, notes, meter)
    first = found if told is None else told  # the listener heard the drums, so its bar line stands and is only questioned
    ask = lead < CLEAR if told is None else (found != told and lead >= CLEAR)
    bars, tones, starts = lay(layer, grid, notes, meter, first)
    fifths = song['fifths'] if song.get('fifths') is not None else layer.signature(tones, bars)
    bars, tones, starts = lay(layer, grid, notes, meter, first, fifths)
    keys, seq, odd = layer.study(tones, bars)
    unit = 4/meter[1]
    sec = lambda q: round(grid.second(q/unit), 3)
    chords = [{**{k: c[k] for k in ('bar', 'root', 'minor', 'pitches', 'bass', 'symbol', 'numeral')}, 'sure': round(c['sure'], 3), 'start': sec(c['start']), 'end': sec(c['end'])}
              for c in seq if c['root'] >= 0]
    # How sure a chord is does not compare between songs, or between two versions of the theory layer. Its order within
    # one song does, so a share of the bars is listed, the least sure first, and not every bar below some number.
    least = {}
    for c in chords:
        least[c['bar']] = min(c['sure'], least.get(c['bar'], 1.))
    worst = sorted(least, key=lambda b: (least[b], b))[:round(SHARE*len(least))]
    apart = []                                # a listener that names chords itself: where the two disagree
    for c in chords:
        over = [(min(c['end'], h['end'])-max(c['start'], h['start']), h) for h in song.get('chords', ())]
        long, h = max(over, key=lambda x: x[0], default=(0, None))
        if long > .5*(c['end']-c['start']) and (c['root'], c['minor']) != (h['root'] % 12, bool(h['minor'])):
            apart.append(dict(bar=c['bar'], start=c['start'], end=c['end'], here=c['symbol']))
    return {**song, 'theory': dict(first_beat=first, suggested_first_beat=found, ask_first_beat=bool(ask), bars=[sec(s) for s in starts], fifths=fifths, keys=keys, chords=chords,
                                   check_first=worst, odd_notes=odd, other_chords=apart)}


def main(args):
    if len(args) not in (1, 2):
        sys.exit(__doc__.split('\n\n')[1])
    try:
        out = check(json.loads(Path(args[0]).read_text(encoding='utf-8')))
    except (ValueError, KeyError) as e:
        sys.exit(f'{args[0]}: {e}')
    t = out['theory']
    if len(args) == 2:
        Path(args[1]).write_text(json.dumps(out, indent=1), encoding='utf-8')
    print(f'{len(t["bars"])} bars, first bar line on beat {t["first_beat"]+1}' + (', not sure: ask the player' if t['ask_first_beat'] else ''))
    print('chords: ' + ' '.join(c['symbol'] for c in t['chords']))
    print(f'bars to check first: {", ".join(str(b+1) for b in t["check_first"]) or "none"}')
    print(f'notes that stand out: {sum(len(f["notes"]) for f in t["odd_notes"])}')


if __name__ == '__main__':
    main(sys.argv[1:])
