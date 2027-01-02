"""Measure a reading of a score against a reference, and say what kind of mistakes it holds.

Bars are aligned by pitch content alone, in order, one to one or with a bar line missed or added on
either side (2:1, 1:2, 3:1, 1:3), so one wrong bar line costs its own bar and nothing after it.
Inside a pair, notes are matched in two separate ways.

pitch    the same pitch is in the same bar, whenever it is played
onset    the same pitch starts within TIGHT (strict) or LOOSE (tolerant) quarter notes of the bar line
full     strict onset, and the duration agrees within 1/16 of a quarter or 10%

Tied continuations are left out on both sides and simultaneous unisons count once. Grace notes in the
reference are optional: files disagree on whether a small-note cadenza is written as grace notes or as
measured ones, so reading one as a played note is neither credited nor counted as an extra. Grace notes
in a reading, which an import writes with no length, are left out as well.

A tremolo between two chords is one sign on the page and many strokes in a MIDI file. Pass played=True
to write out the strokes of a MusicXML reading before it is compared with something that was played.
"""
import sys, struct, zipfile, argparse
from collections import Counter, defaultdict, namedtuple
from pathlib import Path
import xml.etree.ElementTree as ET
import numpy as np

STEP = dict(C=0, D=2, E=4, F=5, G=7, A=9, B=11)
TIGHT, LOOSE = 1/32, 1/8
Note = namedtuple('Note', 'on dur pitch voice staff')          # quarter notes from the bar line

class Bar(list):
    small = ()                                                  # pitches of its grace and cue notes

def strokes(first, second, beams):
    """The strokes of a tremolo between two chords, as the game plays them (Shaken in ScoreRoute.cpp)."""
    start = first[0].on; total = second[0].on + second[0].dur - start
    n = max(2, min(128, round(total * 2 ** min(5, beams))))
    return [q._replace(on=start + total * k / n, dur=total / n) for k in range(n) for q in (second if k % 2 else first)]

def mixed_cues(measure):
    """Notes in measured chords whose labels inconsistently mark only some members as cues."""
    group, mixed = [], set()
    for c in list(measure)+[None]:
        if c is not None and c.tag == 'note' and c.find('chord') is not None and group:
            group.append(c)
            continue
        if (group and all(g.find('grace') is None for g in group)
                and any(g.find('cue') is not None for g in group)
                and any(g.find('cue') is None for g in group)):
            mixed.update(group)
        group = [c] if c is not None and c.tag == 'note' else []
    return mixed


