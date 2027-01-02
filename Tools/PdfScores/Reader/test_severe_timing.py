import unittest
from types import SimpleNamespace as N
from collections import Counter
import clock, severe_timing as S
Q=clock.Q
SP=20.

def event(x, staff, value, count=2, stem=1, group=-1, on=0, tip=220, beam=True):
    line=N(x=x,way=stem,tip=tip,beam=group if beam else -1)
    heads=[N(midi=60+staff*5+12*i,pos=7*i,staff=staff,line=line,grace=False) for i in range(count)]
    return clock.Event(x,staff,heads,{value:1.},{'none':1.},stem=stem,group=group,
                       beams=frozenset([group]) if beam else frozenset(),on=on,duration=value)

def sheet(dets=()):
    sy=N(bars=[0.,2200.],staves=[N(mid=lambda:180.,space=SP),N(mid=lambda:260.,space=SP)])
    return N(systems=[sy],dets=list(dets)),sy

class SevereTiming(unittest.TestCase):
    def test_true_block_chord_is_not_collapse(self):
        es=[event(100,staff,Q,count=6) for staff in (0,1)]
        self.assertEqual(S.collapsed(es,SP),0)

    def test_independent_stems_in_alternating_beam(self):
        p,sy=sheet()
        es=[event(100+k*35,1-k%2,Q//4,stem=1 if k%2==0 else -1,group=k%2,
                  on=(k//2)*Q//4,tip=210+k%2*20) for k in range(24)]
        total,path,reason=S.alternating(es,3*Q,SP,p,sy,0)
        self.assertEqual(total,6*Q)
        ids=[id(h) for e in es for h in e.heads]
        S.set_path(path)
        self.assertEqual([e.on for e in es],[k*Q//4 for k in range(24)])
        self.assertEqual(ids,[id(h) for e in es for h in e.heads])
        # An already sequential row is not rewritten.
        self.assertIsNone(S.alternating(es,6*Q,SP,p,sy,0))
        # A different independent beam outside staff gap is not one interleaved line.
        for e in es:
            e.on=0
            if e.staff==1:
                for h in e.heads:h.line.tip=600
        self.assertIsNone(S.alternating(es,3*Q,SP,p,sy,0))

    def test_paired_triplet_to_duplet_run(self):
        p,sy=sheet()
        es=[]
        for k in range(18):
            for s in (0,1):
                g=k//3 if k<12 else 4+(k-12)//2
                es.append(event(100+k*40,s,Q//2,group=2*g+s,on=min(k,7)*Q//3))
        L,path,_=S.paired(es,4*Q,SP,p,sy,0)
        self.assertEqual(L,7*Q)
        S.set_path(path)
        self.assertEqual([e.on for e in es[::2]], [k*Q//3 for k in range(12)]+[4*Q+k*Q//2 for k in range(6)])
        self.assertEqual(S.collapsed(es,SP),0)
        self.assertEqual(Counter(e.ratio for e in es),{'3/2':24,'none':12})

    def test_nested_triplet_requires_printed_signs(self):
        es=[]
        for s in (0,1):
            es.extend([event(100,s,Q//2,3,beam=False),event(140,s,Q//2,0,beam=False)])
            for k in range(15):
                if s==1 and k>=13:continue
                x=180+k*40
                if k%3==0 and (s==0 or k<12):
                    es.append(event(x,s,Q,1,beam=False))
                if s==1 and k==12:es.append(event(x,s,Q//2,4,beam=False))
                else:es.append(event(x,s,Q//2,1,group=10+s))
        p,sy=sheet()
        self.assertIsNone(S.nested(es,4*Q,SP,p,sy,0))
        p.dets=[dict(cls='tupletNum',conf=.99,xyxy=[x-5,140,x+5,160]) for x in (180,540)]
        L,path,_=S.nested(es,4*Q,SP,p,sy,0)
        self.assertEqual(L,4*Q)
        S.set_path(path)
        self.assertEqual(S.collapsed(es,SP),0)
        self.assertEqual(max(e.on+e.duration for e in es),4*Q)
        self.assertTrue(any(e.ratio=='9/4' and e.duration==2*Q//9 for e in es))

    def test_rejected_retry_is_transactional_and_does_not_drop_notes(self):
        p,sy=sheet()
        es=[event(100+k*40,0,Q,count=1) for k in range(12)]
        saved=S.capture(es)
        def bad(events,old,sp,C,cost):
            for e in events:e.skipped=True
            return 1,12*Q
        L=[4.]; costs=[100.]
        self.assertFalse(S.repair([(es,SP)],L,costs,[p],{},bad,[(4.,False)]))
        self.assertEqual(S.capture(es),saved)
        self.assertEqual(costs,[100.])
        self.assertEqual(L,[4.])
    def test_wide_italic_eight_requires_two_counters(self):
        import cv2, numpy as np, dashes
        # A wide two-counter glyph and its detached dashes, not musical material.
        gray=np.full((100,150),255,np.uint8)
        cv2.ellipse(gray,(45,43),(18,20),0,0,360,0,-1)
        cv2.ellipse(gray,(45,34),(7,5),0,0,360,255,-1)
        cv2.ellipse(gray,(45,52),(8,6),0,0,360,255,-1)
        mask=(gray<128).astype(np.uint8); _,lab,st,_=cv2.connectedComponentsWithStats(mask,connectivity=8); st=st[1:]
        self.assertEqual(dashes.eight(lab,st,65,43,SP,mask)[0],0.)
        self.assertGreaterEqual(dashes.eight(lab,st,65,43,SP,mask,wide=True)[0],.9)
        cv2.ellipse(gray,(45,52),(8,6),0,0,360,0,-1)
        mask=(gray<128).astype(np.uint8); _,lab,st,_=cv2.connectedComponentsWithStats(mask,connectivity=8); st=st[1:]
        self.assertEqual(dashes.eight(lab,st,65,43,SP,mask,wide=True)[0],0.)

if __name__=='__main__':unittest.main()
