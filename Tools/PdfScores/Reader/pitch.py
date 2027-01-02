"""What each notehead is called: its staff, its height on that staff, and the clef, key, accidental and octave line in force."""
from dataclasses import dataclass, field
from collections import defaultdict
import numpy as np
from dashes import octave_lines, settle
from layout import layout

SHARPS, FLATS = [3, 0, 4, 1, 5, 2, 6], [6, 2, 5, 1, 4, 0, 3]     # steps C=0 .. B=6, in signature order
SEMI = [0, 2, 4, 5, 7, 9, 11]
CLEF = dict(G2=34, F4=22, C3=28, C4=26, C1=32, G1=36, F3=24, C2=30, C5=24, F5=20)     # step number (7 per octave, C0 = 0) of the middle line
ALTER = dict(sharp=1, flat=-1, natural=0, dsharp=2, dflat=-2, natsharp=1, natflat=-1)

@dataclass(eq=False)
class Head:
    x: float; y: float; w: float; h: float; conf: float; kind: str
    box: tuple; dist: dict = field(default_factory=dict)         # probability of each printed value
    stem: str = '<na>'; dots: int = 0; grace: bool = False; slot: dict = field(default_factory=dict)
    system: int = -1; staff: int = -1; bar: int = -1; pos: int = 0; off: float = 0.; ledger: float = 1.
    clef: str = ''; step: int = 0; alter: int = 0; shift: int = 0; midi: int = 0; printed: object = None
    others: list = field(default_factory=list)                   # (staff, pos, score) not chosen

def iou(a, b):
    w, h = min(a[2], b[2]) - max(a[0], b[0]), min(a[3], b[3]) - max(a[1], b[1])
    if w <= 0 or h <= 0: return 0.
    i = w * h; return i / ((a[2]-a[0])*(a[3]-a[1]) + (b[2]-b[0])*(b[3]-b[1]) - i)

def unique(dets, thr):
    """One symbol per place. Overlapping boxes of a family vote on its class."""
    out = []
    for d in sorted(dets, key=lambda d: -d['conf']):
        o = next((o for o in out if iou(o['xyxy'], d['xyxy']) > thr), None)
        v = d.get('votes') or {d['cls']: d['conf']}
        if o:
            for k, c in v.items(): o['votes'][k] = o['votes'].get(k, 0) + c
        else: out.append({**d, 'votes': dict(v)})
    return out

def recentre(ink, box, sp, taken):
    """An oversized box holds a head somewhere: find the blob of its size."""
    x0, y0, x1, y1 = box; best = (-1, (x0 + x1) / 2, (y0 + y1) / 2); w, h = 1.25 * sp, .95 * sp
    for y in np.arange(y0 + h / 2, y1 - h / 2 + 1, 2):
        for x in np.arange(x0 + w / 2, x1 - w / 2 + 1, 2):
            if any(abs(x - a) < .6 * sp and abs(y - b) < .6 * sp for a, b in taken): continue
            a, b, c, d = int(x - w * .4), int(y - h * .4), int(x + w * .4), int(y + h * .4)
            v = ink.m[b:d, a:c].mean() if d > b and c > a else 0
            if v > best[0]: best = (v, x, y)
    return best[1], best[2]

THICK, ONE_SIDED, INNER = .5, .3, 5.5                          # ledger lines: staff spaces, staff spaces, half spaces