def read_xml(path, played=False, corrected_cues=False, voice_ties=False):
    path = Path(path)
    if path.suffix == '.mxl':
        z = zipfile.ZipFile(path)
        root = ET.fromstring(z.read(next(n for n in z.namelist() if n.endswith(('.xml', '.musicxml')) and 'META' not in n)))
    else: root = ET.parse(path).getroot()
    notes, length = [], []
    for pi, part in enumerate(root.findall('part')):
        div, open_, shake, sign = 1., {}, {}, None
        for mi, m in enumerate(part.findall('measure')):
            while len(notes) <= mi: notes.append(Bar()); notes[-1].small = []; length.append(0.)
            t = on = 0.
            mixed = mixed_cues(m) if corrected_cues else set()
            for c in m:
                if c.tag == 'attributes': div = float(c.findtext('divisions') or div)
                elif c.tag == 'backup': t = max(0., t - float(c.findtext('duration')) / div)
                elif c.tag == 'forward': t += float(c.findtext('duration')) / div
                elif c.tag == 'note' and c.find('grace') is None and (c.find('cue') is None or c in mixed):
                    d = float(c.findtext('duration') or 0) / div
                    if c.find('chord') is None: on = t; t += d
                    p = c.find('pitch')
                    if p is None: continue
                    key = STEP[p.findtext('step').strip()] + 12 * (int(p.findtext('octave')) + 1) + round(float(p.findtext('alter') or 0))
                    ties = {x.get('type') for x in c.findall('tie') + c.findall('notations/tied')}
                    v, s = (pi, c.findtext('voice') or '1'), (pi, c.findtext('staff') or '1')
                    if played and c.find('chord') is None: sign = c.find('notations/ornaments/tremolo')   # of the whole chord
                    if sign is not None and sign.get('type') in ('start', 'stop'):
                        pair_ = shake.setdefault((mi, v), [])
                        if sign.get('type') == 'start' and (not pair_ or pair_[-1][1]): pair_.append(([], [], int(sign.text or 0)))
                        if pair_: pair_[-1][sign.get('type') == 'stop'].append(Note(on, d, key, v, s)); continue
                    # Adjudicated policy: explicit ties follow voice identity. A
                    # simultaneous unison in another voice must not consume the
                    # start. Keep the legacy policy selectable and unchanged.
                    if voice_ties:
                        link = (pi, v, key)
                        prior = link if link in open_ else None
                        if prior is None and 'stop' in ties:
                            candidates = [k for k in open_ if k[0] == pi and k[-1] == key]
                            if len(candidates) == 1:
                                prior = candidates[0]
                        target = open_.pop(prior, None) if prior is not None and 'stop' in ties else None
                        if target is not None:
                            i, k = target
                            notes[i][k] = notes[i][k]._replace(dur=notes[i][k].dur+d)
                        elif 'stop' not in ties:
                            notes[mi].append(Note(on,d,key,v,s))
                            target=(mi,len(notes[mi])-1)
                        if 'start' in ties and target is not None:
                            open_[link]=target
                    else:
                        if 'stop' in ties and (pi, key) in open_:
                            i, k = open_[pi, key]; notes[i][k] = notes[i][k]._replace(dur=notes[i][k].dur + d)
                        elif 'stop' not in ties:
                            notes[mi].append(Note(on, d, key, v, s)); open_[pi, key] = (mi, len(notes[mi]) - 1)
                        if 'start' not in ties: open_.pop((pi, key), None)
                elif c.tag == 'note' and c.find('pitch') is not None:
                    if c.find('cue') is not None and c.find('chord') is None:
                        if corrected_cues: on = t
                        t += float(c.findtext('duration') or 0) / div
                    p = c.find('pitch'); notes[mi].small.append(STEP[p.findtext('step').strip()] + 12 * (int(p.findtext('octave')) + 1) + round(float(p.findtext('alter') or 0)))
                length[mi] = max(length[mi], t)
        for (mi, _), pairs in shake.items():
            for a, b, n in pairs: notes[mi] += strokes(a, b, n) if a and b else a + b
    return notes, length

def read_notes(path):
    out = []                                                    # a grace note has no length here
    for line in open(path, encoding='utf-8-sig'):
        b, o, d, p = line.split()
        while len(out) <= int(b): out.append(Bar()); out[-1].small = []
        if float(d) > 0: out[int(b)].append(Note(float(o), float(d), int(p), None, None))
        else: out[int(b)].small.append(int(p))
    return out, [max([1.] + [round((n.on + n.dur) * 4) / 4 for n in b]) for b in out]

