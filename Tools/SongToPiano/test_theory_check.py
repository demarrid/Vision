"""The second look at heard notes, on small made-up songs. python test_theory_check.py"""
import copy, json, random, subprocess, sys, tempfile, unittest
from pathlib import Path

import theory_check as C

HERE = Path(__file__).parent
CHORDS = {'C': (48, 64, 67, 72), 'F': (41, 65, 69, 72), 'G': (43, 62, 67, 71), 'Am': (45, 64, 69, 72), 'Dm': (50, 62, 65, 69)}
CHANGED = '''

The theory layer (Tools/PdfScores/Reader/theory.py) changed something this check calls. Nothing here needs a rewrite:
bring class Layer in Tools/SongToPiano/theory_check.py in line with it, the one place that touches it, and run this again.
'''


def song(names, beat=.5, pickup=0, meter=(4, 4), rough=0.):
    """One chord a bar, a long bass and the rest on every beat. pickup: beats before the first bar line."""
    m, notes, rnd = meter[0], [], random.Random(1)
    for i, name in enumerate(names):
        a = pickup+i*m
        bass, *rest = CHORDS[name]
        notes.append((a, a+m, bass))
        notes += [(a+k, a+k+1, p) for k in range(m) for p in rest]
    jog = lambda: rnd.uniform(-rough, rough)
    return dict(beats=[i*beat for i in range(pickup+m*len(names)+1)], meter=list(meter),
                notes=[dict(start=max(0., a*beat+jog()), end=b*beat+jog(), pitch=p, sure=.9) for a, b, p in notes])


TUNE = ['C', 'Am', 'F', 'G', 'C', 'Dm', 'G', 'C']


class Contract(unittest.TestCase):
    """What the check relies on in the theory layer. Results may get better. Names and shapes may not change unseen."""
    def test_names_and_shapes(self):
        try:
            layer = C.Layer()
            bars, tones, _ = C.lay(layer, *C.read(song(TUNE))[:3], 0)
            keys, seq, odd = layer.study(tones, bars)
            plain, fifths = layer.harmony(tones, bars), layer.signature(tones, bars)
        except (AttributeError, TypeError, KeyError, ImportError, ValueError, StopIteration) as e:
            self.fail(f'{type(e).__name__}: {e}'+CHANGED)
        self.assertEqual(len(keys), len(TUNE), CHANGED)
        self.assertIsInstance(fifths, int, CHANGED)
        for c in seq+plain:
            self.assertTrue(0 <= c['bar'] < len(TUNE) and -1 <= c['root'] < 12 and 0 <= c['sure'] <= 1 and c['end'] > c['start'], CHANGED)

    def test_the_kinds_it_listens_for_still_exist(self):
        layer, s = C.Layer(), song(TUNE)
        s['notes'] += [dict(start=8.25, end=8.5, pitch=85, sure=.3)]          # a high C sharp from nowhere, in C
        kinds = {f['kind'] for f in C.check(s, layer)['theory']['odd_notes']}
        self.assertTrue(kinds & {'harmony', 'spike'}, 'a note outside chord and key is no longer reported'+CHANGED)


