"""Synthetic Round 7 reference safety and reader regression fixtures."""
import json, tempfile, unittest
from pathlib import Path
import xml.etree.ElementTree as ET
from types import SimpleNamespace as NS
import bench, reference_overlay as ro, flag_count, curves, pitch
from unittest.mock import patch
from clock import Q

XML="""<score-partwise><part id="P"><measure number="1"><attributes><divisions>4</divisions></attributes><note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice><type>quarter</type></note><backup><duration>4</duration></backup><note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><voice>2</voice><type>quarter</type></note></measure><measure number="2"><note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice><type>quarter</type></note></measure></part></score-partwise>"""

class Overlay(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)/"immutable"; self.root.mkdir()
        self.ref=self.root/"ref.xml";self.ref.write_text(XML,encoding="utf8")
        self.src=self.root/"source.png";self.src.write_bytes(b"synthetic fixture")
        self.dest=Path(self.temp.name)/"derived"
        self.tree=ET.parse(self.ref)
    def loc(self,mi,j):
        node=self.tree.getroot().find("part").findall("measure")[mi][j]
        return dict(part=0,measure=mi,child=j,note_sha256=ro.note_hash(node))
    def manifest(self,op):
        return dict(schema=ro.SCHEMA,version="synthetic-v1",corrections=[dict(status="source_verified",evidence="synthetic explicit tie",source_region=[[0,0,1,1]],reference="ref.xml",reference_sha256=ro.sha(self.ref),source="source.png",source_sha256=ro.sha(self.src),operations=[op])])
    def test_tie_updates_only_owned_attack_and_preserves_source(self):
        op=dict(kind="tie",start=self.loc(0,1),stop=self.loc(1,0)); m=self.manifest(op)
        maps=ro.materialize(self.root,m,self.dest)
        self.assertEqual(self.ref.read_text(),XML)
        fixed=Path(maps[str(self.ref.resolve())])
        rows,L=bench.load(fixed,corrected_cues=True,voice_ties=True)
        self.assertEqual(L,[1.,1.])
        self.assertEqual([(r.on,r.dur,r.pitch) for r in rows[0]],[(0.,2.,60)])
        self.assertEqual(rows[1],[])
        self.assertEqual(bench.load(self.ref,corrected_cues=True)[0][1][0].pitch,60)
        with self.assertRaises(ValueError):ro.materialize(self.root,m,self.dest)
    def test_guards_fail_closed(self):
        op=dict(kind="fields",note=self.loc(0,1),fields={"pitch/alter":{"old":None,"new":"1"}})
        m=self.manifest(op)
        cases=[]
        import copy
        for key,value in (("status","proposed"),("source_sha256","bad"),("reference","../ref.xml"),("reference_sha256","bad")):
            x=copy.deepcopy(m); x["corrections"][0][key]=value;cases.append(x)
        x=copy.deepcopy(m);x["corrections"][0]["operations"][0]["note"]["note_sha256"]="bad";cases.append(x)
        x=copy.deepcopy(m);x["corrections"][0]["operations"]*=2;cases.append(x)
        x=self.manifest(dict(kind="fields",note=self.loc(0,1),fields={"duration":{"old":"4","new":"2"}}));cases.append(x)
        for x in cases:
            with self.assertRaises(ValueError):ro.materialize(self.root,x,self.dest)
            self.assertFalse(self.dest.exists())
            self.assertEqual(self.ref.read_text(),XML)
    def test_pitch_change_is_local(self):
        op=dict(kind="fields",note=self.loc(1,0),fields={"pitch/alter":{"old":None,"new":"1"},"accidental":{"old":None,"new":"sharp"}})
        m=self.manifest(op); path=Path(ro.materialize(self.root,m,self.dest)[str(self.ref.resolve())])
        before,_=bench.load(self.ref);after,_=bench.load(path)
        self.assertEqual(before[0],after[0])
        self.assertEqual(after[1][0].pitch,61)