def read_midi(path):
    d = Path(path).read_bytes(); tracks, div = struct.unpack('>HH', d[10:14]); i = 14; N, sigs = [], []
    for tr in range(tracks):
        size = struct.unpack('>I', d[i+4:i+8])[0]; j = i + 8; end = j + size; t = status = 0; held = {}
        def var():
            nonlocal j; x = 0
            while True:
                b = d[j]; j += 1; x = x << 7 | b & 127
                if b < 128: return x
        while j < end:
            t += var()
            if d[j] & 128: status = d[j]; j += 1
            if status == 255:
                k = d[j]; j += 1; n = var()
                if k == 0x58: sigs.append((t / div, d[j] * 4 / 2 ** d[j+1]))
                j += n
            elif status in (240, 247): n = var(); j += n
            else:
                h = status >> 4; a = d[j]; b = 0 if h in (12, 13) else d[j+1]; j += 1 if h in (12, 13) else 2
                if h == 9 and b: held.setdefault(a, []).append(t)
                elif h in (8, 9) and held.get(a): s = held[a].pop(0); N.append((s / div, (t - s) / div, a, tr))
        i = end
    sigs = sorted(sigs) or [(0, 4.)]
    if sigs[0][0] > 0: sigs.insert(0, (0, 4.))
    bars, pos, last = [], 0., max(n[0] for n in N)
    while pos <= last + 1e-6:
        m = [x for t, x in sigs if t <= pos + 1e-6][-1]; nx = min([t for t, _ in sigs if t > pos + 1e-6] or [1e9])
        bars.append((pos, min(m, nx - pos))); pos += bars[-1][1]
    out = [[] for _ in bars]; k = 0
    for t, dur, p, tr in sorted(N):
        while k + 1 < len(bars) and t >= bars[k+1][0] - 1/96: k += 1
        out[k].append(Note(t - bars[k][0], dur, p, (tr, '1'), (tr, '1')))
    return out, [b[1] for b in bars]

def load(paths, played=False, corrected_cues=False, voice_ties=False):
    notes, length = [], []
    for p in ([paths] if isinstance(paths, (str, Path)) else paths):
        p = str(p); a, b = read_midi(p) if p.endswith(('.mid', '.midi')) else read_notes(p) if p.endswith('.notes') else read_xml(p, played, corrected_cues, voice_ties)
        notes += a; length += b
    seen = []
    for bar in notes:                                           # unisons count once
        d = {}
        for n in bar:
            k = (round(n.on * 48), n.pitch)
            if k not in d or d[k].dur < n.dur: d[k] = n
        seen.append(Bar(sorted(d.values()))); seen[-1].small = getattr(bar, 'small', [])
    return seen, length

MOVES = ((1, 1), (1, 2), (2, 1), (1, 3), (3, 1))
def align(R, H, alternate=None):
    """[(first reference bar, count, first read bar, count)], in order."""
    n, m = len(R), len(H)
    def table(X):
        A = np.zeros((len(X) + 1, 128), np.int32)
        for i, b in enumerate(X):
            for x in b: A[i+1, x.pitch] += 1
        return np.cumsum(A, 0)
    A, B = table(R), table(H); W = {}
    T = table(alternate) if alternate is not None else None
    for a, b in MOVES:
        if n < a or m < b: continue
        x, y = A[a:] - A[:-a], B[b:] - B[:-b]
        o = np.empty((len(x),len(y)),np.float32)
        # Bound the pitch histogram temporary on long multi-page scores.
        for row in range(0,len(x),32):
            o[row:row+32] = np.minimum(x[row:row+32,None], y[None]).sum(-1)
        u = x.sum(1)[:, None] + y.sum(1)[None]
        w = np.where(o > 0, o * 2 * o / np.maximum(u, 1), 0)     # matched notes, times F1
        if (a, b) == (1, 1) and T is not None:
            y = T[1:] - T[:-1]
            for row in range(0, len(x), 32):
                xx = x[row:row+32]
                o = np.minimum(xx[:,None], y[None]).sum(-1)
                u = xx.sum(1)[:,None] + y.sum(1)[None]
                w[row:row+32] = np.maximum(w[row:row+32], o*2*o/np.maximum(u,1))
        W[a, b] = w - (0 if (a, b) == (1, 1) else 1.5)            # joining bars has to pay for itself
    S = np.zeros((n + 1, m + 1), np.float32); K = np.zeros((n + 1, m + 1), np.int8)
    for i in range(n + 1):
        for j in range(m + 1):
            best, k = (S[i-1, j], 1) if i else (0., 0)
            if j and S[i, j-1] > best: best, k = S[i, j-1], 2
            elif j and not i: k = 2
            for q, (a, b) in enumerate(MOVES):
                if i >= a and j >= b and (a, b) in W and W[a, b][i-a, j-b] > 0:
                    v = S[i-a, j-b] + W[a, b][i-a, j-b]
                    if v > best: best, k = v, 3 + q
            S[i, j], K[i, j] = best, k
    out, i, j = [], n, m
    while i and j:
        k = K[i, j]
        if k >= 3: a, b = MOVES[k-3]; i -= a; j -= b; out.append((i, a, j, b))
        elif k == 1: i -= 1
        else: j -= 1
    return out[::-1]

