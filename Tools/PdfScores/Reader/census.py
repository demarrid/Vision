"""What kind of mistake each wrong bar holds, over the 112 reference scores.

  python census.py read FOLDER                  read the scores and keep every reading in FOLDER
  python census.py report FOLDER                ranked table of mistakes and the metrics. Writes FOLDER/census.json
  python census.py report FOLDER --set held     the same on one part of the corpus: all, learn or held
  python census.py compare OLD NEW              bars won and lost, metrics and mistakes of two readings
  python census.py show FOLDER NAME BAR         everything known about one bar

read takes --reader, --data, --workers and --only NAME,NAME like exact_bars.py. Bars are aligned by bench.py, so the
exact bars here are those of exact_bars.py. A reference note and a read one are paired in this order: same pitch and
time, same pitch at another time, same time at another height. What is left over is missing or extra.

A mistake is put down to the first thing that went wrong, as far as the page can tell:

  not a head          missing, and the detector has nothing there at any confidence
  faint head          missing, but the detector or the reserve has a weak head at the place the note should stand
  lost head           missing, though the detector is sure of a head there
  false head          extra, no note of the reference is near
  false chord         a head too many on a chord whose other notes are right
  tie invented        a struck note was read as held over
  tie missed          a held note was read as struck again
  grace               full-size in one, small in the other
  clef or staff       several heads of a staff off by the same number of steps
  ledger, height      one head off by a step or two, outside or inside the staff
  octave              right name, wrong octave
  accidental          right step, wrong alteration
  meter               the bar has another length than the reference's
  beam or flag, dot, tuplet     right note, late or early after a value that was read wrong
  rest or voice       right notes with the right values, put at the wrong time
  bar lines           bars joined, split or not read at all
  silent bar          no mistake: the reference strikes nothing in this bar, and bars are aligned by their notes, so it
                      cannot be counted as exact however it is read
  small print         no mistake either, as far as can be told: the reference marks only the first note of its small
                      chords as a cue. bench.py leaves cues out, and with them the time of the chord's other notes

A bar with one kind only is the gain to expect from curing that kind. Differences from a reference are not always the
reader's fault: references follow other editions, and see CENSUS.md for those looked up on the page."""
import argparse
import json
import sys
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor
from fractions import Fraction
from pathlib import Path
import exact_bars
from functools import partial

KINDS = ('not a head', 'faint head', 'lost head', 'false head', 'false chord', 'tie invented', 'tie missed', 'grace', 'clef or staff',
         'ledger', 'height', 'octave', 'accidental', 'meter', 'beam or flag', 'dot', 'tuplet', 'rest or voice', 'bar lines', 'silent bar', 'small print')
LETTER = dict(C=0, D=1, E=2, F=3, G=4, A=5, B=6)
WRITTEN = dict(breve=8, whole=4, half=2, quarter=1, eighth=Fraction(1, 2), **{'16th': Fraction(1, 4), '32nd': Fraction(1, 8), '64th': Fraction(1, 16),
               '128th': Fraction(1, 32)})
NEAR = 1/8
HELD = 3                                              # every third composition is kept out of all tuning
HISTORICAL = {'op25no5','op13no8','s141no6','s144no3','s541no3'}
LATER = {'s139_1', 's139_9', 's139_11', 'op13no8', 's144no3'}      # local works never used to choose a rule here


def held_out(names, combined=True):
    """Round-two split is the union of both historical holdouts; not fully blind."""
    songs = sorted(n for n in names if n.startswith('ol:'))
    return set(songs[::HELD]) | (LATER | (HISTORICAL if combined else set())) & set(names)


# ---------------------------------------------------------------- the reference, with its spelling

