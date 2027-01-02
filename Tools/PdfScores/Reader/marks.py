"""What a page says besides its notes: bar lines, endings, clefs, beams, slurs, articulations, dynamics.

The detector finds these signs and the reader used to drop them. Here every sign is tied to the bar, chord or moment it
belongs to, so that the score can be set again as it was printed. Nothing in this file changes a pitch or a rhythm."""
from collections import defaultdict
from dataclasses import dataclass, field
import cv2
import numpy as np
import jumps, pdfpages, segno, sweep, words
from clock import Q

FLAGS = {'eighth': 1, '16th': 2, '32nd': 3, '64th': 4, '128th': 5}
ARTIC = {'artic_stacc': 'staccato', 'artic_acc': 'accent', 'artic_marc': 'strong-accent', 'artic_ten': 'tenuto',
         'artic_stacciss': 'staccatissimo'}
RULE = dict(artic=.35, artic_x=.95, artic_y=3.6, fermata=.35, arpeg=.35, slur=.3, slur_x=2.6, slur_y=6., dynam=.35,
            hairpin=.4, pedal=.35, release=.1, ornament=.35, bar=.35, clef=.35,
            beam_hole=.35, beam_share=.86, beam_gap=.5, sweep=4., waves=1, vees=2.5, turns=1, words_up=9., words_down=6., tuplet=.15, tuplet_cost=2.5, slur_faint=.12, slur_cost=4.5, slur_cross=1.5, slur_dx=.75, slur_dy=.3, arc=.5, arc_faint=.9, blank=.2, blank_tall=.32, stub=1)


@dataclass(eq=False)
class Chord:
    """An event, or a chord of small notes, with its place on the page."""
    bar: int                                         # through the document
    system: int
    staff: int
    x: float
    top: float                                       # its outer heads
    low: float
    way: int = 0
    tip: float = 0.
    on: int = 0                                      # ticks from the bar line
    event: object = None
    heads: list = field(default_factory=list)
    line: object = None
    small: bool = False
    # what was found
    artic: dict = field(default_factory=dict)        # name -> above
    ornaments: list = field(default_factory=list)    # (name, attributes, above)
    fermata: int = 0
    arpeggio: object = None                          # number of a wavy line, shared by the staves it crosses
    slurs: list = field(default_factory=list)        # (number, 'start' or 'stop', above)
    beams: list = field(default_factory=list)        # one word per level
    strokes: int = 0                                 # through the stem
    shaken: str = ''                                 # 'start' or 'stop' of a tremolo between two chords
    tuplet: list = field(default_factory=list)       # (start or stop, bracket)
    main: object = None                              # the chord small notes lead to
    slash: bool = False
    after: bool = False                              # small notes that end a bar instead of leading into a note
    place: object = None                             # of a rest: staff spaces above where it usually stands

    def edge(self, above):
        """Outermost ink of the chord on one side."""
        if above:
            return min(self.top, self.tip) if self.way > 0 and self.tip else self.top
        return max(self.low, self.tip) if self.way < 0 and self.tip else self.low


@dataclass(eq=False)
class Bar:
    repeat_start: bool = False
    repeat_end: bool = False
    style: str = ''                                  # of the right edge
    ending: list = field(default_factory=list)       # [(numbers, 'start' | 'stop' | 'discontinue')]
    clefs: list = field(default_factory=list)        # (ticks, staff, name)
    directions: list = field(default_factory=list)   # (ticks, staff, kind, value, above, height in spaces over the top line)
    width: float = 0.
    blank: list = field(default_factory=list)        # staves where nothing at all is printed, not even a rest


def ink_of(png, page):
    """The page as the geometry saw it, dark is 1."""
    gray = pdfpages.picture(png)
    k = getattr(page, 'zoom', 1)
    if k != 1:
        gray = cv2.resize(gray, None, fx=k, fy=k, interpolation=cv2.INTER_CUBIC)
    from layout import Ink
    return Ink(gray).m


def shapes_of(mask, page, what):
    staves = [s for sy in page.systems for s in sy.staves]
    sp = float(np.median([s.space for s in staves]))
    if what == 'blank':
        return blanks(mask, page, sp)
    if what == 'segno':
        return segno.find(mask, page)
    return sweep.arcs(mask, staves, sp, RULE['sweep']) if what == 'arcs' else getattr(sweep, what)(mask, staves, sp)


def blanks(mask, page, sp, rule=RULE):
    """{(line of music, bar, staff)} with nothing on the staff but its lines."""
    m = sweep.bare(mask, [s for sy in page.systems for s in sy.staves], sp).astype(np.uint8)
    m = cv2.morphologyEx(m, cv2.MORPH_OPEN, np.ones((max(2, round(rule['blank_tall']*sp)), 1), np.uint8))   # what is left of thick or wavy lines
    out = set()
    for i, sy in enumerate(page.systems):
        for k, s in enumerate(sy.staves):
            for j, (a, b) in enumerate(zip(sy.bars, sy.bars[1:])):
                # The clef and the signatures at the head of a line stand left of the middle, a rest of the whole bar in it.
                a, b = a+max(.7*s.space, (b-a)*.4 if j == 0 else 0), b-.7*s.space
                if b-a < 2*s.space:
                    continue
                x = np.arange(int(a), int(b)+1)
                y = np.array([s.y(v, 0) for v in x])
                top = int(y.min()-2.4*s.space)
                box = m[max(0, top):int(y.max()+2.4*s.space), x[0]:x[-1]+1]
                n, _, stats, _ = cv2.connectedComponentsWithStats(box, connectivity=8)
                if n < 2 or stats[1:, cv2.CC_STAT_AREA].max() < rule['blank']*s.space**2:
                    out.add((i, j, k))
    return out


def look(png, page):
    """All that marks need from the picture of one page, so that pages can be looked at side by side."""
    if not page.systems:
        return None
    mask = ink_of(png, page)
    return np.packbits(mask > 0), mask.shape, {k: shapes_of(mask, page, k) for k in ('arcs', 'waves', 'vees', 'turns', 'blank', 'segno')}


def middle(d):
    l, t, r, b = d['xyxy']
    return (l+r)/2, (t+b)/2


class Page:
    """Chords of one page by line of music, and the moments they mark."""
    def __init__(self, page, first, evs, L, mask=None, seen=None):
        self.page, self.first, self.L, self.mask, self.found = page, first, L, mask, dict(seen or {})
        self.chords = defaultdict(list)
        self.bars = {}
        self.number = {}
        n = first
        for i, sy in enumerate(page.systems):
            sp = sy.staves[0].space
            small = [h for h in page.heads if h.grace and h.system == i]
            for j in range(len(sy.bars)-1):
                self.number[i, j] = n
                self.bars[n] = Bar(width=(sy.bars[j+1]-sy.bars[j])/sp)
                for e in evs[n]:
                    if e.heads:
                        ys = [h.y for h in e.heads]
                        line = next((h.line for h in e.heads if getattr(h, 'line', None)), None)
                        c = Chord(n, i, e.staff, e.x, min(ys), max(ys), e.stem, on=e.on, event=e, heads=e.heads, line=line)
                        reach = {3: 1, 4: 1.7, 5: 2.4}.get(0, 0)
                        c.tip = line.tip if line and line.way == e.stem else (c.top-(3.3+reach)*sp if e.stem > 0 else c.low+(3.3+reach)*sp if e.stem < 0 else 0)
                    else:
                        y = sy.staves[e.staff].y(e.x, 0)
                        box = e.rest_box
                        c = Chord(n, i, e.staff, e.x, box[1] if box else y-sp, box[3] if box else y+sp, on=e.on, event=e)
                        self.stand(c, sy.staves[e.staff])
                    self.chords[i].append(c)
                n += 1
            self.graces(i, small, sp)
            self.chords[i].sort(key=lambda c: (c.x, c.staff))
        self.last = n

    def seen(self, what):
        """Shapes that sweep.py finds in the ink of the page: arcs, waves, vees or turns."""
        if what not in self.found:
            self.found[what] = shapes_of(self.mask, self.page, what)
        return self.found[what]

    def stand(self, c, s):
        """How far a rest is moved out of the way of another voice, in whole spaces."""
        near = [d for d in self.page.dets if d['cls'].startswith('rest_') and d['conf'] > .2 and
                abs((d['xyxy'][0]+d['xyxy'][2])/2-c.x) < .6*s.space and abs(s.pos(c.x, (d['xyxy'][1]+d['xyxy'][3])/2)) < 16]
        d = max(near, key=lambda d: d['conf'], default=None)
        if d is None:
            return
        c.top, c.low = d['xyxy'][1], d['xyxy'][3]
        usual = .75 if 'whole' in d['cls'].lower() else .25 if 'half' in d['cls'].lower() else 0
        c.place = int(round(s.pos(c.x, (c.top+c.low)/2)/2-usual))

    def graces(self, i, small, sp):
        """Small heads of one stem are a chord, and lead to the next full-size chord of their staff."""
        groups = []
        for h in sorted(small, key=lambda h: h.x):
            for g in groups:
                a = g[0]
                if a.staff == h.staff and a.bar == h.bar and (a.line is not None and a.line is h.line or abs(a.x-h.x) < .5*sp and
                                                              (a.line is None or h.line is None or abs(a.line.x-h.line.x) < .3*sp)):
                    g.append(h)
                    break
            else:
                groups.append([h])
        big = [c for c in self.chords[i] if c.heads]
        for g in groups:
            ys = [h.y for h in g]
            n = self.number.get((i, g[0].bar))
            if n is None:
                continue
            line = next((h.line for h in g if h.line), None)
            x = float(np.median([h.x for h in g]))
            here = [c for c in big if c.bar == n and c.x > x]
            near = [c for c in here if c.staff == g[0].staff] or here
            to = min(near, key=lambda c: c.x, default=None)
            c = Chord(n, i, g[0].staff, x, min(ys), max(ys), line.way if line else 1, line.tip if line else min(ys)-2.4*sp,
                      to.on if to else round(self.L[n]*Q), None, sorted(g, key=lambda h: -h.y), line, True)
            c.after = to is None
            c.main = to
            self.chords[i].append(c)

    def system_of(self, x, y, reach=16.):
        best = None
        for i, sy in enumerate(self.page.systems):
            for s in sy.staves:
                if s.x0-3*s.space < x < s.x1+3*s.space:
                    p = abs(s.pos(x, y))
                    if p < 2*reach and (best is None or p < best[1]):
                        best = i, p, s.row
        return best and (best[0], best[2])

    def bar_at(self, i, x):
        bars = self.page.systems[i].bars
        return int(np.clip(np.searchsorted(bars, x)-1, 0, len(bars)-2))

    def column(self, i, j):
        """[(x, ticks)] of the moments of a bar, rising in both."""
        n = self.number[i, j]
        at = {}
        for c in self.chords[i]:
            if c.bar == n and not c.small and not (c.event and c.event.whole and not c.heads):
                at.setdefault(c.on, []).append(c.x)
        out = []
        for on, xs in sorted(at.items()):
            x = float(np.median(xs))
            if not out or x > out[-1][0]:
                out.append((x, on))
        return out

    def moment(self, i, x, snap=1.6):
        """(bar, ticks) of a place on the line: the chord it stands at, or a time between chords."""
        sp = self.page.systems[i].staves[0].space
        j = self.bar_at(i, x)
        n = self.number[i, j]
        full = round(self.L[n]*Q)
        col = self.column(i, j)
        if not col:
            l, r = self.page.systems[i].bars[j:j+2]
            return n, int(np.clip((x-l)/max(1., r-l), 0, 1)*full)
        near = min(col, key=lambda c: abs(c[0]-x))
        if abs(near[0]-x) < snap*sp:
            return n, near[1]
        xs = [c[0] for c in col]+[self.page.systems[i].bars[j+1]]
        ts = [c[1] for c in col]+[full]
        return n, int(np.interp(x, xs, ts))


