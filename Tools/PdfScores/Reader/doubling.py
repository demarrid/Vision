"""Places where the page says that a head must stand, although the detector saw none.

A hand that plays in octaves keeps playing in octaves.

A run of octaves is one of the plainest habits on a page: every stem carries two heads, seven steps apart. On a worn plate
the detector now and then misses one of them, and the run loses a finger for one stroke. Where the chords on both sides
are octaves, this looks once more at the one place where the missing head has to stand.

The run only says where to look. A head is added when the print shows one there: a faint detection on the same stem, or
ink that looks like the certain heads of the page. Where there is none, the single note stays single.

A sign belongs to a note. Where a sharp, flat or natural stands for certain and no head follows it at its height, the same
look is taken just behind the sign. That mostly finds the second head of two that stand side by side."""
from collections import defaultdict
from copy import copy

NEAR, MOST = 3, .8                                   # chords looked at on either side, and how many of them have to be octaves
FAINT, LIKE, TRACE = .04, .7, .55                    # a weak detection, a clear likeness, and the likeness that backs a weak detection
SIGN, OWNED, BEHIND = .6, .62, (.4, 1.6)             # a certain sign, the likeness asked of its note, and where that stands, in staff spaces
STEP = 7                                             # steps in an octave


def chords(page):
    """{(system, staff): [heads on one stem, lowest first]} from left to right."""
    rows = defaultdict(list)
    for h in sorted((h for h in page.heads if not h.grace and h.kind not in ('whole', 'breve')), key=lambda h: h.x):
        sp = page.systems[h.system].staves[h.staff].space
        row = rows[h.system, h.staff]
        mate = next((c for c in reversed(row[-3:]) if h.line and c[0].line is h.line and abs(c[0].x-h.x) < 1.6*sp), None)
        if mate:
            mate.append(h)
        else:
            row.append([h])
    for row in rows.values():
        for c in row:
            c.sort(key=lambda h: h.pos)
    return rows


def spans(c):
    return c[-1].pos-c[0].pos == STEP


def voices(row):
    """One hand may share its staff with another voice. The chords of each stem direction are a line of their own."""
    by = defaultdict(list)
    for c in row:
        by[c[0].line.way if c[0].line else 0].append(c)
    return [row, *(v for v in by.values() if len(v) < len(row))]


def wanted(row):
    """[(chord, step a missing head may have, its partner)] where the chords on both sides are octaves and one lacks a head."""
    out = {}
    for line in voices(row):
        for k, c in enumerate(line):
            if spans(c) or not c[0].line or c[-1].pos-c[0].pos > STEP:
                continue
            left, right = line[max(0, k-NEAR):k], line[k+1:k+1+NEAR]
            near = left+right
            steady = any(len(side) == NEAR and all(map(spans, side)) for side in (left, right))
            if not steady and (len(near) < NEAR+1 or sum(map(spans, near)) < MOST*len(near)):
                continue
            if not (left and spans(left[-1]) or right and spans(right[0])):
                continue
            # Either finger may be the missing one. The ink tells which.
            out.setdefault(id(c), []).extend([(c, c[0].pos+STEP, c[0]), (c, c[-1].pos-STEP, c[-1])])
    return [v for group in out.values() for v in group]


def complete(page, look):
    """Add the missing heads of octave runs that the print shows. `look()` is the likeness of every point of the page to
    its certain heads, or None. Returns the heads added."""
    added = []
    while True:                                      # a head found makes its chord a witness for the next one
        more = search(page, look)
        if not more:
            return added
        added += more
        page.heads = sorted(page.heads+more, key=lambda h: (h.system, h.bar, h.x))


