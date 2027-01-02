"""Does every written note sound? Made-up passages with grace notes, ornaments and very fast notes, played by every performer.

  python test_strokes.py                     the checks, without private files and without a sound card
  python test_strokes.py -table [PROGRAM]    what each passage loses, also for another build of the performer

The ledger follows each note of the unfolded score to the keys that go down. Only two notes that are written at the same
moment on the same key may share one attack. What an ornament turns into is written down in docs/playing-notes.md."""
import random, subprocess, sys, tempfile, unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import build

STACCATO, TRILL, MORDENT, INVERTED, TURN, GRACE, DELAYED = 1, 64, 128, 256, 512, 4096, 32768
ARPEGGIO = 1024
MODES = ('expressive', 'straight', 'previous')


class Score:
    def __init__(self, bpm=120, bars=4, length=4., fifths=0, repeat=False):
        self.rows = [f'b {k*length} {length} {length} 4 {fifths}'+(' start' if repeat and k == 0 else '')+(' end' if repeat and k == bars-1 else '') for k in range(bars)]
        self.rows.append(f't 0 {bpm}')

    def note(self, beat, length, pitch, staff=0, voice=1, grace=0, **more):
        self.rows.append(f'n {beat:.6f} {length:.6f} {pitch} {staff} {voice} {grace} '+' '.join(f'{k}={v}' for k, v in more.items()))
        return self

    def graces(self, beat, pitches, staff=0, voice=1, **more):
        for k, p in enumerate(pitches):
            self.note(beat, .125, p, staff, voice, len(pitches)-k, **more)
        return self

    def run(self, start, step, pitches, **more):
        for k, p in enumerate(pitches):
            self.note(start+k*step, step, p, **more)
        return self

    def text(self):
        return '\n'.join(self.rows)+'\n'


def cadenza(bpm, many=30):
    """Two bars in a row with nothing but small notes after their first chord, and nothing for them to lead to inside the bar."""
    line = [60+(7*k) % 29 for k in range(many)]
    s = Score(bpm, 4, 2.).note(0, .5, 48, 1, 5).note(0, .5, 55, 1, 5)
    s.graces(2, line).graces(4, line[::-1])
    return s.run(4, .5, [72, 74, 76, 77]), line


def crossing(bpm, apart=.5, many=12):
    """A row of small notes for both hands, left and right in turn. The importer gets their places on the page. With apart near 0 they stand above each other."""
    s = Score(bpm, 4, 2.).note(0, 1, 84).note(0, 1, 36, 1, 5)
    for staff, voice in ((1, 5), (0, 1)):                 # a file tells one staff after the other
        for k in range(many):
            s.note(2, .125, (50 if staff else 70)+(5*k) % 13, staff, voice, k+1+(many if staff == 0 else 0), x=100+40*(k+(0 if staff else apart)), bar=0)
    return s.run(2, .5, [72, 74, 76, 77]).run(2, .5, [48, 50, 52, 53], staff=1, voice=5)


