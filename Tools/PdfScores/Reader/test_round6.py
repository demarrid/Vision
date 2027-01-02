"""Round 6 source-independent positive and adversarial controls."""
import unittest
from types import SimpleNamespace as S
from unittest.mock import patch
import numpy as np
import clock, clockread, pitch, curves, structural4, marks
Q=clock.Q


class RestRoll(unittest.TestCase):
    def test_conflicting_elongated_roll_not_rest(self):
        rest=dict(cls='rest_quarter',conf=.4,xyxy=[10,20,20,120])
        roll=dict(cls='arpeg',conf=.38,xyxy=[10,19,20,121])
        heads=[S(system=0,staff=0,grace=False,conf=.99,x=60,y=y) for y in (30,70,90)]
        p=S(systems=[S(staves=[S(space=20)])],dets=[rest,roll],heads=heads)
        original=[dict(d) for d in p.dets]
        self.assertTrue(clock.arpeggio_rest_conflict(p,rest,(0,0,0)))
        self.assertEqual(p.dets,original)
        p.dets=[rest];self.assertFalse(clock.arpeggio_rest_conflict(p,rest,(0,0,0)))
        p.dets=[rest,roll];p.heads=heads[:2];self.assertFalse(clock.arpeggio_rest_conflict(p,rest,(0,0,0)))
        p.heads=heads;self.assertFalse(clock.arpeggio_rest_conflict(p,dict(rest,xyxy=[10,20,20,75]),(0,0,0)))
        self.assertFalse(clock.arpeggio_rest_conflict(p,dict(rest,conf=.9),(0,0,0)))
        p.heads=[S(**{**vars(h),'x':x}) for h,x in zip(heads,(40,60,80))]
        self.assertFalse(clock.arpeggio_rest_conflict(p,rest,(0,0,0)))


class FaintStem(unittest.TestCase):
    def test_two_observations_need_connecting_ink_and_same_stem(self):
        stem=S(x=48.,way=-1,beam=1,heads=1)
        g=S(x=60.,y=80.,pos=-1,system=0,staff=0,bar=0,kind='16th',grace=False,core=1.,conf=.99,line=stem,w=24,h=20)
        h=S(x=60.1,y=60.,pos=1,system=0,staff=0,bar=0,kind='16th',grace=False,core=1.,conf=.24,line=None,w=23,h=20)
        mask=np.zeros((140,120),np.uint8);mask[60:81,48:52]=1
        p=S(systems=[S(staves=[S(space=20.)])],heads=[g],reserve=[h])
        with patch.object(marks,'ink_of',return_value=np.zeros_like(mask)):
            self.assertFalse(clockread.extend_short_beamed_stem(p,None))
        with patch.object(marks,'ink_of',return_value=mask):
            h.kind='eighth';self.assertFalse(clockread.extend_short_beamed_stem(p,None));h.kind='16th'
            h.pos=0;self.assertFalse(clockread.extend_short_beamed_stem(p,None));h.pos=1
            self.assertEqual(clockread.extend_short_beamed_stem(p,None),[h])
            self.assertIn(h,p.heads);self.assertNotIn(h,p.reserve);self.assertIs(h.line,stem)
            self.assertFalse(clockread.extend_short_beamed_stem(p,None))


class OttavaStart(unittest.TestCase):
    def test_distinct_preceding_head_not_same_chord(self):
        h=S(x=91.,line=object());q=S(x=145.,line=object())
        det=[dict(cls='octave_8a',conf=.5,xyxy=[97,10,301,30])]
        self.assertTrue(pitch.before_ottava_digit(h,[h,q],det,100,300,1,1.8,20))
        self.assertFalse(pitch.before_ottava_digit(h,[h,q],[],100,300,1,1.8,20))
        self.assertFalse(pitch.before_ottava_digit(h,[h,q],det,100,300,-1,1.8,20))
        self.assertFalse(pitch.before_ottava_digit(h,[h,q],det,100,300,1,1.0,20))
        self.assertFalse(pitch.before_ottava_digit(h,[h,q,S(x=103,line=h.line)],det,100,300,1,1.8,20))


class DotPair(unittest.TestCase):
    def test_horizontal_distinct_dots_not_adjacent_voice(self):
        h=S(box=[40,40,64,60],x=52,y=50,staff=0,system=0,dotd={0:1.})
        first=dict(cls='dots_1',conf=.98,xyxy=[70,44,84,56])
        second=dict(cls='dots_1',conf=.98,xyxy=[85,44,99,56])
        p=S(systems=[S(staves=[S(space=20)])],dets=[first,second])
        beside=clock.dotted(p,[h])
        self.assertEqual(beside(h.box,20)[0],2)
        p.dets=[first,dict(second,xyxy=[85,60,99,72])]
        h.dotd={0:1.};self.assertEqual(clock.dotted(p,[h])(h.box,20)[0],1)
        p.dets=[first,dict(second,xyxy=[73,44,87,56])]
        self.assertEqual(clock.dotted(p,[h])(h.box,20)[0],1)


class PartialTie(unittest.TestCase):
    def test_single_actual_curve_does_not_tie_other_chord_member(self):
        e1,e2=object(),object()
        def h(event,step,time,evidence):
            return S(event=event,at=time,end=time+1,head=S(step=step,shift=0,printed=None,alter=0,w=20,h=20,ties=[evidence]))
        a,z=h(e1,24,0,.98),h(e2,24,1,.02)
        b,w=h(e1,28,0,.02),h(e2,28,1,.01)
        held=[a,z,b,w];ties=[(a,z,.9)]
        self.assertFalse(curves.whole(held,ties,{id(a)},{id(z)},.5,{(id(a),id(z))}))
        self.assertEqual(len(curves.whole(held,ties,{id(a)},{id(z)},.5,{(id(a),id(z)),(id(b),id(w))})),1)
        b.head.ties=[.9]
        self.assertEqual(len(curves.whole(held,ties,{id(a)},{id(z)},.5,{(id(a),id(z))})),1)


class DottedLane(unittest.TestCase):
    def test_exact_independent_lane_and_cross_staff_negative(self):
        mine=[];other=[]
        def e(x,row,on,dur,values,ratio='none',dots=0,beams=()):
            return clock.Event(x,row,[S(dotd={dots:1.})],{round(k*Q):v for k,v in values.items()},{},on=round(on*Q),duration=round(dur*Q),ratio=ratio,beams=frozenset(beams))
        for k in range(18):
            other.append(e(k*20,1,k/6,1/6,{.25:1.},'3/2',beams=(-1,)))
        for k in range(5):mine.append(e(k*60,0,k*.5,.5,{.5:1.},beams=(-2,)))
        dotted=e(315,0,8/3,.25,{.25:.2,.375:.8},dots=1,beams=(-2,))
        last=e(345,0,35/12,.125,{.125:1.},beams=(-2,))
        events=mine+[dotted,last]+other
        dotted.beams=frozenset({-1})
        self.assertFalse(structural4.independent_dotted_lane([(events,20)],[3]))
        dotted.beams=frozenset({-2})
        self.assertTrue(structural4.independent_dotted_lane([(events,20)],[3]))
        self.assertEqual((dotted.on,dotted.duration,last.on),(5*Q//2,3*Q//8,23*Q//8))
        self.assertFalse(structural4.independent_dotted_lane([(events,20)],[3]))


if __name__=='__main__':unittest.main()