def join(notes, length, first, count):
    out, t = [], 0.
    for i in range(first, first + count):
        out += [(i, n._replace(on=n.on + t)) for n in notes[i]]; t += length[i]
    return out

def pair(a, b, tol):
    """Maximize cardinality first, then minimize total onset error in order per pitch."""
    groups = defaultdict(lambda: ([], []))
    for side, seq in enumerate((a, b)):
        for k, (_, n) in enumerate(seq):
            groups[n.pitch][side].append((n.on, k))
    result = []
    for left, right in groups.values():
        if not left or not right:
            continue
        left.sort()
        right.sort()
        prev = [(0, 0., ())] * (len(right)+1)
        for t, i in left:
            row = [prev[0]]
            for j, (u, k) in enumerate(right):
                best = max(prev[j+1], row[-1])
                delta = abs(t-u)
                if delta <= tol + 1e-9:
                    count, cost, path = prev[j]
                    best = max(best, (count+1, cost-delta, path+((i,k),)))
                row.append(best)
            prev = row
        result.extend(prev[-1][2])
    return result

def explain(ra, hb):
    """Why each unmatched reference note is unmatched, given the notes read in the same bars."""
    used, why = set(), []
    left = list(range(len(hb)))
    kinds = (('octave', lambda d: d and d % 12 == 0), ('accidental', lambda d: abs(d) == 1), ('step', lambda d: abs(d) == 2),
             ('third', lambda d: abs(d) in (3, 4)), ('clef', lambda d: abs(d) in (20, 21, 8, 9)))
    todo = list(range(len(ra)))
    for name, test in kinds:
        for i in list(todo):
            c = [k for k in left if test(hb[k][1].pitch - ra[i][1].pitch) and abs(hb[k][1].on - ra[i][1].on) <= .26]
            if c: k = min(c, key=lambda k: abs(hb[k][1].on - ra[i][1].on)); left.remove(k); todo.remove(i); why.append((name, i, k))
    return why + [('missing', i, None) for i in todo] + [('extra', None, k) for k in left]

