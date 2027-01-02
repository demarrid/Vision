"""Ties, found from the drawn curve first.

A curve offers its two ends. The heads beside those ends are then asked whether they can be one held note:
the same staff height, one ending exactly when the other begins, nothing struck between. Equal pitch alone never
makes a tie, and a curve whose ends sit better on other heads is a slur."""
from dataclasses import dataclass
import numpy as np
from pitch import SEMI

RULE = dict(reach=2.3, inside=1.6, rise=2.1, confidence=.15, belief=.5, share=.5, blind=1.5)


@dataclass(eq=False)
class Held:
    event: object
    head: object
    page: int
    at: float                                       # quarters from the start of the document
    end: float
    system: int                                     # running number through the document
    small: float = None                             # where the grace notes in front of it begin
    struck: tuple = (False, False)                  # a dot, dash, wedge or accent stands over its chord, and under it


def arc(ink, box):
    """Heights of the curve's ends and which way it bows (+1 above its notes), read from the ink when there is any."""
    l, t, r, b = box
    if ink is not None:
        w = max(2, int((r-l)*.12))
        def mid(x0, x1):
            m = ink[max(0, int(t)):int(b)+1, max(0, int(x0)):int(x1)+1]
            y = np.nonzero(m)[0]
            return t+float(np.median(y)) if len(y) else None
        a, c, z = mid(l, l+w), mid((l+r)/2-w, (l+r)/2+w), mid(r-w, r)
        if None not in (a, c, z):
            return a, z, 1 if c < (a+z)/2 else -1
    return None


def sides(box):
    l, t, r, b = box
    return [(b, b, 1), (t, t, -1)]


FEATURES = ['confidence', 'width', 'height', 'dx left', 'dy left', 'dx right', 'dy right', 'bow known', 'evidence start',
            'evidence end', 'gap', 'between', 'rivals left', 'rivals right', 'level', 'same voice', 'chord ties', 'crosses bar',
            'crosses line', 'left cost', 'right cost', 'distance', 'hole', 'overlap', 'voice next', 'struck', 'passes over', 'lone', 'fewer']
MARKS = ('artic_stacc', 'artic_stacciss', 'artic_ten', 'artic_marc', 'artic_acc')


def gather(pages, ends, L, evs):
    """Sounding heads in document order and the curves drawn beside each line."""
    held, arcs, spaces, edges = [], [], {}, {}
    start = np.cumsum([0]+list(L))
    n = system = 0
    from clock import Q
    for q, p in enumerate(pages):
        first = system
        small = sorted((h for h in p.heads if h.grace), key=lambda h: -h.x)
        marks = [((d['xyxy'][0]+d['xyxy'][2])/2, (d['xyxy'][1]+d['xyxy'][3])/2) for d in p.dets if d['cls'] in MARKS and d['conf'] > .5]
        for sy in p.systems:
            spaces[system] = sy.staves[0].space
            edges[system] = sy.bars[-1] if sy.bars else 0
            for _ in range(len(sy.bars)-1):
                for e in evs[n]:
                    beside = articulated(e.heads, marks, spaces[system])
                    for h in e.heads:
                        held.append(Held(e, h, q, start[n]+e.on/Q, start[n]+(e.on+e.duration)/Q, system, graced(small, h, spaces[system]), beside))
                        held[-1].bar = n
                n += 1
            system += 1
        if not p.systems:
            continue
        holds = [d for d in p.dets if d['cls'] == 'fermata']
        for k, d in enumerate(p.dets):
            if d['cls'] == 'curve' and not any(o['conf'] > d['conf'] and same(o['xyxy'], d['xyxy']) for o in holds):
                y = (d['xyxy'][1]+d['xyxy'][3])/2
                i = int(np.argmin([min(abs(s.mid()-y) for s in sy.staves) for sy in p.systems]))
                arcs.append((q, first+i, d['xyxy'], d['conf'], ends[q].get(k)))
    return held, arcs, spaces, edges