class Flags(unittest.TestCase):
    def fixture(self,followers=False,real32=True):
        s=NS(x=90)
        h=[NS(line=s,kind="16th"),NS(line=s,kind="32nd" if real32 else "16th")]
        e=NS(x=90,staff=0,voice=0,heads=h,on=15*Q//4,duration=Q//4,ratio="none",skipped=False,values={Q//4:1})
        p=NS(systems=[NS(bars=[0,100])])
        ev=[e]
        if followers:ev.append(NS(x=95,staff=0,voice=0,heads=[],on=4*Q,duration=Q//2,ratio="none",skipped=False))
        return [p],[(ev,20.)],[4.],{0:[dict(system=0,bar=0,staff=0,x=90,value="32nd")]},e
    def test_downward_flags_are_not_counted_by_upward_terminal_rule(self):
        line=NS(x=90,way=-1,beam=-1,top=30,low=140)
        hs=[NS(line=line,grace=False,kind='16th',staff=0,system=0,bar=0,y=40),
            NS(line=line,grace=False,kind='16th',staff=0,system=0,bar=0,y=70)]
        st=NS(space=20.);p=NS(dets=[dict(cls='flag',conf=.99,xyxy=[90,80,112,140])],heads=hs,systems=[NS(staves=[st])])
        from numpy import full,uint8
        with patch.object(flag_count,'count',return_value=3):
            self.assertFalse(flag_count.revise(p,full((200,200),255,uint8),terminal=True))

    def test_terminal_anchor(self):
        pages,items,lengths,proof,e=self.fixture()
        self.assertTrue(flag_count.apply_anchored(pages,items,lengths,proof,terminal=True))
        self.assertEqual((e.on,e.duration),(31*Q//8,Q//8))
        self.assertEqual([h.kind for h in e.heads],["32nd","32nd"])
    def test_refuse_following_voice_or_wrong_length(self):
        pages,items,lengths,proof,e=self.fixture(True)
        self.assertFalse(flag_count.apply_anchored(pages,items,lengths,proof,terminal=True))
        pages,items,lengths,proof,e=self.fixture()
        self.assertFalse(flag_count.apply_anchored(pages,items,[4.5],proof,terminal=True))
        proof[0][0]["value"]="64th"
        self.assertFalse(flag_count.apply_anchored(pages,items,lengths,proof,terminal=True))

class Accidental(unittest.TestCase):
    def test_wide_competing_flat_with_independent_natural(self):
        a=dict(cls="accid_flat",conf=.91,xyxy=[34,20,64,65],votes={"accid_flat":.47,"accid_dflat":.44})
        n=dict(cls="accid_natural",conf=.89,xyxy=[24,19,42,66],votes={"accid_natural":.89})
        # width 1.5sp; remove only the overlap on its left
        self.assertEqual(pitch.separate_natural_flat([dict(a),dict(n)],20)[0]["xyxy"],[42,20,64,65])
        self.assertEqual(pitch.separate_natural_flat([dict(a)],20)[0]["xyxy"],a["xyxy"])
        strong=dict(a,votes={"accid_flat":.22,"accid_dflat":.69})
        self.assertEqual(pitch.separate_natural_flat([strong,dict(n)],20)[0]["xyxy"],a["xyxy"])
        far=dict(n,xyxy=[24,49,42,96]);self.assertEqual(pitch.separate_natural_flat([dict(a),far],20)[0]["xyxy"],a["xyxy"])

class TiedChord(unittest.TestCase):
    def fixture(self):
        e0=NS(x=100,staff=0,voice=0);e1=NS(x=220,staff=0,voice=0)
        vals=[(23,0,60),(25,2,64),(27,4,67),(29,6,71)]
        a=[];z=[];arcs=[]
        for j,(step,pos,midi) in enumerate(vals):
            y=50+20*j
            h=NS(x=100,y=y,kind="quarter",clef="G2",shift=0,step=step,pos=pos,midi=midi,alter=0,sure=True,conf=.99,printed=None)
            k=NS(x=220,y=y+3,kind="half",clef="G2",shift=0,step=step-(1 if j==3 else 0),pos=pos-(1 if j==3 else 0),midi=midi-(2 if j==3 else 0),alter=0,sure=False,conf=.99,printed=None)
            a.append(NS(head=h,event=e0,at=1.,end=2.,system=0,bar=0,page=0))
            z.append(NS(head=k,event=e1,at=2.,end=4.,system=0,bar=0,page=0))
            arcs.append((0,0,[112,y-10,208,y+1],.98,(y-9,y-8,1)))
        return a,z,arcs
    def test_complete_curve_set_not_partial_or_explicit_accidental(self):
        a,z,arcs=self.fixture()
        with patch.object(curves,"gather",return_value=(a+z,arcs[:-1],{0:20.},{})):
            self.assertFalse(curves.repair_tied_hollow_chords([],[],[],[]))
        z[-1].head.printed=1
        with patch.object(curves,"gather",return_value=(a+z,arcs,{0:20.},{})):
            self.assertFalse(curves.repair_tied_hollow_chords([],[],[],[]))
        z[-1].head.printed=None
        with patch.object(curves,"gather",return_value=(a+z,arcs,{0:20.},{})):
            self.assertTrue(curves.repair_tied_hollow_chords([],[],[],[]))
        self.assertEqual(z[-1].head.midi,a[-1].head.midi)
        self.assertEqual(z[-1].at,2.)

if __name__=="__main__": unittest.main()