# --- Bar lines ----------------------------------------------------------------------------------------------------------

STYLES = {'barLine_double': 'light-light', 'barLine_final': 'light-heavy', 'barLine_dashed': 'dashed', 'barLine_dotted': 'dotted'}


def strokes(mask, sy, x, reach=1.9):
    """[(left, right, through)] of the upright strokes at a bar line, in staff spaces from it. Every one fills each staff from its
    top line to its bottom line. through is 1 if it also runs on between the staves, as no stem does, and .5 if it is a solid block
    with straight edges on every staff, as old plates have them."""
    sp = sy.staves[0].space
    a, b = int(max(0, x-reach*sp)), int(min(mask.shape[1], x+reach*sp))
    if b-a < 4:
        return []
    xs = np.arange(a, b)
    best = None
    middle_ = (sy.staves[0].y(x, 4)+sy.staves[-1].y(x, -4))/2
    for lean in (0, -.012, .012, -.024, .024):                   # a scan is seldom quite straight
        def cover(top, low):
            n = max(6, int((low-top)*.92))
            ys = top+(low-top)*np.linspace(.04, .96, n)
            at = np.clip(np.round(xs+(ys[:, None]-middle_)*lean).astype(int), 0, mask.shape[1]-1)
            return (mask[np.clip(ys.astype(int), 0, mask.shape[0]-1)[:, None], at] > 0).mean(0)
        full = np.min([cover(s.y(x, 4), s.y(x, -4)) for s in sy.staves], 0)
        score = float(np.sort(full)[-3:].mean())
        if best is None or score > best[0]+.02:
            gap = np.min([cover(u.y(x, -4), v.y(x, 4)) for u, v in zip(sy.staves, sy.staves[1:])], 0) if len(sy.staves) > 1 else full
            most = np.max([cover(s.y(x, 4), s.y(x, -4)) for s in sy.staves], 0)
            best = score, full, gap, most
    _, full, gap, most = best
    on = np.r_[False, full > .84, False]
    starts, ends = np.nonzero(on[1:] & ~on[:-1])[0], np.nonzero(~on[1:] & on[:-1])[0]
    def block(p, q):
        inner, k = full[p+1:q-1] if q-p > 4 else full[p:q], max(1, round(.13*sp))
        beside = [most[v] for v in (p-1-k, q+k) if 0 <= v < len(most)]
        return float(np.mean(inner)) > BLOCK[0] and len(beside) == 2 and max(beside) < BLOCK[1]
    return [((xs[p]-x)/sp, (xs[q-1]+1-x)/sp, 1. if np.median(gap[p:q]) > .8 else .5 if block(p, q) else 0.) for p, q in zip(starts, ends)]


THICK = .3, 1.75                                                # width of a heavy stroke in staff spaces, and against an ordinary one
BLOCK = .88, .6                                                 # a solid stroke on one staff: how full inside, how empty beside it


def drawn_style(seen, plain):
    """The style of a bar line from its strokes, or '' where they do not tell. plain is the width of an ordinary one here."""
    thick = [b-a >= max(THICK[0], THICK[1]*plain) for a, b, _ in seen]
    keep = [(q, t) for q, t in zip(seen, thick) if t or q[2] == 1]
    chain = []                                                   # neighbours, at the bar line itself
    for q, t in keep:
        if chain and q[0]-chain[-1][0][1] > .95:
            if chain[-1][0][1] > -.2:
                break
            chain = []
        chain.append((q, t))
    if len(chain) != 2 or chain[0][0][0] > .9 or chain[1][0][1] < -.9:
        return ''
    if chain[0][1] and chain[1][1] and not any(q[2] == 1 for q, _ in chain) and not all(q[2] for q, _ in chain):
        return ''                                                # figures of a time signature are as thick
    if chain[0][1] and not chain[1][1]:
        return ''                                                # only a repeat opens like that, and it has its dots
    return 'heavy-heavy' if chain[0][1] else 'light-heavy' if chain[1][1] else 'light-light'


def not_wavy(seen, sy, x, dets, sure):
    """The strokes at a bar line without the wavy lines of arpeggios, which run through both staves as well."""
    sp = sy.staves[0].space
    waves = [d['xyxy'] for d in dets if d['cls'] == 'arpeg' and d['conf'] >= sure and d['xyxy'][1] < sy.staves[-1].y(x, -4) and d['xyxy'][3] > sy.staves[0].y(x, 4)]
    return [q for q in seen if not any(l-.1*sp < x+(q[0]+q[1])/2*sp < r+.1*sp for l, _, r, _ in waves)]


def bar_lines(P, rule):
    """Repeat dots and styles, weighed over all staves of the line."""
    inks, plain = {}, .15
    if P.mask is not None:
        inks = {(i, k): not_wavy(strokes(P.mask, sy, x), sy, x, P.page.dets, rule['arpeg']) for i, sy in enumerate(P.page.systems) for k, x in enumerate(sy.bars) if k}
        single = [q[0][1]-q[0][0] for q in inks.values() if len(q) == 1]
        plain = min(.2, float(np.median(single))) if len(single) > 1 else .15
    for i, sy in enumerate(P.page.systems):
        for k in range(1, len(sy.bars)):
            if (i, k) in inks:
                P.bars[P.number[i, k-1]].style = drawn_style(inks[i, k], plain)
        sp = sy.staves[0].space
        found = defaultdict(list)
        for d in P.page.dets:
            if not d['cls'].startswith('barLine_') or d['conf'] < .08:
                continue
            x, y = middle(d)
            for s in sy.staves:
                if s.x0-sp < x < s.x1+2*sp and abs(s.pos(x, y)) < 3:
                    found[d['cls']].append((x, s.row, d['conf']))
        groups = []                                          # (class, x, share of the staves that show it)
        for cls, L in found.items():
            if cls == 'barLine_single':
                continue
            for x, r, c in sorted(L):
                g = next((g for g in groups if g[0] == cls and abs(g[1]-x) < 1.2*sp), None)
                if g:
                    g[2][r] = max(g[2].get(r, 0), c)
                else:
                    groups.append([cls, x, {r: c}])
        for cls, x, by in groups:
            share = sum(by.values())/len(sy.staves)
            if share < rule['bar'] or cls in ('barLine_single',):
                continue
            edges = sy.bars
            if cls == 'barLine_repeat_start':
                # A line opens with its clef. What looks like the sign before it is the thick edge of a brace.
                if x < edges[0]+2.5*sp:
                    continue
                # After the signature of a line the sign stands inside its first bar, before any note.
                # So it does in the middle of a line, when a new key or meter stands between two sections.
                j = max(range(len(edges)-1), key=lambda j: -abs(edges[j]-x) if j else (0 if x < edges[1]-3*sp and not P.before(i, 0, x) else -abs(edges[0]-x)))
                if rule.get('section_context', False) and abs(edges[j]-x) > 2.5*sp:
                    j = next((k for k in range(len(edges)-1) if edges[k] < x < min(edges[k+1]-3*sp, edges[k]+12.5*sp)), j)
                n = P.number[i, j]
                if abs(edges[j]-x) < 2.5*sp or (edges[j] < x and not P.before(i, j, x) if rule.get('section_context', False) else j == 0 and not P.before(i, 0, x)):
                    P.bars[n].repeat_start = True
            else:
                k = min(range(1, len(edges)), key=lambda k: abs(edges[k]-x))
                if abs(edges[k]-x) > 2.5*sp:
                    continue
                n = P.number[i, k-1]
                if cls == 'barLine_repeat_end':
                    P.bars[n].repeat_end = True
                elif not P.bars[n].style:
                    P.bars[n].style = STYLES[cls]