def spelled(path, corrected_cues=False):
    """Per measure of a MusicXML file: its notes with step, staff, written value and ties, held continuations included.
    Follows bench.read_xml step by step so both agree on every onset."""
    if Path(path).suffix.lower() in ('.mid', '.midi', '.mxl'):
        return None
    import bench
    out = []
    for part in ET.parse(path).getroot().findall('part'):
        div = 1.
        for mi, m in enumerate(part.findall('measure')):
            while len(out) <= mi:
                out.append([])
            t = on = 0.
            cue = False
            mixed = bench.mixed_cues(m) if corrected_cues else set()
            for c in m:
                if c.tag == 'attributes':
                    div = float(c.findtext('divisions') or div)
                elif c.tag == 'backup':
                    t = max(0., t-float(c.findtext('duration'))/div)
                elif c.tag == 'forward':
                    t += float(c.findtext('duration'))/div
                elif c.tag == 'note':
                    small = c.find('grace') is not None or (c.find('cue') is not None and c not in mixed)
                    d = float(c.findtext('duration') or 0)/div
                    if c.find('chord') is None and c.find('grace') is None:
                        on = t
                        t += d
                        cue = c.find('cue') is not None and c not in mixed
                    p = c.find('pitch')
                    tm = c.find('time-modification')
                    ratio = Fraction(int(tm.findtext('normal-notes')), int(tm.findtext('actual-notes'))) if tm is not None else Fraction(1)
                    dots = len(c.findall('dot'))
                    value = WRITTEN.get((c.findtext('type') or '').strip())
                    ties = {x.get('type') for x in c.findall('tie')+c.findall('notations/tied')}
                    row = dict(on=on if c.find('grace') is None else t, dur=d, staff=int(c.findtext('staff') or 1)-1, voice=c.findtext('voice') or '1',
                               value=value and float(value*(2-Fraction(1, 2**dots))), dots=dots, ratio=float(ratio), small=small,
                               stop='stop' in ties, start='start' in ties, rest=p is None, sign=c.findtext('accidental'),
                               lost=not corrected_cues and cue and not small)
                    if p is not None:
                        alter = round(float(p.findtext('alter') or 0))
                        step = 7*int(p.findtext('octave'))+LETTER[p.findtext('step').strip()]
                        row.update(step=step, alter=alter, midi=12*(step//7+1)+[0, 2, 4, 5, 7, 9, 11][step % 7]+alter)
                    out[mi].append(row)
    return out


# ---------------------------------------------------------------- reading

def prepared(reader, data, folder, copies, options=None, alternate_evidence=None, geometry=None):
    global FOLDER, OPTIONS
    FOLDER = folder
    OPTIONS = options or {}
    exact_bars.prepare(reader, data, copies, geometry=geometry)
    if alternate_evidence:
        exact_bars.R.CACHE = exact_bars.R.evidence.CACHE = Path(alternate_evidence)


def read_one(name):
    """Keep one reading whole: bars, lengths, pages, events and ties share their objects in one file."""
    R = exact_bars.R
    pngs = R.sources(name)
    if not pngs or not all(R.cached(p).exists() for p in pngs):
        return name, False
    bars, L, info = R.read(pngs, cost=OPTIONS, piano=name.startswith('ol:'))
    for p in info['pages']:
        p.dets = [d for d in p.dets if d['conf'] >= .03]
    R.evidence.save(FOLDER/(name.replace(':', '_')+'.pkl'), dict(name=name, pngs=[str(p) for p in pngs], bars=bars, L=list(L), info=info))
    return name, True


def read_all(args):
    if args.evidence and not args.geometry:
        raise ValueError("Fresh evidence requires isolated geometry")
    options = {key: True for key in args.experiment}
    options.update({key:False for key in args.disable_experiment})
    setup = args.reader.resolve(), exact_bars.data_root(args.data), args.folder.resolve(), not args.no_copies, options, args.evidence, args.geometry
    args.folder.mkdir(parents=True, exist_ok=True)
    prepared(*setup)
    names = args.only.split(',') if args.only else exact_bars.names()
    with ProcessPoolExecutor(args.workers, initializer=prepared, initargs=setup) as pool:
        for k, (name, ok) in enumerate(pool.map(read_one, sorted(names, key=lambda n: n.startswith('ol:'))), 1):
            print(k, name, '' if ok else 'has no stored pages', flush=True)
    (args.folder/'run.json').write_text(json.dumps(dict(reader=str(setup[0]), data=str(setup[1]), experiments=options,evidence=str(args.evidence) if args.evidence else None,geometry=str(args.geometry) if args.geometry else None)))


# ---------------------------------------------------------------- one bar against its reference

def heads_of(events, tied, Q):
    """Every sounding head of a bar with what was decided about it."""
    out = []
    for e in events:
        for h in e.heads:
            best = max(e.values, key=e.values.get)/Q if e.values else None
            a, b = (1, 1)
            if ':' in e.ratio:
                b, a = map(int, e.ratio.split(':'))
            elif e.ratio in RATIO:
                a, b = RATIO[e.ratio]
            out.append(dict(on=e.on/Q, dur=e.duration/Q, midi=h.midi, step=h.step+7*h.shift, alter=h.alter, staff=e.staff, pos=h.pos, clef=h.clef,
                            shift=h.shift, conf=h.conf, x=h.x, y=h.y, stop=id(h) in tied, value=e.duration/Q*b/a, seen=best, ratio=a/b, stem=e.stem,
                            group=e.group, voice=e.voice))
    return out


RATIO = {'none': (1, 1), '3/2': (2, 3), '2/3': (3, 2), '5/4': (4, 5), '6/4': (2, 3), '4/3': (3, 4), '7/4': (4, 7), '9/4': (4, 9), '9/8': (8, 9)}


def close(a, b):
    return a is not None and b is not None and abs(a-b) < 1e-3


def grouped(pairs, key):
    out = defaultdict(list)
    for p in pairs:
        out[key(p)].append(p)
    return out


def shifted(rows):
    """Steps by which most heads of a staff are off together, if they are."""
    out = {}
    for staff, g in grouped(rows, lambda p: p[1]['staff']).items():
        off = Counter(p[0]['step']-p[1]['step'] for p in g)
        d, n = off.most_common(1)[0]
        if d and n >= 3 and n > .6*len(g):
            out[staff] = d
    return out


def judge(ref, heads, small, opt, L, RL, look):
    """[(kind, note)] for one aligned group of bars. ref and heads are dicts as spelled() and heads_of() give them.

    small: the read grace notes. opt: reference graces. look(staff, step, on) tells what the detector has at a place."""
    R = [r for r in ref if not r['rest'] and not r['small'] and not r['stop']]
    held = [r for r in ref if not r['rest'] and not r['small'] and r['stop']]
    H = [h for h in heads if not h['stop']]
    stopped = [h for h in heads if h['stop']]
    out, both = [], []
    def take(rows, others, test, cost):
        found = sorted(((cost(r, h), i, j) for i, r in enumerate(rows) for j, h in enumerate(others) if test(r, h)), key=lambda t: t[0])
        a, b, kept = set(), set(), []
        for _, i, j in found:
            if i not in a and j not in b:
                a.add(i), b.add(j), kept.append((rows[i], others[j]))
        return kept, [r for i, r in enumerate(rows) if i not in a], [h for j, h in enumerate(others) if j not in b]
    gap = lambda r, h: abs(r['on']-h['on'])
    good, R, H = take(R, H, lambda r, h: r['midi'] == h['midi'] and gap(r, h) <= 1/32+1e-9, gap)
    # a grace note of the reference may be read as a played one
    for p in opt:
        h = next((h for h in H if h['midi'] == p), None)
        if h:
            H.remove(h)
    moved, R, H = take(R, H, lambda r, h: r['midi'] == h['midi'], gap)
    known = R and 'step' in R[0] or good and 'step' in good[0][0]
    if known:
        other, R, H = take(R, H, lambda r, h: r['step'] == h['step'], gap)
        for r, h in other:
            out.append(('accidental', r, h))
        both += other
        # Heads of one staff that are off together by more than an accident can be: a clef, or the other staff.
        wrong, R1, H1 = take(R, H, lambda r, h: gap(r, h) <= NEAR and abs(r['step']-h['step']) <= 14, lambda r, h: abs(r['step']-h['step'])+.01*(r['staff'] != h['staff']))
        near = [(r, h) for r, h in good+moved if h['staff'] in {w[1]['staff'] for w in wrong}]
        off = shifted(wrong+near)
        keep = []
        for r, h in wrong:
            d = r['step']-h['step']
            if d % 7 == 0:
                kind = 'octave'
            elif off.get(h['staff']) == d:
                kind = 'clef or staff'
            elif abs(d) <= 2:
                kind = 'ledger' if abs(h['pos']) >= 6 or abs(h['pos']+d) >= 6 else 'height'
            else:
                R1.append(r), H1.append(h)
                continue
            out.append((kind, r, h))
            keep.append((r, h))
        both += keep
        R, H = R1, H1
    else:                                                       # a MIDI file has no spelling
        wrong, R, H = take(R, H, lambda r, h: gap(r, h) <= NEAR and abs(r['midi']-h['midi']) in (1, 2, 3, 4, 12), lambda r, h: abs(r['midi']-h['midi']))
        for r, h in wrong:
            d = abs(r['midi']-h['midi'])
            out.append(('octave' if d == 12 else 'accidental' if d == 1 else 'ledger' if abs(h['pos']) >= 6 else 'height', r, h))
        both += wrong
    right = {round(r['on']*16) for r, _ in good+moved}
    for r in R:
        s = next((h for h in stopped if h['midi'] == r['midi'] and gap(r, h) <= .26), None) or next((h for h in stopped if h['midi'] == r['midi']), None)
        g = next((g for g in small if g == r['midi']), None)
        if s:
            kind = 'tie invented'
        elif g is not None:
            small.remove(g)
            kind = 'grace'
        else:
            seen = look(r) if 'step' in r else None
            kind = 'not a head' if seen is None or seen < .03 else 'faint head' if seen < .3 else 'lost head'
        out.append((kind, r, s))
    for h in H:
        t = next((r for r in held if r['midi'] == h['midi'] and gap(r, h) <= .26), None) or next((r for r in held if r['midi'] == h['midi']), None)
        kind = 'tie missed' if t else 'false chord' if round(h['on']*16) in right else 'false head'
        out.append((kind, t, h))
    if moved:
        kind = clockwork(ref, good, moved, both, out, L, RL)
        out += [(kind, r, h) for r, h in moved]
    return out


def clockwork(ref, good, moved, both, out, L, RL):
    """Why right notes start at the wrong time: the first written value that differs, in the order of the bar."""
    if abs(L-RL) > .01:
        return 'meter'
    rows = sorted(good+moved+both, key=lambda p: (p[0]['on'], p[0].get('staff', 0)))
    first = min(r['on'] for r, _ in moved)
    for r, h in rows:
        if r['on'] > first+1e-6 or r.get('value') is None or not h['value']:
            continue
        if not close(r['value'], h['value']):
            a, b = r['value']/(2-2**-r['dots']), h['value']
            return 'dot' if any(close(a*(2-2**-k), b) for k in range(3)) else 'beam or flag'
        if not close(r['ratio'], h['ratio']):
            return 'tuplet'
    upset = sorted(((r or h)['on'], k) for k, r, h in out if k.endswith(('head', 'chord')))
    if upset:                                                   # the values are right, so a note too many or too few moved the rest
        return upset[0][1]
    for r, h in rows:
        if r.get('value') is not None and h['value'] and not close(r['ratio'], h['ratio']):
            return 'tuplet'
    return 'rest or voice'


def looker(page, system, bar, heads, ref):
    """look(r): the best confidence of any head the detector has where the reference note should stand on the page.

    Its height follows from the clef in force there, its place across from the notes that were read at the same time."""
    from pitch import CLEF
    sy = page.systems[system]
    left, right = sy.bars[bar], sy.bars[bar+1]
    mine = [d for d in page.dets if d['cls'].startswith('note_') and left-20 < (d['xyxy'][0]+d['xyxy'][2])/2 < right+20]
    spots = sorted((h['on'], h['x']) for h in heads)

    def look(r):
        row = min(r['staff'], len(sy.staves)-1)
        st = sy.staves[row]
        same = [h for h in heads if h['staff'] == row]
        at = [x for on, x in spots if abs(on-r['on']) < .05]
        before, after = [x for on, x in spots if on < r['on']], [x for on, x in spots if on > r['on']]
        lo, hi = (min(at)-1.6*st.space, max(at)+1.6*st.space) if at else (max(before, default=left), min(after, default=right))
        best = None
        for s in {(h['clef'], h['shift']) for h in same} or {('G2' if row == 0 else 'F4', 0)}:
            pos = r['step']-7*s[1]-CLEF[s[0]]
            for d in mine:
                x, y = (d['xyxy'][0]+d['xyxy'][2])/2, (d['xyxy'][1]+d['xyxy'][3])/2
                if lo <= x <= hi and abs(st.pos(x, y)-pos) < .8 and not any(abs(h['x']-x) < .4*st.space and abs(h['y']-y) < .3*st.space for h in heads):
                    best = max(best or 0, d['conf'])
        return best
    return look


# ---------------------------------------------------------------- a whole score

def groups_of(reading, corrected=False, reference_paths=None, voice_ties=False):
    """[(label, reference bars and lengths, read bars and lengths, first read bar, spelled bars)]: what bench compares in one go."""
    R, X, B = exact_bars.R, exact_bars.X, exact_bars.B
    name, bars, L, info = reading['name'], reading['bars'], reading['L'], reading['info']
    override = lambda p: Path((reference_paths or {}).get(str(Path(p).resolve()), p))
    if reference_paths is not None and not corrected:
        raise ValueError('Adjudicated references require corrected semantics')
    if not name.startswith('ol:'):
        rows, known = [], True
        for f in X.refs[name]:
            s = spelled(override(X.WORK/'refs'/f), corrected)
            known = known and s is not None
            rows += s or []
        ref = B.load([override(X.WORK/'refs'/f) for f in X.refs[name]], corrected_cues=True, voice_ties=voice_ties) if corrected else X.reference(name)
        return [('', ref, (bars, L), 0, rows if known else None)]
    out, n = [], 0
    songs = R.songs_of(name[3:])
    truth = [B.read_xml(override(R.OLIMPIC/(s+'.musicxml')), corrected_cues=True, voice_ties=voice_ties) for s in songs] if corrected else R.song_truth(name[3:])
    for line, (page, song, (r, rl)) in enumerate(zip(info['pages'], songs, truth)):
        m = sum(len(sy.bars)-1 for sy in page.systems)
        out.append((f'{line}.', (R.clean(r), rl), (bars[n:n+m], L[n:n+m]), n, spelled(override(R.OLIMPIC/(song+'.musicxml')), corrected)))
        n += m
    return out


def examine(path, version="legacy", reference_paths=None, voice_ties=False):
    """Everything about one score: its counts, and every wrong bar with its mistakes."""
    from clock import Q
    R, B = exact_bars.R, exact_bars.B
    reading = R.evidence.load(path)
    name, info = reading['name'], reading['info']
    where = [(p, i, j) for p in info['pages'] for i, sy in enumerate(p.systems) for j in range(len(sy.bars)-1)]
    number = {id(p): k for k, p in enumerate(info['pages'])}
    tied = {id(z.head) for _, z, _ in info['ties']}
    total, rows = Counter(), []
    corrected = version in ('round2', 'adjudicated-v1')
    if corrected:
        import yardstick
        alternatives = yardstick.expanded_bars(reading)
    for label, ref, hyp, first, spelling in groups_of(reading, corrected, reference_paths, voice_ties):
        C, why, per = yardstick.compare(ref, hyp, alternatives[first:first+len(hyp[0])], name == 'op25no5') if corrected else B.compare(ref, hyp, name == 'op25no5')
        total.update(C)
        seen = set()
        for i, a, j, b, notes, read, any_, tight in per:
            seen |= set(range(i, i+a))
            rs, hs, small, opt, t = [], [], [], [], 0.
            for k in range(i, i+a):
                if spelling is None:
                    rs += [dict(on=x.on+t, dur=x.dur, midi=x.pitch, staff=0, stop=False, small=False, rest=False, value=None, dots=0, ratio=1.) for x in ref[0][k]]
                elif k < len(spelling):
                    rs += [{**r, 'on': r['on']+t} for r in spelling[k]]
                opt += list(ref[0][k].small)
                t += ref[1][k]
            once = {}
            for r in rs:                                        # simultaneous unisons count once, as in bench.load
                key = (round(r['on']*48), r.get('midi'), r['small'], r['rest'] and r['staff'])
                if key not in once or once[key]['stop'] and not r['stop']:
                    once[key] = r
            rs, t = list(once.values()), 0.
            for k in range(j, j+b):
                for h in heads_of(info['events'][first+k], tied, Q):
                    hs.append({**h, 'on': h['on']+t, 'bar': first+k})
                small += list(hyp[0][k].small)
                t += hyp[1][k]
            hs = list({(round(h['on']*48), h['midi'], h['stop']): h for h in hs}.values())
            tally(total, rs, hs, small, opt)
            if a == b == 1 and notes == read == tight:
                continue
            page, system, bar = where[first+j]
            found = judge(rs, hs, list(small), list(opt), sum(hyp[1][j:j+b]), sum(ref[1][i:i+a]), looker(page, system, bar, hs, rs))
            kinds = Counter(k for k, *_ in found)
            if (a, b) != (1, 1):
                kinds = Counter({'bar lines': sum(kinds.values()) or 1})
            if any(r.get('lost') for r in rs):
                kinds = Counter({'small print': sum(bool(r.get('lost')) for r in rs)})
            kinds = kinds or Counter({'rest or voice': 1})
            for k in range(i, i+a):
                if corrected and not ref[0][k]:
                    continue
                rows.append(dict(score=name, bar=f'{label}{k}', read=first+j, page=number[id(page)], system=system, place=bar, kinds=dict(kinds), cost=info['cost'][first+j],
                                 notes=notes, heads=read, tight=tight, same=any_,
                                 found=[dict(kind=k, ref=brief(r), read=brief(h)) for k, r, h in found]))
        for k in sorted(set(range(len(ref[0])))-seen):
            if corrected and not ref[0][k]:
                continue
            total['unaligned'] += 1
            gone = sum(bool(r.get('lost')) for r in spelling[k]) if spelling and k < len(spelling) else 0
            rows.append(dict(score=name, bar=f'{label}{k}', read=None, kinds={'small print': gone} if gone else unread(ref[0][k]), notes=len(ref[0][k]), heads=0, tight=0, same=0,
                             found=[]))
    return name, dict(total), rows


def unread(attacks):
    """What to call a reference bar that no bar of the reading was aligned with."""
    return {'bar lines': len(attacks)} if attacks else {'silent bar': 1}


def brief(n):
    keep = 'on dur midi step alter staff pos conf x y value ratio dots clef shift'.split()
    return n and {k: round(n[k], 4) if isinstance(n[k], float) else n[k] for k in keep if k in n}


def tally(C, ref, heads, small, opt):
    """Ties, grace notes and staves, which the exact bars do not measure."""
    R = Counter((round(r['on']*16), r['midi']) for r in ref if not r['rest'] and not r['small'] and r['stop'])
    H = Counter((round(h['on']*16), h['midi']) for h in heads if h['stop'])
    C['tie ref'] += sum(R.values())
    C['tie read'] += sum(H.values())
    C['tie ok'] += sum((R & H).values())
    a, b = Counter(opt), Counter(small)
    C['grace ref'] += sum(a.values())
    C['grace read'] += sum(b.values())
    C['grace ok'] += sum((a & b).values())
    at = {(round(h['on']*16), h['midi']): h['staff'] for h in heads}
    for r in ref:
        s = at.get((round(r['on']*16), r.get('midi'))) if not r['rest'] and not r['small'] else None
        if s is not None:
            C['staff all'] += 1
            C['staff ok'] += s == r['staff']


# ---------------------------------------------------------------- tables

def figures(C):
    import bench
    g = bench.figures(C)
    f = lambda k: 200*C[k+' ok']/max(1, C[k+' ref']+C[k+' read'])
    return dict(exact=C['exact'], bars=C['bars'], precision=g['P'], recall=g['R'], pitch=g['pitch'], strict=g['strict'], tolerant=g['loose'],
                duration=100*C['full']/max(1, C['strict']), full=g['full'], chords=g['chord'],
                aligned=100*(1-(C['unaligned']+C['split'])/max(1, C['bars'])), ties=f('tie'), grace=f('grace'),
                voices=100*C['voice_ok']/max(1, C['voice_pairs']), staff=100*C['staff ok']/max(1, C['staff all']))


def load(folder, part='all', workers=4, fresh=False, version='legacy'):
    """(metrics per score, wrong bars) of a folder of readings, examined once."""
    folder = Path(folder)
    done = folder/('census-round2.json' if version == 'round2' else 'census.json')
    files = sorted(folder.glob('*.pkl'))
    dependencies = [Path(__file__), Path(__file__).with_name('bench.py')]
    if version == 'round2':
        dependencies.append(Path(__file__).with_name('yardstick.py'))
    if fresh or not done.exists() or done.stat().st_mtime < max(f.stat().st_mtime for f in files+dependencies):
        run = json.loads((folder/'run.json').read_text())
        setup = Path(run['reader']), run['data'], True
        exact_bars.prepare(*setup)
        scores, rows = {}, []
        with ProcessPoolExecutor(workers, initializer=exact_bars.prepare, initargs=setup) as pool:
            for name, C, r in pool.map(partial(examine, version=version), files):
                scores[name] = C
                rows += r
        done.write_text(json.dumps(dict(yardstick=version, scores=scores, rows=rows), default=lambda v: v.item()))
    data = json.loads(done.read_text())
    held = held_out(data['scores'], combined=version == 'round2')
    keep = lambda n: part == 'all' or (n in held) == (part == 'held')
    return {n: Counter(c) for n, c in data['scores'].items() if keep(n)}, [r for r in data['rows'] if keep(r['score'])]


def ranked(rows):
    """{kind: (bars holding it, bars holding nothing else, notes)}"""
    out = {k: [0, 0, 0] for k in KINDS}
    for r in rows:
        for k, n in r['kinds'].items():
            out[k][0] += 1
            out[k][1] += len(r['kinds']) == 1
            out[k][2] += n
    return dict(sorted(out.items(), key=lambda t: (-t[1][1], -t[1][0])))


def table(head, rows):
    print('| '+' | '.join(head)+' |')
    print('|---'+'|---:'*(len(head)-1)+'|')
    for r in rows:
        print('| '+' | '.join(f'{v:.1f}' if isinstance(v, float) else f'{v:,}' if isinstance(v, int) else str(v) for v in r)+' |')


def report(args):
    scores, rows = load(args.folder, args.set, args.workers, version=args.yardstick)
    C = sum(scores.values(), Counter())
    print(f'Yardstick: {args.yardstick}; excluded silent bars: {C["silent_ref"]}')
    print(f'{len(scores)} scores, {C["exact"]:,} of {C["bars"]:,} bars exact, {len(rows):,} wrong\n')
    table(['Metric', 'Value'], list(figures(C).items()))
    print()
    table(['Mistake', 'Bars', 'Only this', 'Notes'], [(k, *v) for k, v in ranked(rows).items()])


def compare(args):
    (a, ra), (b, rb) = (load(f, args.set, args.workers, version=args.yardstick) for f in args.folders)
    if a.keys() != b.keys() or any(a[n]['bars'] != b[n]['bars'] for n in a):
        raise ValueError('Different benchmark coverage; comparison refused')
    same = a.keys() & b.keys()
    A, Z = (sum((s[n] for n in same), Counter()) for s in (a, b))
    wrong = [{(r['score'], r['bar']): r for r in rows if r['score'] in same} for rows in (ra, rb)]
    won, lost = sorted(wrong[0].keys()-wrong[1].keys()), sorted(wrong[1].keys()-wrong[0].keys())
    print(f'{A["exact"]:,} -> {Z["exact"]:,} exact bars, {len(won)} won, {len(lost)} lost')
    for title, keys, rows in (('Won', won, wrong[0]), ('Lost', lost, wrong[1])):
        for k in keys:
            print(title, *k, rows[k]['kinds'])
    print()
    fa, fb = figures(A), figures(Z)
    table(['Metric', 'Before', 'After'], [(k, fa[k], fb[k]) for k in fa])
    print()
    ka, kb = (ranked(w.values()) for w in wrong)
    table(['Mistake', 'Bars before', 'after', 'Only this before', 'after', 'Notes before', 'after'],
          [(k, ka[k][0], kb[k][0], ka[k][1], kb[k][1], ka[k][2], kb[k][2]) for k in ka])
    return 1 if lost else 0


def show(args):
    _, rows = load(args.folder, 'all', args.workers, version=args.yardstick)
    for r in rows:
        if r['score'] == args.name and r['bar'] == args.bar:
            print({k: v for k, v in r.items() if k != 'found'})
            for f in r['found']:
                print(f"  {f['kind']:14} reference {f['ref']}\n{'':17}read {f['read']}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='what', required=True)
    p = sub.add_parser('read')
    p.add_argument('folder', type=Path)
    p.add_argument('--reader', type=Path, default=exact_bars.HERE)
    p.add_argument('--data')
    p.add_argument('--only')
    p.add_argument('--experiment', action='append', default=[], choices=('joint_presence','joint_pitch','joint_rhythm','joint_curves','round4_pickup','round4_grace','round4_free','round4_repeat','round4_octave_free','round4_octave_reserve','round4_alternation','round5_explicit_nine','round5_ottava','round5_flag_count','round7_terminal_flags','round7_separate_signs','round7_hollow_ties','section_context','severe_column_repair'))
    p.add_argument('--disable-experiment',action='append',default=[],choices=('joint_rhythm','joint_curves','round4_octave_free','round5_ottava','round5_explicit_nine','round7_terminal_flags','round7_separate_signs','round7_hollow_ties','section_context','severe_column_repair'))
    p.add_argument('--no-copies', action='store_true')
    p.add_argument('--evidence', type=Path, help='Independent fresh detector evidence directory')
    p.add_argument('--geometry', type=Path, help='Independent geometry cache for fresh evidence')
    p.set_defaults(run=read_all)
    p = sub.add_parser('report')
    p.add_argument('folder', type=Path)
    p.set_defaults(run=report)
    q = sub.add_parser('compare')
    q.add_argument('folders', nargs=2, type=Path)
    q.set_defaults(run=compare)
    for s in (p, q):
        s.add_argument('--set', choices=('all', 'learn', 'held'), default='all')
    p = sub.add_parser('show')
    p.add_argument('folder', type=Path)
    p.add_argument('name')
    p.add_argument('bar')
    p.set_defaults(run=show)
    for s in (sub.choices['report'], sub.choices['compare'], sub.choices['show']):
        s.add_argument('--yardstick', choices=('legacy', 'round2'), default='legacy')
    for s in sub.choices.values():
        s.add_argument('--workers', type=int, default=4)
    args = ap.parse_args()
    return args.run(args) or 0


if __name__ == '__main__':
    sys.exit(main())
