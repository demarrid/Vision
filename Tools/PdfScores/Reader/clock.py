"""Rhythm as independent voices that must each add up.

A bar is a set of printed events (a chord on one stem, a head, a rest). They are taken left to right. Each
event starts either together with the one before it, or later at a moment when some voice has just run out.
It then occupies its own written time. Holes, late entries, unfinished tuplets and overfull bars are possible
but priced, so the cheapest explanation is the one in which the printed values add up in every voice.

Times are integers, Q to the quarter. No pitch, reference or piece name enters here."""
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from math import gcd, log
import numpy as np
from pitch import nearest, unique

Q = 1441440                                         # divides 128ths and tuplets of 3, 5, 6, 7, 9, 10, 11 and 13
VALUE = dict(breve=8*Q, whole=4*Q, half=2*Q, quarter=Q, eighth=Q//2,
             **{'16th': Q//4, '32nd': Q//8, '64th': Q//16, '128th': Q//32})
RATIO = {'none': (1, 1), '3/2': (2, 3), '2/3': (3, 2), '5/4': (4, 5), '6/4': (2, 3), '4/3': (3, 4), '7/4': (4, 7), '9/4': (4, 9), '9/8': (8, 9)}
TUPLETS = ['none', '3/2', '2/3', '5/4', '6/4', '4/3', '7/4', 'other']

COST = dict(value=1.4, tuplet=0.468, onset=0.57, space=1.3, gap=4.94, enter=8.193, dangle=1.5, over=5.88, cross=1.2,
            stem=0.55, voice=0.245, grid=1.54, same=1.92, apart=1.776, skip=1.4, jump=1.166, tail=1.44,
            covered=0.27, free=1.9, unlike=3., inside=0.15, prune=14., broken=6., split=3.)


@dataclass(eq=False)
class Event:
    x: float
    staff: int
    heads: list
    values: dict                                     # ticks as printed (with dots) -> probability
    tuplet: dict
    onset: object = None                             # log probability per 1/48 quarter, or None
    stem: int = 0
    slot: int = 1
    conf: float = 1.
    group: int = -1                                  # heads under one beam
    free: tuple = ()                                 # unnumbered ratios that let the beam fill a plain span
    whole: bool = False                              # a rest that can stand for the entire bar
    beams: frozenset = frozenset()
    on: int = 0
    duration: int = 0
    ratio: str = 'none'
    voice: int = 0
    skipped: bool = False
    rest_box: tuple = ()                             # competing ink for a stemless head
    shake: tuple = ()                                # (first or second, strokes) of a tremolo between two chords
    counted: dict = field(default_factory=dict)      # the value its beams show when they are counted in the ink alone


def overlap(a, b):
    w, h = min(a[2], b[2])-max(a[0], b[0]), min(a[3], b[3])-max(a[1], b[1])
    if w <= 0 or h <= 0:
        return 0.
    return w*h/((a[2]-a[0])*(a[3]-a[1])+(b[2]-b[0])*(b[3]-b[1])-w*h)


class Tokens:
    """Finds what the evidence passes said about a box."""
    def __init__(self, passes):
        self.rows = [r for p in passes for r in p]
        self.boxes = np.array([r[0] for r in self.rows], float).reshape(-1, 4)
        self.which = np.array([k for k, p in enumerate(passes) for _ in p], int)
        self.fam = np.array([r[1] for r in self.rows])

    def at(self, box, family):
        if not len(self.rows):
            return []
        B = self.boxes
        w = np.minimum(B[:, 2], box[2])-np.maximum(B[:, 0], box[0])
        h = np.minimum(B[:, 3], box[3])-np.maximum(B[:, 1], box[1])
        near = np.flatnonzero((w > 0) & (h > 0) & (self.fam == family))
        best = {}
        for i in near:
            o = overlap(B[i], box)
            if o > .4 and o > best.get(self.which[i], (0,))[0]:
                best[self.which[i]] = (o, i)
        return [self.rows[i] for _, i in best.values()]


def pool(rows):
    """Mean of the independent readings of one symbol."""
    if not rows:
        return {}, None
    tup, on = {}, None
    t = [r[3]['tup_p'] for r in rows if 'tup_p' in r[3]]
    if t:
        tup = dict(zip(TUPLETS, np.mean(t, 0).tolist()))
    o = [np.outer(r[3]['onset_beat_p'], r[3]['onset_frac_p']).ravel() for r in rows if 'onset_beat_p' in r[3]]
    if o:
        on = np.mean(o, 0)
    return tup, on


def blend(items):
    keys = {k for d in items for k in d}
    return {k: sum(d.get(k, 0) for d in items)/len(items) for k in keys}


def printed_values(dist, dots):
    out = defaultdict(float)
    for k, p in dist.items():
        if k in VALUE:
            for n, q in dots.items():
                if VALUE[k] % 2**n == 0:
                    out[VALUE[k]*2-VALUE[k]//2**n] += p*q
    total = sum(out.values()) or 1
    return {k: v/total for k, v in out.items() if v/total > .01} or {Q: 1.}


def dot_dist(attr, fallback):
    d = {}
    for k, v in (attr or {}).items():
        n = int(k) if str(k).isdigit() else 0
        d[min(n, 3)] = d.get(min(n, 3), 0)+v
    return d or {fallback: 1.}


def arpeggio_rest_conflict(page, d, loc):
    """Suppress an exceptionally tall quarter-rest proposal only when the
    competing arpeggio proposal has almost identical bounds and an aligned
    vertically extended chord immediately to the right confirms its role.
    Raw detector candidates remain unchanged for evidence review.
    """
    if d['cls'] != 'rest_quarter' or d['conf'] >= .65:
        return False
    i, row, _ = loc
    sp = page.systems[i].staves[row].space
    l, t, r, b = d['xyxy']
    if (b-t) < 4.25*sp or (r-l) > .9*sp:
        return False
    if not any(q['cls'] == 'arpeg' and q['conf'] >= .35 and
               q['conf'] >= .85*d['conf'] and overlap(q['xyxy'], d['xyxy']) >= .7
               for q in page.dets):
        return False
    nearby = [h for h in page.heads if h.system == i and h.staff == row
              and not h.grace and h.conf >= .75
              and .4*sp <= h.x-r <= 3.5*sp and t-.5*sp <= h.y <= b+.5*sp]
    for h in nearby:
        aligned = [q for q in nearby if abs(q.x-h.x) <= .35*sp]
        if len(aligned) >= 3 and max(q.y for q in aligned)-min(q.y for q in aligned) >= 2*sp:
            return True
    return False


def events(page, tokens, spare=None):
    """{(system, bar): [Event]} with graces left on their heads."""
    T = Tokens(tokens)
    attrs = {}
    for d in page.dets:
        if d['cls'].startswith('note_'):
            attrs[tuple(d['xyxy'])] = d
    beams = [d['xyxy'] for d in page.dets if d['cls'] == 'beam' and d['conf'] > .3]
    singles = defaultdict(list)
    reserve = getattr(page, 'reserve', []) if spare is not None else []
    for h in page.heads + reserve:
        if h.grace:
            continue
        rows = T.at(h.box, 'note')
        tup, on = pool(rows)
        h.ties = [r[3].get('tie', 0.) for r in rows]
        d = attrs.get(tuple(h.box), {})
        h.dotd = dot_dist((d.get('attr_dist') or {}).get('dots'), h.dots)
        h.tup, h.onset = tup, on
        if h not in reserve:
            singles[h.system, h.bar, h.staff].append(h)
    hollow_mates(page.heads)
    drawn = dotted(page, [h for v in singles.values() for h in v] + reserve)
    out = defaultdict(list)
    for (i, j, r), hs in singles.items():
        sp = page.systems[i].staves[r].space
        for group in stems(hs, sp):
            out[i, j].append(chord(group, r, sp, beams))
    raw = [d for d in page.dets if d['cls'].startswith('rest_')]
    rests = unique([d for d in raw if d['conf'] > .25], .4)
    if spare is not None:
        faint = unique([d for d in raw if .08 < d['conf'] <= .25], .4)
        rests += [d for d in faint if not any(overlap(d['xyxy'], o['xyxy']) > .4 for o in rests)]
    for d in rests:
        l, t, r, b = d['xyxy']
        x = (l+r)/2
        loc = nearest(page.systems, x, (t+b)/2, 10)
        if not loc:
            continue
        if arpeggio_rest_conflict(page, d, loc):
            continue
        i, row, _ = loc
        j = int(np.searchsorted(page.systems[i].bars, x)-1)
        if not 0 <= j < len(page.systems[i].bars)-1:
            continue
        a = d.get('attr_dist') or {}
        tup, on = pool(T.at(d['xyxy'], 'rest'))
        votes = d.get('votes') or {d['cls']: 1}
        total = sum(votes.values())
        dist = {k[5:]: v/total for k, v in votes.items() if k.startswith('rest_')}
        slot = d.get('attrs', {}).get('voice_slot', '1')
        dots = dot_dist(a.get('dots'), 0)
        space = page.systems[i].staves[row].space
        n, c = drawn(d['xyxy'], space, max(.9, (b-t)/2/space+.2))
        target = out if d['conf'] > .25 else spare
        target[i, j].append(Event(x, row, [], printed_values(dist, combine(dots, n, c)), tup, on,
                               slot=int(slot) if str(slot).isdigit() else 1, conf=min(.999, d['conf']),
                               whole=d['cls'] == 'rest_whole', rest_box=tuple(d['xyxy'])))
    for ev in out.values():
        tremolo(ev)
    return out


BANDS = .1


def tremolo(ev):
    """Two hollow chords under beams of their own are one shaken sonority. Each is printed with the length of both."""
    by = defaultdict(list)
    for e in ev:
        for b in e.beams:
            by[b].append(e)
    seen = set()
    for b, g in by.items():
        g = sorted(g, key=lambda e: e.x)
        if len(g) != 2 or (id(g[0]), id(g[1])) in seen:
            continue
        seen.add((id(g[0]), id(g[1])))
        top = [max(e.values, key=e.values.get) for e in g]
        shared = {id(h.line) for e in g for h in e.heads if getattr(h, 'line', None)}
        mixed = any(id(getattr(h, 'line', None)) in shared for e in ev if e not in g for h in e.heads)
        if mixed or not g[0].heads or not g[1].heads or max(top) < 2*Q and not all(getattr(h, 'twin', False) for e in g for h in e.heads) or not all(hollow(h) for e in g for h in e.heads):
            continue
        line = next((h.line for h in g[0].heads if getattr(h, 'line', None)), None)
        strokes = max(1, getattr(line, 'across', 0) or len(g[0].beams & g[1].beams))
        for k, e in enumerate(g):
            e.shake = (k, strokes)
            e.values = {v//2: p for v, p in printed_values({'half': 1.}, blend([h.dotd for h in e.heads])).items()}
            e.tuplet, e.onset, e.beams = {}, None, frozenset()


def shaken(a, b):
    """[(start, length, chord 0 or 1)] in ticks: the strokes written out."""
    unit = Q >> min(5, a.shake[1])
    end = b.on+b.duration
    n = max(2, min(128, (end-a.on)//unit))
    return [(a.on+k*(end-a.on)//n, (end-a.on)//n, k % 2) for k in range(n)]


DOTS = .8
TWIN = .6                                        # most ink in the middle of a white head, as a share of the solid heads around it


def hollow(h):
    return h.kind in ('half', 'whole', 'breve') or getattr(h, 'shell', False)


def hollow_mates(heads):
    """Half notes under tremolo strokes are often taken for short notes. The white inside and a hollow partner tell."""
    under = {h.line.beam for h in heads if h.kind == 'half' and h.line and h.line.beam >= 0}
    pairs = defaultdict(list)
    for h in heads:
        h.shell = bool(h.line and h.line.beam in under and h.core < .75)
        if h.line and h.line.beam >= 0 and not h.grace:
            pairs[h.line.beam].append(h)
    # Two stems alone under a beam with white heads on both can be nothing else, whatever the heads were taken for.
    # White is judged beside the solid heads of the page: thin or worn print leaves those pale as well.
    solid = [h.core for h in heads if not h.grace and h.line and not hollow(h)]
    white = TWIN*float(np.median(solid)) if solid else TWIN
    for hs in pairs.values():
        if len({id(h.line) for h in hs}) == 2 and max(h.core for h in hs) < white:
            for h in hs:
                h.shell = h.twin = True


def combine(dist, n, conf):
    """A dot found as a mark of its own backs or corrects what the note itself was read to have."""
    if not n:
        return dist
    w = DOTS*conf
    out = {k: v*(1-w) for k, v in dist.items()}
    out[n] = out.get(n, 0)+w
    return out


def dotted(page, heads):
    """Give the augmentation dots found on the page to the heads they stand beside."""
    marks = [(d['xyxy'], int(d['cls'][5:]), min(1., d['conf'])) for d in
             unique([d for d in page.dets if d['cls'].startswith('dots_') and d['conf'] > .3], .4) if d['cls'][5:].isdigit()]
    boxes = np.array([m[0] for m in marks], float).reshape(-1, 4)

    def beside(box, sp, tall=.8):
        if not len(boxes):
            return 0, 0.
        dx = (boxes[:, 0]-box[2])/sp
        dy = np.abs((boxes[:, 1]+boxes[:, 3]-box[1]-box[3])/2)/sp
        near = np.flatnonzero((dx > -.3) & (dx < 1.5) & (dy < tall))
        if not len(near):
            return 0, 0.
        k = near[np.argmin(dx[near]+dy[near])]
        # Some engravers print two dots far enough apart that the optical
        # model returns two separate single-dot boxes. Only join a horizontal
        # pair with distinct centers, almost equal height and no intervening head.
        if marks[k][1]==1 and marks[k][2]>=.65:
            singles=[q for q in near if q!=k and marks[q][1]==1 and marks[q][2]>=.65]
            for q in singles:
                a,b=sorted((k,q),key=lambda z:boxes[z,0])
                xa,xb=(boxes[a,0]+boxes[a,2])/2,(boxes[b,0]+boxes[b,2])/2
                ya,yb=(boxes[a,1]+boxes[a,3])/2,(boxes[b,1]+boxes[b,3])/2
                if not (.48*sp<=xb-xa<=1.05*sp and abs(ya-yb)<=.22*sp and
                        -.2<=dx[a]<=.95 and overlap(boxes[a],boxes[b])<.28):
                    continue
                if any(box[2]+.05*sp<h.x<xb and abs(h.y-ya)<.7*sp for h in heads):
                    continue
                return 2,min(marks[a][2],marks[b][2])
        return marks[k][1], marks[k][2]
    for h in heads:
        n, c = beside(h.box, page.systems[h.system].staves[h.staff].space)
        h.dotd = combine(h.dotd, n, c)
    return beside


def stems(hs, sp):
    """Chords: heads that share a stem, seconds printed on its other side included."""
    groups = []
    for k in {id(h.line): h.line for h in hs if getattr(h, 'line', None)}.values():
        mine = [h for h in hs if h.line is k]
        for white in (False, True):                               # two voices can share a stroke, one of them in half notes
            g = [h for h in mine if hollow(h) == white]
            g.sort(key=lambda h: h.x)
            # Two quick notes wider apart than a second's two heads: the stroke is the stem of one of them only.
            # Nor is a pair a second when the higher head stands on the left: engraving always puts the lower one there.
            if len(g) == 2 and (g[1].x-g[0].x > 1.35*sp or g[1].x-g[0].x > .8*sp and g[0].pos > g[1].pos) and all(h.kind in ('16th', '32nd', '64th', '128th') for h in g):
                own = g[0] if k.way > 0 else g[1]
                other = g[1] if own is g[0] else g[0]
                other.line = None                                 # placed below with the other loose heads
                groups.append([own])
            elif g:
                groups.append(g)
    for h in sorted((h for h in hs if not getattr(h, 'line', None)), key=lambda h: h.x):
        for g in () if getattr(h, 'apart', False) else reversed(groups):
            a = min(g, key=lambda o: abs(o.x-h.x))
            if h.x-a.x > 1.6*sp:
                continue
            same = a.stem == h.stem or '<na>' in (a.stem, h.stem)
            alike = hollow(a) == hollow(h)
            near = min(g, key=lambda o: abs(o.pos-h.pos))
            level = abs(h.x-np.median([o.x for o in g])) < .55*sp
            # Short notes under a beam stand so close that the next one can look like a displaced second.
            quick = bool(a.line and a.line.beam >= 0 and {a.kind, h.kind} <= {'16th', '32nd', '64th', '128th'})
            second = abs(near.pos-h.pos) == 1 and abs(near.x-h.x) < (1.3 if quick else 1.5)*sp
            if quick and second and not level and (h.x < near.x) != (h.pos < near.pos):
                second = False                                    # the lower head of a second stands on the left
            if same and alike and (level or second) and not any(o.pos == h.pos and abs(o.x-h.x) > .5*sp for o in g):
                g.append(h)
                break
        else:
            groups.append([h])
    return groups


def chord(g, staff, sp, beams):
    n = len(g)
    votes = defaultdict(float)
    for h in g:
        for k, v in h.dist.items():
            votes[k] += v*h.conf
    total = sum(votes.values()) or 1
    stem = np.sign(sum({'up': 1, 'down': -1}.get(h.stem, 0)*h.conf for h in g))
    on = [h.onset for h in g if h.onset is not None]
    slots = blend([{int(k): v for k, v in h.slot.items() if str(k).isdigit()} for h in g])
    # The head on the usual side of the stem gives the column. A displaced second stands apart from it.
    xs = sorted(h.x for h in g)
    x = xs[0] if stem >= 0 else xs[-1]
    if n > 1 and xs[-1]-xs[0] > .7*sp:
        mid = (xs[0]+xs[-1])/2
        left = [v for v in xs if v < mid]
        x = np.median(left if stem > 0 or (stem == 0 and len(left)*2 >= n) else [v for v in xs if v >= mid])
    else:
        x = float(np.median(xs))
    line = next((h.line for h in g if getattr(h, 'line', None)), None)
    if line:
        stem = line.way
        if n > 1 or abs(x+.6*sp*stem-line.x) > .8*sp:
            x = line.x-.6*sp*stem
    e = Event(float(x), staff, g, printed_values({k: v/total for k, v in votes.items()}, blend([h.dotd for h in g])),
              blend([h.tup for h in g if h.tup]) if any(h.tup for h in g) else {}, np.mean(on, 0) if on else None,
              int(stem), max(slots, key=slots.get, default=1))
    if line:
        tip = line.top if stem > 0 else line.low
        e.beams = frozenset(k for k, (l, t, r, b) in enumerate(beams) if l-.5*sp <= line.x <= r+.5*sp and t-.6*sp <= tip <= b+.6*sp)
        if line.beam >= 0:
            e.beams |= {-1-line.beam}
            n = max(line.left, line.right)
            if not any(hollow(h) for h in g) and n < 6:
                counted = printed_values({('eighth', '16th', '32nd', '64th', '128th')[n-1]: 1.}, blend([h.dotd for h in g]))
                e.values = {k: (1-BANDS)*e.values.get(k, 0)+BANDS*counted.get(k, 0) for k in {*e.values, *counted}}
                e.counted = counted
    elif stem:
        sx = x+.55*sp*stem
        top, low = min(h.y for h in g), max(h.y for h in g)
        e.beams = frozenset(k for k, (l, t, r, b) in enumerate(beams) if l-.5*sp <= sx <= r+.5*sp and
                            (0 < top-(t+b)/2 < 11*sp if stem > 0 else 0 < (t+b)/2-low < 11*sp))
    return e


SPANS = [Q//4, Q//2, 3*Q//4, Q, 3*Q//2, 2*Q, 3*Q, 4*Q]


def missing(evs, g, unit):
    """A rest of the run's own value right beside it, on its staff."""
    side = sorted((e for e in evs if e.staff == g[0].staff and (e in g or not e.heads)), key=lambda e: e.x)
    at = [i for i, e in enumerate(side) if e in g]
    for i in (at[0]-1, at[-1]+1):
        if 0 <= i < len(side) and not side[i].heads and max(side[i].values, key=side[i].values.get) == unit:
            return side[i]


def within(evs, g, unit):
    """Rests of the run's own value printed under its beam, between two of its notes on their staff."""
    out = []
    run = sorted(g, key=lambda e: e.x)
    for a, b in zip(run, run[1:]):
        if a.staff == b.staff:
            out += [e for e in evs if not e.heads and e.staff == a.staff and a.x < e.x < b.x and
                    max(e.values, key=e.values.get) == unit][:1]
    return out


def under(evs):
    """The events that hang on the same beams, as lists."""
    root = list(range(len(evs)))

    def find(i):
        while root[i] != i:
            i = root[i]
        return i
    first = {}
    for i, e in enumerate(evs):
        for b in e.beams:
            if b in first:
                root[find(i)] = find(first[b])
            else:
                first[b] = i
    groups = defaultdict(list)
    for i, e in enumerate(evs):
        if e.beams:
            groups[find(i)].append(e)
    return groups


def bridges(g):
    """One stem that touches a beam of the other staff as well as its own does not make one beam of both.

    Where a beam really runs between two staves, more than one of its notes hangs on it. Returns the two halves of a group
    that hold together by a single note, each on one staff and with at least two notes of its own, or None."""
    if len({e.staff for e in g}) != 2:
        return None
    for e in g:
        if len(e.beams) < 2:
            continue
        rest = [x for x in g if x is not e]
        parts = list(under(rest).values())
        if len(parts) != 2 or sum(map(len, parts)) != len(rest) or min(map(len, parts)) < 2:
            continue
        own = [p for p in parts if {x.staff for x in p} == {e.staff}]
        other = [p for p in parts if {x.staff for x in p} == {1-e.staff}]
        if own and other:
            return sorted(own[0]+[e], key=lambda x: x.x), other[0]
    return None


def beamed(evs):
    """Join events under one beam and work out which common ratios would make the beam fill a plain span."""
    groups = {}
    for g in under(evs).values():
        for part in bridges(g) or (g,):
            groups[len(groups)] = part
    for k, g in groups.items():
        xs = sorted(e.x for e in g)
        if len(g) < 2:
            continue
        for e in g:
            e.group = k
        kinds = Counter(max(e.values, key=e.values.get) for e in g)
        common, most = kinds.most_common(1)[0]
        if most < len(g):                                          # only an even run can hide its number
            if most < .7*len(g) or any(e.values.get(common, 0) < .08 for e in g):
                continue
        value = lambda e: common if e.heads else max(e.values, key=e.values.get)
        inner = within(evs, g, value(g[0]))
        for e in inner:
            e.group = k
        g = g+inner
        total = sum(map(value, g))
        plain = total % (Q//8) == 0 and total in SPANS
        if not plain:
            rest = missing(evs, g, value(g[0]))
            if rest:
                rest.group = k
                g = g+[rest]
                total += value(rest)
                plain = total in SPANS
        found = []
        for t in SPANS:
            if len(g) > 2 and total/2 < t < total:
                found.append((t, 0. if not plain else 1.2))
            if len(g) in (2, 4) and t*2 == 3*total:                # duplets in compound time
                found.append((t, .8))
        out = []
        for t, extra in found:
            d = gcd(t, total)
            a, b = t//d, d and total//d
            if b <= 64:
                out.append(((a, b), extra))
        for e in g:
            e.free = tuple(out[-2:])


def neglog(p, floor=1e-3):
    return -log(max(float(p), floor))


def choices(e, C):
    """[(ticks, ratio, cost)] the event's own ink supports."""
    out = []
    best = max(e.values.values())
    for v, p in e.values.items():
        if p < .02*best:
            continue
        for k, (a, b) in RATIO.items():
            q = e.tuplet.get(k, 0) if e.tuplet else (.9 if k == 'none' else .05 if k == '3/2' else 0)
            if (q < .02 and k != 'none' and not (k == '3/2' and q > .004)) or v*a % b:
                continue
            out.append((v*a//b, k, C['value']*(neglog(p)-neglog(best)), C['tuplet']*neglog(q, .004)))
        for (a, b), extra in e.free:
            if v*a % b == 0 and not any(o[0] == v*a//b for o in out):
                out.append((v*a//b, f'{b}:{a}', C['value']*(neglog(p)-neglog(best)), C['free']+extra))
    out.sort(key=lambda r: r[2]+r[3])
    return out[:8]


ORDER = ('onset space gap enter dangle over cross stem voice grid same apart jump tail covered unlike inside prune broken split').split()
LIBRARY = None


def library():
    global LIBRARY
    if LIBRARY is None:
        import ctypes
        import os
        from pathlib import Path
        import sys
        name = 'clocksearch.dll' if sys.platform == 'win32' else 'libclocksearch.so'
        # A release brings the compiled search beside this file. A developer builds it with build_clock.py.
        beside = Path(__file__).with_name(name)
        found = beside if beside.exists() else Path(os.environ.get('VISION_HOME') or Path(__file__).resolve().parents[3])/'Saved/Omr/clock/bin'/name
        LIBRARY = ctypes.CDLL(str(found)).clock_decode
        LIBRARY.restype = ctypes.c_double
        i, d, l, f = (np.ctypeslib.ndpointer(t, flags='C') for t in (np.int32, np.float64, np.int64, np.float32))
        LIBRARY.argtypes = [ctypes.c_int, d, i, i, i, i, d, i, l, i, d, d, f, i, l, ctypes.c_int64, ctypes.c_double, d,
                            ctypes.c_int, l, i]
    return LIBRARY


def decode(items, L, space, C=COST, beam=120):
    """Place every event of one bar. Returns the cost of the explanation; onsets are left on the events."""
    evs = sorted(items, key=lambda e: e.x)
    fixed = [e for e in evs if e.whole and not any(o is not e and o.staff == e.staff and not o.whole for o in evs)]
    for e in fixed:                                                # a bar's rest is centred and fills it
        e.on, e.duration, e.ratio, e.voice, e.skipped = 0, L, 'none', 0, False
    evs = [e for e in evs if e not in fixed]
    if not evs:
        return 0.
    beamed(evs)
    n = len(evs)
    names = {'none': 0}
    first, ticks, ratio, value, tuplet = [0], [], [], [], []
    opts = [choices(e, C) for e in evs]
    onset = np.zeros((n, 768), np.float32)
    known = np.zeros(n, np.int32)
    likely = np.full((n, 3), -1, np.int64)
    for i, (e, o) in enumerate(zip(evs, opts)):
        for d, k, v, t in o:
            ticks.append(d); ratio.append(names.setdefault(k, len(names)+(100 if ':' in k else 0))); value.append(v); tuplet.append(t)
        first.append(len(ticks))
        if e.onset is not None:
            known[i] = 1
            onset[i] = e.onset
            top = np.argsort(-e.onset)[:3]
            for q, k in enumerate(top):
                if e.onset[k] > .12:
                    likely[i, q] = int(k)*Q//48
    on, pick = np.zeros(n, np.int64), np.zeros(n, np.int32)
    a = lambda v, t=np.int32: np.ascontiguousarray(np.array(v, t))
    skip = [-1. if e.heads else C['skip']*neglog(1-e.conf, 1e-3)+.8 for e in evs]
    cost = library()(n, a([e.x for e in evs], np.float64), a([e.staff for e in evs]), a([e.stem for e in evs]),
                     a([e.slot for e in evs]), a([e.group for e in evs]), a(skip, np.float64), a(first), a(ticks, np.int64),
                     a(ratio), a(value, np.float64), a(tuplet, np.float64), onset, known, likely, L, space,
                     a([C[k] for k in ORDER], np.float64), beam, on, pick)
    for e, o, u, k in zip(evs, opts, on.tolist(), pick.tolist()):
        e.skipped = k < 0
        if k >= 0:
            e.on, e.duration, e.ratio = u, o[k][0], o[k][1]
    number(evs)
    return cost



NBEST_LIBRARY=None

def nbest_library():
    global NBEST_LIBRARY
    if NBEST_LIBRARY is None:
        import ctypes,os,sys
        from pathlib import Path
        name='clocksearch.dll' if sys.platform=='win32' else 'libclocksearch.so'
        beside=Path(__file__).with_name(name)
        found=beside if beside.exists() else Path(os.environ.get('VISION_HOME') or Path(__file__).resolve().parents[3])/'Saved/Omr/clock/bin'/name
        NBEST_LIBRARY=ctypes.CDLL(str(found)).clock_decode_nbest
        NBEST_LIBRARY.restype=ctypes.c_int
        i,d,l,f=(np.ctypeslib.ndpointer(t,flags='C') for t in (np.int32,np.float64,np.int64,np.float32))
        NBEST_LIBRARY.argtypes=[ctypes.c_int,d,i,i,i,i,d,i,l,i,d,d,f,i,l,ctypes.c_int64,ctypes.c_double,d,
                                 ctypes.c_int,ctypes.c_int,ctypes.c_int,l,i,d,d,l]
    return NBEST_LIBRARY


def decode_alternatives(items,L,space,C=COST,beam=120,k=3,max_offers=1000000,null_penalties=None):
    """Rank bounded, distinct event histories, without mutating the original reading.

    Costs are uncalibrated. Optional null penalties are diagnostic only, and must
    come from optically supported ambiguous identities, never an arbitrary note.
    The normal reader still executes the unchanged clock.decode.
    """
    from copy import copy
    import time
    started=time.perf_counter()
    if not 1<=k<=5 or not 1<=beam<=1024 or not 1<=max_offers<=2000000:
        raise ValueError('K-best search limits exceeded')
    original=sorted(items,key=lambda e:e.x)
    evs=[copy(e) for e in original]
    fixed=[e for e in evs if e.whole and not any(o is not e and o.staff==e.staff and not o.whole for o in evs)]
    for e in fixed:e.on,e.duration,e.ratio,e.voice,e.skipped=0,L,'none',0,False
    ids=[i for i,e in enumerate(evs) if e not in fixed]
    evs=[evs[i] for i in ids]
    n=len(evs)
    if not n:return dict(paths=[dict(cost=0.,optical=0.,structural=0.,events=[dict(on=0,duration=L,ratio='none',skipped=False,staff=e.staff,voice=0) for e in fixed])],stats=dict(truncated=False,work_limit_hit=False,ordinary_pruning=False,invalid_limit=False,search_seconds=0.))
    if n>512:return dict(paths=[],stats=dict(truncated=True,reason='event limit',work_limit_hit=False,ordinary_pruning=False,invalid_limit=True))
    beamed(evs); names={'none':0};first,ticks,ratio,value,tuplet=[0],[],[],[],[]
    opts=[choices(e,C) for e in evs]
    onset=np.zeros((n,768),np.float32);known=np.zeros(n,np.int32);likely=np.full((n,3),-1,np.int64)
    for i,(e,o) in enumerate(zip(evs,opts)):
        for d,kx,v,t in o:
            ticks.append(d);ratio.append(names.setdefault(kx,len(names)+(100 if ':' in kx else 0)));value.append(v);tuplet.append(t)
        first.append(len(ticks))
        if e.onset is not None:
            known[i]=1;onset[i]=e.onset
            for q,j in enumerate(np.argsort(-e.onset)[:3]):
                if e.onset[j]>.12:likely[i,q]=int(j)*Q//48
    a=lambda v,t=np.int32:np.ascontiguousarray(np.array(v,t))
    skip=[-1. if e.heads else C['skip']*neglog(1-e.conf,1e-3)+.8 for e in evs]
    for j,penalty in (null_penalties or {}).items():
        if int(j) not in ids:continue
        at=ids.index(int(j))
        if not evs[at].heads or not 0<float(penalty)<100:raise ValueError('Invalid null penalty')
        skip[at]=float(penalty)
    on=np.zeros((k,n),np.int64);pick=np.zeros((k,n),np.int32)
    scores=np.zeros(k,np.float64);optical=np.zeros(k,np.float64);stats=np.zeros(8,np.int64)
    count=nbest_library()(n,a([e.x for e in evs],np.float64),a([e.staff for e in evs]),a([e.stem for e in evs]),
                          a([e.slot for e in evs]),a([e.group for e in evs]),a(skip,np.float64),a(first),a(ticks,np.int64),
                          a(ratio),a(value,np.float64),a(tuplet,np.float64),onset,known,likely,L,space,
                          a([C[x] for x in ORDER],np.float64),beam,k,max_offers,on,pick,scores,optical,stats)
    if count<0:raise ValueError('Invalid native K-best arguments')
    paths=[]
    for j in range(count):
        decoded=[copy(e) for e in evs]
        for h,e in enumerate(decoded):
            choice=int(pick[j,h]);e.skipped=choice<0
            if choice>=0:e.on=int(on[j,h]);e.duration,e.ratio=opts[h][choice][:2]
        number(decoded)
        out=[None]*len(original)
        for i,e in zip(ids,decoded):
            out[i]=dict(on=int(e.on) if not e.skipped else None,duration=int(e.duration) if not e.skipped else None,
                        ratio=e.ratio if not e.skipped else None,skipped=bool(e.skipped),staff=int(e.staff),
                        voice=int(e.voice) if not e.skipped else None)
        # Locate whole rests by the original fixed predicate rather than equality of copies.
        for i,e in enumerate(original):
            if out[i] is None:out[i]=dict(on=0,duration=L,ratio='none',skipped=False,staff=int(e.staff),voice=0)
        paths.append(dict(cost=float(scores[j]),optical=float(optical[j]),structural=float(scores[j]-optical[j]),events=out))
    keys=('offers','state_merges','history_merges','history_pruned','state_pruned','peak_nodes','truncated','returned')
    report=dict(zip(keys,map(int,stats)));flags=report['truncated'];report['truncated']=bool(flags & 1)
    report['work_limit_hit']=bool(flags & 2);report['invalid_limit']=bool(flags & 4)
    report['ordinary_pruning']=bool(report['state_pruned'] or report['history_pruned'] or (flags & 1 and not flags & 6))
    report['search_seconds']=time.perf_counter()-started
    return dict(paths=paths,stats=report,margin=paths[1]['cost']-paths[0]['cost'] if len(paths)>1 else None)

def number(evs):
    """Voice numbers for the writer: per staff, reused as soon as a voice has run out."""
    busy = defaultdict(dict)
    pairs = sorted((e for e in evs if e.shake and not e.skipped), key=lambda e: (e.staff, e.x))
    pairs = [(a, b) for a, b in zip(pairs, pairs[1:]) if a.shake[0] == 0 and b.shake[0] == 1 and b.on > a.on and a.staff == b.staff]
    first, second = {id(b): a for a, b in pairs}, {id(a): b for a, b in pairs}
    for e in sorted((e for e in evs if not e.skipped), key=lambda e: (e.on, -e.stem, e.x)):
        lanes = busy[e.staff]
        if id(e) in first:                                   # either chord of a tremolo is one voice's
            e.voice = first[id(e)].voice
            continue
        free = [v for v, end in lanes.items() if end <= e.on]
        want = 0 if e.stem > 0 else 1
        v = want if want in free or want not in lanes else min(free, default=len(set(range(8)) & set(lanes)))
        while v in lanes and lanes[v] > e.on:
            v += 1
        lanes[v] = max(e.on+e.duration, second[id(e)].on+second[id(e)].duration if id(e) in second else 0)
        e.voice = v