def before(self, i, j, x):
    """Whether music stands in a bar left of x."""
    n = self.number[i, j]
    return any(c.bar == n and c.heads and c.x < x-.3*self.page.systems[i].staves[0].space for c in self.chords[i])


Page.before = before


# --- Endings ------------------------------------------------------------------------------------------------------------

def rule_line(mask, x0, x1, y, sp):
    """(left, right, height) of the thin level line that passes near a place, followed over small gaps, or None."""
    h, w = mask.shape
    y0, y1 = int(max(0, y-1.3*sp)), int(min(h, y+1.3*sp))
    if y1-y0 < 3:
        return None
    a, b = int(max(0, x0)), int(min(w, x1))
    band = mask[y0:y1, a:b] > 0
    if not band.size:
        return None
    share = band.mean(1)
    best = None
    for r in range(len(share)):
        lo, hi = max(0, r-1), min(len(share), r+2)
        cover = float(band[lo:hi].any(0).mean())
        if cover > .9 and (best is None or cover > best[0]+.02):
            best = cover, r
    if not best:
        return None
    r = best[1]
    thick = 1
    while r+thick < len(share) and share[r+thick] > .5:
        thick += 1
    if thick > .4*sp:
        return None
    # follow both ways, allowing the line to lean
    gap = int(.8*sp)
    ends = []
    for step, x, stop in ((-1, a, 0), (1, b-1, w-1)):
        yy, last, miss = y0+r, x, 0
        while 0 < x < w-1 and miss < gap:
            col = mask[max(0, yy-2):yy+3, x] > 0
            if col.any() and col.sum() < 5:
                yy = max(0, yy-2)+int(np.round(np.mean(np.nonzero(col)[0])))
                last, miss = x, 0
            else:
                miss += 1
            x += step
        ends.append((last, yy))
    return ends[0][0], ends[1][0], (ends[0][1]+ends[1][1])/2


def endings(P, rule, short=None):
    """Volta brackets over the top staff: a hook at a bar line, a number, a level line, now and then a closing hook."""
    dets = P.page.dets
    out = []                                                # (system, first bar, last bar, numbers or None, closed, score, open to the next line)
    for i, sy in enumerate(P.page.systems):
        s = sy.staves[0]
        sp = s.space
        def over(d, lo=1., hi=9.):
            x, y = middle(d)
            return s.x0-2*sp < x < s.x1+2*sp and lo*sp < s.y(x, 4)-y < hi*sp
        tl = [d for d in dets if d['cls'] == 'spanEnd_tl' and d['conf'] > .08 and over(d)]
        tr = [d for d in dets if d['cls'] == 'spanEnd_tr' and d['conf'] > .08 and over(d)]
        num = [d for d in dets if d['cls'].startswith('ending_') and d['conf'] > .05 and over(d, .3)]
        edges = sy.bars
        for d in sorted(tl, key=lambda d: d['xyxy'][0]):
            x, top = d['xyxy'][0], d['xyxy'][1]
            j = min(range(len(edges)-1), key=lambda j: abs(edges[j]-x))
            off = abs(edges[j]-x)/sp
            if off > 2.2:
                continue
            mine = [q for q in num if -.5*sp < q['xyxy'][0]-x < 4*sp and abs(middle(q)[1]-top) < 2.5*sp]
            word = max(mine, key=lambda q: q['conf'], default=None)
            right = [q for q in tr if q['xyxy'][2] > x+2.5*sp and abs(q['xyxy'][1]-top) < 1.2*sp]
            close = min(right, key=lambda q: q['xyxy'][2], default=None)
            line = rule_line(P.mask, x+1*sp, x+3*sp, top, sp) if P.mask is not None else None
            if close is not None:
                end = close['xyxy'][2]
            elif line:
                end = line[1]
            else:
                end = edges[j+1]
            k = min(range(j+1, len(edges)), key=lambda k: abs(edges[k]-end))
            miss = abs(edges[k]-end)/sp
            numbers = tuple(int(c) for c in word['cls'][7:].split('_') if c.isdigit()) if word else ()
            if short and (word is None or word['conf'] < .8):       # its printed number, where the detector is not certain
                for a, b, up, _ in short.get((i, j), ()):
                    if max(a, b) > .8 and -1.5 < up-(s.y(x, 4)-d['xyxy'][3])/sp < 2.5:
                        numbers = (1,) if a > b else (2,)
            score = .8*d['conf'] + (1.*word['conf'] if word else 0) + (.7*close['conf'] if close is not None and miss < 2.5 else 0) + (.5 if line else 0) - .25*off
            out.append([i, j, k-1, numbers, close is not None and miss < 2.5, score, end > edges[-1]-1.5*sp and close is None, x])
        # one bracket per place
        mine = sorted((e for e in out if e[0] == i), key=lambda e: -e[5])
        kept = []
        for e in mine:
            if not any(e[1] <= o[2] and o[1] <= e[2] for o in kept):
                kept.append(e)
        out = [e for e in out if e[0] != i or e in kept]
    out.sort(key=lambda e: (e[0], e[1]))
    before = None
    for e in out:
        i, j, k, numbers, closed, score, runs, _ = e
        first, last = P.number[i, j], P.number[i, k]
        follows = before and before[1]+1 == first and P.bars[before[1]].repeat_end
        repeated = P.bars[last].repeat_end
        sure = score + (.8 if follows else 0) + (.5 if repeated and not follows else 0)
        if not numbers or word_doubt(numbers, before if follows else None):
            numbers = (max(before[2])+1,) if follows else (1,) if repeated else ()
        if sure < 1.5 or not numbers:
            continue
        P.bars[first].ending.append((numbers, 'start'))
        P.bars[last].ending.append((numbers, 'stop' if closed else 'discontinue'))
        before = first, last, numbers


def volta_numbers(P, short):
    """{(line, bar): [(share of a 1, share of a 2, how high it stands, its height)]} of what may be the number of an ending."""
    out = {}
    for said, box, i, what, q in short:
        k = jumps.place(P.page, i, box, what) if what == 'begin' else None
        if k is not None:
            s = P.page.systems[i].staves[0]
            up, tall = (s.y((box[0]+box[2])/2, 4)-box[3])/s.space, (box[3]-box[1])/s.space
            heard = {jumps.number(t) for t in said}
            out.setdefault((i, k), []).append((*(max(q[3+n], .6 if n in heard and q[3+n] > .02 else 0) for n in (1, 2)), up, tall))
    return out


def numbered_endings(P, numbers):
    """First and second endings that old editions mark with their numbers alone. A 1 stands over the bars before a repeat sign, a 2
    over the bar behind it, both alike and at one height, so that each speaks for the other. A bracket already read is one of the two."""
    out = []
    for i, sy in enumerate(P.page.systems):
        for e in range(1, len(sy.bars)):
            n = P.number[i, e-1]
            behind = (i, e) if e < len(sy.bars)-1 else (i+1, 0)
            if not P.bars[n].repeat_end or behind not in P.number:
                continue
            after = P.bars[P.number[behind]].ending
            for k in range(e-2, max(-1, e-6), -1):               # a first ending lasts until its repeat sign
                B = P.bars[P.number[i, k]]
                if B.repeat_end or P.bars[P.number[i, k+1]].ending or P.bars[P.number[i, k+1]].repeat_start:
                    break
                if B.ending and B.ending[-1][0] == (1,) and B.ending[-1][1] != 'start':
                    P.bars[n].ending.append(B.ending.pop())
                    break
            closes = [q for k in range(max(0, e-5), e) for q in P.bars[P.number[i, k]].ending]
            first_read = any(q == ((1,), 'start') for q in closes) and P.bars[n].ending and P.bars[n].ending[-1][1] != 'start'
            second_read = ((2,), 'start') in after
            if first_read and second_read or closes and not first_read or after and not second_read:
                continue
            best = None                                          # (certainty, first bar)
            for first in range(e-1, max(-1, e-5), -1):
                if first < e-1 and (P.bars[P.number[i, first]].repeat_end or P.bars[P.number[i, first+1]].repeat_start):
                    break
                ones = [(1., 0, None, None)] if first_read else numbers.get((i, first), ())
                twos = [(0, 1., None, None)] if second_read else numbers.get(behind, ())
                for a, _, up, tall in ones:
                    for _, b, up2, tall2 in twos:
                        alike = up is None or up2 is None or abs(up-up2) < 1.4 and abs(tall-tall2) < .4 or min(a, b) > .8 and abs(up-up2) < 2.5
                        if alike and min(a, b) > .01 and a+b > (1.2 if up is None or up2 is None else .9) and (best is None or a+b > best[0]+.2):
                            best = a+b, first
            if best is not None:
                out.append((None if first_read else P.number[i, best[1]], n, None if second_read else P.number[behind]))
    for a, z, b in out:
        if a is not None:
            P.bars[a].ending.append(((1,), 'start'))
            P.bars[z].ending.append(((1,), 'stop'))
        if b is not None:
            P.bars[b].ending += [((2,), 'start'), ((2,), 'discontinue')]