def same(p, q):
    """Whether two boxes hold the same ink: the arc of a fermata is no slur."""
    w, h = min(p[2], q[2])-max(p[0], q[0]), min(p[3], q[3])-max(p[1], q[1])
    return w > 0 and h > 0 and w*h > .6*((p[2]-p[0])*(p[3]-p[1])+(q[2]-q[0])*(q[3]-q[1])-w*h)


def articulated(heads, marks, sp):
    """Whether a sign of attack stands just over and just under a chord."""
    if not heads or not marks:
        return False, False
    x, top, low = float(np.median([h.x for h in heads])), min(h.y for h in heads), max(h.y for h in heads)
    near = [y for a, y in marks if abs(a-x) < .8*sp]
    return any(.5*sp < top-y < 4*sp for y in near), any(.5*sp < y-low < 4*sp for y in near)


def graced(small, h, sp):
    """Where the grace notes that lead into this head begin."""
    x = None
    for g in small:
        if g.staff == h.staff and abs(g.y-h.y) < 6*sp and .4*sp < (h.x if x is None else x)-g.x < 2.6*sp:
            x = g.x
    return x


def candidates(held, arcs, spaces, right_edges, rule=RULE):
    """[(features, curve, first head, second head)]: pairs a drawn curve could hold together. The curve comes first."""
    by = {}
    for h in held:
        by.setdefault(h.system, []).append(h)
    strikes = {}
    for h in held:
        strikes.setdefault((h.event.staff, h.head.midi), []).append(h.at)
    for v in strikes.values():
        v.sort()
    voices = {}
    for h in held:
        voices.setdefault(h.event.staff, []).append(h.at)
    for k, v in voices.items():
        voices[k] = np.unique(np.round(v, 4))
    chords, lines = {}, {}
    for h in held:
        chords.setdefault(id(h.event), set()).add(h.head.step)
        lines.setdefault((h.event.staff, h.event.stem), set()).add(round(h.at, 4))
    out = []
    stubs = arrivals(by, arcs, spaces, rule)
    for c, (page, system, box, conf, ends) in enumerate(arcs):
        if conf < rule['confidence']:
            continue
        here = by.get(system, [])
        sp = spaces[system]
        l, t, r, b = box
        best = {}
        for y0, y1, bow in ([ends] if ends else sides(box)):
            left = near(here, l, y0, bow, sp, rule, True)
            right = near(here, r, y1, bow, sp, rule, False)
            options = [(ca, a, cz, z, 0) for ca, a in left for cz, z in right]
            if r > right_edges[system]-2.5*sp:                       # runs off the line and goes on in the next
                options += [(ca, a, stubs.get(id(z), rule['blind']), z, 1) for ca, a in left for z in by.get(system+1, [])
                            if z.head.x < min([q.head.x for q in by[system+1]])+3*sp]
            for ca, a, cz, z, over in options:
                if not joins(a, z) or figure(a, z) or not over and skips(a, z, here, r):
                    continue
                if not over and z.small is not None and a.head.x < z.small and l > (a.head.x+z.small)/2:
                    continue                                         # a slur from the grace notes to their note
                cost = ca+cz
                if (id(a), id(z)) in best and best[id(a), id(z)][0] <= cost:
                    continue
                inside = sum(a.at+.01 < u < z.at-.01 for u in strikes[a.event.staff, a.head.midi])
                partners = sum(o.head.step == q.head.step and q.at > o.at for o in here if o.event is a.event
                               for q in (here if not over else by[system+1]) if q.event is z.event)
                best[id(a), id(z)] = (cost, [
                    conf, (r-l)/sp, (b-t)/sp, (l-a.head.x)/sp, (a.head.y-y0)/sp*bow, (z.head.x-r)/sp if not over else 9.,
                    (z.head.y-y1)/sp*bow if not over else 9., bool(ends), likely(a), likely(z), z.at-a.at, inside,
                    sum(ca-u for u, q in left if q.head.midi != a.head.midi and u < ca),
                    sum(cz-u for u, q in right if q.head.midi != z.head.midi and u < cz) if not over else 0.,
                    abs(y1-y0)/sp, a.event.stem == z.event.stem, partners/max(1, len(a.event.heads)), a.bar != z.bar, over,
                    ca, cz, (z.head.x-a.head.x)/sp if not over else 0.,
                    max(0., z.at-a.end), max(0., a.end-z.at), next_in(voices[a.event.staff], a, z),
                    z.struck[bow < 0], z.at-a.end > .05 and any(a.at+.01 < u < z.at-.01 for u in lines[a.event.staff, a.event.stem])
                    or not over and passed(a, z, here, sp)], a, z)
        out += [([float(v) for v in f], c, a, z) for _, f, a, z in best.values()]
    # How many curves lead from one chord to the next, and how many notes they have in common. Each tie has a curve of its own.
    drawn = {}
    for f, c, a, z in out:
        if f[19]+f[20] < 2.2:
            drawn.setdefault((id(a.event), id(z.event)), set()).add(c)
    for f, c, a, z in out:
        common, n = len(chords[id(a.event)] & chords[id(z.event)]), len(drawn.get((id(a.event), id(z.event)), ()))
        f += [float(common > 1 and n < 2), float(n < common)]
    return out