def search(page, look):
    found = {}
    for (i, r), row in chords(page).items():
        staff = page.systems[i].staves[r]
        sp = staff.space
        for c, at, mate in wanted(row):
            y = staff.y(mate.x, at)
            # A head a step away would lend its own shape to the empty place beside it.
            if any(abs(h.y-y) < .8*sp and abs(h.x-mate.x) < 1.6*sp for h in page.heads if h.system == i):
                continue
            faint = [h for h in page.reserve if h.system == i and h.staff == r and abs(h.y-y) < .5*sp and abs(h.x-mate.x) < .7*sp
                     and h.conf > FAINT and not h.grace]
            shape, best = look(), 0.
            if shape is not None:
                a, b, k = int(round(mate.x)), int(round(y)), max(1, int(round(.3*sp)))
                part = shape[max(0, b-k):b+k+1, max(0, a-k):a+k+1]
                best = float(part.max()) if part.size else 0.
            if best > LIKE or faint and (shape is None or best > TRACE):
                score = best+max((h.conf for h in faint), default=0.)
                if score > found.get(id(c), (0,))[0]:
                    found[id(c)] = score, best, at, y, mate, faint
    added = []
    for _, best, at, y, mate, faint in found.values():
        if faint:
            h = max(faint, key=lambda h: h.conf)
            page.reserve = [o for o in page.reserve if o is not h]
        else:
            h = copy(mate)
            h.conf, h.ties, h.others, h.printed = best, [], [], None
        h.x, h.y, h.pos, h.off, h.line = mate.x, y, at, 0., mate.line
        h.box = (h.x-mate.w/2, y-mate.h/2, h.x+mate.w/2, y+mate.h/2)
        h.kind, h.dist, h.dots, h.bar, h.octave = mate.kind, dict(mate.dist), mate.dots, mate.bar, True
        added.append(h)
    return added


def unowned(page, look):
    """Add the head of a certain sign that has none. Returns the heads added."""
    from pitch import accidentals, nearest
    if not page.systems or not page.heads:
        return []
    sp = sorted(s.space for y in page.systems for s in y.staves)
    sp = sp[len(sp)//2]
    start = {}
    for h in page.heads:
        start[h.system] = min(h.x, start.get(h.system, h.x))
    added = []
    for a, x0, y, x1, conf in accidentals(page.dets, sp, SIGN, 0., True):
        if any(h.x > x1-.2*sp and h.x-x1 < 4.5*sp and abs(h.y-y) < .4*sp for h in page.heads):
            continue
        at = nearest(page.systems, (x0+x1)/2, y, 10)
        if not at or x1 < start.get(at[0], 1e9)-3*sp:            # a key signature
            continue
        shape = look()
        if shape is None:
            return added
        top, left = max(0, int(y-.35*sp)), int(x1+BEHIND[0]*sp)
        part = shape[top:int(y+.35*sp), left:int(x1+BEHIND[1]*sp)]
        if not part.size or part.max() < OWNED:
            continue
        x = left+int(part.argmax()) % part.shape[1]
        staff = page.systems[at[0]].staves[at[1]]
        pos = round(staff.pos(x, y))
        # Its stem, value and bar are those of the note beside it. A head with no neighbour at all is left to the detector.
        near = [h for h in page.heads if (h.system, h.staff) == (at[0], staff.row) and not h.grace and abs(h.x-x) < 1.5*sp and abs(h.y-y) < 5*sp]
        if not near or any(h.pos == pos and abs(h.x-x) < 1.5*sp for h in near):
            continue
        mate = min(near, key=lambda h: abs(h.x-x)+.3*abs(h.y-y))
        h = copy(mate)
        h.x, h.y, h.pos, h.off, h.conf = float(x), staff.y(x, pos), pos, 0., float(part.max())
        h.box = (h.x-mate.w/2, h.y-mate.h/2, h.x+mate.w/2, h.y+mate.h/2)
        h.dist, h.ties, h.others, h.printed = dict(mate.dist), [], [], None
        added.append(h)
    if added:
        page.heads = sorted(page.heads+added, key=lambda h: (h.system, h.bar, h.x))
    return added