def word_doubt(numbers, before):
    """A number that does not go on from the ending beside it was misread."""
    return before is not None and min(numbers) != max(before[2])+1


# --- Clefs --------------------------------------------------------------------------------------------------------------

def clefs(P, signs, held):
    """Clefs in force where a line begins and every change inside it, at the moment of the note that follows."""
    for i, sy in enumerate(P.page.systems):
        first = P.number[i, 0]
        for s in sy.staves:
            sp = s.space
            heads = sorted((c for c in P.chords[i] if c.staff == s.row and c.heads), key=lambda c: c.x)
            here = sorted((x, n) for x, r, n, _ in signs.get(i, []) if r == s.row)
            opening = [c for c in here if c[0] < s.x0+6*sp]
            low = len(sy.staves)-1-s.row
            now = opening[0][1] if opening else held.get(low, 'F4' if low == 0 else 'G2')
            P.bars[first].clefs.append((0, s.row, now))
            for x, name in here:
                if (x, name) in opening[:1]:
                    continue
                if name == now:
                    continue
                j = P.bar_at(i, x)
                n = P.number[i, j]
                later = [c for c in P.chords[i] if c.bar == n and c.staff == s.row and c.x > x and not c.small]
                at = min((c.on for c in later), default=round(P.L[n]*Q))
                P.bars[n].clefs.append((at, s.row, name))
                now = name
            held[low] = now


# --- Signs on chords ----------------------------------------------------------------------------------------------------

def attach(P, i, x, y, reach_x, reach_y, rests=False, small=True, side=None, staff=None):
    """The chord a sign belongs to, and whether the sign stands above it."""
    sp = P.page.systems[i].staves[0].space
    best = None
    for c in P.chords[i]:
        if not c.heads and not rests or c.small and not small or staff is not None and c.staff != staff:
            continue
        dx = abs(c.x-x)
        if c.line is not None:
            dx = min(dx, abs(c.line.x-x)+.1*sp)
        if dx > reach_x*sp:
            continue
        for above in (True, False):
            if side is not None and above != side:
                continue
            gaps = [c.edge(above)-y if above else y-c.edge(above)]
            head = c.top-y if above else y-c.low
            if abs(head-gaps[0]) > .1*sp:
                gaps.append(head+.15*sp)
            gaps = [g for g in gaps if g > -.35*sp]
            if not gaps:
                continue
            gap = min(gaps)
            if gap > reach_y*sp:
                continue
            cost = dx/sp*.8+gap/sp*.45+(.1 if c.small else 0)
            if best is None or cost < best[0]:
                best = cost, c, above
    return best


def unique(P, wanted, floor, share=.5):
    from pitch import unique as once
    return [d for d in once([d for d in P.page.dets if wanted(d['cls']) and d['conf'] > min(floor, .2)], share) if d['conf'] > floor]


