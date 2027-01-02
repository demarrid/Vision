"""Bars that look alike are played alike.

A long passage keeps one rhythm, and a pianist reads each bar in the light of the bars around it. The decoder reads every
bar alone, so the same printed figure can come out steady in one bar and broken in the next. Here a bar is laid beside
its neighbours, column by column. Where most of them show the same columns (the same hands, stems, rests and written
values, in the same order) and agree on when each one sounds, those moments are offered to the decoder once more.

The neighbours only say when a printed symbol sounds. They never add, remove or rename one, and a bar whose columns or
written values differ is left alone. Nothing here knows a piece, an edition or a bar number."""
from collections import Counter, defaultdict
from clock import Q

REACH, FEW = 16, 3                                   # bars to either side, and how many of them have to agree
ALIKE, SHARE = .8, .7                                # how much of both bars has to match, and how many of the neighbours have to say the same
DIFFERS = .34                                        # share of matched columns that may show another written value
CALM = 6.                                            # a bar that reads this well on its own is not questioned


def likely(e):
    return max(e.values, key=e.values.get)


def columns(ev, sp):
    """The printed columns of a bar from left to right, each with its events."""
    out = []
    for e in sorted((e for e in ev if not e.whole), key=lambda e: e.x):
        if out and e.x-out[-1][0].x < .55*sp:
            out[-1].append(e)
        else:
            out.append([e])
    return out


def face(column):
    """What a column shows apart from its pitches."""
    return Counter((e.staff, bool(e.heads), e.stem if e.heads else 0) for e in column)


def match(a, b):
    """Likeness of two columns, from 0 to 1."""
    shared = sum((a & b).values())
    if shared:
        return 2*shared/(sum(a.values())+sum(b.values()))
    loose = Counter(k[:2] for k in a.elements()) & Counter(k[:2] for k in b.elements())      # the stem was seen on the other side
    return 1.2*sum(loose.values())/(sum(a.values())+sum(b.values()))


def beside(A, B):
    """Pairs of columns that stand for each other, in order, and how much of both bars they cover."""
    n, m = len(A), len(B)
    S = [[0.]*(m+1) for _ in range(n+1)]
    for i in range(1, n+1):
        for j in range(1, m+1):
            S[i][j] = max(S[i-1][j], S[i][j-1], S[i-1][j-1]+match(A[i-1], B[j-1]))
    pairs, i, j = [], n, m
    while i and j:
        if S[i][j] == S[i-1][j]:
            i -= 1
        elif S[i][j] == S[i][j-1]:
            j -= 1
        else:
            i, j = i-1, j-1
            pairs.append((i, j))
    return pairs[::-1], 2*S[n][m]/max(1, n+m)


def partner(e, column):
    """The event of another bar's column that stands for this one."""
    same = [o for o in column if o.staff == e.staff and bool(o.heads) == bool(e.heads)]
    return min(same, key=lambda o: (o.stem != e.stem, likely(o) != likely(e)), default=None)


def advice(n, shown, faces, L, costs, calm=CALM):
    """{event: (tick, duration, ratio)} for bar n, as far as its like neighbours agree, or None."""
    mine = shown[n]
    if len(mine) < 4:
        return None
    votes, heard, seen = defaultdict(Counter), Counter(), 0
    for k in sorted(range(max(0, n-REACH), min(len(shown), n+REACH+1)), key=lambda k: abs(k-n)):
        if k == n or L[k] != L[n] or not shown[k] or abs(len(shown[k])-len(mine)) > max(1, .2*len(mine)) or costs[k] > costs[n]:
            continue
        pairs, share = beside(faces[n], faces[k])
        if share < ALIKE:
            continue
        both = [(e, partner(e, shown[k][j])) for i, j in pairs for e in mine[i]]
        both = [(e, o) for e, o in both if o is not None]
        if sum(likely(e) != likely(o) for e, o in both) > DIFFERS*len(both):
            continue
        seen += 1
        trust = 1/(1+costs[k]/CALM)                  # a neighbour that reads well itself counts for more
        for e, o in both:
            heard[id(e)] += 1
            votes[id(e)][o.on, o.duration, o.ratio] += trust
        if seen >= 8:
            break
    if seen < FEW:
        return None
    out = {}
    for column in mine:
        for e in column:
            v = votes.get(id(e))
            if not v or heard[id(e)] < FEW:
                continue
            at = Counter()
            for (on, _, _), c in v.items():
                at[on] += c
            on, c = at.most_common(1)[0]
            if c >= SHARE*sum(at.values()):
                _, duration, ratio = max((q for q in v if q[0] == on), key=lambda q: v[q])
                out[id(e)] = e, on, duration, ratio
    agreed = list(out.values())
    if len(agreed) < .75*sum(map(len, mine)):
        return None
    # The moments have to follow the order of the page.
    line = sorted(agreed, key=lambda a: a[0].x)
    if any(b[1] < a[1] for a, b in zip(line, line[1:]) if b[0].x-a[0].x > 0 and b[0].staff == a[0].staff and b[0].stem == a[0].stem):
        return None
    return agreed