def arrivals(by, arcs, spaces, rule):
    """{note: cost} for notes a short curve leads into from before the first note of the line."""
    out = {}
    for _, system, (l, t, r, b), conf, ends in arcs:
        here, sp = by.get(system, []), spaces[system]
        if conf < rule['confidence'] or not here or r-l > 6*sp or l > min(h.head.x for h in here)-.8*sp:
            continue
        for y0, y1, bow in ([ends] if ends else sides((l, t, r, b))):
            for c, z in near(here, r, y1, bow, sp, rule, False):
                out[id(z)] = min(c, out.get(id(z), 9.))
    return out


def repeated_curves(held, rows, arcs, spaces, edges):
    """A short arc across a barline recurs at the same place in a run.
    Require one occurrence with two independent stubs at a line break.
    Both readings need their own curve and consecutive, equal-pitch heads.
    """
    lines = {}
    for h in held:
        lines.setdefault((h.bar, h.event.staff), []).append(h)
    groups = {}
    for k, (f, c, a, z) in enumerate(rows):
        if (a.bar+1 != z.bar or a.event.staff != z.event.staff or a.head.midi != z.head.midi
                or abs(a.end-z.at) > .001 or f[0] < .9 or f[1] > 6 or not f[7]
                or f[11] or f[12] or f[13] or max(f[19:21]) > 1.2):
            continue
        before = sorted(lines[a.bar, a.event.staff], key=lambda h: h.at)
        after = sorted(lines[z.bar, z.event.staff], key=lambda h: h.at)
        if len(before) < 3 or len(after) < 3 or before[-1] is not a or after[0] is not z:
            continue
        run = before[-3:]+after[:3]
        if any(abs(h.end-j.at) > .001 for h, j in zip(run, run[1:])):
            continue
        key = tuple((h.head.midi, round(h.end-h.at, 5)) for h in run)
        split = a.system != z.system
        if split:
            sp = spaces[z.system]
            if abs(arcs[c][2][2]-edges[a.system]) > spaces[a.system]:
                continue
            if not any(s == z.system and conf >= .9 and ends and ends[2] == arcs[c][4][2]
                       and l < z.head.x-.8*sp and r-l < 6*sp and abs(r-z.head.x) < sp
                       and 0 < (z.head.y-ends[1])*ends[2] < 1.6*sp
                       for _, s, (l, _, r, _), conf, ends in arcs):
                continue
        groups.setdefault(key, []).append((k, a.bar, split))
    return {k for g in groups.values() if len({bar for _, bar, _ in g}) > 1
            and any(split for _, _, split in g) for k, _, _ in g}



