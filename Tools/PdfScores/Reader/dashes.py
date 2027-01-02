"""Octave lines read from the ink: a regular chain of dashes or dots with an 8 (or 15) where it starts."""
import numpy as np, cv2

def blobs(ink):
    n, lab, st, cen = cv2.connectedComponentsWithStats(ink.m, connectivity=8)
    return lab, st[1:], cen[1:]

def chains(st, sp, staves, min_marks=3):
    """Rows of small flat marks at an even pitch: [(list of blob ids)]."""
    w, h = st[:, 2], st[:, 3]
    ok = np.flatnonzero((h <= .56 * sp) & (st[:, 4] > .55 * w * h) & (w <= 1.6 * sp) & (w >= .07 * sp) & (h >= 2) & (w >= .7 * h))
    if not len(ok): return []
    x0, x1, y = st[ok, 0].astype(float), (st[ok, 0] + st[ok, 2]).astype(float), st[ok, 1] + st[ok, 3] / 2
    # marks inside a staff are bits of staff line
    keep = np.ones(len(ok), bool)
    for s in staves:
        t, q = np.interp(x0, s.x, s.top), np.interp(x0, s.x, s.sp); keep &= ~((y > t - .5 * q) & (y < t + 4.5 * q) & (x0 > s.x0 - q) & (x0 < s.x1 + q))
    ok, x0, x1, y = ok[keep], x0[keep], x1[keep], y[keep]; o = np.argsort(x0); ok, x0, x1, y = ok[o], x0[o], x1[o], y[o]
    n = len(ok); root = list(range(n)); out = []
    def find(i):
        while root[i] != i: root[i] = root[root[i]]; i = root[i]
        return i
    # every mark is tied to the nearest like it on its right; what hangs together is one line
    for i in range(n):
        best = None; j = i + 1
        while j < n and x0[j] < x1[i] + 1.9 * sp:
            g, dy = x0[j] - x1[i], abs(y[j] - y[i]); r = (x1[j] - x0[j] + 2) / (x1[i] - x0[i] + 2)
            if g > .03 * sp and dy < .22 * sp and .33 < r < 3:
                cost = g / sp + 3 * dy / sp + .5 * abs(np.log(r))
                if best is None or cost < best[0]: best = (cost, j)
            j += 1
        if best: root[find(best[1])] = find(i)
    group = {}
    for i in range(n): group.setdefault(find(i), []).append(i)
    for c in group.values():
        c = np.array(c)
        if len(c) < min_marks: continue
        for _ in range(3):                                        # a straight line, less what does not lie on it
            f = np.polyfit(x0[c], y[c], 1) if len(c) > 5 else (0., np.median(y[c])); keep_ = abs(y[c] - np.polyval(f, x0[c])) < .2 * sp
            if keep_.all() or keep_.sum() < min_marks: break
            c = c[keep_]
        c = c[np.argsort(x0[c])]; step = np.diff(x0[c]); wid = x1[c] - x0[c]; m = np.median(step)
        if len(c) < min_marks or m <= 0 or abs(f[0]) > .07: continue
        even = np.mean(abs(step / m - np.maximum(1, np.round(step / m))) < .3)
        if even < .7 or np.std(wid) > .6 * np.mean(wid) + 1 or np.median(wid) > .9 * m: continue
        ya, yb = np.polyval(f, x0[c[0]]), np.polyval(f, x1[c[-1]]); out.append(([int(ok[q]) for q in c], float(x0[c[0]]), float(x1[c[-1]]), float(ya), float(yb), float(m)))
    # stretches of one line, parted where something crosses it
    out.sort(key=lambda c: c[1]); done = []
    for c in out:
        best = None
        for k, p in enumerate(done):
            gap = c[1] - p[2]
            if -.2 * sp < gap < 7 * sp and .5 < c[5] / p[5] < 2:
                slope = (p[4] - p[3]) / (p[2] - p[1]) if p[2] - p[1] > 8 * sp else (c[4] - c[3]) / (c[2] - c[1]) if c[2] - c[1] > 8 * sp else 0
                miss = abs(c[3] - p[4] - slope * gap)
                if miss < .3 * sp and (gap < 4 * sp or len(c[0]) + len(p[0]) > 12) and (best is None or gap < best[0]): best = (gap, k)
        if best: p = done[best[1]]; done[best[1]] = (p[0] + c[0], p[1], c[2], p[3], c[4], max(p, c, key=lambda q: len(q[0]))[5])
        else: done.append(c)
    return done