def revise(items, L, costs, C, settle, snapshot, restore, gain=3., slack=4.):
    """Read strained bars again with the moments on which their neighbours agree. Returns {bar: edit}."""
    shown = [columns(ev, sp) for ev, sp in items]
    faces = [[face(c) for c in s] for s in shown]
    # Advice comes from the first reading only, so that no repair vouches for another.
    wanted = {n: advice(n, shown, faces, L, costs) for n in range(len(items)) if CALM < costs[n] < float('inf')}
    edits = {}
    for n, agreed in wanted.items():
        if not agreed:
            continue
        ev, sp = items[n]
        off = [a for a in agreed if a[0].skipped or a[0].on != a[1]]
        if not off:
            continue
        from beam_sums import lean
        base = snapshot(ev)
        for e, on, duration, ratio in agreed:
            lean(e, on)
            if ratio == '3/2':
                e.tuplet = {'3/2': .98, 'none': .02}
            elif ratio == 'none':
                e.tuplet = {'none': .98, '3/2': .02}
        c = settle(ev, round(L[n]*Q), sp, C)
        kept = sum(not e.skipped and e.on == on for e, on, _, _ in agreed)
        was = len(agreed)-len(off)
        whole = all(not e.skipped for e in ev if e.heads)
        if whole and (c <= costs[n]-gain and kept > was or kept == len(agreed) and c <= costs[n]+slack):
            edits[n] = dict(kind='like its neighbours', old=round(costs[n], 2), new=round(c, 2), cost=round(c, 2),
                            why=[f'{len(off)} of {len(agreed)} symbols stood elsewhere than in the bars that look the same'], pitch=None)
            costs[n] = c
        else:
            restore(base)
    return edits


APART = .6                                           # staff spaces between columns that do not sound together
LIKELY = .25                                         # how sure a shorter written value has to be to settle where a pickup stands


def pickups(ev, length, sp):
    """A short note alone on its stem just before a beat leads into that beat and ends there.

    Its voice may have left a gap before it, as Liszt does in Mazeppa: the outer chords stop, and the pickup stands behind
    the last inner notes. The decoder prefers a moment when another voice runs out, which puts the pickup on top of notes
    that are printed before it, or leaves the gap behind it. Returns the events that were moved."""
    played = [e for e in ev if not e.skipped]
    moved = []
    for e in played:
        if not e.heads or e.group >= 0 or e.beams or likely(e) > Q//4:
            continue
        later = [o for o in played if o.x > e.x+APART*sp]
        if any(o.on <= e.on for o in later):
            continue
        beat = min((o.on for o in later), default=length)
        if beat % Q and beat != length:
            continue
        before = max((o.on for o in played if o.x < e.x-APART*sp), default=-1)
        if e.on+e.duration == beat and e.on > before:
            continue
        for v in sorted((v for v, p in e.values.items() if p >= LIKELY and v <= Q//4), key=lambda v: -e.values[v]):
            if beat-v > before and beat-v >= e.on:
                moved.append(e)
                e.on, e.duration, e.ratio, e.values = beat-v, v, 'none', {v: 1.}
                break
        else:
            # No shorter value was seen, but the page reads from left to right. Only notes of one staff have to step aside.
            near = [o for o in played if o.on == before and o.x < e.x-APART*sp]
            if before >= e.on and near and all(o.staff != e.staff for o in near) and beat-before <= Q//2:
                moved.append(e)
                e.on, e.duration, e.ratio = (before+beat)//2, (beat-before)//2, 'none'
                e.values = {e.duration: 1.}
    return moved
