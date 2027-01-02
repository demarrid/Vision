"""Read whole documents with the clock decoder. Works from evidence caches, so experiments need no GPU."""
import copy, json, os, pickle, sys, time
for k in ('OPENBLAS_NUM_THREADS', 'OMP_NUM_THREADS', 'MKL_NUM_THREADS'):   # one core per worker process
    os.environ.setdefault(k, '1')
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
from functools import lru_cache
import numpy as np
import bench, clock, curves, evidence, pdfpages
import pitch
from pitch import name_all, signs as page_signs
import doubling, second_look, turns, twins
from evidence import CACHE, ROOT, OLIMPIC

GEOMETRY = ROOT/'Saved/Omr/clock/pages33'
WORDS = ROOT/'Saved/Omr/clock/words3'                        # printed words of the pages, as words.ps1 reads them


ENDS = ROOT/'Saved/Omr/clock/ends1'                          # and the short ones at bar lines, as jumps.py reads them
FAINT = .2


def standing(h, dets):
    """A faint head counts when it hangs on a stem. A stemless head on top of a rest is that rest (weak_heads.py)."""
    if h.grace or h.line:
        return h.conf >= .3 or not h.grace
    on_rest = any(d['cls'].startswith('rest_') and d['conf'] > .3 and d['xyxy'][0] < h.x < d['xyxy'][2]
                  and d['xyxy'][1] < h.y < d['xyxy'][3] for d in dets)
    return h.conf >= .3 and not on_rest


SMALL, FULL = 16., 24.                               # staff spaces in pixels: too coarse to measure, and good to measure