def holes(lab, k, box):
    """Holes in a blob, and how the ink divides: an 8 has two, one over the other."""
    x, y, w, h = box; m = np.pad((lab[y:y+h, x:x+w] == k + 1).astype(np.uint8), 1); n, L, s, c = cv2.connectedComponentsWithStats(1 - m, connectivity=4)
    return sorted((c[i][1] / (h + 2), c[i][0] / (w + 2)) for i in range(1, n) if L[0, 0] != i and s[i, 4] >= 3)

def lettered(st, ids, sp):
    """Whether most marks of a short row stand right on top of other ink: the dots of i and j in a printed line."""
    x, y = st[:, 0], st[:, 1]; on = 0
    for k in ids:
        mid, low = x[k] + st[k, 2] / 2, y[k] + st[k, 3]
        on += bool(np.any((x <= mid) & (x + st[:, 2] >= mid) & (y >= low) & (y < low + .5 * sp) & (st[:, 3] > .5 * sp) & (st[:, 3] < 2.5 * sp)))
    return on > len(ids) / 2

def eight(lab, st, x, y, sp, m, wide=False):
    """How much the ink just left of (x, y) looks like an 8. Returns (score, left edge)."""
    best = (0., x)
    near = np.flatnonzero((st[:, 0] + st[:, 2] <= x + 1.3 * sp) & (st[:, 0] < x) & (st[:, 0] + st[:, 2] > x - 3.2 * sp) & (st[:, 3] > .7 * sp) & (st[:, 3] < 2.2 * sp) & (st[:, 2] > .35 * sp) & (st[:, 2] < (1.95 if wide else 1.6) * sp)
                          & (st[:, 1] < y + .9 * sp) & (st[:, 1] + st[:, 3] > y - .9 * sp))
    for k in near:
        bx, by, w, h = st[k, :4]; q = holes(lab, k, (bx, by, w, h)); s = 0.
        two = [a for a in q if .1 < a[0] < .9]
        if len(two) == 2 and two[0][0] < .48 and two[1][0] > .5: s = 1.
        elif len(two) == 1: s = .45
        elif w < .95 * h: s = .15
        # A broad italic 8 may be almost two spaces wide; admit it only
        # when the two closed, vertically separated counters prove the digit.
        if w >= 1.6*sp and s < 1.:
            continue
        s *= 1 - .12 * max(0, (x - bx - w) / sp - .6)
        if s > best[0]: best = (s, float(bx))
    return best