def touches(P, rule):
    for d in unique(P, lambda c: c in ARTIC, rule['artic']):
        x, y = middle(d)
        at = P.system_of(x, y)
        if at is None:
            continue
        side = None
        if d['cls'] == 'artic_marc' and P.mask is not None:         # the point looks away from the note
            l, t, r, b = (int(round(v)) for v in d['xyxy'])
            part = P.mask[max(0, t):b, max(0, l):r] > 0
            if part.shape[0] > 5 and part.shape[1] > 4:
                spread = lambda rows: float(np.mean([np.ptp(np.flatnonzero(q)) if q.any() else 0 for q in rows]))
                k = max(1, part.shape[0]//3)
                up, down = spread(part[:k]), spread(part[-k:])
                side = True if down > 1.5*up else False if up > 1.5*down else None
        hit = attach(P, at[0], x, y, rule['artic_x'], rule['artic_y'], side=side)
        if hit:
            hit[1].artic.setdefault(ARTIC[d['cls']], hit[2])
    if P.mask is not None and rule['vees']:
        staves = [s for sy in P.page.systems for s in sy.staves]
        for (l, t, r, b), up in P.seen('vees'):
            at = P.system_of((l+r)/2, (t+b)/2)
            hit = at and attach(P, at[0], (l+r)/2, (t+b)/2, .8, rule['vees'], side=up)
            if hit:
                hit[1].artic.setdefault('strong-accent', hit[2])


def fermatas(P, rule):
    for d in unique(P, lambda c: c == 'fermata', rule['fermata']):
        x, y = middle(d)
        at = P.system_of(x, y, 20)
        if at is None:
            continue
        i, row = at
        s = P.page.systems[i].staves[row]
        above = s.pos(x, y) > 0
        near = [c for c in P.chords[i] if c.staff == row and not c.small and abs(c.x-x) < 1.7*s.space]
        c = min(near, key=lambda c: abs(c.x-x), default=None)
        if c:
            c.fermata = 1 if above else -1
            continue
        # over a bar line, or over a rest that stands for the bar
        n, on = P.moment(i, x)
        whole = [c for c in P.chords[i] if c.bar == n and c.staff == row and not c.heads and c.event and c.event.whole]
        if whole:
            whole[0].fermata = 1 if above else -1
        else:
            P.bars[n].directions.append((on, row, 'fermata', '', above, (s.y(x, 4)-y)/s.space))


def turned(P, rule):
    """A turn stands above its note, or after it when it is played late."""
    if P.mask is None or not rule['turns']:
        return
    staves = [s for sy in P.page.systems for s in sy.staves]
    for (l, t, r, b), name in P.seen('turns'):
        x, y = (l+r)/2, (t+b)/2
        at = P.system_of(x, y)
        if not at:
            continue
        sp = P.page.systems[at[0]].staves[0].space
        best = None
        for c in P.chords[at[0]]:
            if not c.heads or c.small or c.x > x+.8*sp or c.x < x-6*sp or not -1.5*sp < c.top-y < 6*sp:
                continue
            cost = abs(x-c.x)/sp+.3*abs(c.top-y)/sp
            if best is None or cost < best[0]:
                best = cost, c, x-c.x > 1.2*sp
        if best:
            best[1].ornaments.append(('delayed-'+name if best[2] else name, {}, True))


def ornaments(P, rule):
    for d in unique(P, lambda c: c in ('trill', 'mordent'), rule['ornament']):
        x, y = middle(d)
        l, t, r, b = d['xyxy']
        at = P.system_of(x, y)
        if at is None:
            continue
        sp = P.page.systems[at[0]].staves[0].space
        name = 'trill-mark'
        if d['cls'] == 'mordent':
            name = 'inverted-mordent'
            if P.mask is not None:
                # The stroke through a mordent reaches well past its waves.
                m = P.mask[int(max(0, y-1.1*sp)):int(y+1.1*sp), int(max(0, x-.3*sp)):int(x+.3*sp)] > 0
                if m.size and m.mean(0).max() > .72:
                    name = 'mordent'
        hit = attach(P, at[0], x if d['cls'] == 'mordent' else l+.7*sp, y, 1.5, 5.)
        if hit:
            hit[1].ornaments.append((name, {}, hit[2]))


def rolls(P, rule):
    """Wavy lines in front of chords. One line can cross both staves."""
    number = 0
    boxes = [d['xyxy'] for d in unique(P, lambda c: c == 'arpeg', rule['arpeg'])]
    if P.mask is not None and rule['waves']:
        staves = [s for sy in P.page.systems for s in sy.staves]
        other = [d['xyxy'] for d in P.page.dets if d['conf'] > .2 and d['cls'].startswith(('accid', 'keySig', 'rest', 'meter', 'clef', 'note', 'grpSym'))]
        for w in P.seen('waves'):
            if sum(max(0, min(q[3], w[3])-max(q[1], w[1])) for q in other if q[0] < w[2] and w[0] < q[2]) > .25*(w[3]-w[1]):
                continue
            same = [q for q in boxes if q[0] < w[2] and w[0] < q[2] and q[1] < w[3] and w[1] < q[3]]
            if not same or w[3]-w[1] > 1.3*max(q[3]-q[1] for q in same):
                boxes = [q for q in boxes if not any(q is o for o in same)]+[w]
    for i, sy in enumerate(P.page.systems):
        sp = sy.staves[0].space
        for x in getattr(sy, 'rolls', []):
            boxes.append((x-.3*sp, sy.staves[0].y(x, 6), x+.3*sp, sy.staves[-1].y(x, -6)))
    for l, t, r, b in boxes:
        x, y = (l+r)/2, (t+b)/2
        at = P.system_of(x, y)
        if at is None:
            continue
        i = at[0]
        sp = P.page.systems[i].staves[0].space
        mine = [c for c in P.chords[i] if c.heads and not c.small and -.4*sp < c.x-x < 4.8*sp and c.low > t-.8*sp and c.top < b+.8*sp]
        if not mine:
            continue
        near = min(c.x for c in mine)
        number += 1
        for c in mine:
            if c.x < near+1.2*sp:
                c.arpeggio = number


# --- Beams --------------------------------------------------------------------------------------------------------------

def band(m, a, b, sp, level=1):
    """How well a thick stroke joins two stem tips: (share of the way it is there, longest hole in spaces)."""
    (xa, ya, wa), (xb, yb, wb) = a, b
    n = max(6, int(xb-xa))
    x = np.linspace(xa+.12*sp, xb-.12*sp, n)
    y = np.linspace(ya, yb, n)
    if wa == wb:
        lo, hi = (-.45, .3+.75*level) if wa > 0 else (-.3-.75*level, .45)
    else:
        lo, hi = -.9, .9
    u = np.clip(x.astype(int), 0, m.shape[1]-1)
    rows = np.arange(int(np.floor(lo*sp)), int(np.ceil(hi*sp))+1)
    v = np.clip(np.round(y).astype(int)[None]+rows[:, None], 0, m.shape[0]-1)
    ink = m[v, u[None]] > 0
    # the longest unbroken run of ink down every column
    run, most = np.zeros(n, int), np.zeros(n, int)
    for r in ink:
        run = np.where(r, run+1, 0)
        most = np.maximum(most, run)
    there = most >= max(2., .3*sp)
    hole = longest = 0
    for t in there:
        hole = 0 if t else hole+1
        longest = max(longest, hole)
    return float(there.mean()), longest*(xb-xa)/n/sp


def beam_groups(P, i, value, rule):
    """Chords under one beam, in order. The strokes were traced from stem to stem; here holes are cut, near misses
    joined, and a chord whose own stem could not be made out takes its place between its neighbours."""
    sp = P.page.systems[i].staves[0].space
    m = P.mask
    flagged = [c for c in P.chords[i] if c.heads and not c.small and FLAGS.get(value(c))]
    rows = defaultdict(list)
    for c in flagged:
        if c.line is not None:
            rows[id(c.line)].append(c)
    stems = sorted(rows.values(), key=lambda r: r[0].line.x)
    end = lambda r: (r[0].line.x, r[0].line.tip, r[0].line.way)
    groups, open_ = [], []
    for r in stems:
        line = r[0].line
        best = None
        for g in open_:
            o = g[-1][0].line
            dx = (line.x-o.x)/sp
            if dx < .6 or dx > 16 or g[-1][0].bar != r[0].bar and line.beam != o.beam:
                continue
            same = line.beam >= 0 and line.beam == o.beam
            if m is None:
                if same:
                    best = 1., g
                continue
            if not same and (abs(line.tip-o.tip) > (.8*dx+.8)*sp or not set(c.staff for c in r) & set(c.staff for c in g[-1]) and line.beam < 0 and o.beam < 0):
                continue
            share, hole = band(m, end(g[-1]), end(r), sp, min(FLAGS[value(r[0])], FLAGS[value(g[-1][0])]))
            if same and hole < rule['beam_hole'] or not same and share > rule['beam_share'] and hole < rule['beam_gap']:
                if best is None or share > best[0]:
                    best = share, g
        if best:
            best[1].append(r)
        else:
            g = [r]
            groups.append(g); open_.append(g)
        open_ = [g for g in open_ if line.x-g[-1][0].line.x < 16*sp]
    # chords without a stem of their own
    for c in flagged:
        if c.line is not None:
            continue
        for g in groups:
            if len(g) < 2 or g[0][0].bar != c.bar:
                continue
            k = next((k for k in range(len(g)-1) if g[k][0].x+.6*sp < c.x < g[k+1][0].x-.6*sp), None)
            if k is None:
                continue
            a, b = g[k][0], g[k+1][0]
            if not (a.on < c.on < b.on) or c.staff not in (a.staff, b.staff) or a.line is None or b.line is None:
                continue
            way = a.line.way
            x = c.x+way*.55*sp
            y = a.line.tip+(b.line.tip-a.line.tip)*(x-a.line.x)/max(1., b.line.x-a.line.x)
            if way == b.line.way and (c.top-y if way > 0 else y-c.low) < 1.2*sp:
                continue
            from stemlines import Stem
            c.line = Stem(x, min(y, c.top), max(y, c.low), way, 1, a.line.beam, min(a.line.right, FLAGS[value(c)]), min(b.line.left, FLAGS[value(c)]))
            c.way, c.tip = way, y
            g.insert(k+1, [c])
            break
    return [g for g in groups if len(g) > 1]


def beams(P, value, rule):
    """Words for every beam level: who begins, continues and ends, and which strokes are stubs."""
    for i in range(len(P.page.systems)):
        for order in beam_groups(P, i, value, rule):
            flags = [max(FLAGS[value(c)] for c in r) for r in order]
            lines = [r[0].line for r in order]
            def joined(k, level):
                """Whether stroke number level runs from stem k to the next."""
                if min(flags[k], flags[k+1]) < level:
                    return False
                return level == 1 or max(lines[k].right, lines[k+1].left) >= level or lines[k].beam != lines[k+1].beam
            runs = {level: [joined(k, level) for k in range(len(order)-1)] for level in range(1, max(flags)+1)}
            if rule['stub']:
                # A stub never points at a neighbour that has the same stroke. There the stroke goes on, and a gap in it is the scan's.
                for level, on in runs.items():
                    for k, a in ((0, 0), (len(order)-1, len(order)-2)):
                        if min(flags[a], flags[a+1]) >= level and not on[a] and flags[k] >= level:
                            on[a] = True
            for k, r in enumerate(order):
                words = []
                for level in range(1, flags[k]+1):
                    back, on = k > 0 and runs[level][k-1], k+1 < len(order) and runs[level][k]
                    if back or on:
                        words.append('continue' if back and on else 'end' if back else 'begin')
                    elif k == 0 or k+1 < len(order) and lines[k].right >= level > lines[k].left:
                        words.append('forward hook')
                    else:
                        words.append('backward hook')
                for c in r:
                    c.beams = words
    # small notes in a row
    for L in P.chords.values():
        rows = defaultdict(list)
        for c in L:
            if c.small and FLAGS.get(value(c)):
                rows[c.bar, c.staff, id(c.main)].append(c)
        for g in rows.values():
            if len(g) > 1:
                g.sort(key=lambda c: c.x)
                n = min(FLAGS[value(c)] for c in g)
                for k, c in enumerate(g):
                    c.beams = ['begin' if k == 0 else 'end' if k == len(g)-1 else 'continue']*n


def shakes(P, value, rule):
    """Short thick strokes through a stem that no beam holds: the chord is struck again and again."""
    if P.mask is None:
        return
    m = P.mask
    solid = [d['xyxy'] for d in P.page.dets if d['conf'] > .2 and d['cls'].startswith(('note', 'fermata', 'artic', 'accid', 'flag', 'rest', 'clef', 'dynam'))]
    solid += [h.box for h in P.page.heads]
    solid = np.array(solid, float).reshape(-1, 4)
    for i, sy in enumerate(P.page.systems):
        sp = sy.staves[0].space
        thin = []
        for s in sy.staves:                                  # how thick a staff line is here
            for x in np.linspace(s.x0+.05*(s.x1-s.x0), s.x1-.05*(s.x1-s.x0), 60):
                y = int(s.y(x, 0))
                col = m[max(0, y-int(.45*sp)):y+int(.45*sp)+1, int(min(x, m.shape[1]-1))] > 0
                if 0 < col.sum() < .5*sp:
                    thin.append(col.sum())
        least = max(.3*sp, 1.8*float(np.median(thin)) if thin else 0.)
        for c in P.chords[i]:
            if c.small or not c.heads or c.beams or c.line is None or c.shaken or c.event and c.event.shake or FLAGS.get(value(c)):
                continue
            x, way = c.line.x, c.way or c.line.way
            near, far = (c.top, c.line.tip) if way > 0 else (c.low, c.line.tip)
            a, b = sorted((near-way*.95*sp, far-way*.7*sp))
            if b-a < 1.2*sp:
                continue
            def cuts(dx):
                """Middles of strokes as thick as a beam in the column this far from the stem."""
                u = int(round(x+dx*sp))
                if not 0 <= u < m.shape[1]:
                    return []
                col = m[max(0, int(a)):int(b)+1, u] > 0
                e = np.flatnonzero(np.diff(np.concatenate([[0], col.astype(np.int8), [0]])))
                return [(p+q)/2 for p, q in zip(e[::2], e[1::2]) if least < q-p < .85*sp]
            sides = [cuts(d) for d in (-.6, -.42, .42, .6)]
            away = [cuts(d) for d in (-1.5, 1.5)]
            n = 0
            for y in sides[1]:
                right = [z for z in sides[2] if .04*sp < y-z < .75*sp]
                if not right:
                    continue
                z = min(right, key=lambda z: abs(y-z-.25*sp))
                lean = (z-y)/.84
                if not any(abs(q-(y-.18*lean)) < .22*sp for q in sides[0]) and not any(abs(q-(z+.18*lean)) < .22*sp for q in sides[3]):
                    continue
                if any(abs(q-(y-1.08*lean)) < .35*sp for q in away[0]) or any(abs(q-(z+1.08*lean)) < .35*sp for q in away[1]):
                    continue                                 # it goes on: a beam or a staff line under a blot
                mid = (y+z)/2
                if len(solid) and ((solid[:, 0] < x+.5*sp) & (solid[:, 2] > x-.5*sp) & (solid[:, 1]-.1*sp < mid) & (solid[:, 3]+.1*sp > mid)).any():
                    continue
                n += 1
            if 0 < n < 5:
                c.strokes = n


def slashes(P, value, rule):
    """The stroke through the stem of a short grace note. It rises to the right and starts on the empty side of the stem."""
    if P.mask is None:
        return
    m = P.mask
    for i, sy in enumerate(P.page.systems):
        sp = sy.staves[0].space
        for c in P.chords[i]:
            if not c.small or c.line is None or value(c) not in ('eighth', 'quarter') or c.beams:
                continue
            x, way = c.line.x, c.line.way
            a, b = (c.line.tip+.1*sp, c.top-.35*sp) if way > 0 else (c.low+.35*sp, c.line.tip-.1*sp)
            if b-a < .5*sp:
                continue
            best = 0
            for slope in (.45, .7, 1., 1.4):                 # rise for each step to the right
                for y in np.arange(a, b, max(1., .1*sp)):
                    hits = []
                    for dx in (-.62, -.5, -.38, -.26):
                        u, v = int(round(x+dx*sp)), y-slope*dx*sp
                        if not 0 <= u < m.shape[1]:
                            continue
                        col = m[int(max(0, v-.4*sp)):int(v+.4*sp)+1, u] > 0
                        k = min(len(col)-1, int(round(v-max(0, v-.4*sp))))
                        on = col[max(0, k-1):k+2].any()
                        hits.append(on and col.mean() < .62)
                    best = max(best, sum(hits)/max(1, len(hits)))
            c.slash = best > .99


# --- Tuplet numbers -----------------------------------------------------------------------------------------------------

LENGTH = {'breve': 8, 'whole': 4, 'half': 2, 'quarter': 1, 'eighth': .5, '16th': .25, '32nd': .125, '64th': .0625, '128th': .03125}


def tuplets(P, value, rule):
    """Which groups carry a printed number, and which a bracket. Most pages number the first groups and leave the rest."""
    marks_ = unique(P, lambda c: c == 'tupletNum' or c.startswith('tuplet_'), rule['tuplet'], .3)
    for i, sy in enumerate(P.page.systems):
        sp = sy.staves[0].space
        voices = defaultdict(list)
        for c in P.chords[i]:
            if not c.small and c.event and getattr(c.event, 'ratio', 'none') != 'none':
                voices[c.bar, c.event.staff, c.event.voice].append(c)
        runs = []                                            # (chords, aligned, one beam)
        for (n, staff, voice), L in voices.items():
            L.sort(key=lambda c: c.on)
            for a in range(len(L)):
                normal = int(L[a].event.ratio.replace(':', '/').split('/')[1])
                total, base = 0, 9.
                for b in range(a, min(len(L), a+12)):
                    c = L[b]
                    if c.event.ratio != L[a].event.ratio or b > a and c.on <= L[b-1].on:
                        break
                    total = (c.on+c.event.duration-L[a].on)/Q
                    base = min(base, LENGTH.get(value(c), 9.))
                    k = total/(normal*base)
                    if b > a and total <= 2.01 and any(abs(k-j) < .02 for j in (1, 2, 4)):
                        beams_ = [w.beams[0] if w.beams else '' for w in L[a:b+1]]
                        whole = beams_[0] == 'begin' and beams_[-1] == 'end' and all(w == 'continue' for w in beams_[1:-1])
                        runs.append((L[a:b+1], abs(L[a].on/Q/total-round(L[a].on/Q/total)) < .02, whole, k))
        taken = set()
        found = []
        for d in marks_:
            x, y = middle(d)
            for r in runs:
                L, aligned, whole, k = r
                ends = [c.line.x if c.line is not None and c.beams else c.x for c in (L[0], L[-1])]
                off = abs(sum(ends)/2-x)/sp
                if off > 1.6:
                    continue
                top, low = min(c.edge(True) for c in L), max(c.edge(False) for c in L)
                gap = min(max(0, top-y), abs(y-low) if y > low else 99*sp)/sp if not top < y < low else .8
                if gap > 5:
                    continue
                found.append((off+(0 if aligned else 1.2)+(0 if whole else .7)+.12*gap+(.4 if k > 1.5 else 0), len(found), d, L, whole))
        used = set()
        for cost, _, d, L, whole in sorted(found, key=lambda f: f[:2]):
            if cost > rule['tuplet_cost'] or id(d) in used or any(id(c) in taken for c in L):
                continue
            used.add(id(d))
            taken |= {id(c) for c in L}
            bracket = False
            if P.mask is not None and not whole:
                l, t, r, b = d['xyxy']
                y = (t+b)/2
                for x0, x1 in ((l-1.6*sp, l-.35*sp), (r+.35*sp, r+1.6*sp)):
                    box = P.mask[int(max(0, y-.8*sp)):int(y+.8*sp), int(max(0, x0)):int(x1)] > 0
                    near = box.any(0).mean() if box.size else 0
                    bracket |= near > .85 and box.mean() < .35
            L[0].tuplet.append(('start', bracket))
            L[-1].tuplet.append(('stop', bracket))


# --- Slurs --------------------------------------------------------------------------------------------------------------

def shapes():
    """Arcs in a unit box, 0 at its top: (heights along 25 places, height of the left end, of the right end)."""
    t = np.linspace(0, 1, 97)
    rows, ends = [], []
    for low in np.linspace(0, .97, 14):                      # how far the higher end lies under the crown
        for left_high in (True, False):
            y0, y1 = (1-low, 1.) if left_high else (1., 1-low)
            y0, y1 = 1-y0, 1-y1                              # measured upwards from the lower end
            for u, v in ((1, 1), (1.7, 1), (1, 1.7), (3, 1), (1, 3)):
                a, z = 0., 9.
                for _ in range(30):                          # lift the controls until the crown touches the top
                    k = (a+z)/2
                    y = y0*(1-t)**3+3*(1-t)**2*t*(y0+k*u)+3*(1-t)*t*t*(y1+k*v)+y1*t**3
                    a, z = (a, k) if y.max() > 1 else (k, z)
                x = 3*(1-t)**2*t*.16+3*(1-t)*t*t*.84+t**3
                rows.append(1-np.interp(np.linspace(.01, .99, 25), x, y))
                ends.append((1-y0, 1-y1))
    return np.array(rows), np.array(ends)


ARCS = shapes()


def trace(m, box, sp):
    """(left height, right height, bow, share of the arc that is ink) of the curve in a box: the drawn arc that covers most ink."""
    l, t, r, b = box
    rows, ends = ARCS
    pad = min(.12*sp, .2*(b-t))
    top, tall = t+pad, max(1., b-t-2*pad)
    x = np.clip((l+(r-l)*np.linspace(.01, .99, 25)).astype(int), 0, m.shape[1]-1)
    best = None
    for bow in (1, -1):
        y = top+rows*tall if bow > 0 else top+(1-rows)*tall
        v = np.round(y).astype(int)
        hit = np.zeros(rows.shape)
        for o in (0, -1, 1):
            hit = np.maximum(hit, (m[np.clip(v+o, 0, m.shape[0]-1), x] > 0)*(1. if o == 0 else .9))
        score = hit.mean(1)
        k = int(score.argmax())
        if best is None or score[k] > best[3]:
            e = ends[k] if bow > 0 else 1-ends[k]
            best = float(top+e[0]*tall), float(top+e[1]*tall), bow, float(score[k])
    return best


def landing(P, i, x, y, bow, left, rule):
    """Chords an end of a curve can belong to: [(cost, chord)]."""
    sp = P.page.systems[i].staves[0].space
    out = []
    above = bow > 0
    for c in P.chords[i]:
        if not c.heads:
            continue
        dx = (x-c.x)/sp if left else (c.x-x)/sp                 # how far the end stands inside the pair
        if c.line is not None and (c.way > 0) == above:          # it can also end at the stem
            e = (x-c.line.x)/sp if left else (c.line.x-x)/sp
            dx = e if abs(e) < abs(dx-.1) else dx
        if not -rule['slur_x']*.6 < dx < rule['slur_x']:
            continue
        gaps = [(c.edge(above)-y)/sp if above else (y-c.edge(above))/sp, (c.top-y)/sp if above else (y-c.low)/sp]
        gap = min((abs(g-.6) for g in gaps if g > -1.2), default=None)
        if gap is None or gap > rule['slur_y']:
            continue
        out.append((abs(dx-.1)*rule['slur_dx']+gap*rule['slur_dy']+(.0 if c.small else .05), c))
    return sorted(out, key=lambda q: q[0])


def dropped(open_):
    """Slurs that ran past the end of a line and were not taken up by the next one end where they are, or were none."""
    for number, _, above, start, stop in open_:
        if stop is not None:
            stop.slurs.append((number, 'stop', above))
        else:
            start.slurs = [s for s in start.slurs if s[0] != number]


def slurs(P, ends, taken, rule, number, carried):
    """Curves that are not ties, from chord to chord. One that runs off the line is taken up on the next."""
    arcs = []
    for k, d in enumerate(P.page.dets):
        if d['cls'] != 'curve' or d['conf'] < rule['slur_faint'] or tuple(d['xyxy']) in taken:
            continue
        l, t, r, b = d['xyxy']
        i = int(np.argmin([min(abs(s.mid()-(t+b)/2) for s in sy.staves) for sy in P.page.systems]))
        sp = P.page.systems[i].staves[0].space
        if r-l < .9*sp:
            continue
        e = ends.get(k)
        if P.mask is not None:
            y0, y1, bow, share = trace(P.mask, d['xyxy'], sp)
            if share > rule['arc']:
                e = y0, y1, bow
            if d['conf'] < rule['slur'] and share < rule['arc_faint']:
                continue
        elif d['conf'] < rule['slur']:
            continue
        arcs.append((i, l, r, d['conf'], e, t, b))
    if P.mask is not None and rule['sweep']:
        sp = float(np.median([s.space for sy in P.page.systems for s in sy.staves]))
        seen = [(a[1], a[5], a[2], a[6]) for a in arcs]+[tuple(t) for t in taken]
        for (l, t, r, b), y0, y1, bow in P.seen('arcs'):
            if t < 2 or b > P.mask.shape[0]-3:                      # cut off at the edge of the picture
                continue
            i = int(np.argmin([min(abs(s.mid()-(t+b)/2) for s in sy.staves) for sy in P.page.systems]))
            same = [k for k, q in enumerate(seen) if min(q[2], r)-max(q[0], l) > .5*min(r-l, q[2]-q[0]) and q[1] < b+.5*sp and t < q[3]+.5*sp]
            if any(k >= len(arcs) or seen[k][2]-seen[k][0] > .75*(r-l) for k in same):
                continue
            for k in same:                                          # a piece of this curve was found before
                arcs[k] = None
            arcs = [a for a in arcs if a]+[(i, l, r, .5, (y0, y1, bow), t, b)]
            seen = [(a[1], a[5], a[2], a[6]) for a in arcs]+[tuple(t) for t in taken]
    pending = carried                                            # [(number, staff, above)] still open from the line before
    for i, sy in enumerate(P.page.systems):
        sp = sy.staves[0].space
        here = sorted((a for a in arcs if a[0] == i), key=lambda a: a[1])
        first = min((c.x for c in P.chords[i] if c.heads), default=sy.bars[0])
        open_, pending = pending, []
        used = set()
        for _, l, r, conf, e, t, b in here:
            options, closed = [], []
            for y0, y1, bow in ([e] if e else [(b, b, 1), (t, t, -1)]):
                a = landing(P, i, l, y0, bow, True, rule)
                z = landing(P, i, r, y1, bow, False, rule)
                late = r > sy.bars[-1]-2.2*sp and not (z and z[0][0] < .9)
                # A curve that starts before the first note comes from the line above, if one was left open there.
                early = bool(open_) and l < first-.4*sp and not (a and a[0][0] < .5)
                if early:
                    options += [(cz+.4, None, q, bow, y1) for cz, q in z[:1]]
                else:
                    both = [(ca+cz+(rule['slur_cross'] if p.staff != q.staff else 0), p, q, bow, y0) for ca, p in a[:5] for cz, q in z[:5]
                            if q.x > p.x+.3*sp and (q.bar, q.on) >= (p.bar, p.on)]
                    options += [(ca+.4, q, None, bow, y0) for ca, q in a[:1]] if late else both
                    closed += both if late else []
            if not options:
                continue
            cost, p, q, bow, y = min(options, key=lambda o: o[0])
            if cost > rule['slur_cost']:
                continue
            above = bow > 0
            if p is None:
                row = q.staff
                match = [o for o in open_ if o[1] == row] or [o for o in open_]
                if match:
                    o = min(match, key=lambda o: abs(o[2]-above))
                    open_.remove(o)
                    q.slurs.append((o[0], 'stop', o[2]))
                continue
            if q is None:
                number[0] += 1
                p.slurs.append((number[0], 'start', above))
                closed = min((o for o in closed if o[0] <= rule['slur_cost'] and o[1] is p), key=lambda o: o[0], default=None)
                pending.append((number[0], p.staff, above, p, closed and closed[2]))
                continue
            if (id(p), id(q), above) in used:                        # a pair of chords may have one on either side
                continue
            used.add((id(p), id(q), above))
            number[0] += 1
            p.slurs.append((number[0], 'start', above))
            q.slurs.append((number[0], 'stop', above))
        dropped(open_)
    return pending


# --- Dynamics, hairpins, pedal, octave lines ------------------------------------------------------------------------------

def directions(P, rule):
    page = P.page
    for d in unique(P, lambda c: c.startswith('dynam_'), rule['dynam'], .3):
        x, y = middle(d)
        at = P.system_of(x, y, 20)
        if at is None:
            continue
        i, row = at
        s = page.systems[i].staves[row]
        n, on = P.moment(i, x, 3.)
        P.bars[n].directions.append((on, row, 'dynamics', d['cls'][6:], s.pos(x, y) > 0, (s.y(x, 4)-y)/s.space))
    for d in unique(P, lambda c: c.startswith('hairpin_'), rule['hairpin'], .3):
        l, t, r, b = d['xyxy']
        x, y = middle(d)
        at = P.system_of(x, y, 20)
        if at is None:
            continue
        i, row = at
        s = page.systems[i].staves[row]
        a, z = P.moment(i, l+.3*s.space, 1.8), P.moment(i, r-.3*s.space, 1.2)
        if z <= a:
            z = a[0], min(round(P.L[a[0]]*Q), a[1]+Q//2)
        kind = 'crescendo' if d['cls'].endswith('cres') else 'diminuendo'
        height = (s.y(x, 4)-y)/s.space
        P.bars[a[0]].directions.append((a[1], row, 'wedge', kind, s.pos(x, y) > 0, height))
        P.bars[z[0]].directions.append((z[1], row, 'wedge', 'stop', s.pos(x, y) > 0, height))
    for d in unique(P, lambda c: c == 'pedal', rule['pedal'], .3):
        x, y = middle(d)
        at = P.system_of(x, y, 20)
        if at is None:
            continue
        i, row = at
        s = page.systems[i].staves[row]
        wide = (d['xyxy'][2]-d['xyxy'][0])/s.space
        n, on = P.moment(i, d['xyxy'][0]+.8*s.space if wide > 2.2 else x, 2.2)
        P.bars[n].directions.append((on, row, 'pedal', 'start' if wide > 2.2 else 'stop', False, (s.y(x, 4)-y)/s.space))
    # In some old editions the pedal is lifted at a ring with a cross, which the detector takes for a coda.
    pressed = any(d[2] == 'pedal' and d[3] == 'start' for B in P.bars.values() for d in B.directions)
    for d in unique(P, lambda c: c == 'repeatMark_coda', rule['release'], .3) if pressed else ():
        x, y = middle(d)
        at = P.system_of(x, y, 20)
        if at is None or at[1] == 0 and page.systems[at[0]].staves[0].pos(x, y) > 0:
            continue
        i, row = at
        s = page.systems[i].staves[row]
        n, on = P.moment(i, x, 2.2)
        P.bars[n].directions.append((on, row, 'pedal', 'stop', False, (s.y(x, 4)-y)/s.space))
    for q in page.lines:
        i, row, l, r, o = q[:5]
        s = page.systems[i].staves[row]
        mine = [c for c in P.chords[i] if c.staff == row and c.heads and any(h.shift == o for h in c.heads) and l-.6*s.space < c.x < r+.4*s.space]
        if not mine:
            continue
        a, z = min(mine, key=lambda c: c.x), max(mine, key=lambda c: c.x)
        P.bars[a.bar].directions.append((a.on, row, 'octave-shift', 'down' if o > 0 else 'up', o > 0, 0.))
        end = z.on+(z.event.duration if z.event else 0)
        P.bars[z.bar].directions.append((min(end, round(P.L[z.bar]*Q)), row, 'octave-shift', 'stop', o > 0, 0.))


def lettering(P, box, text, i, s, above, kind, more=()):
    """Sets printed letters again where they stood, in their size and style."""
    l, t, r, b = box
    sp, x = s.space, (l+r)/2
    n, on = P.moment(i, l+.6*sp, 3.)
    col = min(P.column(i, n-P.number[i, 0]), key=lambda c: abs(c[1]-on), default=(l, 0))
    shift = float(np.clip((l-col[0])/sp, -14, 14))
    letters = ''.join(c for c in text if c.isalpha())
    tall = any(c.isupper() or c in 'bdfhklt' for c in letters)
    deep = any(c in 'gjpqy' for c in letters)
    size = (b-t)/sp/({(True, False): .7, (True, True): .92, (False, True): .72, (False, False): .5}[tall, deep])
    slant, heavy = words.style(P.mask, (l, t, r, b)) if P.mask is not None else (not above, above)
    base = (b-t)*(.24 if deep else 0)
    P.bars[n].directions.append((on, s.row, kind, (text, slant, heavy, float(np.clip(size, 1.5, 4.5)), shift, *more), above, (s.y(x, 4)-(b-base))/sp))
    return n


def unsaid(P, box):
    """Takes back the dynamics that were read from the ink of a word."""
    for d in P.page.dets:
        x, y = middle(d)
        at = P.system_of(x, y, 20) if d['cls'].startswith('dynam_') and box[0] < x < box[2] and box[1] < y < box[3] else None
        if at is not None:
            s = P.page.systems[at[0]].staves[at[1]]
            n, height = P.moment(at[0], x, 3.)[0], (s.y(x, 4)-y)/s.space
            P.bars[n].directions[:] = [q for q in P.bars[n].directions if not (q[2] == 'dynamics' and q[1] == at[1] and q[3] == d['cls'][6:] and abs(q[5]-height) < .01)]


def ways(P, short, rule):
    """Fine, D.C. and D.S. at the end of a bar, and the segno over the beginning of one. Returns the places of the words."""
    page, taken = P.page, []
    def stops(i, k):
        B = P.bars[P.number[i, k-1]]
        return bool(B.repeat_end or B.style)
    for told, box, i, k in jumps.phrases(short, page, stops):
        sy, x, y = page.systems[i], (box[0]+box[2])/2, (box[1]+box[3])/2
        s = min(sy.staves, key=lambda s: min(abs(s.y(float(np.clip(x, s.x0, s.x1)), p)-y) for p in (4, -4)))
        n = P.number[i, k-1]
        if any(d[2] == 'way' and d[3][5] == told[0] for d in P.bars[n].directions):
            taken.append(box)
            continue
        above = y < s.y(float(np.clip(x, s.x0, s.x1)), 0)
        unsaid(P, box)
        lettering(P, box, jumps.spelled(*told), i, s, above, 'way', (told[0], n))
        taken.append(box)
    signs = []
    for d in page.dets:
        if d['cls'] == 'repeatMark_segno' and d['conf'] > .2:
            x, y = middle(d)
            for i, sy in enumerate(page.systems):
                s = sy.staves[0]
                up = (s.y(float(np.clip(x, s.x0, s.x1)), 4)-y)/s.space
                j = min(range(len(sy.bars)), key=lambda j: abs(sy.bars[j]-x))
                if 0 < up < 9 and (abs(sy.bars[j]-x) < 3*s.space or j == 0):
                    signs.append((d['xyxy'], i, j, float(d['conf']), 'seen'))
    for box, i, j, sure in P.seen('segno') if P.mask is not None else ():
        s = page.systems[i].staves[0]
        x, y = (box[0]+box[2])/2, (box[1]+box[3])/2
        if y < s.y(float(np.clip(box[0], s.x0, s.x1)), 4):
            signs.append((box, i, j, sure, 'like'))
        elif sure > .95 and not any(d['cls'].startswith('keyboardPedal') and d['conf'] > .05 and abs(middle(d)[0]-x) < 1.5*s.space and abs(middle(d)[1]-y) < 1.5*s.space for d in page.dets):
            signs.append((box, i, j, sure, 'below'))             # not the star that lifts the pedal
    done = set()
    for box, i, j, sure, how in sorted(signs, key=lambda q: -q[3]):
        x, y = (box[0]+box[2])/2, (box[1]+box[3])/2
        sy = page.systems[i]
        near = lambda s: min(abs(s.y(float(np.clip(x, s.x0, s.x1)), p)-y) for p in (4, -4))
        s = sy.staves[0] if how != 'below' else min(sy.staves, key=near)
        above = y < s.y(float(np.clip(x, s.x0, s.x1)), 0)
        other = any(q[4] != how and q[1:3] == (i, j) for q in signs)
        if (i, j, s.row, above) in done or not (sure > (.35 if how == 'seen' else .98) or other):
            continue
        done.add((i, j, s.row, above))
        last = j == len(sy.bars)-1
        n = P.number[i, j-1 if last else j]
        P.bars[n].directions.append((round(P.L[n]*Q) if last else 0, s.row, 'segno', 'end' if last else 'begin', above, (s.y(x, 4)-y)/s.space))
    return taken


def wording(P, lines, rule, taken=()):
    """Printed words with their place, size and style, and Ped. where the detector passed over it."""
    page = P.page
    sp = float(np.median([s.space for sy in page.systems for s in sy.staves]))
    for line in lines[0]+lines[1]:
        for w in line:
            if words.PEDAL.match(w[0]) and len(w[0]) > 2 and 1.6*sp < w[3]-w[1] < 7*sp:
                x, y = w[1]+.8*sp, (w[2]+w[4])/2
                at = P.system_of(x, y, 20)
                if at is None or at[1] == 0 or page.systems[at[0]].staves[at[1]].pos(x, y) > 0:
                    continue
                s = page.systems[at[0]].staves[at[1]]
                n, on = P.moment(at[0], x, 2.2)
                if not any(d[2] == 'pedal' and d[3] == 'start' and abs(d[0]-on) < Q//2 for d in P.bars[n].directions):
                    P.bars[n].directions.append((on, at[1], 'pedal', 'start', False, (s.y(x, 4)-y)/s.space))
    for text, run in words.printed(lines, sp):
        l, t, r, b = min(w[1] for w in run), min(w[2] for w in run), max(w[3] for w in run), max(w[4] for w in run)
        x, y = (l+r)/2, (t+b)/2
        best = None
        for i, sy in enumerate(page.systems):
            for s in sy.staves:
                at = float(np.clip(x, s.x0, s.x1))
                up = (s.y(at, 4)-y)/s.space                       # spaces above the top line, or below the bottom one
                down = (y-s.y(at, -4))/s.space
                gap = max(up, down)
                if gap > .3 and gap < (rule['words_up'] if up > 0 and s.row == 0 else rule['words_down']) and s.x0-4*sp < x < s.x1+2*sp and (best is None or gap < best[0]):
                    best = gap, i, s, up > 0
        if best is None or not .7*sp < b-t < 3.6*sp:
            continue
        _, i, s, above = best
        if any(min(r, q[2]) > max(l, q[0]) and min(b, q[3]) > max(t, q[1]) for q in taken):
            continue                                             # set as a sign that leads somewhere
        lettering(P, (l, t, r, b), text, i, s, above, 'words')


# --- All of it ----------------------------------------------------------------------------------------------------------

def collect(info, L, value, pngs=None, rule=None, lines=None, looks=None, short=None):
    """[Page] with every sign in place. value(chord) names the printed note value."""
    from pitch import signs
    rule = {**RULE, 'section_context': info.get('section_context', False), **(rule or {})}
    out, n, held, number, carried = [], 0, {}, [0], []
    taken = tied(info)
    for q, page in enumerate(info['pages']):
        mask, seen = None, None
        if looks and looks[q]:
            bits, shape, seen = looks[q]
            mask = np.unpackbits(bits, count=shape[0]*shape[1]).reshape(shape)
        elif pngs is not None and page.systems:
            mask = ink_of(pngs[q], page)
        P = Page(page, n, info['events'], L, mask, seen)
        n = P.last
        if page.systems:
            bar_lines(P, rule)
            if P.mask is not None:
                full = {(i, c.bar, c.staff) for i, row in P.chords.items() for c in row}
                for i, j, k in P.seen('blank'):
                    if (i, P.number[i, j], k) not in full:
                        P.bars[P.number[i, j]].blank.append(k)
            counts = volta_numbers(P, short[q]) if short else {}
            endings(P, rule, counts)
            numbered_endings(P, counts)
            clefs(P, signs(page.systems, page.dets)[0], held)
            touches(P, rule)
            fermatas(P, rule)
            ornaments(P, rule)
            turned(P, rule)
            rolls(P, rule)
            beams(P, value, rule)
            shakes(P, value, rule)
            tuplets(P, value, rule)
            slashes(P, value, rule)
            carried = slurs(P, info['ends'][q], taken[q], rule, number, carried)
            directions(P, rule)
            leading = ways(P, short[q] if short else (), rule)
            if lines:
                wording(P, lines[q], rule, leading)
        out.append(P)
    dropped(carried)
    return out


def tied(info):
    """Per page, the boxes of curves that were read as ties."""
    out = [set() for _ in info['pages']]
    for q, box in info.get('tie_arcs', ()):
        out[q].add(tuple(box))
    return out