def slur_hypotheses(held,arcs,spaces,rule=RULE):
    """Actual two-ended optical alternatives to a tie, including a non-equal-pitch slur.

    Use measured curve ends and bow, not a harmonic guess or a blanket prohibition
    on outer curves. Leave ambiguous and line-continuation arcs unresolved here.
    """
    by={}
    for h in held:by.setdefault(h.system,[]).append(h)
    result={}
    for c,(_,system,box,conf,ends) in enumerate(arcs):
        if not ends or conf<rule['confidence']:continue
        l,_,r,_=box; y0,y1,bow=ends; sp=spaces[system]
        here=by.get(system,[])
        left=near(here,l,y0,bow,sp,rule,True);right=near(here,r,y1,bow,sp,rule,False)
        choices=[]
        for ca,a in left:
            for cz,z in right:
                if a is z or a.event.staff!=z.event.staff or z.at<=a.at+.01 or a.head.midi==z.head.midi:continue
                if a.event.stem!=z.event.stem and a.event.stem and z.event.stem:continue
                # Two distinct endpoints on an actual phrase, not two estimates of one head.
                choices.append((ca+cz,ca,cz,a,z))
        result[c]=sorted(choices,key=lambda q:q[:3])[:4]
    return result


def slur_competes(f,a,z,options):
    """A stronger non-tie explanation must independently fit both actual ends."""
    if not f[7] or f[18]:return False    # do not infer line-break stubs
    ca,cz=f[19],f[20]
    for total,left,right,u,v in options:
        if u.event is a.event and v.event is z.event:continue
        if left>ca+.02 or right>cz+.02:continue
        # If the proposed tie is temporally continuous, demand both ends clearly closer.
        if abs(a.end-z.at)<.05:
            if ca-left<.3 or cz-right<.3:continue
        elif ca+cz-total<.65:continue
        if ca+cz-total>=.65:return True
    return False

def link(held, arcs, spaces, right_edges, rule=RULE, taken=None):
    """[(first, second, confidence)]. Each curve holds one pair, each head is held once on either side.
    The curves that were used are added to taken."""
    rows = candidates(held, arcs, spaces, right_edges, rule)
    if not rows:
        return []
    p = weighed([f for f, *_ in rows], rule['belief'])
    for k in repeated_curves(held, rows, arcs, spaces, right_edges):
        p[k] = max(p[k], rule['belief'])
    low = rule.get('alone', ALONE) if rule.get('section_context', False) else float('inf')
    for k, (f, _, a, z) in enumerate(rows):
        # The note goes on without a gap, and neither end of the curve has another note to lead to. A slur needs two notes.
        # Inside a beat a longer value would be printed instead of a tie, so there the curve is left alone.
        if low <= p[k] < rule['belief'] and abs(a.end-z.at) < .001 and (a.bar != z.bar or z.at-a.at > .999) and f[7] and not f[11] and not f[12] and not f[13] and not any(z.struck):
            p[k] = rule['belief']
    rejected=set()
    if rule.get('competing_slurs',False):
        slurs=slur_hypotheses(held,arcs,spaces,rule)
        for k,(f,c,a,z) in enumerate(rows):
            if slur_competes(f,a,z,slurs.get(c,())):
                p[k]=0.
                rejected.add((id(a),id(z)))
    used, start, stop, out = set(), set(), set(), []
    for k in np.argsort(-p):
        _, c, a, z = rows[k]
        if p[k] < rule['belief']:
            break
        if c in used or id(a) in start or id(z) in stop:
            continue
        used.add(c); start.add(id(a)); stop.add(id(z))
        out.append((a, z, float(p[k])))
        if taken is not None:
            taken.append((arcs[c][0], tuple(arcs[c][2])))
    return out+[t for t in whole(held, out, start, stop, rule['share'], {(id(a),id(z)) for _,_,a,z in rows}) if (id(t[0]),id(t[1])) not in rejected]