def ledgers(ink, staff, head, pos):
    """How many of the ledger lines this reading needs are really there, and where the last one is."""
    if abs(pos) < 6: return 1., None
    sp = staff.at(head.x)[1]; sign = 1 if pos > 0 else -1; need = range(6, abs(pos) + 1, 2); found = 0; y = staff.y(head.x, 4 * sign); last = None
    hw = max(head.w, sp) / 2; reach = int(.34 * sp); wide = reach + int(.3 * sp); inner = abs(staff.pos(head.x, head.y) + .09) < INNER
    for k in need:
        guess = y - sign * sp; v, both = [], []
        for d in range(-wide, wide + 1):
            q = guess + d; l, r = ink.across(q, head.x - hw - .3 * sp, head.x - hw - .06 * sp), ink.across(q, head.x + hw + .06 * sp, head.x + hw + .3 * sp)
            near = min(ink.across(q, head.x - hw - .15 * sp, head.x - hw - .03 * sp), ink.across(q, head.x + hw + .03 * sp, head.x + hw + .15 * sp))
            c, two = max(l, r, .95 * near), near > .6
            if abs(q - head.y) > .75 * sp: under = ink.across(q, head.x - .45 * sp, head.x + .45 * sp); c = max(c, under); two = two or under > .9
            v.append(c); both.append(two)
        def runs(lo, hi, most, clear):
            """The middle of every black run near to where the line should be. Ink on one side only may be an accidental or the next head, so a line through both sides goes first."""
            out, d = [], lo
            while d < hi:
                if v[d] > .6:
                    e = d
                    while e + 1 < hi and v[e + 1] > .6: e += 1
                    mid = (d + e) / 2 - wide; two = any(both[d:e + 1])
                    if e - d + 1 <= most * sp and abs(mid) <= reach and (not clear or d > lo and e < hi - 1) and (two or k > 6 or not inner):
                        out.append((abs(mid) + (0 if two else ONE_SIDED * sp), mid, max(v[d:e + 1])))
                    d = e
                d += 1
            return out
        # Some plates have ledger lines as thick as a third of a space or more. They need two clear edges.
        seen = runs(wide - reach, wide + reach + 1, .36, False) or runs(0, len(v), THICK, True)
        if seen: _, d, c = min(seen); y = guess + d; found += min(1., c / .8); last = (k * sign, y)
        else: y = guess; found += .5 if max(v[wide - reach:wide + reach + 1]) > .6 else 0       # a blob: another head of the chord hides the line
    return found / len(need), last