def passages():
    """name: score"""
    out = {}
    for bpm in (60, 120, 200):
        for step, name in ((1, 'quarters'), (.5, 'eighths'), (.25, '16ths'), (.125, '32nds')):
            for many in (1, 2, 3):
                s = Score(bpm)
                line = [72, 74, 76, 77, 76, 74, 72, 71]
                s.run(0, step, line)
                s.graces(4*step, [79, 77, 79][-many:])
                out[f'{many} grace before {name} at {bpm}'] = s
            out[f'grace on the key before it, {name} at {bpm}'] = Score(bpm).run(0, step, [72, 74, 76, 77]).graces(2*step, [74])
            out[f'grace on its own main note, {name} at {bpm}'] = Score(bpm).run(0, step, [72, 74, 76, 77]).graces(2*step, [76])
            out[f'grace between equal notes, {name} at {bpm}'] = Score(bpm).run(0, step, [72]*6).graces(2*step, [72]).graces(4*step, [72, 72])
            for sign, mark in (('trill', TRILL), ('mordent', MORDENT), ('inverted mordent', INVERTED), ('turn', TURN), ('late turn', TURN | DELAYED)):
                s = Score(bpm).run(0, step, [72, 74])
                s.note(2*step, step, 76, marks=mark).note(3*step, step, 77)
                out[f'{sign} on {name} at {bpm}'] = s
                if mark != TURN | DELAYED:
                    out[f'{sign} with a dot on {name} at {bpm}'] = Score(bpm).run(0, step, [72, 74]).note(2*step, step, 76, marks=mark | STACCATO).note(3*step, step, 77)
        for step, name in ((.25, '16ths'), (.125, '32nds'), (.0625, '64ths'), (.03125, '128ths')):
            many = int(2/step)
            out[f'one key in {name} at {bpm}'] = Score(bpm).run(0, step, [64]*many)
            out[f'two keys in {name} at {bpm}'] = Score(bpm).run(0, step, [64, 65]*(many//2))
            out[f'scale in {name} at {bpm}'] = Score(bpm).run(0, step, [60+k % 12 for k in range(many)])
            out[f'tremolo signs, {name} at {bpm}'] = Score(bpm).note(0, 1, 60, trem={.25: 2, .125: 3, .0625: 4, .03125: 5}[step]).note(1, 1, 62)
        out[f'triplets and nonuplets at {bpm}'] = Score(bpm).run(0, 1/3, [67]*3).run(1, 1/9, [67, 69]*4+[67]).run(2, 1/6, [67]*6)
        s = Score(bpm).run(0, .5, [72, 74, 76, 77], voice=1).run(0, .25, [64, 65]*4, voice=2)
        out[f'graces in both voices of a hand at {bpm}'] = s.graces(1, [77], voice=1).graces(1, [62, 64], voice=2)
        s = Score(bpm).run(0, .5, [72, 74, 76, 77]).run(0, .5, [48, 52, 55, 52], staff=1, voice=5)
        out[f'graces in both hands at {bpm}'] = s.graces(1, [77]).graces(1, [45, 48, 52], staff=1, voice=5)
        out[f'graces read in one list at {bpm}'] = Score(bpm).run(0, .5, [72, 74, 76, 77]).run(0, .5, [48, 52, 55, 52], staff=1, voice=5)\
            .note(1, .125, 77, 0, 1, 4).note(1, .125, 45, 1, 5, 3).note(1, .125, 48, 1, 5, 2).note(1, .125, 52, 1, 5, 1)
        out[f'grace at the very start at {bpm}'] = Score(bpm).run(0, .5, [72, 74]).graces(0, [71, 72, 74])
        out[f'grace chord at {bpm}'] = Score(bpm).run(0, .5, [72, 74, 76]).note(.5, .125, 65, grace=1).note(.5, .125, 69, grace=1)
        out[f'trill with its ending at {bpm}'] = Score(bpm).note(0, 2, 71, marks=TRILL).graces(2, [69, 71]).note(2, 1, 72)
        out[f'grace before a rolled chord at {bpm}'] = Score(bpm).note(0, 1, 72).graces(1, [74]).note(1, 1, 60, marks=ARPEGGIO).note(1, 1, 64, marks=ARPEGGIO).note(1, 1, 72, marks=ARPEGGIO)
        out[f'unisons at {bpm}'] = Score(bpm).run(0, .5, [64, 65, 67, 65]).run(0, 1, [64, 67], voice=2)
        out[f'held key struck by the other voice at {bpm}'] = Score(bpm).note(0, 2, 64, voice=2).run(.125, .125, [64, 65, 64, 65, 64, 67])
        out[f'repeat with graces at {bpm}'] = Score(bpm, 2, repeat=True).run(0, .5, [72, 74, 76, 77]*4).graces(0, [71]).graces(2, [77, 79]).graces(8, [79, 77])
        out[f'grace timing from the file at {bpm}'] = Score(bpm).run(0, 1, [72, 74, 76, 77]).graces(1, [76], after=.5).graces(2, [74, 77], before=.5).graces(3, [79], make=.5)
        out[f'plain and crossed appoggiatura at {bpm}'] = Score(bpm).run(0, 1, [72, 74, 76, 77]).graces(1, [76], slash=0, value=.5).graces(2, [77], slash=1, value=.5)
    for ms in (1, 2, 3, 3.9, 4.1, 6, 10, 15, 20, 27.9, 28.1, 30, 40, 60):
        d = ms/500
        out[f'one key twice, {ms} ms apart'] = Score(120).note(0, d, 64).note(d, 1, 64)
        out[f'one key from two voices, {ms} ms apart'] = Score(120).note(0, 1, 64, voice=2).note(d, 1, 64)
    for bpm in (60, 120, 200):
        out[f'bars full of small notes at {bpm}'] = cadenza(bpm)[0]
        out[f'small notes from hand to hand at {bpm}'] = crossing(bpm)
        out[f'small notes in both hands together at {bpm}'] = crossing(bpm, .02)
    s = Score(100).run(0, .125, [72, 74, 76, 77, 79, 81, 83, 84]*2)
    s.rows += ['t 0.5 180', 't 1.3 60', 'r 0.5 1.5 0.6']
    out['fast notes through changes of tempo'] = s.graces(1, [76]).graces(1.5, [77, 76])
    return out


def least(note, seconds):
    """Attacks that a written note has to have."""
    marks, tremolo = note['marks'], note['tremolo']
    if marks & GRACE:
        return 1
    if marks & (TRILL | MORDENT | INVERTED):
        return 3
    if marks & TURN:
        return 5 if marks & DELAYED else 4
    return 1


def perform(exe, score, mode, folder, name, *options):
    folder = Path(folder)
    source = folder/f'{name}.score'; source.write_text(score.text())
    files = {k: folder/f'{name}.{mode}.{k}' for k in ('events', 'notes', 'same', 'clock')}
    r = subprocess.run([str(exe), 'play', str(source), '-', str(files['events']), f"-notes={files['notes']}", f"-same={files['same']}", f"-clock={files['clock']}",
                        *([] if mode == 'expressive' else [f'-mode={mode}']), *options], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f'{name}: {r.returncode} {r.stderr}')
    keys = ('id', 'beat', 'length', 'pitch', 'part', 'staff', 'voice', 'marks', 'order', 'tremolo', 'written', 'visit')
    notes = [dict(zip(keys, [int(float(v)) if k not in ('beat', 'length') else float(v) for k, v in zip(keys, row.split())])) for row in files['notes'].read_text().splitlines()]
    events = [(float(t), int(s), int(a), int(b), int(n)) for t, s, a, b, n in (row.split() for row in files['events'].read_text().splitlines())]
    same = [row.split() for row in files['same'].read_text().splitlines()] if files['same'].exists() else []
    clock = [tuple(map(float, row.split())) for row in files['clock'].read_text().splitlines()]
    return dict(notes=notes, events=events, same=[(int(a), int(b)) for a, b in same if a != 'plain'], plain=[int(b) for a, b in same if a == 'plain'], clock=clock)


def ledger(take):
    """What happened to every note, and everything that is wrong."""
    notes, faults = take['notes'], []
    struck, down = {}, {}
    for t, status, a, b, n in take['events']:
        kind, key = status & 0xf0, (status & 15, a)
        if kind == 0x90 and b:
            if key in down:
                faults.append(f'key {a} struck at {t:.3f} while down since {down[key][0]:.3f}')
            down[key] = (t, n); struck.setdefault(n, []).append([t, None, a, b])
        elif kind == 0x80 or kind == 0x90:
            if key not in down:
                faults.append(f'key {a} let go at {t:.3f} without being down')
                continue
            on, owner = down.pop(key)
            struck[owner][-1][1] = t
            if t-on < .004:
                faults.append(f'key {a} down for {1000*(t-on):.1f} ms only')
    faults += [f'key {k[1]} never comes up' for k in down]
    # Two notes at one moment on one key are one attack. Worked out here from the page, not taken from the performer.
    first, twins = {}, {}
    for n in notes:
        if not n['marks'] & GRACE:
            at = first.setdefault((n['part'], n['pitch'], round(n['beat']*960)), n['id'])
            if at != n['id']:
                twins[n['id']] = at
    lost = []
    for n in notes:
        if len(struck.get(n['id'], [])) < least(n, 0) and n['id'] not in take['plain']:
            if n['id'] in twins and (struck.get(twins[n['id']]) or any(twins.get(a) == twins[n['id']] and struck.get(a) for a in twins)):
                continue
            if any(t == n['id'] for t in twins.values()) and any(struck.get(a) for a, t in twins.items() if t == n['id']):
                continue
            lost.append((n['id'], n['beat'], n['pitch'], 'grace' if n['marks'] & GRACE else 'ornament' if least(n, 0) > 1 else 'note', len(struck.get(n['id'], []))))
    extra = [k for k in struck if not 0 <= k < len(notes)]
    extra += [n['id'] for n in notes if not n['marks'] & (TRILL | MORDENT | INVERTED | TURN) and not n['tremolo'] and len(struck.get(n['id'], [])) > 1]
    # Small notes come one after the other and before their main note.
    groups = {}
    for n in notes:
        if n['marks'] & GRACE and n['id'] in struck:
            groups.setdefault((n['part'], n['staff'], n['voice'], n['beat'], n['visit']), []).append(n)
    for (part, staff, voice, beat, _), group in groups.items():
        on = {}
        for n in group:
            on.setdefault(n['order'], []).append(struck[n['id']][0][0])
        row = [min(on[k]) for k in sorted(on, reverse=True)]
        main = [struck[n['id']][0][0] for n in notes if n['part'] == part and n['staff'] == staff and n['voice'] == voice and abs(n['beat']-beat) < 1e-4 and not n['marks'] & GRACE and n['id'] in struck]
        if main:
            row.append(min(main))
        if any(b-a < .004 for a, b in zip(row, row[1:])):
            faults.append(f'grace notes at beat {beat:g} are out of order or together: '+' '.join(f'{1000*(x-row[0]):.0f}' for x in row)+' ms')
    return dict(lost=lost, extra=extra, faults=faults, struck=struck, twins=twins)


def program():
    if build.build():
        raise RuntimeError('The performer did not compile')
    return build.EXE


def table(exe):
    total = {}
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(4) as pool:
        every = list(passages().items())
        for mode in MODES:
            takes = list(pool.map(lambda q: ledger(perform(exe, q[1][1], mode, tmp, str(q[0]))), enumerate(every)))
            kinds = {'grace': 0, 'ornament': 0, 'note': 0}
            for (name, _), L in zip(every, takes):
                for row in L['lost']:
                    kinds[row[3]] += 1
                if (L['lost'] or L['faults'] or L['extra']) and '-long' in sys.argv:
                    print(f"{mode:10} {name:52} lost {len(L['lost'])} {L['lost'][:3]} extra {len(L['extra'])} faults {L['faults'][:2]}")
            bad = sum(bool(L['lost'] or L['faults'] or L['extra']) for L in takes)
            total[mode] = bad
            print(f"{mode:10} {bad} of {len(takes)} passages wrong. Missing: {kinds['grace']} grace notes, {kinds['note']} plain notes, {kinds['ornament']} ornaments played plain. Other faults: {sum(len(L['faults']) for L in takes)}")
    return total


def busy(seed):
    """Two hands full of fast notes, small notes, signs and keys that both voices want."""
    r = random.Random(seed)
    bpm = r.choice((50, 92, 132, 168, 208))
    s = Score(bpm, 8)
    for staff, voices, low, high in ((0, (1, 2), 60, 84), (1, (5,), 36, 62)):
        for voice in voices:
            beat, last = 0., 1.
            while beat < 31.99:
                step = min(r.choice((.0625, .125, .25, .25, 1/3, 1/6, .5, 1, 2)), 32-beat)
                pitch = r.randint(low, high)
                marks = r.choice((0, 0, 0, 0, 0, 0, STACCATO, TRILL, MORDENT, INVERTED, TURN, TURN | DELAYED, 4, 8, MORDENT | STACCATO))
                s.note(beat, step, pitch, staff, voice, marks=marks, slur=r.choice((-1, int(beat//4)*10+voice)), trem=0 if marks or r.random() > .05 else r.randint(1, 5))
                fit = int((step+last)*60/bpm/.04)                     # as many small notes as ten fingers could bring in there
                last = step
                if r.random() < .15 and fit:
                    s.graces(beat, [pitch+r.randint(-3, 3) for _ in range(min(fit, r.randint(1, 4)))], staff, voice, slash=r.choice((-1, 0, 1)), value=r.choice((.25, .5)),
                             **r.choice(({}, {}, {}, {'after': .3}, {'before': .4}, {'make': .25})))
                beat += step
    s.rows += [f't {r.randint(1, 15)} {r.choice((40, 90, bpm))}', f'p {r.randint(0, 9)} 1', f'p {r.randint(10, 20)} 0']
    return s


class Strokes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.exe = program()
        cls.folder = tempfile.TemporaryDirectory()
        cls.pool = ThreadPoolExecutor(4)

    @classmethod
    def tearDownClass(cls):
        cls.pool.shutdown(); cls.folder.cleanup()

    def every(self, scores, mode, *options):
        """(name, score, take) of each, played side by side."""
        rows = list(scores.items())
        takes = self.pool.map(lambda q: perform(self.exe, q[1][1], mode, self.folder.name, f'{abs(hash((mode, options, q[0])))}', *options), enumerate(rows))
        return [(name, score, take) for (name, score), take in zip(rows, takes)]

    def sound(self, name, take, mode):
        L = ledger(take)
        self.assertFalse(L['lost'], f'{mode}: {name}: not struck (note, beat, key, kind, strikes)')
        self.assertFalse(L['extra'], f'{mode}: {name}: struck without being written')
        self.assertFalse(L['faults'], f'{mode}: {name}')
        # The performer's own list of shared attacks says the same as the page. Its silent notes are silent, and the others sound.
        self.assertLessEqual(set(a for a, _ in take['same']), set(L['twins']) | set(L['twins'].values()), f'{mode}: {name}: shares an attack that the page does not')
        for silent, other in take['same']:
            self.assertIn(other, L['struck'], f'{mode}: {name}')
        return L

    def test_every_passage(self):
        for mode in MODES:
            for name, _, take in self.every(passages(), mode):
                with self.subTest(mode=mode, passage=name):
                    self.sound(name, take, mode)

    def test_zero_metrical_duration_graces_from_musicxml(self):
        # The real MusicXML parser assigns Length=0 to <grace>, unlike the
        # original positive-duration synthetic fixtures. Keep both attacks.
        s = Score(180).note(0, .5, 47, 1, 5)
        s.note(.5, 0., 71, grace=2, slash=1, value=.125)
        s.note(.5, 0., 73, grace=1, slash=0, value=.25)
        s.run(.5, .125, [74, 76, 74, 77, 74, 76, 74, 77])
        for name, _, take in self.every({'zero metrical duration grace': s}, 'expressive'):
            self.sound(name, take, 'expressive')
            self.assertEqual(sum(bool(n['marks'] & GRACE) for n in take['notes']), 2)

    def test_busy_music(self):
        for mode in MODES:
            for name, _, take in self.every({f'busy {k}': busy(k) for k in range(24)}, mode):
                with self.subTest(mode=mode, passage=name):
                    self.sound(name, take, mode)

    def test_every_preset(self):
        source = (build.ROOT/'Source/Vision/Performance/InterpretationStyles.cpp').read_text(encoding='utf8')
        presets = [l.split('"')[1] for l in source.splitlines() if l.startswith('\t\t{"')]
        self.assertGreater(len(presets), 10)
        every = passages()
        some = {k: v for k, v in every.items() if 'grace' in k or 'one key' in k or 'dot' in k}
        some.update({f'busy {k}': busy(k) for k in range(4)})
        for preset in presets:
            for name, _, take in self.every(some, 'expressive', f'-preset={preset}'):
                with self.subTest(preset=preset, passage=name):
                    self.sound(name, take, preset)

    def test_controls_at_their_ends(self):
        some = {f'busy {k}': busy(k) for k in range(3)}
        some['graces'] = passages()['2 grace before 16ths at 120']
        for option in ('ornament_speed:50', 'ornament_speed:200', 'grace_time:100', 'grace_time:50', 'repeat_gap:10', 'repeat_gap:180', 'legato:200', 'note_length:50', 'release:120', 'rolling:100', 'chord_spread:90', 'melody_lead:80',
                       'melody_lead:-40', 'hands:300', 'micro:250', 'precision:0', 'strength:200', 'rubato:250', 'appoggiatura:0'):
            for name, _, take in self.every(some, 'expressive', f'-set={option}'):
                with self.subTest(option=option, passage=name):
                    self.sound(name, take, option)

    def test_samples(self):
        """At every speed of playback and sample rate each stroke still has its own start, an end after it, and lets go before the key is struck again."""
        for mode in MODES:
            for name, _, take in self.every({f'busy {k}': busy(k) for k in range(6)}, mode):
                for rate in (44100, 48000, 96000):
                    for speed in (.25, 1, 1.5, 2):
                        down = {}
                        for t, status, key, velocity, _ in take['events']:
                            at, where = round(t/speed*rate), (status & 15, key)
                            if status & 0xf0 == 0x90:
                                self.assertNotIn(where, down, f'{mode} {name} {rate} {speed}')
                                down[where] = at
                            elif status & 0xf0 == 0x80:
                                self.assertGreater(at, down.pop(where))
                        self.assertFalse(down)

    def test_file_timing(self):
        """What a MusicXML file says about the time of its small notes is what is played."""
        score = Score(60).run(0, 1, [72, 74, 76, 77]).graces(1, [76], after=.5).graces(2, [73, 77], before=.25).graces(3, [79], make=.5)
        take = perform(self.exe, score, 'straight', self.folder.name, 'file')
        on = {n: t for t, s, _, _, n in take['events'] if s & 0xf0 == 0x90}
        place = {(n['beat'], n['pitch'], bool(n['marks'] & GRACE)): on[n['id']] for n in take['notes']}
        self.assertAlmostEqual(place[1, 76, True], 1, 4); self.assertAlmostEqual(place[1, 74, False], 1.5, 4)          # half of the main note
        self.assertAlmostEqual(place[2, 73, True], 1.5, 4); self.assertAlmostEqual(place[2, 77, True], 1.75, 4); self.assertAlmostEqual(place[2, 76, False], 2, 4)   # a quarter of the note before, each
        self.assertAlmostEqual(place[3, 79, True], 2.5, 4); self.assertAlmostEqual(place[3, 77, False], 3, 4)
        # Expressive puts in the time that the file asks for, Straight keeps the beats of the page.
        loud = perform(self.exe, score, 'expressive', self.folder.name, 'file', '-preset=precise')
        bare = perform(self.exe, Score(60).run(0, 1, [72, 74, 76, 77]), 'expressive', self.folder.name, 'bare', '-preset=precise')
        self.assertAlmostEqual(loud['clock'][-1][1]-bare['clock'][-1][1], .5, 2)

    def test_appoggiatura(self):
        """Without a stroke and a step away it leans on the beat for its printed value. Crossed or unknown it is short and comes before."""
        def main_after(slash, *options):
            score = Score(60).run(0, 1, [72, 74, 76, 77]).graces(2, [77], slash=slash, value=.5)
            take = perform(self.exe, score, 'expressive', self.folder.name, f'lean{slash}{len(options)}', '-preset=precise', *options)
            on = {n: t for t, s, _, _, n in take['events'] if s & 0xf0 == 0x90}
            beat = dict(take['clock'])[0]+2
            return on[4]-beat, on[2]-beat
        small, main = main_after(0)
        self.assertAlmostEqual(small, 0, 2); self.assertAlmostEqual(main, .5, 2)
        for slash in (-1, 1):
            small, main = main_after(slash)
            self.assertLess(small, -.05); self.assertAlmostEqual(main, 0, 2)
        small, main = main_after(0, '-set=appoggiatura:0')
        self.assertLess(small, -.05); self.assertAlmostEqual(main, 0, 2)

    def onsets(self, score, mode, name):
        take = perform(self.exe, score, mode, self.folder.name, name)
        on = {n: t for t, s, _, _, n in take['events'] if s & 0xf0 == 0x90}
        return take, [on.get(k) for k in range(len(take['notes']))]

    def test_long_rows(self):
        """A bar full of small notes is played inside that bar, one after the other, and the next bar's row waits for it."""
        for mode in MODES:
            for bpm in (60, 120, 160):
                with self.subTest(mode=mode, bpm=bpm):
                    score, line = cadenza(bpm)
                    take, on = self.onsets(score, mode, f'row{bpm}')
                    small = [(n['beat'], -n['order'], on[n['id']]) for n in take['notes'] if n['marks'] & GRACE]
                    times = [t for *_, t in sorted(small)]
                    self.assertTrue(all(b-a > .015 for a, b in zip(times, times[1:])), times)
                    self.assertGreaterEqual(times[0], on[0]-.01)
                    self.assertLess(times[-1], min(on[n['id']] for n in take['notes'] if n['beat'] > 3.9 and not n['marks'] & GRACE))
                    if mode == 'expressive':                # fingers can play it
                        self.assertGreater((times[-1]-times[0])/(len(times)-1), .04)

    def test_rows_flow(self):
        """A few small notes in a long slow bar do not crawl. The note before them is held instead."""
        for mode in MODES:
            with self.subTest(mode=mode):
                score = Score(40, 2).note(0, 1, 48, 1, 5).graces(4, [60+k for k in range(10)]).note(4, 1, 72)
                take, on = self.onsets(score, mode, 'slowrow')
                times = sorted(on[n['id']] for n in take['notes'] if n['marks'] & GRACE)
                self.assertLess((times[-1]-times[0])/9, .2)
                self.assertGreater((times[-1]-times[0])/9, .03)

    def rate(self, score, mode, name, every=1):
        """The fastest eight steps in a row of the upper staff. A chord counts once, so only every second or third note of the score is looked at."""
        take, on = self.onsets(score, mode, name)
        times = sorted({round(on[n['id']], 4) for n in take['notes'] if n['staff'] == 0 and n['id'] % every == 0})
        return take, times, max(8/(b-a) for a, b in zip(times, times[8:]))

    def test_human_speed(self):
        """No hand plays a passage faster than a pianist can. The beats stay where they were, and music that can be played keeps its tempo."""
        scale = [60+(k % 15) for k in range(64)]
        for mode in MODES:
            with self.subTest(mode=mode):
                fast = Score(132, 4).run(0, .0625, scale).run(4, 1, [72, 74, 76, 77])                 # 35 notes a second as written
                take, times, rate = self.rate(fast, mode, 'fast')
                self.assertLess(rate, 24 if mode != 'straight' else 18.5)
                self.assertEqual(len(times), 68)
                octaves = Score(200, 4)
                for k in range(32):
                    octaves.note(k/8, .125, 48+k % 12).note(k/8, .125, 60+k % 12)                      # 27 octaves a second
                self.assertLess(self.rate(octaves, mode, 'octaves', 2)[2], 15 if mode != 'straight' else 11.5)
        # Liszt's thirty-seconds at Allegro lie within what has been recorded, and so do the octaves that follow them.
        for name, score in (('runs', Score(132, 4).run(0, .125, scale)), ('plain', Score(168, 4).run(0, .25, scale))):
            take, _, _ = self.rate(score, 'straight', name)
            start, seconds = take['clock'][0][1], [b-a for (_, a), (_, b) in zip(take['clock'], take['clock'][1:])]
            beats = [(b-a)/max(1e-9, t-s) for (a, s), (b, t) in zip(take['clock'], take['clock'][1:])]
            self.assertLess(max(beats)-min(beats), 1e-3, name)
        # Two hands that take turns are two hands.
        turns = Score(132, 4)
        for k in range(64):
            turns.note(k/16, .0625, 50+k % 30, k % 2, 1+4*(k % 2))
        take, _, _ = self.rate(turns, 'straight', 'turns')
        self.assertLess(max((b-a)/(t-s) for (a, s), (b, t) in zip(take['clock'], take['clock'][1:]))-132/60, 1e-3)

    def test_row_of_two_hands(self):
        """Printed in turn they sound in turn. Printed above each other they sound together."""
        for mode in MODES:
            for apart in (.5, .2, .02):
                with self.subTest(mode=mode, apart=apart):
                    take, on = self.onsets(crossing(120, apart), mode, f'two{int(100*apart)}')
                    left, right = ([on[n['id']] for n in take['notes'] if n['marks'] & GRACE and n['staff'] == s] for s in (1, 0))
                    if apart > .1:
                        times = [t for pair in zip(left, right) for t in pair]
                        self.assertTrue(all(b-a > .01 for a, b in zip(times, times[1:])), times)
                    else:
                        self.assertTrue(all(abs(a-b) < .05 for a, b in zip(left, right)), list(zip(left, right)))

    def test_same_again(self):
        a, b, c = (perform(self.exe, busy(1), 'expressive', self.folder.name, f'again{k}', f'-seed={s}') for k, s in enumerate((5, 5, 6)))
        self.assertEqual(a['events'], b['events'])
        self.assertNotEqual(a['events'], c['events'])


if __name__ == '__main__':
    if '-table' in sys.argv:
        named = [a for a in sys.argv[1:] if not a.startswith('-')]
        table(Path(named[0]) if named else program())
    else:
        unittest.main()