def whole(held, ties, start, stop, share, observed=None):
    """When most of a chord is seen to be held into the next, a curve lost between the others is supplied."""
    of = {}
    for h in held:
        of.setdefault(id(h.event), []).append(h)
    pairs = {}
    for a, z, _ in ties:
        pairs.setdefault((id(a.event), id(z.event)), []).append((a, z))
    out = []
    for (i, j), seen in pairs.items():
        open_z = {z.head.step: z for z in of[j] if id(z) not in stop}
        rest = [(a, open_z[a.head.step]) for a in of[i] if id(a) not in start and a.head.step in open_z]
        rest = [(a, z) for a, z in rest if joins(a, z)]
        # Small heads show what is held. A full-sized one among them is struck.
        small = max(z.head.w*z.head.h for _, z in seen)
        rest = [(a, z) for a, z in rest if z.head.w*z.head.h < 1.3*small]
        # One curve, over the note that is not already held: the chord trades its voices, and the other note is struck.
        if len(seen) <= len(rest) and not any(id(a) in stop for a, _ in seen):
            rest = [(a, z) for a, z in rest if id(a) not in stop]
        if rest and len(seen) >= share*(len(seen)+len(rest)):
            for a,z in rest:
                # Partial chord ties are legal: a single actual curve does
                # not grant a neighboring head a tie when that head has
                # explicit strong contrary evidence and no own candidate.
                if (observed is not None and len(seen)==len(rest)==1 and
                    (id(a),id(z)) not in observed and getattr(a.head,'ties',None) and
                    likely(a)<.1 and likely(seen[0][0])>.85):
                    continue
                out.append((a,z,.5))
    return out


# Fitted on the 73 compositions that census.py does not hold out, one curve end at a time and as the reader sees them.
TIED = {None: -.39, 'left cost': -.66, 'right cost': -.66, 'evidence start': 2.81, 'struck': -1.58, 'passes over': -1.92, 'fewer': -1.13,
        'lone': -.91, 'chord ties': 2.72}


def belief(F):
    """Chance that the pair is one held note, from the fit of the curve's ends, the note's own tie reading and the signs of a slur.

    A dot, dash, wedge or accent on the side of the curve says that the second note is struck. A curve that passes over other
    notes of its own voice, or a single one between chords with more than one note in common, is more often a slur.
    Trees over all of FEATURES were fitted on labelled scans and did no better on unseen songs (train_ties.py)."""
    F = np.array(F, np.float32)
    return 1/(1+np.exp(-TIED[None]-sum(w*F[:, FEATURES.index(k)] for k, w in TIED.items() if k)))


ALONE = .3                                           # how likely a curve has to be that leads from a note to itself and to no other
AGAINST, FOR = .45, .6                              # how clear it has to be to overrule the ends of the curve


def weighed(F, limit):
    """belief, held to what the curve's ends say by themselves unless the other signs are clear. Where the two differ by
    little, one is as often wrong as the other, and a reading should not turn on it."""
    F = np.array(F, np.float32)
    p = belief(F)
    ends = 1/(1+np.exp(2.*(F[:, 19]+F[:, 20]-1.3*(F[:, 8]-.5)-1.6))) >= .4
    p = np.where(ends & (p > AGAINST), np.maximum(p, limit), p)
    return np.where(~ends & (p < FOR), np.minimum(p, limit-.01), p)


def next_in(times, a, z):
    """Other moments struck on this staff while the note would be held."""
    return int(np.searchsorted(times, z.at-.01)-np.searchsorted(times, a.at+.01))


def likely(a):
    t = getattr(a.head, 'ties', None)
    return float(np.mean(t)) if t else .5


def near(here, x, y, bow, sp, rule, left):
    out = []
    for h in here:
        k = h.head
        dx = (x-k.x)/sp if left else (k.x-x)/sp
        if not -rule['inside'] <= dx <= rule['reach']+.5:
            continue
        dy = (k.y-y)/sp*bow                          # how far the head lies on the open side of the curve
        if not -.6 <= dy <= rule['rise']+.6:
            continue
        cost = abs(dx-.55)*.7+abs(dy-.75)*.9
        out.append((cost, h))
    return sorted(out, key=lambda q: q[0])[:6]


def joins(a, z):
    if a is z or z.at <= a.at+.01 or z.at-a.at > 8.1 or a.head.step != z.head.step or a.head.shift != z.head.shift:
        return False
    if z.head.printed is not None and z.head.alter != a.head.alter:
        return False
    return True


def figure(a, z):
    """Two ends of one beamed run with other notes between them. A curve over it is a slur."""
    return a.bar == z.bar and bool(a.event.beams & z.event.beams) and z.at-a.end > .05


