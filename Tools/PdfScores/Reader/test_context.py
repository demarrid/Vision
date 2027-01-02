"""What the bars and notes around a place say about it: cadenzas, rows shared by two hands, octave runs, bars that look
alike, small notes and the gap between two repeat signs. Hand-made cases, no model and no reference."""
import unittest
from types import SimpleNamespace as NS
from unittest.mock import patch
import numpy as np
import alike, clock, clockread, curves, doubling, marks, pitch, turns
from clock import Q
from test_clock import PLAIN, det, model, note, page, rest, staff

SP = 20.
COST = {**clock.COST, 'blank': clockread.BLANK}


def read(ev, quarters):
    return clockread.settle(ev, round(quarters*Q), SP, dict(COST))


class Cadenza(unittest.TestCase):
    """A run without a meter takes the time its notes ask for."""
    def run_of(self, count, value=.25):
        ev = []
        for k in range(count):
            for s in (0, 1):
                e = note(100+30*k, value, staff=s, group=[(s, k//8)], pitch=50+k % 12+12*s)
                e.counted = dict(e.values)
                ev.append(e)
        return ev

    def test_a_long_run_makes_its_own_bar(self):
        ev = self.run_of(32)
        cost = read(ev, 4)
        found = clockread.unmeasured(ev, 4*Q, SP, dict(COST), cost)
        self.assertIsNotNone(found)
        self.assertEqual(found[1], 8*Q)
        self.assertEqual([e.on for e in ev if e.staff == 0], [k*Q//4 for k in range(32)])

    def test_nothing_lands_together_on_the_last_moment(self):
        ev = self.run_of(40)
        clockread.unmeasured(ev, 4*Q, SP, dict(COST), read(ev, 4))
        at = [e.on for e in ev if e.staff == 0]
        self.assertEqual(len(set(at)), len(at))

    def test_a_bar_that_fits_keeps_its_meter(self):
        ev = self.run_of(16)
        self.assertIsNone(clockread.unmeasured(ev, 4*Q, SP, dict(COST), read(ev, 4)))
        self.assertEqual([e.on for e in ev if e.staff == 0], [k*Q//4 for k in range(16)])

    def test_a_try_that_fails_changes_nothing(self):
        ev = self.run_of(24)
        read(ev, 4)
        before = [(e.on, e.duration, e.ratio, e.voice, e.skipped, dict(e.values), e.onset) for e in ev]
        self.assertIsNone(clockread.unmeasured(ev, 4*Q, SP, dict(COST), 0.))         # nothing reads better than free of charge
        self.assertEqual([(e.on, e.duration, e.ratio, e.voice, e.skipped, dict(e.values), e.onset) for e in ev], before)

    def test_triplets_are_no_cadenza(self):
        ev = self.run_of(12, .5)                               # twelve eighths in four quarters
        for e in ev:
            e.tuplet = {'3/2': 1.}
        self.assertIsNone(clockread.unmeasured(ev, 4*Q, SP, dict(COST), read(ev, 4)))


class Turns(unittest.TestCase):
    """Octaves that the hands strike in turn never sound together."""
    def row(self, count, value=.25, step=40):
        return [note(100+step*k, value, staff=k % 2, stem=-1 if k % 2 else 1, group=[1]) for k in range(count)]

    def settle(self, ev, ticks):
        return clockread.settle(ev, ticks, SP, dict(COST))

    def test_one_after_the_other(self):
        for count, length in ((16, 4), (32, 8)):
            ev = self.row(count)
            self.assertEqual(turns.even(ev, 4*Q, SP, self.settle), length*Q)
            self.assertEqual([e.on for e in ev], [k*Q//4 for k in range(count)])

    def test_triplets_without_their_number(self):
        ev = self.row(12, .5)
        self.assertEqual(turns.even(ev, 4*Q, SP, self.settle), 4*Q)
        self.assertEqual([e.on for e in ev], [k*Q//3 for k in range(12)])

    def test_what_follows_the_row_comes_after_it(self):
        ev = self.row(32)+[note(1500, 1, staff=1), note(1600, 1, staff=1)]
        self.assertEqual(turns.even(ev, 4*Q, SP, self.settle), 10*Q)
        self.assertEqual([e.on for e in ev[-2:]], [8*Q, 9*Q])

    def test_two_lines_side_by_side_stay_two(self):
        ev = self.row(16)
        for e in ev:
            e.beams = frozenset([e.staff])                       # each hand has a beam of its own
        self.assertIsNone(turns.even(ev, 4*Q, SP, self.settle))

    def test_columns_that_line_up_are_struck_together(self):
        ev = self.row(16)
        for a, b in zip(ev[::2], ev[1::2]):
            b.x = a.x
        self.assertIsNone(turns.even(ev, 4*Q, SP, self.settle))


def head(x, pos, line, conf=.95, **k):
    h = pitch.Head(x, staff(0).y(x, pos), 25., 20., conf, 'eighth', (0, 0, 0, 0), {'eighth': 1.}, system=0, staff=0, bar=0, pos=pos, **k)
    h.line = line
    return h


class Octaves(unittest.TestCase):
    """A run of octaves points at the place of a lost head. Only the print can put one there."""
    def page(self, lost=4, count=9):
        heads, gone = [], None
        for k in range(count):
            line = NS(way=1, beam=0, x=100+60*k+12)
            low, high = head(100+60*k, -4-k % 2, line), head(100+60*k, 3-k % 2, line)
            heads += [high] if k == lost else [low, high]
            gone = low if k == lost else gone
        return NS(heads=heads, reserve=[], systems=[NS(staves=[staff(0)], bars=[0., 1000.])]), gone

    def shape(self, h=None, value=.9):
        a = np.zeros((600, 1000), np.float32)
        if h:
            a[int(h.y)-3:int(h.y)+4, int(h.x)-3:int(h.x)+4] = value
        return lambda: a

    def test_a_head_the_print_shows_is_found(self):
        p, gone = self.page()
        added = doubling.complete(p, self.shape(gone))
        self.assertEqual([(h.x, h.pos) for h in added], [(gone.x, gone.pos)])

    def test_without_ink_the_note_stays_single(self):
        p, _ = self.page()
        self.assertEqual(doubling.complete(p, self.shape()), [])

    def test_a_faint_head_needs_some_likeness(self):
        for value, found in ((.6, 1), (.3, 0)):
            p, gone = self.page()
            gone.conf = .1
            p.reserve = [gone]
            self.assertEqual(len(doubling.complete(p, self.shape(gone, value))), found)

    def test_the_neighbour_of_a_head_is_no_octave(self):
        p, _ = self.page()
        single = next(h for h in p.heads if h.x == 340.)
        beside = head(340., single.pos-6, single.line)           # a seventh, its head a step from where the octave would be
        p.heads.append(beside)
        self.assertEqual(doubling.complete(p, self.shape(beside)), [])

    def test_single_notes_are_no_octaves(self):
        p, gone = self.page()
        p.heads = [h for h in p.heads if h.pos > 0]
        self.assertEqual(doubling.complete(p, self.shape(gone)), [])


class Alike(unittest.TestCase):
    """A bar that looks like its neighbours is played like them."""
    def bar(self, ons=None):
        ev = [note(100+60*k, .5, group=[k//3], tuplet={'3/2': .9, 'none': .1}) for k in range(6)]
        for k, e in enumerate(ev):
            e.on, e.duration, e.ratio = (ons or [j*Q//3 for j in range(6)])[k], Q//3, '3/2'
        return ev

    def test_neighbours_agree(self):
        odd = [0, Q//2, 3*Q//4, Q, 5*Q//4, 7*Q//4]
        bars = [self.bar(odd if n == 3 else None) for n in range(7)]
        shown = [alike.columns(b, SP) for b in bars]
        faces = [[alike.face(c) for c in s] for s in shown]
        said = alike.advice(3, shown, faces, [2.]*7, [1., 1., 1., 20., 1., 1., 1.])
        self.assertEqual([a[1] for a in said], [k*Q//3 for k in range(6)])

    def test_other_values_are_left_alone(self):
        bars = [self.bar() for _ in range(7)]
        for e in bars[3]:
            e.values = {Q//4: 1.}
        shown = [alike.columns(b, SP) for b in bars]
        faces = [[alike.face(c) for c in s] for s in shown]
        self.assertIsNone(alike.advice(3, shown, faces, [2.]*7, [1., 1., 1., 20., 1., 1., 1.]))

    def test_two_neighbours_are_too_few(self):
        bars = [self.bar() for _ in range(3)]
        shown = [alike.columns(b, SP) for b in bars]
        faces = [[alike.face(c) for c in s] for s in shown]
        self.assertIsNone(alike.advice(1, shown, faces, [2.]*3, [1., 20., 1.]))

    def test_a_pickup_ends_on_the_beat(self):
        a, b, short, c = note(100, .5), note(160, .5, staff=1), note(230, .125), note(300, 1)
        for e, on, d in ((a, 0, Q//2), (b, Q//2, Q//2), (short, Q//2, Q//8), (c, Q, Q)):
            e.on, e.duration = on, d
        self.assertEqual(alike.pickups([a, b, short, c], 2*Q, SP), [short])
        self.assertEqual((short.on, short.duration), (Q-Q//8, Q//8))


class Gap(unittest.TestCase):
    """Between two repeat signs there may stand a new clef and key, and no bar."""
    def sheet(self, gap=100., signs=True, marks=('barLine_repeat_end', 'barLine_repeat_start')):
        p = page([det('keySig_3f', 540, 240), det('keySig_3f', 540, 440)] if signs else [], bars=(0., 500., 500.+gap, 1200.))
        p.systems[0].marks = ['start', *marks, 'end']
        return p

    def music(self):
        return {(0, 0): [note(200, 1)], (0, 2): [note(900, 1)]}

    def test_no_bar_of_silence(self):
        p = self.sheet()
        self.assertTrue(clockread.tidy(p, self.music(), context=True))
        self.assertEqual(p.systems[0].bars, [0., 500., 1200.])

    def test_a_wide_empty_bar_stays(self):
        p = self.sheet(gap=400., signs=False)
        self.assertFalse(clockread.tidy(p, self.music(), context=True))

    def test_a_bar_with_a_rest_stays(self):
        p = self.sheet()
        self.assertFalse(clockread.tidy(p, {**self.music(), (0, 1): [rest(540, 2)]}, context=True))

    def test_the_second_sign_still_opens_its_bar(self):
        p = page([*[det('barLine_repeat_end', 500, y) for y in (240, 440)], *[det('barLine_repeat_start', 600, y) for y in (240, 440)]], bars=(0., 500., 1200.))
        P = model(p, [[note(200, 1)], [note(900, 1)]])
        marks.bar_lines(P, {**marks.RULE, "section_context": True})
        self.assertEqual((P.bars[0].repeat_end, P.bars[1].repeat_start), (True, True))


class Leaning(unittest.TestCase):
    """A few small heads before a full one are grace notes, however large the edition prints them."""
    def page(self, small, ratio=.77):
        heads = [pitch.Head(100+60*k, 240., 25., 21., 1., 'eighth', (), system=0, staff=0, bar=0) for k in range(24)]
        heads += [pitch.Head(x, 240., 25*ratio, 21*ratio, 1., 'eighth', (), system=0, staff=0, bar=1) for x in small]
        heads += [pitch.Head(2100., 240., 25., 21., 1., 'eighth', (), system=0, staff=0, bar=1)]
        return NS(heads=heads, systems=[NS(bars=[0., 1600., 3000.], staves=[NS(space=20.)])])

    def test_before_a_full_note(self):
        p = self.page([1980., 2020., 2060.])
        self.assertEqual(clockread.leaning_heads([p]), 3)
        self.assertEqual(sum(h.grace for h in p.heads), 3)

    def test_sizes_that_run_together_say_nothing(self):
        p = self.page([1980., 2020., 2060.], ratio=.9)
        self.assertEqual(clockread.leaning_heads([p]), 0)

    def test_a_long_row_is_left_to_the_clock(self):
        self.assertEqual(clockread.leaning_heads([self.page([1700.+40*k for k in range(9)])]), 0)


class Signs(unittest.TestCase):
    """A half-seen sign counts where the passage has it, and a certain sign has a note."""
    def line(self, *notes):
        hs = [pitch.Head(x, staff(0).y(x, pos), 25., 20., .99, 'quarter', (0, 0, 0, 0), system=0, staff=0, bar=bar, pos=pos) for x, pos, bar in notes]
        for h in hs:
            h.step = pitch.CLEF['G2']+h.pos
        return hs

    def found(self, hs, conf, a=1, dy=0., context=True):
        h = hs[0]
        pitch.traces([(staff(0), hs, [])], [(a, h.x-45, h.y+dy*SP, h.x-25, conf)], [(-1e9, 0)], context)
        return h.printed

    def test_a_leading_note_moves_on_by_a_half_step(self):
        # F sharp to G in C major
        self.assertEqual(self.found(self.line((200, 4, 0), (300, 5, 0)), .25), 1)
        self.assertIsNone(self.found(self.line((200, 4, 0), (300, 3, 0)), .25))
        self.assertIsNone(self.found(self.line((200, 4, 0), (300, 5, 0)), .25, context=False))

    def test_a_fainter_one_needs_both_hints(self):
        hs = self.line((200, 4, 0), (300, 5, 0))
        self.assertIsNone(self.found(hs, .12))
        hs = self.line((200, 4, 0), (300, 5, 0), (700, 4, 2))
        hs[2].printed = 1
        self.assertEqual(self.found(hs, .12), 1)

    def test_it_has_to_stand_at_its_note(self):
        self.assertIsNone(self.found(self.line((200, 4, 0), (300, 5, 0)), .25, dy=.35))

    def sheet(self):
        line = NS(way=-1, beam=0, x=190.)
        low = head(200, 3, line)
        low.conf = .99
        return NS(heads=[head(100, 0, None), low], reserve=[], dets=[det('accid_sharp', 170, staff(0).y(170, 4), w=16, h=55)],
                  systems=[NS(staves=[staff(0)], ossia=[], bars=[0., 1000.])])

    def test_a_sign_without_a_note(self):
        for value, count in ((.8, 1), (.3, 0)):
            p = self.sheet()
            shape = np.zeros((600, 1000), np.float32)
            y = int(staff(0).y(196, 4))
            shape[y-3:y+4, 193:200] = value
            added = doubling.unowned(p, lambda: shape)
            self.assertEqual(len(added), count)
            if added:
                self.assertEqual((added[0].pos, added[0].line), (4, p.heads[1].line))


class Alone(unittest.TestCase):
    """A doubtful curve that leads from a note to itself and to no other note is a tie."""
    def ties(self, doubt, other=None):
        notes = [note(100, 1), note(240, 1)]
        clock.decode(notes, 2*Q, SP)
        for e in notes:
            e.heads[0].y, e.heads[0].ties = 200., None
        if other:                                                # a second voice has a note right at the end of the curve
            e = note(238, 1, stem=-1, pitch=62)
            e.heads[0].y, e.heads[0].ties, e.heads[0].step, e.on, e.duration = other, None, 36, Q, Q
            notes.append(e)
        for e in notes:
            e.heads[0].printed = None
        p = page([dict(cls='curve', conf=.95, xyxy=(112., 210., 228., 226.))])
        p.systems[0].bars = [0., 1000.]
        held, arcs, spaces, edges = curves.gather([p], [{0: (219., 219., -1)}], [2.], [notes])
        with patch.object(curves, 'weighed', lambda F, limit: np.full(len(F), doubt)):
            return curves.link(held, arcs, spaces, edges, {**curves.RULE, "section_context": True})

    def test_no_other_note_to_lead_to(self):
        self.assertEqual(len(self.ties(.4)), 1)

    def test_hardly_a_tie_at_all(self):
        self.assertEqual(self.ties(.1), [])

    def test_another_note_fits_the_end_better(self):
        self.assertEqual(self.ties(.4, other=204.), [])


if __name__ == '__main__':
    unittest.main()
