"""One row of equal notes, shared by both hands, runs evenly.

Octaves or chords that the hands strike in turn are printed on two staves under one beam, or under beams that follow each
other, with every stem in a column of its own. That is one line of notes: each sounds after the one printed before it.
Read staff by staff, with a meter that the row does not fit, the two hands drift onto the same moment or limp.

The print has to show it: a column for every stem, no rest in between, and the same value almost throughout. The notes
then follow one another in that value. If the row is longer than the meter allows, the bar is as long as its notes, as in
a cadenza."""
from collections import Counter
from clock import Q

FEWEST, ALIKE, TRACE, APART = 8, .8, .05, .6         # notes in a row, share with the common value, the least sign of it, staff spaces between columns
TURNS = .5                                           # how often the next stem is on the other staff
STRANGERS = .25                                      # share of the stems inside one beam that may hang on another
LONGER = 1.25                                        # how far past its meter a row may run before the bar is taken as free


def row(ev, sp):
    """(events before it, the even row from left to right, events behind it, the printed value it has in common), or None."""
    line = sorted((e for e in ev if not e.whole), key=lambda e: e.x)
    best = (0, 0)
    first = 0
    for k in range(1, len(line)+1):
        # A new beam may go on with the row, but a rest, a note without a beam or a second stem in the column ends it.
        if k == len(line) or not joined(line, k, sp):
            if k-first > best[1]-best[0]:
                best = first, k
            first = k
    a, b = best
    run = line[a:b]
    if len(run) < FEWEST or len({e.staff for e in run}) < 2:
        return None
    sums = Counter()
    for e in run:
        for v in {*e.values, *e.counted}:
            sums[v] += e.values.get(v, 0)+e.counted.get(v, 0)
    value = sums.most_common(1)[0][0]
    agree = sum(max(e.values, key=e.values.get) == value for e in run)
    if agree < ALIKE*len(run) or any(e.values.get(value, 0) < TRACE and e.counted.get(value, 0) < .5 for e in run):
        return None
    # One line and not two: the staves take turns from beginning to end.
    # Nor two lines side by side, one under each beam: few stems inside a beam's span may belong to another one.
    for mark in set().union(*(e.beams for e in run)):
        at = [k for k, e in enumerate(run) if mark in e.beams]
        inside, shared = run[at[0]:at[-1]+1], set().union(*(run[k].beams for k in at))
        if sum(bool(e.beams) and not e.beams & shared for e in inside) > STRANGERS*len(inside):
            return None
    turns = sum(p.staff != q.staff for p, q in zip(run, run[1:]))
    return (line[:a], run, line[b:], value) if turns >= TURNS*(len(run)-1) else None


def joined(line, k, sp):
    """Whether a stem goes on with the row of the one before it. One lost stroke under a beam that runs on is overlooked."""
    a, b = line[k-1], line[k]
    if not (a.heads and b.heads) or b.x-a.x < APART*sp:
        return False
    if a.beams and b.beams:
        return True
    left, right = next((e for e in reversed(line[max(0, k-2):k]) if e.beams), None), next((e for e in line[k:k+2] if e.beams), None)
    return bool(left and right and left.beams & right.beams)


def asked(ev, sp):
    """Ticks that the printed values of a few events fill, by the staff that asks for most."""
    longest = 0
    for staff in {e.staff for e in ev}:
        at = {}
        for e in ev:
            if e.staff == staff:
                v = max(e.values, key=e.values.get)
                v = v*2//3 if e.tuplet.get('3/2', 0) > .5 else v
                x = next((x for x in at if abs(x-e.x) < APART*sp), e.x)
                at[x] = min(at.get(x, v), v)
        longest = max(longest, sum(at.values()))
    return longest


def even(ev, length, sp, settle):
    """Set the row of a bar evenly, and read what stands before and behind it for itself. Returns the length of the bar, or
    None where there is no such row or it does not fit. `settle(events, ticks)` reads a few events in a given time."""
    found = row(ev, sp)
    if not found:
        return None
    lead, run, tail, value = found
    # The other hand may still rest while the row begins, so only the staff that begins it counts.
    before, behind = asked([e for e in lead if e.staff == run[0].staff], sp), asked(tail, sp)
    total = before+len(run)*value+behind
    if 2*total == 3*length:
        return thirds(ev, run, length, settle)
    if total != length and (total <= LONGER*length or abs(2*total-3*length) < .3*length):
        return None
    for part, at, ticks in ((lead, 0, before), (tail, before+len(run)*value, behind)):
        if part:
            settle(part, ticks or value)
            for e in part:
                e.on += at
    for k, e in enumerate(run):
        e.on, e.duration, e.ratio, e.skipped, e.values = before+k*value, value, 'none', False, {value: 1.}
    return total


def thirds(ev, run, length, settle):
    """A row half as long again as its bar is in triplets, with or without the number. Kept only if it then runs evenly."""
    kept = [(e, e.tuplet, e.onset) for e in ev]
    for e in ev:
        e.tuplet, e.onset = {'3/2': .98, 'none': .02}, None
    settle(ev, length)
    gaps = {q.on-p.on for p, q in zip(run, run[1:])}
    if len(gaps) == 1 and min(gaps) > 0 and not any(e.skipped for e in ev if e.heads):
        return length
    for e, tuplet, onset in kept:
        e.tuplet, e.onset = tuplet, onset
    settle(ev, length)
    return None