def skips(a, z, here, right):
    """The curve ends nearer to a note that the same voice strikes before the second. It is a slur to that note."""
    return a.bar == z.bar and z.at-a.end > .05 and any(
        o.event.staff == a.event.staff and o.event.stem == a.event.stem and a.end-.01 <= o.at < z.at-.01
        and abs(o.head.x-right) < abs(z.head.x-right) for o in here)


def passed(a, z, here, sp):
    """Another note of the same beam is printed between the two, whatever time it was read at."""
    return bool(a.event.beams & z.event.beams) and any(
        o.event is not a.event and o.event is not z.event and o.event.beams & a.event.beams
        and a.head.x+.8*sp < o.head.x < z.head.x-.8*sp for o in here)


def carry(a, z):
    """An accidental lasts as long as the note it is on, across the barline too."""
    if z.head.printed is None and z.head.alter != a.head.alter:
        z.head.alter = a.head.alter
        z.head.midi = 12*(z.head.step//7+1)+SEMI[z.head.step % 7]+z.head.alter+12*z.head.shift

def repair_tied_hollow_chords(pages, ends, lengths, events):
    """Where four or more distinct, near-horizontal curves attach every member
    of two adjacent chord columns, a hollow-head centre a fraction of a space
    lower than the corresponding solid head need not denote a new pitch.
    Require an independently certain original ledger and an uncertain target.
    Do not create heads/curves, change rhythm or apply to partial chord ties.
    """
    from clock import hollow
    held, arcs, spaces, _ = gather(pages, ends, lengths, events)
    by_event = {}
    by_lane = {}
    for h in held:
        by_event.setdefault(id(h.event), []).append(h)
    for g in by_event.values():
        h=g[0]; by_lane.setdefault((h.system,h.event.staff,h.event.voice),[]).append(g)
    evidence={}
    for lane,groups in by_lane.items():
        system=lane[0];sp=spaces[system]
        for left,right in zip(sorted(groups,key=lambda g:g[0].at),sorted(groups,key=lambda g:g[0].at)[1:]):
            if len(left)!=len(right) or len(left)<4:continue
            a,z=left[0],right[0]
            if a.page!=z.page or a.bar!=z.bar or abs(a.end-z.at)>.00001:continue
            if any(hollow(h.head) for h in left) or not all(hollow(h.head) for h in right):continue
            left=sorted(left,key=lambda h:h.head.y);right=sorted(right,key=lambda h:h.head.y)
            if any(abs(h.head.y-k.head.y)>.42*sp or h.head.clef!=k.head.clef or h.head.shift!=k.head.shift for h,k in zip(left,right)):continue
            wanted=[(h,k) for h,k in zip(left,right) if h.head.step!=k.head.step]
            if not wanted or len(wanted)>=len(left):continue
            if any(abs(h.head.step-k.head.step)!=1 or not getattr(h.head,'sure',False) or getattr(k.head,'sure',False)
                   or k.head.printed is not None or h.head.conf<.9 or k.head.conf<.8 for h,k in wanted):continue
            x0,x1=a.event.x,z.event.x
            relevant=[]
            for page,sy,box,conf,endpoint in arcs:
                l,t,r,b=box
                if page!=a.page or sy!=system or conf<.87 or not endpoint:continue
                ly,ry,bow=endpoint
                if not (-.15*sp<l-x0<1.55*sp and -.15*sp<x1-r<1.55*sp and abs(ly-ry)<.38*sp):continue
                if ly<left[0].head.y-1.9*sp or ly>left[-1].head.y+1.9*sp:continue
                relevant.append((ly,ry,bow,conf))
            if len(relevant)!=len(left):continue
            relevant.sort()
            if any(not (.13*sp<(h.head.y-ly)*bow<1.65*sp and .13*sp<(k.head.y-ry)*bow<1.65*sp)
                   for (ly,ry,bow,_),h,k in zip(relevant,left,right)):continue
            for h,k in wanted:
                old=k.head.midi
                k.head.pos=h.head.pos;k.head.step=h.head.step;k.head.alter=h.head.alter;k.head.midi=h.head.midi
                evidence.setdefault(z.bar,[]).append(dict(old=old,new=k.head.midi,reason='complete independently observed tied chord; uncertain hollow head centre',curve_count=len(relevant)))
    return evidence
