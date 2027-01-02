"""The piece's own habits as a prior for the clock reader.

After every bar has been decoded and every head named, theory.py describes what the document does most of the
time: in this section the right hand plays triplet eighths, one note at a time. A bar that breaks such a habit and
reads badly is decoded again with the habit in mind:

- a head struck together with another where the staff always plays one line, and that is the least sure or the
  least musical of the two, is dropped;
- an event in a figuration that has one onset too many is tried without it;
- the onsets the habit expects are offered to the decoder as a prior, with the tuplet the habit implies.

An edit is kept only if the bar then reads at least as well as before, once its price and the strength of the habit
are counted. The price of dropping a head grows with the detector's confidence in it. Nothing here reads a piece
name, a reference or a bar number. Every edit is recorded, with why it was made, in info['theory'].
"""
from collections import defaultdict
from copy import copy
import numpy as np
import alike
import beam_sums
import clock
import theory as T
from clock import Q

HABIT = 4.                                    # cost of a beat that breaks a solid habit, times the habit's share
TEXTURE = 10.                                 # an onset with more heads than a one-line staff ever plays
SLACK = 4.
STRAIN = 6.                                   # a bar that already reads this well is left alone unless a head is doubled
DROP, SURE = 3., 6.                           # price of dropping a head: DROP + SURE * its confidence
KEEP = .92                                    # a head the detector is this sure of is never dropped
PRIOR = 1.                                    # price of reading a bar with the habit's onsets
MARGIN = .5
BINS = 768                                    # onset bins of the decoder, 1/48 of a quarter each
LINES = {'barLine_final': 'end', 'barLine_double': 'double', 'barLine_repeat': 'repeat', 'barLine_repeatEnd': 'repeat',
         'barLine_repeatBoth': 'repeat', 'barLine_heavy': 'heavy'}


def line_of(mark):
    mark = mark or ''
    if mark in LINES:
        return LINES[mark]
    if 'repeat' in mark.lower():
        return 'repeat'
    if 'final' in mark.lower():
        return 'end'
    if 'double' in mark.lower():
        return 'double'
    return 'plain'


def fifths_at(page, i, x):
    keys = getattr(page, 'keys', None)
    if not keys or i >= len(keys) or not keys[i]:
        return 0
    f = [v for at, v in keys[i] if at <= x]
    return int(f[-1] if f else keys[i][0][1])


def layout(pages, L, signs):
    """Measures of the document, in the order of items: start, length, key, meter and the bar line at the right."""
    out, t, n = [], 0., 0
    for p in pages:
        for i, sy in enumerate(p.systems):
            for j in range(len(sy.bars)-1):
                meter = T.guess_meter(L[n]) if n < len(L) else None
                line = line_of(sy.marks[j+1] if j+1 < len(sy.marks) else '')
                out.append(T.Measure(t, L[n], fifths_at(p, i, sy.bars[j]), meter, line))
                t += L[n]
                n += 1
    # A time signature printed again, as at the head of a variation, starts a new section.
    for k in range(1, len(out)):
        if k < len(signs) and signs[k][1] and out[k-1].line == 'plain':
            out[k-1].line = 'double'
    return out


def tones_of(items, measures):
    tones = []
    for n, ((ev, _), m) in enumerate(zip(items, measures)):
        for e in ev:
            if e.skipped or not e.heads:
                continue
            for h in e.heads:
                tones.append(T.Tone(m.start+e.on/Q, max(e.duration, 1)/Q, int(h.midi), min(1, e.staff), n, float(getattr(h, 'conf', 1.)), (e, h)))
    return tones


STATE = ('on', 'duration', 'ratio', 'voice', 'skipped', 'onset', 'tuplet', 'heads')


def snapshot(ev):
    return [(e, {k: copy(getattr(e, k)) for k in STATE}) for e in ev]


def restore(saved):
    for e, s in saved:
        for k, v in s.items():
            setattr(e, k, v)


def deviation(ev, m, f, ends, n):
    """How far one staff of a decoded bar is from a habit, in severity-weighted beats."""
    tones = [T.Tone(m.start+e.on/Q, e.duration/Q, 60, e.staff, n) for e in ev if not e.skipped and e.heads and e.staff == f.staff]
    pats = T.beat_patterns(tones, m, f.staff)
    bad = 0.
    for k, pat in enumerate(pats):
        if pat != f.pattern:
            last = n in ends and k >= len(pats)-2
            bad += .3 if last else 1.
    return bad*f.share