def place(ink, system, h):
    """Weigh every staff of the system for one head."""
    S = system.staves; out = []
    for s in S:
        if h.x < s.x0 - 2 * s.space or h.x > s.x1 + 2 * s.space: continue
        p = s.pos(h.x, h.y) + .09; pos = int(round(p))
        if abs(pos) > 22: continue
        support, last = ledgers(ink, s, h, pos)
        if last and abs(last[0] - pos) <= 2:                      # old plates space ledger lines unlike the staff
            sp = s.at(h.x)[1]; p2 = last[0] + (last[1] - h.y) / (sp / 2) + .09
            if abs(p2 - p) < 1.3: p = p2; pos = int(round(p))
        n = max(0, (abs(pos) - 4) // 2)
        cost = 3.2 * (1 - support) * min(n, 3) + .10 * max(0, abs(pos) - 5) + .3 * abs(p - pos)
        # a head cannot belong to a staff on the far side of another staff
        for o in S:
            if o is not s and (o.mid() - s.mid()) * (h.y - o.mid()) > 0: cost += 4
        out.append((cost, s.row, pos, p - pos, support))
    return sorted(out)

def heads(ink, systems, dets, floor=.3, trace=None):
    raw = [d for d in dets if d['cls'].startswith('note_') and d['conf'] > .08]; H = []
    if trace:
        for d in dets:
            if d['cls'].startswith('note_') and d['conf'] <= .08:
                trace('head_screen', d, 'below floor .08', floor=floor)
    if not systems: return H
    allst = [(s, i) for i, y in enumerate(systems) for s in y.staves]
    distinct = unique(raw, .4)
    if trace:
        for d in raw:
            if not any(d['xyxy'] == q['xyxy'] for q in distinct):
                trace('head_screen', d, 'merged overlapping note box', floor=floor)
    for d in distinct:
        if d['conf'] < floor:
            if trace: trace('head_screen', d, 'below requested confidence floor', floor=floor)
            continue
        x0, y0, x1, y1 = d['xyxy']; x, y = (x0 + x1) / 2, (y0 + y1) / 2; a = d['attrs']
        s, sy = min(allst, key=lambda q: abs(q[0].mid() - y) + (0 if q[0].x0 - 40 < x < q[0].x1 + 40 else 1e4)); sp = s.at(x)[1]
        t = sum(d['votes'].values()); dist = {k[5:]: v / t for k, v in d['votes'].items()}
        h = Head(x, y, x1 - x0, y1 - y0, d['conf'], d['cls'][5:], (x0, y0, x1, y1), dist, a.get('stem_dir', '<na>'),
                 0 if a.get('dots', '<na>') == '<na>' else int(a['dots']), a.get('grace', '<na>') != '<na>', d.get('attr_dist', {}).get('voice_slot', {}))
        h.system = sy; H.append(h)
    # sizes, and a second look at boxes that are far too large
    for h in H:
        sp = systems[h.system].staves[0].space
        # Most ink is no guide to the middle of a hollow head: it leads onto the nearest staff line.
        inside = min(abs(s.pos(h.x, h.y)) for s in systems[h.system].staves) < 5
        if h.h > (2. if inside and h.kind in ('half', 'whole') else 1.5) * sp or h.w > 2.2 * sp:
            h.x, h.y = recentre(ink, h.box, sp, [(o.x, o.y) for o in H if o is not h and o.system == h.system]); h.w, h.h = 1.25 * sp, sp
    out = []
    for h in sorted(H, key=lambda h: -h.conf):
        sp = systems[h.system].staves[0].space
        if any(abs(o.x - h.x) < .45 * sp and abs(o.y - h.y) < .3 * sp and o.system == h.system for o in out):
            if trace: trace('head_screen', h, 'near higher-confidence accepted centre', floor=floor)
            continue
        c = place(ink, systems[h.system], h)
        # the system above or below may explain a head in the gap between two systems better
        for j in (h.system - 1, h.system + 1):
            if 0 <= j < len(systems):
                e = place(ink, systems[j], h)
                if e and (not c or e[0][0] + .3 < c[0][0]): c = e; h.system = j
        if not c:
            if trace: trace('head_screen', h, 'no eligible staff position', floor=floor)
            continue
        cost, h.staff, h.pos, h.off, h.ledger = c[0]; h.others = [(q[1], q[2], q[0] - cost) for q in c[1:]]
        bars = systems[h.system].bars; h.bar = int(np.clip(np.searchsorted(bars, h.x) - 1, 0, max(0, len(bars) - 2)))
        out.append(h)
        if trace: trace('staff_position', h, 'lowest geometric cost', floor=floor, eligible=[list(q) for q in c])
    return sorted(out, key=lambda h: (h.system, h.bar, h.x))

def nearest(systems, x, y, reach=9):
    """(system, staff, half-space position) of a symbol that sits on or beside a staff."""
    best = None
    for i, sy in enumerate(systems):
        for s in sy.staves + sy.ossia:
            if s.x0 - 3 * s.space < x < s.x1 + 3 * s.space:
                p = s.pos(x, y)
                if abs(p) < reach and (best is None or abs(p) < abs(best[2])): best = (i, s.row if s in sy.staves else -1, p)
    return best if best and best[1] >= 0 else None

def fifths(name):
    if name == '0': return 0
    return int(name[:-1]) * (1 if name[-1] == 's' else -1)

def signs(systems, dets):
    """Per system: clefs [(x, staff, name, right edge)], key votes [(x0, x1, staff, {fifths: weight})], meters [(x, num, den, staff)]."""
    clefs, keys, meters = defaultdict(list), defaultdict(list), defaultdict(list)
    for d in unique([d for d in dets if d['cls'].startswith('clef_') and d['conf'] > .2], .3):
        x0, y0, x1, y1 = d['xyxy']; n = d['cls'][5:].split('_')[0]
        if n not in CLEF or d['conf'] < .35: continue
        q = nearest(systems, (x0 + x1) / 2, (y0 + y1) / 2, 6)
        if q: clefs[q[0]].append(((x0 + x1) / 2, q[1], n, x1))
    for d in unique([d for d in dets if d['cls'].startswith('keySig_') and d['conf'] > .05], .3):
        x0, y0, x1, y1 = d['xyxy']; q = nearest(systems, (x0 + x1) / 2, (y0 + y1) / 2, 7)
        if q: keys[q[0]].append((x0, x1, q[1], {fifths(k[7:]): v for k, v in d['votes'].items()}))
    for d in unique([d for d in dets if d['cls'].startswith('meterSig_') and d['conf'] > .3], .3):
        x0, y0, x1, y1 = d['xyxy']; q = nearest(systems, (x0 + x1) / 2, (y0 + y1) / 2, 5); n = d['cls'].split('_')[1:]
        if q and 'x' not in n: meters[q[0]].append(((x0 + x1) / 2, int(n[0]), int(n[1]), q[1]))
    return clefs, keys, meters

def key_timeline(L, change=1.2, blank=0.):
    """L: [(system, key votes)] through the whole document. Returns per system [(x, fifths)].

    What each line prints at its start is decided together, as one path through all lines; a new key that is
    also printed in the line before, at a bar line or as a warning at its end, costs less. With blank, a line that opens
    without any trace of a signature speaks for none."""
    K = range(-7, 8); n = len(L); E = np.zeros((n, 15)); mid = []; spare = []
    for i, (sy, votes) in enumerate(L):
        s = sy.staves[0]; sp = s.space; groups = []
        for x0, x1, r, v in sorted(votes, key=lambda k: k[0]):
            if x0 < s.x0 + 9 * sp:
                for k, c in v.items(): E[i, k + 7] += c / len(sy.staves) * 2
            elif groups and x0 < groups[-1][1] + .5 * sp: groups[-1][1] = max(groups[-1][1], x1); groups[-1][2].append((r, v))
            else: groups.append([x0, x1, [(r, v)]])
        G, loose = [], []
        for x0, x1, g in groups:
            w = np.zeros(15)
            for r, v in g:
                for k, c in v.items(): w[k + 7] += c
            # a change stands just after a bar line
            if any(-1.5 * sp < x0 - b < 6.5 * sp for b in sy.bars[1:]) and (len({r for r, _ in g}) * 2 >= len(sy.staves) or w.max() > .8): G.append((x0, x1, w))
            elif w.max() > .15: loose.append((x0, x1, w))
        if blank and not E[i].any(): E[i, 7] += blank
        mid.append(G); spare.append(loose)
    S = np.full((n, 15), -1e9); P = np.zeros((n, 15), int); S[0] = E[0] - .3 * (np.arange(15) != 7)
    for i in range(1, n):
        seen = sum((np.minimum(1.1, 2.2 * w) for _, _, w in mid[i-1]), np.zeros(15))
        again = np.minimum(1., sum((w for _, _, w in mid[i-1]), np.zeros(15))) * blank     # nobody prints the key in force again: it is being cancelled
        for k in range(15):
            c = S[i-1] - change * (np.arange(15) != k); c += (seen[k] + again) * (np.arange(15) != k); P[i, k] = c.argmax(); S[i, k] = c.max() + E[i, k]
    path = [int(S[-1].argmax())]
    for i in range(n - 1, 0, -1): path.append(int(P[i, path[-1]]))
    path = path[::-1]; out = []
    for i in range(n):
        at = [(-1e9, path[i] - 7)]; cur = path[i]; nxt = path[i+1] if i + 1 < n else None
        if nxt is not None and nxt != cur and not any(w[nxt] > .04 for _, _, w in mid[i]) and spare[i]:
            x0 = spare[i][-1][0]; sp = L[i][0].staves[0].space       # the next line opens in a new key, and a signature stands inside this one
            if x0 < L[i][0].bars[-1] - 4 * sp: at.append((x0, nxt - 7)); out.append(at); continue
        for g, (x0, x1, w) in enumerate(mid[i]):
            v = w.copy(); v[cur] = 0
            if blank and nxt is not None and nxt != cur and w[cur] > .5 and g == len(mid[i]) - 1 and v.max() < .5: at.append((x0, nxt - 7)); cur = nxt; continue
            if nxt is not None and g == len(mid[i]) - 1: v[nxt] += .5 if nxt != cur and w[nxt] > .04 else 0
            k = int(v.argmax()); last = g == len(mid[i]) - 1
            if k != cur and (v[k] > .7 or last and nxt == k and nxt != cur or v[k] > .3 and v[k] > 2 * w[cur] and not (last and nxt == cur)): at.append((x0, k - 7)); cur = k
        out.append(at)
    return out

def gathered(dets, sp):
    """Boxes of one accidental that the scales drew too differently to be merged. Their shares of the vote belong together."""
    out = []
    for d in sorted((d for d in dets if d['cls'].startswith('accid_')), key=lambda d: -d['conf']):
        x, y = (d['xyxy'][0] + d['xyxy'][2]) / 2, (d['xyxy'][1] + d['xyxy'][3]) / 2
        o = next((o for o in out if o['cls'] == d['cls'] and abs((o['xyxy'][0] + o['xyxy'][2]) / 2 - x) < .35 * sp
                  and abs((o['xyxy'][1] + o['xyxy'][3]) / 2 - y) < .35 * sp), None)
        if o: o['conf'] = min(1., o['conf'] + d['conf'])
        else: out.append(dict(d))
    return out

def digit(d, sp):
    """A fingering beside a head, mistaken for a sharp. A sharp is at least half as high again as it is wide, a double sharp about square."""
    x0, y0, x1, y1 = d['xyxy']; w, h = x1 - x0, y1 - y0
    return d['cls'] == 'accid_sharp' and h < 1.5 * w and h < 1.8 * sp or d['cls'] == 'accid_dsharp' and h > 1.25 * w and d['conf'] < .75

def separate_natural_flat(signs, sp):
    """An independently observed natural overlaps a wide, uncertain flat box.
    Trim only the shared left portion; retain both printed signs for their
    individual heads rather than convert the whole box into a double flat.
    """
    for a in signs:
        if a['cls'] != 'accid_flat' or a['conf'] < .65:
            continue
        l,t,r,b=a['xyxy']; votes=a.get('votes', {})
        flat,double=votes.get('accid_flat',0.),votes.get('accid_dflat',0.)
        if not (1.28*sp < r-l < 1.85*sp and 1.7*sp < b-t < 3*sp and flat>=double>=.20 and flat-double<.16):
            continue
        candidates=[]
        for n in signs:
            if n['cls']!='accid_natural' or n['conf']<.80:continue
            nl,nt,nr,nb=n['xyxy']
            overlap=nr-l
            if (.25*sp<l-nl<.75*sp and .23*sp<overlap<.65*sp and
                .55*sp<r-nr<1.23*sp and abs(nt-t)<.23*sp and abs(nb-b)<.35*sp):
                candidates.append(n)
        if len(candidates)==1:
            a['xyxy']=[candidates[0]['xyxy'][2],t,r,b]
    return signs


def accidentals(dets, sp, floor=.35, squiggle=0., gather=False, separate_signs=True):
    """[(alteration, x0, y, x1, conf)], with two flats side by side read as one double flat.
    A sign lying on a rolled chord's wavy line can be asked for more confidence."""
    if gather: dets = [d for d in dets if not d['cls'].startswith('accid_')] + gathered(dets, sp)
    waves = [d['xyxy'] for d in dets if d['cls'] == 'arpeg' and d['conf'] > .3] if squiggle else []
    A = [dict(d) for d in unique([d for d in dets if d['cls'].startswith('accid_') and d['conf'] > min(.2, floor)], .5) if d['cls'][6:] in ALTER and not digit(d, sp)]
    if separate_signs:separate_natural_flat(A,sp)
    F = sorted((d for d in A if d['cls'] == 'accid_flat'), key=lambda d: d['xyxy'][0]); gone = set()
    for i, a in enumerate(F):
        p = a['xyxy']
        if id(a) in gone: continue
        # some plates print one flat this large, but then it is as slender as any
        if p[2] - p[0] > 1.25 * sp and (p[2] - p[0] > .6 * (p[3] - p[1]) or 'accid_dflat' in a.get('votes', ())): a['cls'] = 'accid_dflat'; continue
        for b in F[i+1:]:
            q = b['xyxy']
            if id(b) not in gone and .4 * sp < q[0] - p[0] < 1.05 * sp and abs(q[1] - p[1]) < .22 * sp:
                a['cls'] = 'accid_dflat'; a['conf'] = max(a['conf'], b['conf']); a['xyxy'] = [p[0], min(p[1], q[1]), q[2], max(p[3], q[3])]; gone.add(id(b)); break
    out = []; doubles = [d['xyxy'] for d in A if d['cls'] == 'accid_dflat']
    for d in A:
        x0, y0, x1, y1 = d['xyxy']
        if id(d) in gone or d['conf'] < floor: continue
        if d['conf'] < squiggle and any(q[0] - .1 * sp < (x0 + x1) / 2 < q[2] + .1 * sp and q[1] - .3 * sp < (y0 + y1) / 2 < q[3] + .3 * sp for q in waves): continue
        if d['cls'] == 'accid_flat' and any(min(x1, q[2]) - max(x0, q[0]) > .6 * (x1 - x0) and abs(y0 - q[1]) < .3 * sp for q in doubles): continue
        a = ALTER[d['cls'][6:]]; out.append((a, x0, y0 + .72 * (y1 - y0) if a < 0 or 'flat' in d['cls'] else (y0 + y1) / 2, x1, d['conf']))
    return out

@dataclass(eq=False)
class Page:
    systems: list; heads: list; lines: list; dets: list; width: int = 0; height: int = 0
    keys: list = field(default_factory=list); meters: dict = field(default_factory=dict)

def read_page(gray, dets, supported=False):
    ink, Y = layout(gray, dets, supported); H = heads(ink, Y, dets)
    return Page(Y, H, octave_lines(ink, Y, dets, H), dets, ink.w, ink.h)

def paired_natural(hs, weak, flats, sp):
    """Two staggered adjacent heads, a flat and a faint natural beside it.
    Require distinct sign columns in the same order as the pitches.
    """
    for x0, y0, x1, y1 in weak:
        y = (y0+y1)/2
        if not 2*sp < y1-y0 < 4*sp or not .4*sp < x1-x0 < 1.25*sp:
            continue
        for h in hs:
            if h.printed is not None or abs(h.y-y) > .25*sp or not sp < h.x-x1 < 2.5*sp:
                continue
            if any(o.bar == h.bar and o.printed == -1 and o.pos == h.pos-1
                   and .7*sp < o.x-h.x < 1.6*sp and abs(o.y-h.y-.5*sp) < .25*sp
                   and x1-.2*sp < left < x1+.5*sp and abs(cy-o.y) < .25*sp
                   for o, left, cy in flats):
                h.printed = 0


def namesakes(h, a, owned):
    """Whether another head of the bar has this sign at the same note, in any octave."""
    return any(o is not h and o.printed == a and o.bar == h.bar and not o.grace and (o.step - h.step) % 7 == 0 for _, hs, _ in owned for o in hs)


def seconds(owned, keys, accs):
    """Two notes a step apart stand side by side, and a sign between their heights is no nearer to one for standing closer to it.

    It goes to the note that it changes and that has the same sign in another octave, where its height leaves both open."""
    for s, hs, mine in owned:
        sp = s.space
        for _, j, _, a, x0, y in mine:
            u = hs[j]
            if u.printed != a or u.grace or sum(abs(b[2] - y) < .8 * sp and abs(b[1] - x0) < 1.5 * sp for b in accs) > 1: continue
            w = next((h for h in hs if h.printed is None and not h.grace and abs(h.pos - u.pos) == 1 and h.bar == u.bar and abs(h.x - u.x) < 1.7 * sp and abs(h.y - y) < .45 * sp), None)
            if w is None: continue

            def doubt(h):
                f = [v for x, v in keys if x <= h.x][-1]; n = h.step % 7
                before = [o for o in hs if o.printed is not None and o.step == h.step and o.bar == h.bar and o.x < h.x - .3 * sp]
                now = max(before, key=lambda o: o.x).printed if before else 1 if n in SHARPS[:max(0, f)] else -1 if n in FLATS[:max(0, -f)] else 0
                return 2 * abs(h.y - y) / sp, .25 * (now == a) + .15 * (not namesakes(h, a, owned))
            far, other = doubt(u); near, more = doubt(w)
            # height alone has to be clear: old plates and faint scans place a sign a tenth of a space off
            if near + more < far + other and (more < other or near < far - .2): u.printed, w.printed = None, a


TRACE = .1                                           # a sign this doubtful counts where the same note has it in another octave


def traces(owned, faint, keys=(), context=False):
    """Signs the detector half saw, in front of a note whose surroundings have the same sign for certain.

    In the bar itself another octave of the note is enough. Beyond the bar, a passage that raises or lowers a note goes on
    doing so: the leading note of a borrowed chord comes back with its sign, and moves on by a half step. So a faint sign
    also counts where the same note has it within a few bars and the line then moves on in the sign's own direction. The
    faint ink has to be there. A note without any is never changed."""
    found = []
    for s, hs, _ in owned:
        sp = s.space
        for a, x0, y, x1, conf in faint:
            near = [h for h in hs if h.printed is None and not h.grace and x1 - .2 * sp < h.x < x1 + 2.4 * sp and abs(h.y - y) < .4 * sp]
            if near:
                h = min(near, key=lambda h: 2 * abs(h.y - y) + .22 * (h.x - x1))
                if namesakes(h, a, owned) or context and abs(h.y - y) < LEVEL * sp and (recurs(h, a, owned) + leads(h, a, hs, keys, sp) >= 1 + (conf < HALF)): found.append((h, a))
    for h, a in found: h.printed = a


NEARBY, HALF, LEVEL = 4, .2, .25                     # bars in which a sign that comes back speaks for a faint one, the confidence below which both hints are needed,
                                                     # and how far off the height of its note such a sign may stand


def recurs(h, a, owned):
    """Whether the same note, in any octave, has this sign for certain in a bar close by."""
    return any(o.printed == a and abs(o.bar - h.bar) <= NEARBY and not o.grace and (o.step - h.step) % 7 == 0 for _, hs, _ in owned for o in hs if o is not h)


def usual(step, x, keys):
    f, n = [v for at, v in keys if at <= x][-1], step % 7
    return 1 if n in SHARPS[:max(0, f)] else -1 if n in FLATS[:max(0, -f)] else 0


def leads(h, a, hs, keys, sp):
    """Whether the note goes on by a half step in the direction in which the sign moves it, as a leading note does."""
    if not keys: return False
    way = a - usual(h.step, h.x, keys)
    if not way: return False
    way = 1 if way > 0 else -1
    after = sorted((o for o in hs if not o.grace and h.x + .8 * sp < o.x < h.x + 12 * sp), key=lambda o: o.x)
    for o in after[:6]:
        if o.step == h.step + way:
            b = o.printed if o.printed is not None else usual(o.step, o.x, keys)
            return (SEMI[o.step % 7] + b - SEMI[h.step % 7] - a) * way % 12 == 1
        if o.step == h.step: continue
    return False


def octaves(hs, sp):
    """Two notes an octave apart in one chord are one note twice. A sign lost or left out at one of them is that of the other."""
    for h in hs:
        if h.printed is not None or h.grace: continue
        mate = next((o for o in hs if o.printed is not None and not o.grace and o.bar == h.bar and abs(o.step - h.step) in (7, 14) and abs(o.x - h.x) < .4 * sp
                     and getattr(o, 'line', None) is not None and o.line is getattr(h, 'line', None)), None)
        if mate is None: continue
        # in a filled chord that repeats both notes, one of them may move on while the other stays: no sign, no change
        last = max((o.x for o in hs if o.bar == h.bar and not o.grace and o.x < h.x - .6 * sp), default=None)
        prior = {o.step for o in hs if last is not None and o.bar == h.bar and not o.grace and abs(o.x - last) < .4 * sp}
        filled = any(min(h.step, mate.step) < o.step < max(h.step, mate.step) and abs(o.x - h.x) < .4 * sp for o in hs if o.bar == h.bar and not o.grace)
        if filled and {h.step, mate.step} <= prior: continue
        # a sign that this height had before in the bar stays in force
        if not any(o.printed is not None and o.step == h.step and o.bar == h.bar and o.x < h.x for o in hs): h.echo = mate.printed


def before_ottava_digit(h, heads, dets, a, b, direction, score, sp):
    """Do not capture a distinct preceding head in the start tolerance
    when a strong measured sign and its independent detector box both
    begin to its right. Keep aligned or shared-stem chord members together.
    """
    if score < 1.4 or not .3*sp < a-h.x < .5*sp:
        return False
    sign = 'octave_8a' if direction>0 else 'octave_8b'
    if not any(d['cls']==sign and d['conf']>=.3 and
               abs(d['xyxy'][0]-a)<.4*sp and d['xyxy'][0]-h.x>.2*sp and
               min(d['xyxy'][2],b)-max(d['xyxy'][0],a)>.65*(b-a)
               for d in dets):
        return False
    if any(q is not h and (abs(q.x-h.x)<.8*sp or (h.line and q.line is h.line))
           and q.x>=a-.3*sp for q in heads):
        return False
    return any(a<=q.x<=a+4*sp and q.x-h.x>1.3*sp for q in heads)


def name_all(pages, blank=0., floor=.35, squiggle=0., gather=False, dashed=(.6, .3), separate_signs=True, context=False):
    """Fill in clef, step, alteration, octave and MIDI pitch of every head, with what carries over from page to page."""
    pages = [p for p in pages if p.systems]; G = [signs(p.systems, p.dets) for p in pages]
    L = [(sy, g[1].get(i, [])) for p, g in zip(pages, G) for i, sy in enumerate(p.systems)]
    if not L: return
    T = key_timeline(L, blank=blank); held_clef = {}; carry = False; k = 0
    for p, (clefs, _, meters) in zip(pages, G):
        Y, H, D = p.systems, p.heads, p.dets; p.lines, carry = settle(p.lines, Y, carry, *dashed); lines = p.lines; keys = p.keys = T[k:k + len(Y)]; k += len(Y); p.meters = meters
        accs = accidentals(D, float(np.median([s.space for y in Y for s in y.staves])), floor, squiggle, gather, separate_signs) if Y else []; by = defaultdict(list)
        faint = [a for a in accidentals(D, float(np.median([s.space for y in Y for s in y.staves])), TRACE, squiggle, gather, separate_signs) if a[4] < floor] if Y else []
        weak = [d['xyxy'] for d in D if d['cls'] == 'accid_natural' and .2 < d['conf'] < floor]
        for h in H: by[h.system, h.staff].append(h)
        for i, sy in enumerate(Y):
            owned = []
            for s in sy.staves:
                hs = by[i, s.row]; sp = s.space; low = len(sy.staves) - 1 - s.row          # with a different number of staves, match from the bottom
                C = sorted((x, n) for x, r, n, _ in clefs.get(i, []) if r == s.row); first = [c for c in C if c[0] < s.x0 + 6 * sp]
                times = [(-1e9, first[0][1] if first else held_clef.get(low, 'F4' if low == 0 else 'G2'))] + [c for c in C if not (first and c == first[0])]
                held_clef[low] = times[-1][1]
                for h in hs: h.clef = [n for x, n in times if x <= h.x + .3 * sp][-1]; h.step = CLEF[h.clef] + h.pos; h.printed = h.echo = None; h.shift = 0
                mine = []
                for a, x0, y, x1, conf in accs:
                    if not s.x0 < x0 < s.x1 + sp: continue
                    c = [(abs(h.y - y) / sp * 2 + max(0, h.x - h.w / 2 - x1) / sp * .22, j) for j, h in enumerate(hs) if h.x > x1 - .2 * sp and h.x - x1 < 4.5 * sp and abs(h.y - y) < .55 * sp]
                    if c: mine.append((*min(c), -conf, a, x0, y))
                for c, j, _, a, *_ in sorted(mine):
                    if hs[j].printed is None: hs[j].printed = a
                owned.append((s, hs, mine))
            seconds(owned, keys[i], accs); traces(owned, faint, keys[i], context)
            for s, hs, mine in owned:
                sp = s.space
                if weak:
                    flats = [(hs[j], x0, y) for _, j, _, a, x0, y in mine if a == -1]
                    if flats:
                        paired_natural(hs, weak, flats, sp)
                octaves(hs, sp)
                held, bar = {}, -1
                for h in sorted(hs, key=lambda h: (h.bar, h.x)):
                    if h.bar != bar: held, bar = {}, h.bar
                    f = [v for x, v in keys[i] if x <= h.x][-1]; n = h.step % 7
                    if h.printed is not None: held[h.step] = h.printed
                    elif getattr(h, 'echo', None) is not None: held[h.step] = h.echo
                    h.alter = held.get(h.step, 1 if n in SHARPS[:max(0, f)] else -1 if n in FLATS[:max(0, -f)] else 0)
                for si, r, a, b, o, score in lines:
                    if (si, r) == (i, s.row):
                        for h in hs:
                            if a - .5 * sp < h.x < b + .3 * sp and (h.pos > -7 if o > 0 else h.pos < 7) and not before_ottava_digit(h, hs, D, a, b, o, score, sp): h.shift = o
                for h in hs: h.midi = 12 * (h.step // 7 + 1) + SEMI[h.step % 7] + h.alter + 12 * h.shift