def compare(ref, hyp, scope=False, *, aligned=None):
    """scope: the file holds other music before or after the reference; bars outside the aligned span are left out."""
    R, RL = ref; H, HL = hyp; X = align(R, H) if aligned is None else aligned; C = Counter(); per = []
    span = range(X[0][2], X[-1][2] + X[-1][3]) if scope and X else range(len(H))
    C['ref'] = sum(map(len, R)); C['read'] = sum(len(H[j]) for j in span); C['bars'] = len(R); C['outside'] = sum(map(len, H)) - C['read']
    seenr, seenh = set(), set(); why = Counter()
    for i, a, j, b in X:
        ra, hb = join(R, RL, i, a), join(H, HL, j, b); seenr |= set(range(i, i+a)); seenh |= set(range(j, j+b))
        anyw = pair(ra, hb, 1e9); C['pitch'] += len(anyw)
        opt = Counter(p for k in range(i, i + a) for p in getattr(R[k], 'small', ())); hit = {y for _, y in anyw}; drop = set()
        for y in range(len(hb)):
            if y not in hit and opt[hb[y][1].pitch] > 0: opt[hb[y][1].pitch] -= 1; drop.add(y)
        C['read'] -= len(drop); C['optional'] += len(drop); hb = [h for y, h in enumerate(hb) if y not in drop]; anyw = pair(ra, hb, 1e9)
        tight = pair(ra, hb, TIGHT); C['strict'] += len(tight); C['loose'] += len(pair(ra, hb, LOOSE))
        # Pairwise voice agreement is invariant to renumbering across editions.
        for k, (x,y) in enumerate(tight):
            for u,v in tight[:k]:
                rv, hv = (ra[x][1].voice,ra[u][1].voice), (hb[y][1].voice,hb[v][1].voice)
                if None not in rv+hv:
                    C['voice_pairs'] += 1
                    C['voice_ok'] += (rv[0]==rv[1]) == (hv[0]==hv[1])
        C['full'] += sum(abs(ra[x][1].dur - hb[y][1].dur) <= max(1/16, .1 * ra[x][1].dur) for x, y in tight)
        near = pair(ra, hb, LOOSE); mr, mh = {x for x, _ in near}, {y for _, y in near}
        # octave accuracy: of the notes whose name is right, how many are in the right octave
        nm = sum((Counter(n.pitch % 12 for _, n in ra) & Counter(n.pitch % 12 for _, n in hb)).values()); C['name'] += nm
        ch = defaultdict(set), defaultdict(set)
        for s, l in ((0, ra), (1, hb)):
            for _, n in l: ch[s][round(n.on * 16)].add(n.pitch)
        C['chords'] += len(ch[0]); C['chord_ok'] += sum(any(ch[1].get(t + e) == p for e in (0, -1, 1)) for t, p in ch[0].items())
        if a == b == 1 and len(tight) == len(ra) == len(hb): C['exact'] += 1
        anyr, anyh = {x for x, _ in anyw}, {y for _, y in anyw}
        for name, x, y in explain([ra[k] for k in range(len(ra)) if k not in anyr], [hb[k] for k in range(len(hb)) if k not in anyh]): why[name] += 1
        per.append((i, a, j, b, len(ra), len(hb), len(anyw), len(tight)))
        C['split'] += (a, b) != (1, 1)
    why['bar not read'] = sum(len(R[i]) for i in range(len(R)) if i not in seenr)
    why['bar not in ref'] = sum(len(H[j]) for j in span if j not in seenh)
    return C, why, per

def figures(C):
    f = lambda k: 200 * C[k] / max(1, C['ref'] + C['read'])
    return dict(P=100 * C['pitch'] / max(1, C['read']), R=100 * C['pitch'] / max(1, C['ref']), pitch=f('pitch'), octave=100 * C['pitch'] / max(1, C['name']),
                strict=f('strict'), loose=f('loose'), full=f('full'), chord=100 * C['chord_ok'] / max(1, C['chords']), exact=100 * C['exact'] / max(1, C['bars']))

HEAD = f"{'':22}{'P':>6}{'R':>6}{'pitch':>7}{'oct':>6}{'loose':>7}{'strict':>7}{'full':>6}{'chord':>6}{'bars=':>6}"
def line(name, C):
    g = figures(C); return f"{name:22}" + ''.join(f'{g[k]:{w}.1f}' for k, w in (('P', 6), ('R', 6), ('pitch', 7), ('octave', 6), ('loose', 7), ('strict', 7), ('full', 6), ('chord', 6), ('exact', 6)))

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('reading', nargs='+', help='.notes, .mid or partwise MusicXML, pages in order'); ap.add_argument('--ref', nargs='+', required=True)
    ap.add_argument('--scope', action='store_true', help='leave out bars read before and after the aligned span')
    a = ap.parse_args(); C, why, per = compare(load(a.ref), load(a.reading, True), a.scope)
    print(HEAD); print(line(Path(a.reading[0]).stem[:21], C)); print(dict(why))