def hook(ink, st, x, y, sp):
    """+1 when the end turns down (a line above its notes), -1 when it turns up. The turn is a stroke or a column of dots."""
    r = max(2, int(.4 * sp)); d = max(ink.down(q, y + 2, y + .75 * sp) for q in range(int(x) - r, int(x) + r)); u = max(ink.down(q, y - .75 * sp, y - 2) for q in range(int(x) - r, int(x) + r))
    if d > .8 and u < .5: return 1
    if u > .8 and d < .5: return -1
    # a broken stroke
    r = int(.9 * sp); d = max(ink.down(q, y + .1 * sp, y + 1.2 * sp) for q in range(int(x) - r // 2, int(x) + r)); u = max(ink.down(q, y - 1.2 * sp, y - .1 * sp) for q in range(int(x) - r // 2, int(x) + r))
    if d > .6 and u < .3: return 1
    if u > .6 and d < .3: return -1
    cx, cy = st[:, 0] + st[:, 2] / 2, st[:, 1] + st[:, 3] / 2
    for sign in (1, -1):
        k = np.flatnonzero((abs(cx - x) < .6 * sp) & ((cy - y) * sign > .3 * sp) & ((cy - y) * sign < 1.3 * sp) & (st[:, 2] < .5 * sp) & (st[:, 3] < .7 * sp) & (st[:, 2] > .06 * sp) & (st[:, 3] > .06 * sp))
        if len(k): return sign
    return 0

def octave_lines(ink, systems, dets, H, raw=None, extended=False, wide_recovery=False):
    """Every chain that could govern a staff also goes to `raw` with its number of marks and their pitch in spaces.
    [(system, staff, x0, x1, +1 or -1, score)]. A weak one at the start of the page is kept for `settle` to judge."""
    staves = [s for y in systems for s in y.staves]
    if not staves: return []
    sp = float(np.median([s.space for s in staves])); lab, st, _ = blobs(ink); out = []
    boxes = [d for d in dets if d['cls'].startswith('octave') and d['conf'] > .04]; ends = [d for d in dets if d['cls'].startswith('spanEnd') and d['conf'] > .3]
    for ids, x0, x1, y0, y1, step in chains(st, sp, staves, 2 if extended else 3):
        if step > 2.6 * sp: continue
        s8, left = eight(lab, st, x0, y0, sp, ink.m, wide=wide_recovery); det = 0.; kind = 0; anchor = None
        few = len(ids) < 5 or x1 - x0 < 2.5 * sp
        for d in boxes:
            a, b, c, e = d['xyxy']
            if b - .8 * sp < (y0 + y1) / 2 < e + .8 * sp and min(c, x1) - max(a, x0) > .4 * (x1 - x0) and (not extended or d['conf'] > det):
                det = max(det,d['conf']); kind = 1 if d['cls'].endswith('a') else -1
                anchor = a
        turn = hook(ink, st, x1, y1, sp)
        for d in ends:
            a, b, c, e = d['xyxy']
            if abs((a + c) / 2 - x1) < 1.2 * sp and b - .5 * sp < y1 < e + .5 * sp: turn = 1 if d['cls'].endswith('tr') else -1 if d['cls'].endswith('br') else turn; x1 = max(x1, c)
        if few and (not turn or lettered(st, ids, sp) or (s8 < .9 and (not extended or det < .4))): continue
        # The digit may touch nearby ink, leaving no independently segmented blob.
        # A corroborated complete sign box anchors the start rather than the first detached dash.
        if extended and anchor is not None and det >= .4 and turn == kind and x0 - 2.5*sp < anchor < x0 + .5*sp:
            left = max(left, anchor) if s8 >= .9 else min(left, anchor)
        # the staff it governs: the nearest one below a line that turns down, above one that turns up
        c = []
        for i, sy in enumerate(systems):
            for s in sy.staves:
                if s.x1 < x0 or s.x0 > x1: continue
                m = (max(x0, s.x0) + min(x1, s.x1)) / 2; y = np.interp(m, [x0, x1], [y0, y1]); p = s.pos(m, y); side = 1 if p > 0 else -1
                if not 4 < abs(p) < 34: continue
                hs = [h for h in H if h.system == i and h.staff == s.row and left - .5 * sp < h.x < x1 + .4 * sp]
                if not hs: continue
                # With only two detached dashes and no legible digit, require a single actual chord under the span.
                if extended and len(ids) == 2 and s8 < .9 and (len(hs) < 2 or max(h.x for h in hs)-min(h.x for h in hs) > .45*s.space): continue
                far = sum((h.y - y) * side > 0 for h in hs) / len(hs)
                cost = abs(p) / 10 + 2 * (1 - far) + (1.5 if turn and turn != side else 0) + (.8 if kind and kind != side else 0) + (.5 if side < 0 else 0)
                c.append((cost, i, s.row, side))
        if not c: continue
        cost, i, r, side = min(c); s = systems[i].staves[r]
        # A legible 8 and terminal down/up hook can belong to an excluded
        # ossia, not the main staff on the opposite side of the dotted line.
        if wide_recovery and s8 >= .9 and turn and turn != side and det < .4:
            continue
        top = i == 0 and x0 < s.x0 + 12 * s.space
        prev = next((o for o in out if o[0] == i - 1 and o[1] == r and o[4] == side and o[3] > systems[i-1].staves[min(r, len(systems[i-1].staves) - 1)].x1 - 2 * sp), None)
        score = s8 + min(.6, 1.2 * det) + (.35 if turn == side else 0) + (.3 if prev and x0 < s.x0 + 12 * s.space else 0) + min(.3, len(ids) / 40) + (.2 if len(ids) >= 12 and step < 1.6 * sp else 0)
        if raw is not None: raw.append((i, r, left, x1, side, score, len(ids), step / sp))
        if score > (.3 if top else .6): out.append((i, r, left, x1, side, score))
    # pieces of one line
    out.sort(); joined = []
    for o in out:
        if joined and joined[-1][:2] == o[:2] and joined[-1][4] == o[4] and o[2] - joined[-1][3] < 3 * sp: joined[-1] = (*joined[-1][:3], max(o[3], joined[-1][3]), o[4], max(o[5], joined[-1][5]))
        else: joined.append(o)
    return joined

def settle(lines, systems, carry, sure=.6, bonus=.3):
    """Keep the certain lines, and an uncertain one that carries on from the page before."""
    out = [o for o in lines if o[5] + (bonus if carry and o[0] == 0 and o[2] < systems[0].staves[o[1]].x0 + 12 * systems[0].staves[o[1]].space else 0) > sure]
    return out, any(o[0] == len(systems) - 1 and o[3] > systems[-1].staves[o[1]].x1 - 2 * systems[-1].staves[o[1]].space for o in out)