def enlarged(gray, data):
    """(gray, data, factor). Lines, strokes and heights are measured in whole pixels, too coarse on a small scan."""
    import cv2
    from layout import Ink, staff_space
    boxes = sorted((d['xyxy'][3]-d['xyxy'][1])/4 for d in data['dets'] if d['cls'] == 'measure' and d['conf'] > .5)
    sp = boxes[len(boxes)//2] if boxes else staff_space(Ink(gray))
    if not sp or sp >= SMALL:
        return gray, data, 1
    k = int(np.ceil(FULL/sp))
    gray = cv2.resize(gray, None, fx=k, fy=k, interpolation=cv2.INTER_CUBIC)
    dets = [{**d, 'xyxy': [v*k for v in d['xyxy']]} for d in data['dets']]
    tokens = [[(tuple(v*k for v in t[0]), *t[1:]) for t in row] for row in data['tokens']]
    return gray, {**data, 'dets': dets, 'tokens': tokens, 'shape': gray.shape}, k


STEMMED = .12                                       # a faint head on a proven stem
GRACE_SHARED_STAFF = True                           # validated shared-stem, small-head association
CLOSE, SHARED = .7, 4.                              # how nearly as good the other staff must be: alone, and with a chord there


def across(ink, page):
    """Put heads between two staves on the staff their stem belongs to.

    Between two staves a slur can pass for a ledger line. A head goes with the rest of the chord on its stem, and the
    stem of a chord far outside a staff points back to that staff."""
    from heights import refine
    from pitch import Page
    held = [h for h in page.heads if h.line and not h.grace]
    space = lambda h: page.systems[h.system].staves[h.staff].space

    def move(hs, r, limit):
        """Move these heads to staff r if each has a place there and the ledger lines bear it out."""
        if not all(any(q == r and diff < limit for q, _, diff in h.others) for h in hs):
            return False
        before = [(h.staff, h.pos) for h in hs]
        for h in hs:
            h.staff, h.pos = r, next(pos for q, pos, _ in h.others if q == r)
        if len(refine(ink, Page(page.systems, list(hs), [], page.dets)).heads) == len(hs):
            return True
        for h, old in zip(hs, before):
            h.staff, h.pos = old
        return False

    def one_stem(h, o):
        sp = space(h)
        return (h.system == o.system and h.line.way == o.line.way and abs(h.line.x-o.line.x) < .25*sp
                and abs(h.line.tip-o.line.tip) < .3*sp and abs(h.x-o.x) < 1.5*sp)

    for h in held:
        mates = [o for o in held if o is not h and one_stem(h, o)]
        rows = {o.staff for o in mates}
        if len(rows) == 1 and h.staff not in rows and abs(h.pos) > 6:
            move([h], rows.pop(), SHARED)
    if GRACE_SHARED_STAFF:
        # A two-head small ornament on an identical measured stem may
        # straddle the geometric staff-cost boundary. Require one
        # already recognized grace head and unambiguously small ink;
        # a beamed cross-staff chord or normal-size head is untouched.
        for h in page.heads:
            if not h.line or h.line.beam>=0 or abs(h.pos)<11:
                continue
            sp=space(h)
            if h.w>=.95*sp or h.h>=.90*sp:
                continue
            mates=[o for o in page.heads if o is not h and o.line is h.line and o.system==h.system and o.bar==h.bar]
            if len(mates)!=1:
                continue
            o=mates[0]
            if o.grace and o.staff!=h.staff and abs(o.pos)<10 and o.w<.95*sp and o.h<.90*sp:
                r=o.staff
                if any(q==r and abs(pos)<10 and diff<CLOSE for q,pos,diff in h.others) and move([h],r,CLOSE):
                    h.grace=True
    groups = defaultdict(list)
    for h in held:
        groups[id(h.line), h.system, h.staff].append(h)
    for (_, i, row), hs in groups.items():
        s, side, sp = hs[0].line, 1 if hs[0].pos > 0 else -1, space(hs[0])
        if s.way != side or any(h.pos*side < 7 for h in hs):
            continue
        # A beam from here to heads that stay would hold this chord on their staff.
        if any(o.system == i and o.staff == row and o.pos*side < 7 and o.line.way == s.way
               and abs(o.line.x-s.x) < 4*sp and abs(o.line.tip-s.tip) < sp for o in held):
            continue
        for r in {r for h in hs for r, pos, diff in h.others if diff < CLOSE and pos*side < 0}:
            if abs(page.systems[i].staves[r].pos(s.x, s.tip)) <= 5.5 and move(hs, r, CLOSE):
                break


def same_stem(page):
    """Bring back a faint head on a beamed stem that other heads already prove.

    A solid one joins them. Where the only head there is hollow, which no beamed stem can carry, it takes its place."""
    on = defaultdict(list)
    for h in page.heads:
        if h.line and h.line.beam >= 0 and not h.grace:
            on[id(h.line)].append(h)
    solid = [h.core for h in page.heads if not h.grace and h.line and not clock.hollow(h)]
    if not solid:
        return
    dark = .9*float(np.median(solid))
    back = []
    for h in page.reserve:
        mates = on.get(id(h.line), ()) if h.line else ()
        if not mates or h.conf < STEMMED or clock.hollow(h) or h.core < dark or any(h is g for g in page.heads):
            continue
        sp = page.systems[h.system].staves[h.staff].space
        if any((g.system, g.staff) != (h.system, h.staff) or abs(g.y-h.y) < .8*sp or abs(g.x-h.x) > .4*sp for g in mates):
            continue
        white = [g for g in mates if clock.hollow(g)]
        beamed = [g for g in page.heads if g.line and g.line.beam == h.line.beam and g.line is not h.line]
        if white and (len(white) < len(mates) or any(clock.hollow(g) for g in beamed)):
            continue
        if white:
            page.heads = [g for g in page.heads if not any(g is w for w in white)]
        back.append(h)
        on[id(h.line)].append(h)
    page.heads = sorted(page.heads+back, key=lambda h: (h.system, h.bar, h.x))
    page.reserve = [h for h in page.reserve if not any(h is b for b in back)]


def extend_short_beamed_stem(page, png):
    """A very weak, solid, separately observed head may sit immediately
    beyond the end of a measured beamed chord stem. Require independent
    notehead shape, matching written class, local staff position, and ink
    continuing from its edge to the existing head. Never infer a head from
    harmonic expectation or replace the existing head.
    """
    import marks
    mask = None
    accepted = []
    for h in getattr(page, 'reserve', ()):
        if not (.2 <= h.conf < .3 and h.core >= .97 and not h.grace and
                not h.line and h.kind in ('16th', '32nd', '64th') and not clock.hollow(h)):
            continue
        sp = page.systems[h.system].staves[h.staff].space
        if not (.9 <= h.w/sp <= 1.4 and .85 <= h.h/sp <= 1.2):
            continue
        neighbors = [g for g in page.heads if g.system==h.system and g.bar==h.bar and g.staff==h.staff and
                     abs(g.x-h.x)<.19*sp and abs(g.y-h.y)<1.6*sp]
        if len(neighbors)!=1:
            continue
        g=neighbors[0]
        stem=g.line
        if (g.conf < .95 or g.grace or g.kind!=h.kind or not stem or stem.beam<0 or
                clock.hollow(g) or abs(g.pos-h.pos)!=2 or abs(g.y-h.y)<.8*sp or
                (h.y-g.y)*stem.way <= 0 or stem.heads!=1):
            continue
        if not (.38*sp <= abs(stem.x-h.x) <= .9*sp):
            continue
        if mask is None:
            mask=marks.ink_of(png,page)
        # The stem lies to the edge of the heads. Inspect the connecting strip
        # (including the heads' edges), not a pitch- or reference-derived location.
        x0=max(0,round(stem.x-.12*sp));x1=min(mask.shape[1],round(stem.x+.22*sp)+1)
        y0=max(0,round(min(h.y,g.y)));y1=min(mask.shape[0],round(max(h.y,g.y))+1)
        strip=mask[y0:y1,x0:x1]
        if not strip.size or (strip.mean(axis=0).max()<.69):
            continue
        h.line=stem
        accepted.append(h)
    if accepted:
        page.heads=sorted(page.heads+accepted,key=lambda h:(h.system,h.bar,h.x))
        page.reserve=[h for h in page.reserve if all(h is not g for g in accepted)]
    return accepted


def strokes(gray, box, sp):
    """Vertical strokes in a box as (x, top, length), in staff spaces.

    Two close together with the same top are the edges of one thick stroke."""
    x0, y0, x1, y1 = box
    k = gray[max(0, int(y0-.5*sp)):int(y1+.5*sp), max(0, int(x0-.3*sp)):int(x1+.3*sp)].astype(float)
    if not k.size:
        return []
    paper, dark = np.percentile(k, (80, 3))
    ink = k < paper-.38*(paper-dark)
    longest, top = np.zeros(ink.shape[1]), np.zeros(ink.shape[1])
    for x in range(ink.shape[1]):
        run = 0
        for y, v in enumerate(ink[:, max(0, x-1):x+2].any(1)):
            run = run+1 if v else 0
            if run > longest[x]:
                longest[x], top[x] = run, y+1-run
    out = []
    near = int(.28*sp)
    while len(longest) and longest.max() > 1.1*sp:
        x = int(longest.argmax())
        if not any(abs(x/sp-a) < .5 and abs(top[x]/sp-b) < .5 for a, b, _ in out):
            out.append((x/sp, top[x]/sp, longest[x]/sp))
        longest[max(0, x-near):x+near+1] = 0
    return out


STALK = 2.1                                       # spaces: the stem of a flat, or either stem of a natural


def cancelled(page, gray):
    """Naturals that cancel a key, taken for its flats. They stand in the same places, but each has two long strokes.

    The detector must be in doubt, the last sign must be a natural too, and the box must hold no new key after them."""
    zoom = getattr(page, 'zoom', 1) or 1
    for k, d in enumerate(page.dets):
        if not (d['cls'].startswith('keySig_') and d['cls'].endswith('f') and .05 < d['conf'] < .9):
            continue
        n = int(d['cls'][7:-1])
        where = pitch.nearest(page.systems, (d['xyxy'][0]+d['xyxy'][2])/2, (d['xyxy'][1]+d['xyxy'][3])/2, 7) if n > 1 else None
        if where is None:
            continue
        sp = page.systems[where[0]].staves[where[1]].space/zoom
        if d['xyxy'][2]-d['xyxy'][0] > 1.05*n*sp*zoom:             # too wide for the naturals alone: a new key follows them
            continue
        found = strokes(gray(), [v/zoom for v in d['xyxy']], sp)
        if found and max(found)[2] >= STALK and sum(s[2] >= STALK for s in found) >= max(2*n-1, n+2):
            page.dets[k] = {**d, 'cls': 'keySig_0', 'conf': 1., 'votes': {'keySig_0': 1.}}


WAVE, SQUARE, CROSS = 3.7, 1.25, .12                # height to width of a wavy line, and of a double sharp, and how sure its look must be


def crosses(page, gray):
    """Signs taken for one another. Their shape settles it, unless the detector is all but certain.

    A fingering is no double sharp. A small square sharp is a double sharp if it looks like one. Nothing much taller than
    a sharp ever is can be one: of 5,406 certain sharps hardly one is 3.3 times as high as it is wide. It is a short
    wavy line, the sign of a rolled chord."""
    zoom = getattr(page, 'zoom', 1) or 1
    found = [d for d in page.dets if d['cls'] in ('accid_dsharp', 'accid_sharp') and .2 < d['conf'] < .97]
    if not found or not page.systems:
        return
    sp = float(np.median([s.space for y in page.systems for s in y.staves]))/zoom
    for d in found:
        l, t, r, b = (v/zoom for v in d['xyxy'])
        if d['cls'] == 'accid_dsharp':
            if twins.crossed(gray(), [l, t, r, b], sp) < 0:
                d['conf'] = 0.                            # kept in its place: curves are known by their number
        elif b-t > WAVE*(r-l):
            d['conf'] = 0.
        elif b-t < SQUARE*(r-l) and b-t < 1.1*sp and twins.crossed(gray(), [l, t, r, b], sp) > CROSS:
            d.update(cls='accid_dsharp', votes={'accid_dsharp': d['conf']})


CERTAIN, MIDDLE = .9, 12                            # a key signature beyond doubt, and how far into a line a change begins


def announced(pages):
    """Settles a doubtful change of key inside a line by the signature at the start of the next line.

    A change prints naturals for the old signs before the new ones, and the detector then miscounts. Every line repeats the
    signature in force, so the first certain one of the next line says what the last change of this line was."""
    lines = []
    for p in pages:
        for i, sy in enumerate(p.systems):
            lines.append((sy, []))
            for d in p.dets:
                if d['cls'].startswith('keySig_') and d['conf'] > .15:
                    x, y = (d['xyxy'][0]+d['xyxy'][2])/2, (d['xyxy'][1]+d['xyxy'][3])/2
                    q = pitch.nearest(p.systems, x, y, 7)
                    if q and q[0] == i:
                        s = sy.staves[q[1]]
                        lines[-1][1].append(((x-s.x0)/s.space, d))
    for (_, here), (_, there) in zip(lines, lines[1:]):
        change = [(x, d) for x, d in here if x > MIDDLE]
        start = {max(d['votes'], key=d['votes'].get) for x, d in there if x < MIDDLE and d['conf'] > CERTAIN}
        if not change or len(start) != 1:
            continue
        last = max(x for x, _ in change)
        change = [d for x, d in change if x > last-MIDDLE]
        key = start.pop()
        if all(d['conf'] < CERTAIN for d in change):
            for d in change:
                d.update(cls=key, votes={key: d['conf']})


FLAT = .98                                          # height of a head that may be the bar of a rest, if it looks unlike the page's heads


def old_rests(page, gray=None):
    """Old plates print the quarter rest as a short bar on a thin stroke. The detector takes the bar for a note.

    It is flatter than a head, hardly believed, in or near the staff, and has no stem to speak of. Where it is not much
    flatter, it also has to look unlike the heads of its page."""
    company = defaultdict(int)
    for h in [*page.heads, *page.reserve]:
        if h.line:
            company[id(h.line)] += 1
    out, seen, zoom = [], [], getattr(page, 'zoom', 1) or 1

    def unlike(h, sp):
        if gray is None:
            return False
        if not seen:
            seen.append(twins.resemblance(gray(), page.heads, sp, zoom))
        if seen[0] is None:
            return False
        x, y, r = round(h.x/zoom), round(h.y/zoom), round(.3*sp/zoom)
        near = seen[0][max(0, y-r):y+r+1, max(0, x-r):x+r+1]
        return near.size > 0 and near.max() < twins.UNLIKE
    for h in [*page.heads, *page.reserve]:
        sp = page.systems[h.system].staves[h.staff].space
        stub = not h.line or (h.line.beam < 0 and h.line.way < 0 and company[id(h.line)] == 1 and abs(h.line.tip-h.y) < 2.3*sp)
        if h.kind != 'quarter' or h.grace or not stub:
            continue
        if h.conf < .7 and h.h < .83*sp and abs(h.pos) < 4 or h.conf < .9 and h.h < FLAT*sp and abs(h.pos) < 8 and unlike(h, sp):
            out.append(h)
    for h in out:
        sp = page.systems[h.system].staves[h.staff].space
        page.dets.append(dict(cls='rest_quarter', conf=.9, votes={'rest_quarter': .9},
                              xyxy=[h.x-h.w/2, h.y-h.h/2, h.x+h.w/2, h.y+1.9*sp]))
    page.heads = [h for h in page.heads if not any(h is o for o in out)]
    page.reserve = [h for h in page.reserve if not any(h is o for o in out)]


def unlike(page, sure):
    """Take out the doubtful half notes on the stem of a head that looks just like the certain solid ones of the page.

    The notes of one stem are all solid or all hollow. What is read as a half there is often a fingering."""
    out = [h for h in page.heads if h.kind == 'half' and h.conf < .6 and h.line and any(
        b.kind in twins.SOLID and b.look > .9 and b.system == h.system and abs(b.line.x-h.line.x) < .25*h.w
        and min(b.line.low, h.line.low) > max(b.line.top, h.line.top) for b in sure)]
    page.heads = [h for h in page.heads if not any(h is o for o in out)]
    return out



def occupies_copy(head, other, original=None):
    """A vouching copy can overlap the box of a different, separately printed chord head.

    Only override box proximity for a replacement whose original and refined ink copy
    agree on staff, staff position, and attached stem. Both heads must remain on
    that stem and at least two staff positions apart. No new head is inferred.
    """
    close = (other.system == head.system and abs(other.x-head.x) < .6*other.w
             and abs(other.y-head.y) < .6*other.h)
    if not close:
        return False
    independent = (original is not None and head.line is not None
                   and original.line is head.line is other.line
                   and original.staff == head.staff == other.staff
                   and original.pos == head.pos and abs(head.pos-other.pos) >= 2)
    return not independent


def page_of(png, cache, trace=None):
    """(page geometry with heads, evidence tokens, curve ends), computed once."""
    import cv2
    dst = GEOMETRY/cache.relative_to(CACHE)
    if dst.exists() and trace is None:
        return evidence.load(dst)
    from dashes import octave_lines
    from layout import ink_of, layout
    from pitch import Page, heads
    from heights import refine
    from stemlines import attach
    gray = pdfpages.picture(png)
    data = evidence.load(cache)
    gray, data, zoom = enlarged(gray, data)
    if trace:
        for d in data['dets']:
            trace('fused', d, 'stored multi-scale fused observation', zoom=zoom)
    ink, systems = layout(gray, data['dets'], True)
    data = {**data, 'dets': data['dets']+twins.missed_heads(gray, ink.m, systems, data['dets'])}
    page = Page(systems, heads(ink, systems, data['dets'], floor=FAINT, trace=trace), [], data['dets'], ink.w, ink.h)
    # Measure reserves separately so their boxes cannot displace a stronger head or turn its stem.
    faint = [h for h in heads(ink, systems, data['dets'], floor=.08, trace=trace) if h.conf < FAINT and not h.grace]
    reserve = refine(ink, Page(systems, faint, [], page.dets)).heads
    if trace:
        for h in reserve: trace('reserve', h, 'weak observation retained before stem refinement')
    # Copies of the heads of the page: where a measured place has no stem, the detector's own box still counts.
    weak = [(h, copy.copy(h)) for h in page.heads if h.conf < .3]
    plain = refine(ink, Page(systems, twins.vouched(gray, ink, systems, page.heads, reserve+[c for _, c in weak]), [], page.dets)).heads
    attach(ink.m, refine(ink, page), gray, reserve+[c for _, c in weak if any(c is h for h in plain)])
    across(ink, page)
    back = [h for h in plain if h.line and h.core > .9]
    if trace:
        for h in plain: trace('page_copy', h, 'stem/core-supported copy' if h in back else 'copy lacks stem/core support')
    page.heads = [h for h in page.heads if not any(h is o and any(c is b for b in back) for o, c in weak)]
    originals = {id(c): o for o, c in weak}
    if trace:
        for h in back:
            trace('copy_screen', h, 'overlap rejected' if any(occupies_copy(h, o, originals.get(id(h))) for o in page.heads) else 'copy accepted')
    back = [h for h in back if not any(occupies_copy(h, o, originals.get(id(h))) for o in page.heads)]
    page.heads = sorted(page.heads+back, key=lambda h: (h.system, h.bar, h.x))
    reserve = [h for h in reserve if not any(h is b for b in back)]
    reserve += unlike(page, back)
    page.reserve = reserve + [h for h in page.heads if not h.grace and not standing(h, page.dets)]
    if trace:
        for h in page.heads: trace('standing', h, 'accepted head' if standing(h, page.dets) else 'not standing; reserve or excluded grace')
    page.heads = [h for h in page.heads if standing(h, page.dets)]
    from heights import screen_clipped_part, screen_wide_ledger
    clipped=screen_clipped_part(ink,page)
    wide=screen_wide_ledger(ink,page)
    if trace:
        for h in clipped: trace('standing',h,'orphaned row at clipped margin, no ledger ladder')
        for h,old in wide: trace('staff_position',h,'one visible ledger followed by wide full-size head space',previous_position=old)
    page.dets = page.dets+twins.missed_signs(gray, page)
    page.chains = []
    page.lines = octave_lines(ink, systems, page.dets, page.heads, page.chains)
    page.zoom = zoom
    page.joins = {i: joins(ink, sy) for i, sy in enumerate(systems)}
    mask = ink.m
    ends = {}
    for k, d in enumerate(page.dets):
        if d['cls'] == 'curve':
            ends[k] = curves.arc(mask, d['xyxy'])
    out = (page, data['tokens'], ends)
    if trace is None:
        evidence.save(dst, out)
    return out


def sources(name):
    if name.startswith('ol:'):
        song = name[3:]
        return [OLIMPIC/(s+'.png') for s in songs_of(song)]
    return evidence.local_pages(name)


def olimpic_songs(split='dev'):
    songs = defaultdict(list)
    for s in (OLIMPIC/f'samples.{split}.txt').read_text().split():
        songs[s.split('/')[1]].append(s)
    key = lambda s: tuple(int(v[1:]) for v in Path(s).name.split('-'))
    return {k: sorted(v, key=key) for k, v in songs.items()}


def cached(png):
    return CACHE/('olimpic/'+str(png.relative_to(OLIMPIC).with_suffix('.pkl')).replace('\\', '/') if 'olimpic' in str(png)
                  else f'{png.parent.name}/{png.stem}.pkl')


def placed(page, ev):
    """Drop time signatures on one staff that stand after the first note of their bar: fingerings, one above the other."""
    for i, sy in enumerate(page.systems):
        sp, keep = sy.staves[0].space, []
        for j, (l, r) in enumerate(zip(sy.bars, sy.bars[1:])):
            here = [m for m in page.meters.get(i, []) if l-sp <= m[0] < r-sp]
            first = min((h.x-h.w/2 for e in ev.get((i, j), []) for h in e.heads), default=r)
            if len(sy.staves) == 1 or len({m[3] for m in here}) > 1 or any(m[0] < first for m in here):
                keep += here
        page.meters[i] = keep


def meters(pages):
    """Printed meter in force for each bar, in quarters, and whether a sign says so."""
    m = None
    out = []
    for p in pages:
        for i, sy in enumerate(p.systems):
            sp = sy.staves[0].space
            for j, (l, r) in enumerate(zip(sy.bars, sy.bars[1:])):
                s = Counter((a, b) for x, a, b, _ in p.meters.get(i, []) if l-sp <= x < r-sp)
                if s:
                    m = s.most_common(1)[0][0]
                out.append((4*m[0]/m[1] if m else None, bool(s)))
    return out


LENGTHS = (4., 3., 2., 6., 1.5, 4.5, 1., 2.5, 5., 8.)


MOVE = 22.
SIGN = 30.
STRAY = 1.5


def lengths(costs, signs):
    """One meter per run of bars: printed signs weigh heavily, bars that do not add up speak against it."""
    n = len(costs)
    S = len(LENGTHS)
    cap = 7.
    score = np.zeros(S)
    back = []
    first = next((l for l, s in signs if s), None)
    for i in range(n):
        low = min(costs[i])                             # a bar that fits nothing says nothing about the meter
        e = np.minimum(np.array(costs[i])-low, cap)/(1+max(0., low-4)/4)
        l, printed = signs[i]
        if printed and l in LENGTHS:
            e = e+SIGN*(np.array(LENGTHS) != l)
        if l in LENGTHS:
            e = e+STRAY*(np.array(LENGTHS) != l)
        move = MOVE if not printed else 1.
        best = int(score.argmin())
        take = np.where(score <= score[best]+move, np.arange(S), best)
        score = np.minimum(score, score[best]+move)+e
        back.append(take)
    k = int(score.argmin())
    out = []
    for take in reversed(back):
        out.append(LENGTHS[k])
        k = int(take[k])
    return out[::-1]


PLAIN, TROUBLE, AGREES, POOR = 3., 4., 6., 12.               # price of triplets without a number, when a bar may ask for them, and when they will do


def triplets(notes):
    """Reads notes as triplets. What the model thought of their onsets rested on the other reading and no longer counts."""
    for x in notes:
        x.tuplet, x.onset = {'3/2': 1.}, np.ones(768, np.float32)


def clusters(xs, reach):
    """One place for every column of notes."""
    out = []
    for x in sorted(xs):
        if not out or x-out[-1] > reach:
            out.append(x)
    return out


def attempt(e, length, sp, C, cost, ways):
    """(cost, events) of the bar with one of these sets of notes as triplets, if that explains it much better."""
    best, won = cost-TROUBLE, []
    for notes in ways:
        if not notes:
            continue
        old = [(x.tuplet, x.onset) for x in notes]
        triplets(notes)
        c = clock.decode(e, length, sp, C, 24)+PLAIN
        for x, kept in zip(notes, old):
            x.tuplet, x.onset = kept
        if c < best:
            best, won = c, notes
    return (best, won) if won else (cost, [])


def unnumbered(e, length, sp, C, cost):
    """(cost, events) of a bar of this length if its beams of three or six equal notes are triplets whose number is left out.

    A plate prints the 3 over the first triplets of a passage and then no more. Such bars must not look like a new meter."""
    runs = defaultdict(list)
    for x in e:
        if x.heads and x.group >= 0:
            runs[x.group].append(x)
    chosen = []
    for g in runs.values():
        likely = {max(x.values, key=x.values.get) for x in g}
        columns = clusters([x.x for x in g], .6*sp)
        # three notes and a rest of their own value are four, and need no number
        if (len(likely) == 1 and likely <= {clock.Q//2, clock.Q//4}
                and (len(columns) != 3 or not clock.missing(e, g, max(g[0].values, key=g[0].values.get)))):
            # a chord whose stem was not seen on the beam still stands in its place
            staves = {x.staff for x in g}
            g = g+[x for x in e if x.heads and x.group < 0 and x.staff in staves and max(x.values, key=x.values.get) in likely
                   and columns[0]+.6*sp < x.x < columns[-1]-.6*sp]
            columns = clusters([x.x for x in g], .6*sp)
            if len(columns) in (3, 6) and all(x.tuplet.get('3/2', 0) < .5 for x in g):
                chosen += g
    return attempt(e, length, sp, C, cost, [chosen])


def overfull(e, length, sp, C, cost):
    """(cost, events) of a bar whose equal notes, on one staff or both, fill it only if every three stand for two.

    Runs of this kind are seldom beamed in threes, so their beams say nothing. Their number in the bar does."""
    likely = lambda x: max(x.values, key=x.values.get)

    def places(notes):                                             # two voices on one staff stand side by side, two hands may interlock
        return clusters([c for s in (0, 1) for c in clusters([x.x for x in notes if x.staff == s], 1.3*sp)], .6*sp)
    ways = []
    for staves in ((0,), (1,), (0, 1)):
        side = [x for x in e if x.staff in staves]
        for v in (clock.Q//2, clock.Q//4, clock.Q//8):
            groups = {x.group for x in side if x.group >= 0 and likely(x) == v}
            run = [x for x in side if likely(x) == v or x.group in groups and x.values.get(v, 0) > .2]
            notes = [x for x in run if x.heads]
            if {x.staff for x in notes} != set(staves) or all(x.tuplet.get('3/2', 0) >= .9 for x in notes):
                continue
            at, held = places(run), 0
            for c in places(side):                                 # a plain note before or after the run takes its own time
                here = [likely(x) for x in side if abs(x.x-c) <= .6*sp]
                held += 0 if not here or any(abs(x.x-c) <= .6*sp for x in run) else min(here)
            if len(at) > 5 and length in (2*v*len(at)//3, 2*v*len(at)//3+held):
                ways.append(run)
    return attempt(e, length, sp, C, cost, ways)


def assemble(pages, ends, L, evs, numbers, tie_rule=curves.RULE, taken=None):
    """Notes of the document with ties joined, as bench bars."""
    held, arcs, spaces, edges = curves.gather(pages, ends, L, evs)
    start = np.cumsum([0]+list(L))
    ties = curves.link(held, arcs, spaces, edges, tie_rule, taken)
    for a, z, _ in sorted(ties, key=lambda t: t[1].at):
        curves.carry(a, z)
    follow = {id(a): z for a, z, _ in ties}
    stopped = {id(z) for _, z, _ in ties}
    bars = [[] for _ in L]
    for h in held:
        if id(h) in stopped:
            continue
        z = h
        while id(z) in follow:
            z = follow[id(z)]
        bars[h.bar].append(bench.Note(h.at-start[h.bar], z.end-h.at, h.head.midi, (h.event.staff, str(h.event.voice)), (0, str(h.event.staff))))
    n = 0
    small = []
    for p in pages:
        by = defaultdict(list)
        for h in p.heads:
            if h.grace:
                by[h.system, h.bar].append(h.midi)
        for i, sy in enumerate(p.systems):
            small += [by[i, j] for j in range(len(sy.bars)-1)]
    out = []
    for bar, s in zip(bars, small):
        d = {}
        for x in bar:
            k = (round(x.on*48), x.pitch)
            if k not in d or d[k].dur < x.dur:
                d[k] = x
        out.append(bench.Bar(sorted(d.values())))
        out[-1].small = s
    return out, ties


def pulsing_stroke(strip, space):
    """A worn arpeggio may have a solid core. Its width still pulses once per wave."""
    if len(strip) < 3.5*space or strip.shape[1] < .7*space:
        return False
    width = (strip > 0).sum(1)/space
    low, mid, high = np.percentile(width, [10, 50, 90])
    if not (.08 < low and .24 < mid < .55 and high-low > .16 and high < .76):
        return False
    delta = width-width.mean()
    power = np.abs(np.fft.rfft(delta))**2
    freq = np.fft.rfftfreq(len(width), 1/space)
    return power[(freq > .75) & (freq < 1.8)].sum() > .38*power.sum()


WAVES, SWING = .72, .05                             # share of an edge's movement at the pace of a wavy line, and its size in spaces


def wavy(strip, space):
    """Whether a stroke between two staves is a wavy line: both its edges swing once in about a staff space.

    The edges of a printed bar line move too, where the scan is rough, but at no pace of their own. Of 4,852 bar edges on
    labelled scans, 15 show such a swing and every one is the sign of a rolled chord through both staves."""
    tall, wide = strip.shape
    if tall < 2*space or wide < 3:
        return False
    edges = np.full((2, tall), np.nan)
    for y, row in enumerate(strip > 0):
        xs = np.flatnonzero(row)
        if len(xs):
            a = b = xs[np.abs(xs-wide//2).argmin()]
            while a > 0 and row[a-1]:
                a -= 1
            while b < wide-1 and row[b+1]:
                b += 1
            edges[:, y] = a, b+1
    with np.errstate(invalid='ignore'):
        clear = edges[1]-edges[0] < .62*space                     # no slur or hairpin crosses it here
    if clear.mean() < .6:
        return False
    at, pace = np.arange(tall), np.fft.rfftfreq(tall, 1/space)
    for edge in edges:
        v = np.interp(at, at[clear], edge[clear])
        v -= np.polyval(np.polyfit(at, v, 1), at)
        power = np.abs(np.fft.rfft(v*np.hanning(tall)))**2
        if v.std() < SWING*space or power[(pace > .7) & (pace < 2.4)].sum() < WAVES*power.sum():
            return False
    return True


def rolled_edges(page, png):
    """Before assigning time, distinguish grand-staff rolls from bar lines."""
    import marks
    mask = None
    for i, sy in enumerate(page.systems):
        if len(sy.staves) != 2:
            continue
        upper, lower = sy.staves
        sp = upper.space
        candidates, rolls = [], []
        heads = [h for h in page.heads if h.system == i and not h.grace]
        for j, x in enumerate(sy.bars[1:-1], 1):
            if sy.marks[j] == 'barLine_single':
                if mask is None:
                    mask = marks.ink_of(png, page)
                if wavy(mask[int(upper.y(x, -4)+.25*sp):int(lower.y(x, 4)-.25*sp), int(max(0, x-.6*sp)):int(x+.6*sp)], sp):
                    rolls.append((j, x))
                    continue
            if sy.marks[j] != 'barLine_single' or sy.bars[j+1]-x > 12.5*sp:
                continue
            near = [h for h in heads if .6*sp < h.x-x < 5*sp]
            if len(near) < 5 or len({h.staff for h in near}) < 2:
                continue
            if mask is None:
                mask = marks.ink_of(png, page)
            strip = mask[int(upper.y(x, -5)):int(lower.y(x, 5)), int(x-.46*sp):int(x+.46*sp)]
            if pulsing_stroke(strip, sp):
                candidates.append((j, x))
        # A run of short apparent bars has two consecutive wave edges.
        # Isolated strokes on long measures can be broken or uneven bar lines.
        if not any(k == j+1 for (j, _), (k, _) in zip(candidates, candidates[1:])):
            candidates = []
        candidates = sorted(candidates+rolls)
        if not candidates:
            continue
        sy.rolls = [x for j, x in candidates]
        for j, x in reversed(candidates):
            del sy.bars[j], sy.marks[j]
        for h in page.heads + getattr(page, 'reserve', []):
            if h.system == i:
                h.bar = int(np.clip(np.searchsorted(sy.bars, h.x)-1, 0, len(sy.bars)-2))


SIGNS = 'keySig', 'meterSig', 'clef'


def tidy(page, ev, context=False):
    """Take out edges that only fence off a clef, a signature or a stroke. A bar left truly empty is wide.

    Where a section closes with a repeat sign and the next one opens with its own, the new clef, key and meter stand
    between the two signs. That gap is no bar: read as one, it would sound as a bar of silence."""
    changed = False
    for i, sy in enumerate(page.systems):
        sp = sy.staves[0].space
        top, foot = sy.staves[0].mid()-4*sp, sy.staves[-1].mid()+4*sp
        signs = [(d['xyxy'][0]+d['xyxy'][2])/2 for d in page.dets
                 if d['cls'].startswith(SIGNS) and d['conf'] > .5 and top < (d['xyxy'][1]+d['xyxy'][3])/2 < foot]
        for j in reversed(range(len(sy.bars)-1)):
            n = len(sy.bars)-1
            if n < 2 or ev.get((i, j)):
                continue
            wide = (sy.bars[j+1]-sy.bars[j])/sp
            if j == n-1 and sy.marks[j+1] == 'end' and wide < 12.5:
                k = n                                        # signatures announced for the next line
            elif j == 0 and wide < 12.5 or wide < 3:
                k = j+1
            elif context and wide < 12.5 and (sy.marks[j].endswith('repeat_end') and sy.marks[j+1].endswith('repeat_start')
                                  or any(sy.bars[j] < x < sy.bars[j+1] for x in signs)):
                k = j+1
            else:
                continue
            del sy.bars[k], sy.marks[k]
            changed = True
        if changed:
            for h in page.heads + getattr(page, 'reserve', []):
                if h.system == i:
                    h.bar = int(np.clip(np.searchsorted(sy.bars, h.x)-1, 0, max(0, len(sy.bars)-2)))
    return changed


SHORT = 3.5
BLANK = .8
DASHED, CARRY = .96, .3                              # asked of a dashed line before it moves notes by an octave
FLOOR, SQUIGGLE = .35, .8                             # confidence asked of an accidental, and of one on a wavy line


def partial(evs, L):
    """Where every staff stops together before the bar is full: a pickup, or a bar parted by a repeat."""
    ends = {}
    for e in evs:
        ends[e.staff] = max(ends.get(e.staff, 0), e.on+e.duration)
    if ends and len(set(ends.values())) == 1 and 0 < max(ends.values()) < L:
        return max(ends.values())


FREE, CROWD, WORTH = 1.25, 12, 15.                   # how far past its meter a free bar runs, in how many columns, and what it must save
EVEN = 1.                                            # cost of a bar whose notes follow one another evenly, as printed
COUNT = .7                                           # weight of the beams counted in the ink, where no meter can correct the detector


def unmeasured(e, length, sp, C, cost):
    """(cost, length) of a cadenza: a bar that its written values overrun by far in every staff that plays.

    A cadenza has no meter and no bar lines. Forced into the meter in force, its first notes are squeezed and the rest
    all land on the last moment of the bar, as one chord of neighbouring notes. Here the printed values say how long the
    bar is. Both hands have to ask for about the same length, and the bar has to read much better with it. The learned
    guesses at the onsets were made for bars with a meter and say nothing here."""
    kept = [(x, x.values, x.onset, x.on, x.duration, x.ratio, x.voice, x.skipped) for x in e]
    for x in e:
        x.onset = None
        if x.counted and x.heads:
            x.values = {k: (1-COUNT)*x.values.get(k, 0)+COUNT*x.counted.get(k, 0) for k in {*x.values, *x.counted}}
    likely = lambda x: max(x.values, key=x.values.get)*(2 if x.tuplet.get('3/2', 0) > .5 else 3)//3
    sums, places = {}, {}
    for s in {x.staff for x in e}:
        row = [x for x in e if x.staff == s]
        at = clusters([x.x for x in row], .6*sp)
        places[s] = len(clusters([x.x for x in row if x.heads], .6*sp))
        sums[s] = sum(min(likely(x) for x in row if c-.1*sp <= x.x <= c+.7*sp) for c in at if any(c-.1*sp <= x.x <= c+.7*sp for x in row))
    busy = [s for s in sums if places[s] >= CROWD]
    left, right = min((x.x for x in e), default=0), max((x.x for x in e), default=0)
    # A run may leave its staff for the other one. The staff it left stops early and has no say.
    gone = {s for s in busy if max(x.x for x in e if x.heads and x.staff == s) < right-.12*(right-left)}
    full = [s for s in busy if s not in gone]
    best = None
    if full and min(sums[s] for s in full) > FREE*length:
        busy = full
        unit = clock.Q//8
        for start in {max(sums[s] for s in busy), min(sums[s] for s in busy)}:
            trial = -(-start//unit)*unit
            for _ in range(3):
                c = clock.decode(e, trial, sp, {**C, 'prune': DEEP}, 400)
                end = max((x.on+x.duration for x in e if not x.skipped and x.heads), default=0)
                end = -(-end//unit)*unit
                if best is None or c < best[0]:
                    best = c, trial
                if end == trial or end <= FREE*length:
                    break
                trial = end
    if best and best[0]+WORTH < cost:
        clock.decode(e, best[1], sp, {**C, 'prune': DEEP}, 400)
        return best
    for x, *old in kept:
        x.values, x.onset, x.on, x.duration, x.ratio, x.voice, x.skipped = old
    return None


HARD, WIDE, DEEP = 40., 2000, 40.
DOUBT, SUMS = 30., 36.


def settle(e, L, sp, C, tentative=False):
    """Decode a bar, and look much further where the first answer is a strained one."""
    c = clock.decode(e, L, sp, C)
    if c > HARD and tentative:
        return float('inf')
    if c > HARD:
        c = clock.decode(e, L, sp, {**C, 'prune': DEEP}, WIDE)
    if c > DOUBT:
        # Written values that fill the bar by themselves outweigh a learned guess at its timing.
        kept = [(x.onset, x.tuplet) for x in e]
        for x in e:
            x.onset, x.tuplet = None, {}
        plain = clock.decode(e, L, sp, C)
        for x, (onset, tuplet) in zip(e, kept):
            x.onset, x.tuplet = onset, tuplet
        if plain > SUMS:
            clock.decode(e, L, sp, *(({**C, 'prune': DEEP}, WIDE) if c > HARD else (C,)))
    return c


def joins(ink, system):
    """For each pair of neighbouring staves, how many of the inner bar lines run through the gap between them."""
    out = []
    for a, b in zip(system.staves, system.staves[1:]):
        seen = [ink.stroke(x, a.y(x, -5), b.y(x, 5), max(2, int(.3*a.space))) > .85 for x in system.bars[1:]]
        out.append(float(np.mean(seen)) if seen else 0.)
    return out


def accompaniment(page):
    """Keep the piano part of a song: the pair of staves that shares its bar lines, else the lowest pair."""
    for i, sy in enumerate(page.systems):
        n = len(sy.staves)
        if n < 3:
            continue
        j = getattr(page, 'joins', {}).get(i) or [0.]*(n-1)
        k = max(range(n-1), key=lambda r: (j[r], r))
        rows = (k, k+1)
        page.heads = [h for h in page.heads if h.system != i or h.staff in rows]
        page.reserve = [h for h in getattr(page, 'reserve', []) if h.system != i or h.staff in rows]
        for h in page.heads + page.reserve:
            if h.system == i:
                h.staff -= k
                h.others = [(r-k, pos, diff) for r, pos, diff in h.others if r in rows]

        def ours(d):
            x, y = (d['xyxy'][0]+d['xyxy'][2])/2, (d['xyxy'][1]+d['xyxy'][3])/2
            r = min(range(n), key=lambda r: abs(sy.staves[r].mid()-y))
            return r in rows or abs(sy.staves[r].pos(x, y)) > 14
        page.dets = [d for d in page.dets if ours(d)]
        sy.staves = sy.staves[k:k+2]
        for r, st in enumerate(sy.staves):
            st.row = r
        page.lines = [(q[0], q[1]-k, *q[2:]) if q[0] == i else q for q in page.lines if q[0] != i or q[1] in rows]


SURE, LONG, ALIKE = 1.2, 20, .1


def styled(pages):
    """A long dashed line drawn just like this document's certain octave lines is one too, even where its 8 is lost."""
    known = [c for p in pages for c in getattr(p, 'chains', []) if c[5] >= SURE and c[6] >= LONG]
    if len(known) < 2:
        return
    step = float(np.median([c[7] for c in known]))
    for p in pages:
        same = sorted(c for c in getattr(p, 'chains', []) if c[6] >= LONG and abs(np.log(c[7]/step)) < ALIKE)
        joined = []
        for c in same:
            sy = p.systems[c[0]].staves[c[1]]
            if joined and joined[-1][:2] == c[:2] and joined[-1][4] == c[4] and min(c[5], joined[-1][5]) < SURE and c[2]-joined[-1][3] < 20*sy.space:
                joined[-1] = (*joined[-1][:3], c[3], c[4], max(joined[-1][5], c[5]))      # one line, something drawn across it
            else:
                joined.append(c[:6])
        for c in joined:
            if c[5] >= SURE and c in [o[:6] for o in same]:
                continue                                     # certain by itself, and already there
            mine = [o for o in p.lines if o[:2] == c[:2] and o[4] == c[4] and o[2] < c[3] and o[3] > c[2]]
            p.lines = [o for o in p.lines if o not in mine]
            p.lines.append((*c[:2], min([c[2], *[o[2] for o in mine]]), max([c[3], *[o[3] for o in mine]]), c[4],
                            max([SURE, c[5], *[o[5] for o in mine]])))


RUN = 8


def long_runs(pages):
    """For each bar, whether it holds a whole passage of small notes."""
    return [len({round(h.x/(.6*sy.staves[0].space)) for h in p.heads if h.grace and (h.system, h.bar) == (i, j)}) >= RUN
            for p in pages for i, sy in enumerate(p.systems) for j in range(len(sy.bars)-1)]


def small_heads(pages):
    """Call a note small by its size where the detector took it for a full one.

    A full head fills the space between two lines, a small one about two thirds of it. In a long row of small notes the
    detector has nothing full-sized to compare with. Used only where the heads of the whole piece fall into two clear
    sizes, and for a note in the company of other small ones."""
    solid = [(h, h.h/p.systems[h.system].staves[h.staff].space, h.w/p.systems[h.system].staves[h.staff].space)
             for p in pages for h in p.heads if not clock.hollow(h)]
    if not solid:
        return 0
    tiny = [(h, t, w) for h, t, w in solid if t < .76 and w < .95]
    full = [t for _, t, w in solid if t >= .88 and w >= 1]
    if len(tiny) < 3 or len(full) < 3 or len(solid)-len(tiny)-len(full) > .05*len(tiny) or np.median(full) < 1.3*np.median([t for _, t, _ in tiny]):
        return 0
    changed = 0
    ours = {id(h) for h, _, _ in tiny}
    for p in pages:
        row = defaultdict(list)
        for h in p.heads:
            if id(h) in ours:
                row[h.system, h.bar].append(h)
        for group in row.values():
            if len(group) >= 3:
                for h in group:
                    changed += not h.grace
                    h.grace = True
    return changed


SMALL, GREY, ROW = .87, .93, 4                         # height of a small head beside a full one, the gap between the sizes, and the longest little group


def leaning_heads(pages):
    """Call small heads grace notes where a few of them lead into a full-sized note of their staff.

    How much smaller an edition prints them differs, so the piece itself says what small is: its solid heads have to fall
    into two sizes with next to nothing in between. Read as full notes, a few of them crowd a bar until its chords land on
    each other. Rows of small notes that carry a bar by themselves are left to small_heads and to the clock."""
    size = {}
    for p in pages:
        for h in p.heads:
            if not clock.hollow(h):
                sp = p.systems[h.system].staves[h.staff].space
                size[id(h)] = h.h/sp, h.w/sp
    if len(size) < 20:
        return 0
    tall, wide = np.percentile([v[0] for v in size.values()], 75), np.percentile([v[1] for v in size.values()], 75)
    rel = {k: max(t/tall, w/wide) for k, (t, w) in size.items()}
    tiny = {k for k, v in rel.items() if v < SMALL}
    between = sum(SMALL <= v < GREY for v in rel.values())
    if len(tiny) < 3 or between > .1*len(tiny) or len(tiny) > .4*len(rel):
        return 0
    changed = 0
    for p in pages:
        rows = defaultdict(list)
        for h in p.heads:
            rows[h.system, h.staff, h.bar].append(h)
        for (i, r, _), hs in rows.items():
            sp, at = p.systems[i].staves[r].space, []
            for h in sorted(hs, key=lambda h: h.x):
                if at and h.x-at[-1][0].x < .6*sp:
                    at[-1].append(h)
                else:
                    at.append([h])
            small = [all(h.grace or id(h) in tiny for h in c) for c in at]
            k = 0
            while k < len(at):
                n = k
                while n < len(at) and small[n]:
                    n += 1
                if k < n < len(at) and n-k <= ROW and at[n][0].x-at[n-1][0].x < 5*sp:
                    for c in at[k:n]:
                        for h in c:
                            changed += not h.grace
                            h.grace = True
                k = n+1
    return changed


def grace_tail(page):
    """Reconsider a small detected head that continues two grace notes by step.
    Use its measured staff position. The neighbours only test its plausibility.
    """
    weak = [d for d in page.dets if d['cls'].startswith('note_') and .08 < d['conf'] < .3
            and d.get('attrs', {}).get('grace', '<na>') != '<na>']
    if not weak:
        return
    by = defaultdict(list)
    for h in page.heads:
        by[h.system, h.staff, h.bar].append(h)
    for (system, staff, bar), group in by.items():
        if sum(h.grace for h in group) < 2:
            continue
        row = page.systems[system].staves[staff]
        line = sorted(group, key=lambda h: h.x)
        for a, b, main in zip(line, line[1:], line[2:]):
            if not (a.grace and b.grace and not main.grace and abs(b.pos-a.pos) == 1):
                continue
            gap = b.x-a.x
            if not .5*row.space < gap < 1.5*row.space:
                continue
            for d in sorted(weak, key=lambda d: -d['conf']):
                l, t, r, u = d['xyxy']
                x, y = (l+r)/2, (t+u)/2
                if not (.65*gap < x-b.x < 1.35*gap and .5*row.space < main.x-x < 2*row.space
                        and .7*b.w < r-l < 1.3*b.w and .7*b.h < u-t < 1.3*b.h):
                    continue
                pos = row.pos(x, y)
                if abs(pos-round(pos)) > .35 or round(pos)-b.pos != b.pos-a.pos:
                    continue
                h = pitch.Head(x, y, r-l, u-t, d['conf'], d['cls'][5:], tuple(d['xyxy']),
                               stem=d['attrs'].get('stem_dir', b.stem), grace=True,
                               system=system, staff=staff, bar=bar, pos=round(pos))
                h.line = None
                page.heads.append(h)
                break


def read(pngs, cost=None, tie_rule=curves.RULE, known=None, piano=False, tell=None):
    global MOVE, SHORT, SIGN, STRAY, DOUBT, SUMS
    C = {**clock.COST, **(cost or {})}
    context = bool(C.pop('section_context', False))
    C.setdefault('alike', context)
    DOUBT, SUMS = C.pop('doubt', DOUBT), C.pop('sums', SUMS)
    MOVE, SHORT = C.pop('move', MOVE), C.pop('short', SHORT)
    C.setdefault('blank', BLANK)
    tie_rule = {**tie_rule, **{k[4:]: C.pop(k) for k in list(C) if k.startswith('tie_')}}
    tie_rule.setdefault('section_context', context)
    if C.pop('joint_curves',True): tie_rule['competing_slurs']=True
    SIGN, STRAY = C.pop('sign', SIGN), C.pop('stray', STRAY)
    tell = tell or (lambda share: None)
    data = [page_of(p, cached(p)) for p in pngs]
    pages = [d[0] for d in data]
    if C.pop('round5_ottava', True):
        import cv2
        from dashes import octave_lines
        from layout import Ink
        for p,png in zip(pages,pngs):
            if not any(d['cls'].startswith('octave') and d['conf']>=.4 for d in p.dets):
                continue
            gray=pdfpages.picture(png)
            if p.zoom != 1:
                gray=cv2.resize(gray,None,fx=p.zoom,fy=p.zoom,interpolation=cv2.INTER_CUBIC)
            p.lines=octave_lines(Ink(gray),p.systems,p.dets,p.heads,extended=True)
    for p in pages if piano else ():
        accompaniment(p)
    if C.pop('rolled_edges', True):
        for page, png in zip(pages, pngs):
            rolled_edges(page, png)
    second = C.pop('second', True)
    habit = C.pop('theory', True)
    found, spare = [], []
    import cv2
    from heights import restore_screened
    for p, png in zip(pages, pngs):
        gray = lru_cache(1)(lambda png=png: pdfpages.picture(png))
        restore_screened(p, gray)
        cancelled(p, gray)
        crosses(p, gray)
    announced(pages)
    sizes = C.pop('sizes', True)
    if sizes:
        small_heads(pages)
    if sizes and C.pop('leaning', context):
        leaning_heads(pages)
    octave_runs, signs_own = C.pop('octave_runs', context), C.pop('signs_own', context)
    if C.pop('round4_grace', False):
        import structural4
        structural4.small_leaders(pages)
    flag_evidence = {}
    count_flags = C.pop('round5_flag_count',False)
    terminal_flags = C.pop('round7_terminal_flags',True)
    for page_index,((p, tokens, _), png) in enumerate(zip(data, pngs)):
        same_stem(p)
        extend_short_beamed_stem(p, png)
        look = lru_cache(1)(lambda p=p, png=png: twins.resemblance(
            pdfpages.picture(png), p.heads, float(np.median([s.space for y in p.systems for s in y.staves]))))
        if octave_runs:
            doubling.complete(p, look)
        if signs_own:
            doubling.unowned(p, look)
        if (count_flags or terminal_flags) and any(d['cls']=='flag' and d['conf']>=.8 for d in p.dets):
            import flag_count
            gray=pdfpages.picture(png)
            if p.zoom != 1:
                gray=cv2.resize(gray,None,fx=p.zoom,fy=p.zoom,interpolation=cv2.INTER_CUBIC)
            if proof:=flag_count.revise(p,gray,terminal=terminal_flags and not count_flags):flag_evidence[page_index]=proof
        old_rests(p, lru_cache(1)(lambda png=png: pdfpages.picture(png)))
        rests = defaultdict(list) if second else None
        ev = clock.events(p, tokens, rests)
        if tidy(p, ev, context):
            if second:
                rests.clear()
            ev = clock.events(p, tokens, rests)
        found.append(ev)
        spare.append(rests)
    if C.pop('styled', 1):
        styled(pages)
    for p, ev in zip(pages, found):
        p.meters = page_signs(p.systems, p.dets)[2]
        placed(p, ev)
    signs = meters(pages)
    items = []
    for p, ev in zip(pages, found):
        for i, sy in enumerate(p.systems):
            sp = sy.staves[0].space
            items += [(ev.get((i, j), []), sp) for j in range(len(sy.bars)-1)]
    q = [round(l*clock.Q) for l in LENGTHS]
    fit, hidden = [], {}
    for n, ((e, sp), (l, sign)) in enumerate(zip(items, signs)):
        tell(.45*n/len(items))
        row = [clock.decode(e, v, sp, C, 24) if e else 0. for v in q]
        k = LENGTHS.index(l) if l in LENGTHS else None
        if e and k is not None and row[k] > min(row)+TROUBLE:
            c, hidden[n] = unnumbered(e, q[k], sp, C, row[k])
            # A bar that reads well as triplets is no sign of a new meter, however many of them follow one another.
            row[k] = min(row) if c < min(row)+AGREES else c
        if e and k is not None and row[k] > POOR and not hidden.get(n):
            row[k], hidden[n] = overfull(e, q[k], sp, C, row[k])    # may also be a new meter, if more such bars follow
        fit.append(row)
    L = known or lengths(fit, signs)
    for n, chosen in hidden.items():
        if chosen and L[n] == signs[n][0]:
            e, sp = items[n]
            plain, old = settle(e, round(L[n]*clock.Q), sp, C), [(x, x.tuplet, x.onset) for x in chosen]
            triplets(chosen)
            if settle(e, round(L[n]*clock.Q), sp, C)+PLAIN > plain:
                for x, *kept in old:
                    x.tuplet, x.onset = kept
    def solve(n):
        e, sp = items[n]
        return settle(e, round(L[n]*clock.Q), sp, C) if e else 0.

    # The native search releases the GIL. Bars own their events, and results stay in print order.
    cost = []
    with ThreadPoolExecutor(6 if len(items) >= 100 else 1) as pool:
        for c in pool.map(solve, range(len(items))):
            cost.append(c)
            tell(.45+.35*len(cost)/len(items))
    cadenzas, in_turn = C.pop('cadenzas', context), C.pop('in_turn', context)
    if not known:
        L = list(L)
        runs = long_runs(pages)
        for n, (e, sp) in enumerate(items):
            if runs[n]:
                continue                                  # the small notes fill what the others leave open
            length = turns.even(e, round(L[n]*clock.Q), sp, lambda part, ticks: settle(part, ticks, sp, C)) if in_turn else None
            if length:
                clock.number(e)
                L[n], cost[n] = length/clock.Q, min(cost[n], EVEN)
                continue
            free = unmeasured(e, round(L[n]*clock.Q), sp, C, cost[n]) if cadenzas and cost[n] > DOUBT else None
            if free:
                cost[n], L[n] = free[0], free[1]/clock.Q
                continue
            short = partial([x for x in e if not x.skipped], round(L[n]*clock.Q))
            if short and cost[n] > SHORT:
                c = settle(e, short, sp, C)
                if c < cost[n]-SHORT:
                    L[n], cost[n] = short/clock.Q, c
                else:
                    settle(e, round(L[n]*clock.Q), sp, C)
    edits = {}
    if second:
        edits = second_look.revisit(pages, spare, items, L, cost, signs, fit, LENGTHS, C, settle, known, tell)
    # Only the winning heads can consume an accidental, carry it, or become a tie endpoint.
    joint_timing = {}
    if C.pop('joint_rhythm',True):
        from joint_candidates import rhythm_revisit
        joint_timing = rhythm_revisit(items,L,cost,C)
    grouping = {}
    if habit and C.pop('grouping', True):
        import beam_groups, theory_repair
        grouping = beam_groups.revise(pages, pngs, items, L, cost, C, settle,
                                      theory_repair.snapshot, theory_repair.restore)
    import severe_timing
    severe_ottava = severe_timing.recover_wide_ottava(items,pages,pngs,pdfpages.picture) if C.get('severe_column_repair',True) else {}
    placed_signs = [p.meters for p in pages]
    naming = (C['blank'], C.pop('floor', FLOOR), C.pop('squiggle', SQUIGGLE), C.pop('gather', True), (C.pop('dashed', DASHED), C.pop('carry', CARRY)), C.pop('round7_separate_signs',True), bool(C.pop('signs_around', context)))
    octave_edits = {}
    if C.pop('round4_octave_reserve',False):
        import structural4
        octave_edits = structural4.octave_reserves(items,pages)
    for p in pages:
        grace_tail(p)
    name_all(pages, *naming)
    borne, old = False, twins.worn(pages)
    for p, png in zip(pages, pngs):
        more = twins.seconded(lru_cache(1)(lambda png=png: pdfpages.picture(png)), p, old)
        p.dets = p.dets+more
        borne = borne or bool(more)
    if borne:
        name_all(pages, *naming)
    for p, kept in zip(pages, placed_signs):
        p.meters = kept
    # The piece's own habits: a section in continuous triplets, a staff that plays one line (theory_repair.py).
    habits = {}
    if habit:
        import theory_repair
        habits = theory_repair.revisit(pages, items, L, cost, signs, C, settle, pngs=pngs)
        if any(edit['kind'] in ('recover head', 'shared stem') for edit in habits.values()):
            for p in pages:
                p.heads.sort(key=lambda h: (h.system, h.bar, h.x))
            name_all(pages, *naming)
            for p, kept in zip(pages, placed_signs):
                p.meters = kept
            for n, edit in habits.items():
                if edit['kind'] == 'recover head':
                    edit['pitch'] = next(int(h.midi) for e in items[n][0] for h in e.heads if getattr(h, 'recovered', False))
    for n, edit in {**joint_timing, **grouping, **octave_edits, **severe_ottava}.items():
        if n in habits:
            habits[n]['why'] = edit['why'] + habits[n]['why']
        else:
            habits[n] = edit
    import structural4
    for flag, rule in (('round4_pickup',structural4.pickup),('round4_free',structural4.free_bars),('round4_repeat',structural4.repeated),('round4_alternation',structural4.shared_alternation)):
        if C.pop(flag,False):
            habits.update(rule(items,L,cost,C))
    if C.pop('round4_octave_free',True) and not known:
        habits.update(structural4.octave_free(items,L,cost,pages))
    if (count_flags or terminal_flags) and flag_evidence:
        for n,proof in flag_count.apply_anchored(pages,items,L,flag_evidence,terminal=terminal_flags and not count_flags).items():
            habits.setdefault(n,dict(kind='flag count',why=[],pitch=None))['why'].append('independently counted flags with preserved following or bar-end anchor')
    habits.update(structural4.independent_dotted_lane(items,L))
    if C.pop('pickups', context):
        import alike
        for n, (ev, sp) in enumerate(items):
            moved = alike.pickups(ev, round(L[n]*clock.Q), sp)
            if moved:
                clock.number(ev)
                habits.setdefault(n, dict(kind='pickup', cost=round(float(cost[n]), 2), why=[], pitch=None))
                habits[n]['why'] = habits[n]['why'] + ['a short note leads into the next beat']
    if C.pop('severe_column_repair', True) and not known:
        import severe_timing
        for n,edit in severe_timing.repair(items,L,cost,pages,C,unmeasured,signs).items():
            if n in habits: edit['why'] = [*habits[n].get('why',[]), *edit['why']]
            habits[n]=edit
    evs = [[e for e in ev if not e.skipped] for ev, _ in items]
    taken = []
    ends = [d[2] for d in data]
    if C.pop('round7_hollow_ties', True):
        for n, proof in curves.repair_tied_hollow_chords(pages,ends,L,evs).items():
            habits.setdefault(n,dict(kind='tied chord geometry',why=[],pitch=None))['why'].append(str(proof))
    bars, ties = assemble(pages, ends, L, evs, None, tie_rule, taken)
    return bars, L, dict(section_context=context, cost=cost, events=evs, pages=pages, ties=ties, signs=signs, edits=edits, habits=habits, ends=ends, tie_arcs=taken, flag_evidence=flag_evidence)


def song_truth(song):
    """Per printed line, the transcription's own bars."""
    dst = ROOT/f'Saved/Omr/clock/truth/{song}.pkl'
    if not dst.exists():
        evidence.save(dst, [([(list(b), list(b.small)) for b in r], l) for r, l in
                            (bench.read_xml(OLIMPIC/(s+'.musicxml')) for s in songs_of(song))])
    out = []
    for r, l in evidence.load(dst):
        bars = [bench.Bar(b) for b, _ in r]
        for b, (_, small) in zip(bars, r):
            b.small = small
        out.append((bars, l))
    return out


def songs_of(song):
    for split in ('dev', 'test'):
        found = olimpic_songs(split).get(song)
        if found:
            return found


def clean(bars):
    out = []
    for bar in bars:
        d = {}
        for n in bar:
            k = (round(n.on*48), n.pitch)
            if k not in d or d[k].dur < n.dur:
                d[k] = n
        out.append(bench.Bar(sorted(d.values())))
        out[-1].small = getattr(bar, 'small', [])
    return out


def columns(pngs):
    """The earlier shared-column timing on identical detections, for comparison."""
    import rhythm
    data = [page_of(p, cached(p)) for p in pngs]
    pages = [d[0] for d in data]
    name_all(pages)
    bars, L, meter = [], [], 4.
    signs = iter(meters(pages))
    for p in pages:
        by = rhythm.symbols(p)
        rhythm.ties(p, [s for b in by.values() for s in b])
        for i, sy in enumerate(p.systems):
            for j in range(len(sy.bars)-1):
                meter = next(signs)[0] or meter
                rhythm.decode(by[i, j], sy.staves[0].space, meter)
                bars.append(bench.Bar(bench.Note(s.on, s.duration, s.head.midi, (s.row, str(s.voice)), (0, str(s.row)))
                                      for s in by[i, j] if s.head and not s.head.grace and not s.stop))
                bars[-1].small = [s.head.midi for s in by[i, j] if s.head and s.head.grace]
                L.append(meter)
    return clean(bars), L, dict(pages=pages)


def job(args):
    name, cost = args
    t = time.monotonic()
    pngs = sources(name)
    if not all(cached(p).exists() for p in pngs):
        return name, None, None, 0
    bars, L, info = columns(pngs) if cost == 'columns' else read(pngs, cost, piano=name.startswith('ol:'))
    if name.startswith('ol:'):
        # Lines are compared one by one. Which bars belong to a printed line is known.
        C, why = Counter(), Counter()
        n = 0
        for p, (r, rl) in zip(info['pages'], song_truth(name[3:])):
            m = sum(len(sy.bars)-1 for sy in p.systems)
            c, w, _ = bench.compare((clean(r), rl), (bars[n:n+m], L[n:n+m]))
            C.update(c); why.update(w)
            n += m
    else:
        from experiments import reference
        C, why, _ = bench.compare(reference(name), (bars, L), name == 'op25no5')
    return name, C, why, time.monotonic()-t


def evaluate(names, cost=None, workers=12, show=True):
    total, why = Counter(), Counter()
    rows = {}
    with ProcessPoolExecutor(workers) as pool:
        for name, c, w, sec in pool.map(job, [(n, cost) for n in names]):
            if c is None:
                continue
            rows[name] = c
            total.update(c); why.update(w)
            if show:
                print(bench.line(name, c), c['exact'], c['bars'], round(sec, 1), flush=True)
    print(bench.HEAD)
    print(bench.line('ALL %d' % len(rows), total), total['exact'], total['bars'], dict(why), flush=True)
    return rows, total


if __name__ == '__main__':
    from experiments import dev
    from regress import pieces
    what = sys.argv[1]
    names = {'dev': dev, 'hist': pieces, 'blind': ['ol:'+s for s in olimpic_songs('test')]}.get(what) or (
        ['ol:'+s for s in list(olimpic_songs())[:int(sys.argv[2])]] if what == 'ol' else what.split(','))
    cost = {k: float(v) for k, v in (a.split('=') for a in sys.argv if '=' in a)}
    out = evaluate(names, 'columns' if 'columns' in sys.argv else cost, show='quiet' not in sys.argv)
    if what in ('blind', 'hist'):
        evidence.save(ROOT/f"Saved/Omr/clock/results/{what}-{'columns' if 'columns' in sys.argv else 'clock'}.pkl", out)