def judge_of(reading):
    return reading[0]-reading[1]


def crowding(ev, f):
    """Onsets of one staff with more heads than the staff's usual texture, times the habit's share."""
    at = defaultdict(int)
    for e in ev:
        if not e.skipped and e.heads and e.staff == f.staff:
            at[e.on] += len(e.heads)
    return sum(1 for v in at.values() if v > f.texture)*f.texture_share


def expected(m, f):
    """Onsets in ticks from the bar line that the habit asks of a full bar."""
    out = []
    k = 0
    while m.start + k*f.beat < m.start + m.length - T.EPS:
        out += [round(k*f.beat*Q) + o*Q//T.GRID for o in f.pattern]
        k += 1
    return [o for o in out if o < round(m.length*Q)]


def lean(notes, ticks, division):
    """Offer the decoder the habit's onsets, one per note event in print order, and the tuplet it implies."""
    for e, t in zip(notes, ticks):
        prior = np.full(BINS, 1e-4, np.float32)
        k = int(round(t*T.GRID/Q))
        if 0 <= k < len(prior):
            prior[k] = 1.
        prior /= prior.sum()
        e.onset = prior if e.onset is None else (.35*np.asarray(e.onset, np.float32) + .65*prior).astype(np.float32)
        if division == 'triplet':
            e.tuplet = {'3/2': .85, 'none': .15}
        elif division == 'duplet':
            e.tuplet = {'none': .95, '3/2': .05}


def suspicion(e, tones_by_event, an):
    """Least likely to be printed first: faint, then outside the harmony, then a leap away and straight back."""
    conf = min((getattr(h, 'conf', 1.) for h in e.heads), default=1.)
    kinds = [an.nonchord.get(id(t), 'chord') for t in tones_by_event.get(id(e), [])]
    odd = sum(k in ('unexplained', 'incomplete neighbor', 'escape') for k in kinds)
    return (conf, -odd)


def ink_head(mask, staff, left, right, first=False):
    """Look for a stem from the shared beam to a filled head in the gap.
    Measure the pitch from ink, independently of the neighbouring pitches."""
    from stemlines import Stem
    sp = staff.space
    a, b = left.line, right.line
    way = a.way
    if first:
        # Require a continuous beam extending one slot before both visible stems.
        mid, tip = 2*a.x-b.x, 2*a.tip-b.tip
        xs = np.arange(round(min(mid,a.x)+.3*sp), round(max(mid,a.x)-.3*sp))
        ys = np.rint(tip+(xs-mid)*(a.tip-tip)/(a.x-mid)+way*.18*sp).astype(int)
        band = np.arange(-round(.16*sp), round(.16*sp)+1)
        tip += way*.25*sp
        if (not len(xs) or xs[0] < 0 or xs[-1] >= mask.shape[1] or ys.min()+band[0] < 0
                or ys.max()+band[-1] >= mask.shape[0]
                or mask[ys[:, None]+band, xs[:, None]].max(axis=1).mean() < .88):
            return None
    else:
        mid = (a.x+b.x)/2
        tip = (a.tip+b.tip)/2+way*.22*sp
    candidates = []
    for u in range(round(mid-.55*sp), round(mid+.55*sp)+1):
        x = u-way*.55*sp
        for pos in range(-8, 9):
            y = staff.y(x, pos)
            if not 2.4*sp < (y-tip)*way < 5.5*sp:
                continue
            lo, hi = sorted((round(tip), round(y-way*.35*sp)))
            l, r = round(x-.44*sp), round(x+.44*sp)
            top, low = round(y-.32*sp), round(y+.32*sp)
            if min(top, lo, l, u-1) < 0 or max(low, hi) >= mask.shape[0] or max(r, u+1) >= mask.shape[1]:
                continue
            stem = mask[lo:hi, u-1:u+2]
            head = mask[top:low, l:r]
            if stem.size and head.size and stem.max(axis=1).mean() > .96 and head.mean() > .84:
                candidates.append((head.mean()+.25*stem.mean(), pos, x, y, u))
    if not candidates or len({c[1] for c in candidates}) != 1:
        return None
    _, pos, x, y, u = max(candidates)
    h = copy(left)
    h.recovered = True
    h.ties, h.others = [], []
    h.x, h.y, h.pos, h.conf = x, y, pos, .85
    h.box = (x-h.w/2, y-h.h/2, x+h.w/2, y+h.h/2)
    h.line = Stem(u, min(tip,y), max(tip,y), way, 1, a.beam, 0 if first else 1, 1)
    h.dist, h.kind, h.dots = {'eighth': 1.}, 'eighth', 0
    h.onset, h.tup, h.printed = None, {'3/2': .85, 'none': .15}, None
    return h


def recover(notes, f, m, page, png):
    """A single missing interior eighth in an otherwise regular triplet run."""
    if (f.pattern != (0, 16, 32) or f.share < .75 or f.texture_share < .95 or f.texture != 1
            or len(notes) < 5 or len(notes)+1 != len(expected(m, f))
            or any(len(e.heads) != 1 or e.heads[0].kind != 'eighth' for e in notes)):
        return None
    gaps = np.diff([e.x for e in notes])
    unit = np.median(gaps)
    k = int(np.argmax(gaps))
    if k % 3 == 1 or not 1.7*unit < gaps[k] < 2.5*unit or np.max(np.delete(gaps,k)) > 1.4*unit:
        return None
    first = k % 3 == 2
    if first and k+2 >= len(notes):
        return None
    a, b = notes[k+1:k+3] if first else notes[k:k+2]
    left, right = a.heads[0], b.heads[0]
    if (not left.line or not right.line or left.line.beam < 0 or left.line.beam != right.line.beam
            or left.line.way != right.line.way or not left.line.way):
        return None
    from marks import ink_of
    staff = page.systems[left.system].staves[left.staff]
    h = ink_head(ink_of(png, page), staff, left, right, first)
    if h:
        return clock.Event(h.x, a.staff, [h], {Q//2: 1.}, h.tup, stem=a.stem,
                           slot=a.slot, conf=h.conf, beams=a.beams & b.beams)




def paired_beams(ev, page, png):
    """Two equal rest-led beats, one missing the final stem of its double beam."""
    from marks import ink_of
    for staff in {e.staff for e in ev}:
        run = sorted((e for e in ev if e.staff == staff), key=lambda e:e.x)
        if len(run) != 7 or [i for i,e in enumerate(run) if not e.heads] not in ([0,3],[0,4]):
            continue
        # A dot can be an articulation. Keep the plain value when the
        # detector supports it and let the full decode price that alternative.
        if any(e.values.get(Q//4, 0) < .15 for e in run):
            continue
        cut = next(i for i in (3,4) if not run[i].heads)
        short, full = (run[:cut],run[cut:]) if cut == 3 else (run[cut:],run[:cut])
        a,b = short[1:]
        if (not a.beams & b.beams or not full[1].beams & full[2].beams & full[3].beams
                or not .7 < (b.x-a.x)/max(1,full[2].x-full[1].x) < 1.4):
            continue
        x, y = a.heads[0], b.heads[0]
        if (not x.line or not y.line or x.line.beam < 0 or x.line.beam != y.line.beam
                or x.line.way != y.line.way or x.line.right != 2 or y.line.left != 2):
            continue
        st = page.systems[x.system].staves[staff]
        h = ink_head(ink_of(png,page), st, y, x, first=True)
        if not h or h.x >= page.systems[x.system].bars[x.bar+1] or cut == 3 and h.x >= full[0].x:
            continue
        h.line.left, h.line.right = 2, 0
        h.kind, h.dist, h.tup = '16th', {'16th': 1.}, {'none': 1.}
        return clock.Event(h.x, staff, [h], {Q//4: 1.}, h.tup, stem=a.stem, slot=a.slot,
                           conf=h.conf, beams=a.beams & b.beams)


def separate(notes, count, sp):
    """Keep both heads when their horizontal spacing fits consecutive slots."""
    heads = sorted([h for e in notes for h in e.heads], key=lambda h: h.x)
    if len(heads) != count or len(notes) != count-1 or count < 5:
        return None
    pair = next((e for e in notes if len(e.heads) == 2), None)
    gaps = np.diff([h.x for h in heads])
    if not pair or min(gaps) < max(1.25*sp, .7*np.median(gaps)) or max(gaps) > 1.45*np.median(gaps):
        return None
    a, b = pair.heads
    if a.kind != b.kind or a.line and a.line is b.line:
        return None
    split = []
    for h in (a, b):
        e = copy(pair)
        e.x, e.heads, e.conf, e.onset = h.x, [h], h.conf, getattr(h, 'onset', None)
        split.append(e)
    return pair, split


def same_stem(ev, page):
    """An isolated ledger head on the same physical stem as a close chord."""
    for e in ev:
        if len(e.heads) != 1:
            continue
        h = e.heads[0]
        if abs(getattr(h, 'pos', 0)) < 10 or not h.line or h.line.beam >= 0:
            continue
        for other in ev:
            if (other.staff == e.staff or len(other.heads) < 2 or
                    not all(g.line is h.line and g.kind == h.kind for g in other.heads)):
                continue
            staff = page.systems[h.system].staves[other.staff]
            pos = staff.pos(h.x, h.y)
            heights = sorted([pos]+[g.pos for g in other.heads])
            if abs(pos-round(pos)) < .3 and max(np.diff(heights)) <= 2.3:
                return e, other, round(pos)


def triplets(items, tones, measures, spans):
    """(bar, staff) in a passage whose beams hold three eighths each, where several already read as triplets."""
    by = defaultdict(list)
    for t in tones:
        by[t.bar].append(t)
    out = set()
    for a, b in spans:
        for staff in (0, 1):
            hits = sum(p == (0, 16, 32) for i in range(a, b) for p in T.beat_patterns(by[i], measures[i], staff))
            beams = [g for i in range(a, b) for g in beam_sums.runs(items[i][0]) if g[0].staff == staff]
            threes = sum([beam_sums.written(e) for e in g] == [Q//2]*3 for g in beams)
            if hits >= 4 and threes >= 6 and threes >= .6*len(beams):
                out |= {(i, staff) for i in range(a, b)}
    return out


def revisit(pages, items, L, costs, signs, C, settle, tell=None, pngs=None):
    """Try the habit on strained bars. Returns {bar: [edit]} and changes items, costs and the pages' heads in place."""
    measures = layout(pages, L, signs)
    if len(measures) != len(items):
        return {}
    sums = {}
    # A line can switch staff halfway through a tuplet. Require repetition in a
    # neighbouring bar and let the decoder place all the other voices freely.
    shared = [beam_sums.interlocked(ev, round(length*Q)) for (ev, _), length in zip(items, L)]
    for n, places in enumerate(shared):
        if not places or not np.isfinite(costs[n]) or not any(
                0 <= j < len(shared) and shared[j] and L[j] == L[n] for j in (n-1, n+1)):
            continue
        ev, sp = items[n]
        base = snapshot(ev)
        for e, tick, triplet in places:
            beam_sums.lean(e, tick)
            if triplet:
                e.tuplet = {'3/2': .99, 'none': .01}
        c = settle(ev, round(L[n]*Q), sp, C)
        if c <= costs[n]-beam_sums.GAIN and all(
                not e.skipped and e.on == tick and (not triplet or e.duration == Q//3)
                for e, tick, triplet in places):
            sums[n] = dict(kind='cross-staff triplets', old=round(costs[n], 2), new=round(c, 2),
                           cost=round(c, 2), why=['repeated interlocking eighths'], pitch=None)
            costs[n] = c
        else:
            restore(base)
    # Long passages keep one rhythm. Bars that look like their neighbours are read like them (alike.py).
    if C.get('alike', False):
        sums.update(alike.revise(items, L, costs, {k: v for k, v in C.items() if k != 'alike'}, settle, snapshot, restore))
    first = tones_of(items, measures)
    three = triplets(items, first, measures, T.passages(first, measures))
    for n, ((ev, sp), m) in enumerate(zip(items, measures)):
        if ev and np.isfinite(costs[n]):
            c, what = beam_sums.correct(ev, round(L[n]*Q), sp, C, costs[n], round(T.beat_of(m)*Q), settle, snapshot, restore,
                                        [s for s in (0, 1) if (n, s) in three])
            if what:
                sums[n] = dict(kind='beam arithmetic', old=round(costs[n], 2), new=round(c, 2), cost=round(c, 2), why=what, pitch=None)
                costs[n] = c
    # Freeze the evidence so a repair cannot confirm another repair.
    from collections import Counter
    originals = Counter((round(l*Q), beam_sums.pattern(ev)) for (ev, _), l in zip(items, L))
    for n, ((ev, _), m) in enumerate(zip(items, measures)):
        if n not in sums and np.isfinite(costs[n]) and beam_sums.repeated_dot(
                ev, round(L[n]*Q), round(T.beat_of(m)*Q), originals):
            sums[n] = dict(kind='repeated dotted pair', cost=round(costs[n], 2),
                           why=['short written value and matching full bar'], pitch=None)
    tones = tones_of(items, measures)
    an = T.analyse(tones, measures)
    an.figurations = T.figurations(tones, measures, T.passages(tones, measures, an.sections))
    F = T.findings(tones, measures, an)
    ends = T.phrase_ends(measures, an.sections)
    habits = {}
    for f in an.figurations:
        if f.share >= T.HABIT and len(f.pattern) >= 2:
            for b in range(*f.section):
                habits[b, f.staff] = f
    texture = {}
    for f in an.figurations:
        if f.texture_share >= T.SOLID:
            for b in range(*f.section):
                texture[b, f.staff] = f
    by_event = defaultdict(list)
    for t in tones:
        by_event[id(t.ref[0])].append(t)
    todo = defaultdict(list)
    for f in F:
        if f.kind in ('extra onset', 'division', 'rhythm', 'extra note', 'missing onset'):
            todo[f.bar].append(f)
    edits = dict(sums)
    dropped = set()
    locations = [(page,png) for page,png in zip(pages, pngs or []) for sy in page.systems for _ in sy.bars[1:]]
    for n,(page,_) in enumerate(locations):
        ev, sp = items[n]
        if L[n] == 2 and costs[n] > STRAIN:
            extra = paired_beams(ev, page, locations[n][1])
            if extra:
                base = snapshot(ev)
                kept = sorted([*ev, extra], key=lambda e:e.x)
                cost = settle(kept, 2*Q, sp, C)
                onsets = sorted(e.on for e in kept if e.staff == extra.staff and not e.skipped)
                if cost + 1 < costs[n] and onsets == [i*Q//4 for i in range(8)]:
                    page.heads.extend(extra.heads)
                    edits[n] = dict(kind='recover head', old=round(costs[n],2), new=round(cost+1,2),
                                    cost=round(cost,2), why=['double beam extends to an unassigned stem and head'])
                    items[n], costs[n] = (kept, sp), cost
                    todo.pop(n, None)
                    continue
                restore(base)
        move = same_stem(ev, page)
        if move:
            source, target, pos = move
            h = source.heads[0]
            kept = [e for e in ev if e is not source]
            base = snapshot(ev)
            target.heads = target.heads + [h]
            cost = settle(kept, round(L[n]*Q), sp, C)
            # Charge a split of one physical stem as a broken group, once.
            split_cost = costs[n] + C['broken']
            if cost + MARGIN < split_cost:
                h.staff, h.pos = target.staff, pos
                edits[n] = dict(kind='shared stem', old=round(split_cost,2), original_cost=round(costs[n],2), new=round(cost,2),
                                cost=round(cost,2), why=['one stem for a close chord across the staff boundary'])
                items[n], costs[n] = (kept, sp), cost
                todo.pop(n, None)
            else:
                restore(base)
    for n, found in sorted(todo.items()):
        ev, sp = items[n]
        m = measures[n]
        length = round(L[n]*Q)
        doubled = [f for f in found if f.kind == 'extra note']
        rhythm = [f for f in found if f.kind != 'extra note']
        if costs[n] <= STRAIN and not doubled and not any(f.kind in ('extra onset', 'division') for f in rhythm):
            continue
        staves = {f.staff for f in found}
        def judge(kept):
            return sum(HABIT*deviation(kept, m, habits[n, s], ends, n) for s in staves if (n, s) in habits) + \
                sum(TEXTURE*crowding(kept, texture[n, s]) for s in staves if (n, s) in texture)

        base = snapshot(ev)
        before = [(e.on, e.skipped) for e in ev]
        tried = []

        def trial(kept, price, what, prepare=None):
            """Decode one variant of the bar. Wherever a habit's onsets fit its notes they are offered, in every
            variant alike, so that no variant wins only by the prior."""
            restore(base)
            if prepare:
                prepare()
            for s in staves:
                if (n, s) in habits and not any(not e.heads and e.staff == s for e in kept):
                    f = habits[n, s]
                    notes = sorted((e for e in kept if e.heads and e.staff == s), key=lambda e: e.x)
                    ticks = expected(m, f)
                    if len(notes) == len(ticks):
                        lean(notes, ticks, f.division)
            c = settle(kept, length, sp, C, True)
            if not np.isfinite(c):
                c = settle(kept, length, sp, C)
            tried.append((c + price + judge(kept), c, what, list(kept), snapshot(kept)))
            return tried[-1]

        plain = (costs[n] + judge(ev), costs[n], ('as read',), list(ev), snapshot(ev))
        same = trial(list(ev), 0., ('habit',))
        # 1. A doubled head in a staff that plays one line.
        for f in doubled:
            if len(f.tones) < 2:
                continue
            for t in f.tones[:2]:
                e, h = t.ref
                conf = getattr(h, 'conf', 1.)
                if conf >= KEEP:
                    continue
                price = DROP + SURE*conf - (1. if an.nonchord.get(id(t)) in ('unexplained', 'incomplete neighbor') else 0.)
                if len(e.heads) > 1:
                    # A missing slot cannot be filled by deleting a member of a chord.
                    if (n, e.staff) in habits and sum(len(x.heads) for x in ev if x.staff == e.staff) <= len(expected(m, habits[n, e.staff])):
                        continue
                    def without(e=e, h=h):
                        e.heads = [x for x in e.heads if x is not h]
                    trial(list(ev), price, ('drop head', h, e), without)
                # Separate stems can be real voices, even in a usually single line.
                # Only the excess-event test below may remove an entire stem.
        # 2. A figuration with one event too many: try it without each of the likeliest intruders.
        for s in staves:
            if (n, s) not in habits:
                continue
            restore(base)
            f = habits[n, s]
            notes = sorted((e for e in ev if e.heads and e.staff == s), key=lambda e: e.x)
            split = separate(notes, len(expected(m, f)), sp) if f.texture == 1 and f.texture_share >= T.SOLID else None
            if split:
                pair, pieces = split
                candidate = trial([e for e in ev if e is not pair]+pieces, 1., ('split onset', pair))
                if deviation(candidate[3], m, f, ends, n) or candidate[1] > costs[n]:
                    tried.pop()
            if n < len(locations) and all(e.heads for e in ev if e.staff == s):
                extra = recover(notes, f, m, *locations[n])
                if extra:
                    candidate = trial(sorted([*ev, extra], key=lambda e: e.x), 1., ('recover head', extra.heads[0], extra))
                    if deviation(candidate[3], m, f, ends, n) or candidate[1] > costs[n]:
                        tried.pop()
            if (f.texture == 1 and f.texture_share >= T.SOLID
                    and len(notes) == len(expected(m, f))+1 and all(len(e.heads) == 1 for e in notes)
                    and not any(not e.heads and e.staff == s for e in ev)):
                for e in sorted(notes, key=lambda e: suspicion(e, by_event, an))[:3]:
                    conf = min(getattr(h, 'conf', 1.) for h in e.heads)
                    if conf < KEEP:
                        trial([x for x in ev if x is not e], DROP + SURE*conf, ('drop event', e.heads[0], e))
        restore(base)
        # An edit must beat the same notes read with the same help. A retiming by the habit alone must make the bar
        # obey the habit without reading much worse than it first did.
        edits_ = [t for t in tried if t[2][0] != 'habit']
        choice = min(edits_, key=lambda t: t[0], default=None)
        if choice is None or choice[0] >= min(same[0], plain[0]) - MARGIN:
            choice = None
            restore(same[4])
            if judge(ev) < judge_of(plain) - T.EPS and same[1] <= costs[n] + SLACK and [(e.on, e.skipped) for e in ev] != before:
                choice = same
            restore(base)
        if choice is None:
            continue
        total, c, what, kept, state = choice
        restore(state)
        for e in ev:
            if e not in kept and what[0] != 'split onset':
                e.skipped = True
                dropped.update(id(h) for h in e.heads)
        if what[0] == 'recover head':
            locations[n][0].heads.append(what[1])
        if what[0] == 'drop head':
            dropped.add(id(what[1]))
        items[n] = kept, sp
        edits[n] = dict(kind=what[0], old=round(plain[0], 2), new=round(total, 2), cost=round(c, 2),
                        why=[f'{f.kind}: {f.detail}' for f in found][:3],
                        pitch=int(getattr(what[1], 'midi', 0)) if what[0].startswith('drop') else None)
        costs[n] = c
    if dropped:
        for p in pages:
            p.heads = [h for h in p.heads if id(h) not in dropped]
    return edits


def describe(edits):
    return [f"bar {n+1}: {e['kind']}" + (f" {e['pitch']}" if e.get('pitch') else '') + f", {e['old']} to {e['new']}" for n, e in sorted(edits.items())]