class Check(unittest.TestCase):
    def test_chords_keys_and_times(self):
        t = C.check(song(TUNE, rough=.03))['theory']
        self.assertEqual([c['symbol'] for c in t['chords']], TUNE)
        self.assertEqual((set(t['keys']), t['fifths']), ({'C'}, 0))
        self.assertEqual([c['start'] for c in t['chords']], [2.*i for i in range(8)])
        self.assertEqual(t['chords'][1]['pitches'], [0, 4, 9])

    def test_another_key_finds_its_signature(self):
        s = song(TUNE)
        for n in s['notes']:
            n['pitch'] += 3                                                   # E flat major, three flats
        self.assertEqual(C.check(s)['theory']['fifths'], -3)

    def test_first_beat_of_the_bar(self):
        for meter in ((3, 4), (4, 4)):
            for pickup in range(meter[0]):
                t = C.check(song(TUNE, pickup=pickup, meter=meter))['theory']
                self.assertEqual((t['first_beat'], t['ask_first_beat']), (pickup, False), (meter, pickup))

    def test_asks_when_nothing_tells_the_bar(self):
        s = song(['C']*8)
        for n in s['notes']:
            n['end'] = n['start']+.5                                          # one chord, struck alike on every beat
        s['notes'] += [dict(start=i*.5, end=i*.5+.5, pitch=48, sure=.9) for i in range(32) if i % 4]
        self.assertTrue(C.check(s)['theory']['ask_first_beat'])

    def test_listener_keeps_its_bar_line_and_is_questioned(self):
        s = song(TUNE, pickup=1)
        self.assertFalse(C.check({**s, 'first_beat': 1})['theory']['ask_first_beat'])
        t = C.check({**s, 'first_beat': 0})['theory']
        self.assertEqual((t['first_beat'], t['suggested_first_beat'], t['ask_first_beat']), (0, 1, True))

    def test_compound_and_odd_meters(self):
        for meter in ((6, 8), (7, 8), (5, 4), (2, 2)):
            t = C.check(song(TUNE, meter=meter))['theory']
            self.assertEqual(len(t['bars']), 8)
            self.assertEqual([c['root'] for c in t['chords']][:2], [0, 9], meter)

    def test_muddled_bar_comes_first(self):
        s = song(TUNE)
        rnd = random.Random(2)
        s['notes'] = [n for n in s['notes'] if not 6 <= n['start'] < 8]+[dict(start=6+k*.25, end=6.5+k*.25, pitch=rnd.randint(50, 80), sure=.5) for k in range(8)]
        t = C.check(s)['theory']
        self.assertEqual(len(t['check_first']), 2)
        self.assertEqual(t['check_first'][0], 3)

    def test_never_touches_what_was_heard(self):
        s = song(TUNE, rough=.05)
        s['notes'] += [dict(start=3.1, end=3.3, pitch=61, sure=.2), dict(start=99, end=100, pitch=60, sure=.9)]
        before = copy.deepcopy(s)
        out = C.check(s)
        self.assertEqual(s, before)
        out.pop('theory')
        self.assertEqual(out, before)

    def test_odd_notes_point_back(self):
        s = song(TUNE)
        s['notes'].insert(5, dict(start=8.25, end=8.5, pitch=85, sure=.3))
        self.assertIn(5, [i for f in C.check(s)['theory']['odd_notes'] for i in f['notes']])

    def test_other_opinion_on_a_chord(self):
        s = {**song(TUNE), 'chords': [dict(start=0, end=2, root=0, minor=False), dict(start=2, end=4, root=5, minor=False)]}
        self.assertEqual([(a['bar'], a['here']) for a in C.check(s)['theory']['other_chords']], [(1, 'Am')])

    def test_uneven_beats(self):
        s, t = song(TUNE), [0.]
        for i in range(32):
            t.append(t[-1]+.4+.01*i)
        g = C.Grid(s['beats'])
        at = lambda x: C.Grid(t).second(g.at(x))
        s['notes'] = [{**n, 'start': at(n['start']), 'end': at(n['end'])} for n in s['notes']]
        s['beats'] = t
        self.assertEqual([c['symbol'] for c in C.check(s)['theory']['chords']], TUNE)

    def test_silence(self):
        t = C.check(dict(beats=[0, 1, 2, 3, 4, 5, 6, 7, 8], notes=[]))['theory']
        self.assertEqual((t['chords'], t['check_first'], t['odd_notes'], t['ask_first_beat']), ([], [], [], True))

    def test_says_what_is_wrong_with_a_song(self):
        good = song(TUNE)
        for bad in (dict(beats=[0]), dict(beats=[0, 2, 1]), dict(meter=[4, 3]), dict(first_beat=4), dict(notes=[dict(start=1, end=1, pitch=60)]), dict(notes=[dict(start=1, end=2, pitch=200)])):
            with self.assertRaises(ValueError):
                C.check({**good, **bad})

    def test_command(self):
        with tempfile.TemporaryDirectory() as d:
            a, b = Path(d)/'song.json', Path(d)/'checked.json'
            a.write_text(json.dumps(song(TUNE)), encoding='utf-8')
            said = subprocess.run([sys.executable, str(HERE/'theory_check.py'), str(a), str(b)], capture_output=True, text=True)
            self.assertEqual(said.returncode, 0, said.stderr)
            self.assertIn('chords: C Am F G C Dm G C', said.stdout)
            self.assertIn('theory', json.loads(b.read_text(encoding='utf-8')))


if __name__ == '__main__':
    unittest.main()
