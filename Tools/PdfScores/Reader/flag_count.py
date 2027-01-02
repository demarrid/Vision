"""Independent near-stem counting for clearly flagged, un-beamed fast notes.

This candidate never creates heads; it only offers an observed written value.
"""
from collections import defaultdict, Counter
import numpy as np
from layout import Ink
from clock import Q

NAMES={3:'32nd',4:'64th',5:'128th'}
OLD={'eighth':1,'16th':2,'32nd':3,'64th':4,'128th':5}

def count(ink, stem, box, space, nearest_head_y):
    """Count well-separated strokes before the closest head, at several slices.
    Reject staff-line intersections, merging strokes, and disagreement.
    """
    l,t,r,b=box;x=float(stem.x);sp=float(space)
    if not .45*sp < r-l < 2.2*sp or not 1.2*sp < b-t < 5.5*sp:
        return None
    if abs(l-x)>.5*sp:return None
    if stem.way>0:
        lo=max(t,stem.top);hi=min(b,nearest_head_y-.38*sp)
    else:
        lo=max(t,nearest_head_y+.38*sp);hi=min(b,stem.low)
    lo,hi=max(0,round(lo)),min(ink.h,round(hi))
    if hi-lo<1.1*sp:return None
    rows=[]
    for d in (.22,.32,.42):
        col=round(x+d*sp)
        if not 0<=col<ink.w or not l<=col<=r:continue
        ys=np.flatnonzero(ink.m[lo:hi,col])+lo
        runs=[q for q in np.split(ys,np.flatnonzero(np.diff(ys)>1)+1) if len(q)>=.09*sp]
        if not 3<=len(runs)<=5 or any(len(q)>.52*sp for q in runs):continue
        centers=np.array([float(np.mean(q)) for q in runs])
        # Paper staff rules are long across the stem: they are not flag bands.
        if any(ink.across(y,x-.7*sp,x+2.2*sp)>.72 for y in centers):continue
        gaps=np.diff(centers)
        if not (.35*sp<min(gaps) and max(gaps)<1.12*sp and max(gaps)-min(gaps)<.35*sp):continue
        rows.append(centers)
    if len(rows)<2:return None
    counts=Counter(map(len,rows));n,support=counts.most_common(1)[0]
    peers=[row for row in rows if len(row)==n]
    if support<2 or max(np.max(abs(a-b)) for a in peers for b in peers)>.45*sp:return None
    return n

def revise(page,gray,terminal=False):
    """Return evidence trace for a complete, strongly detected chord; no writes."""
    out=[];groups=defaultdict(list)
    flags=[d for d in page.dets if d['cls']=='flag' and d['conf']>=.8]
    if not flags:return out
    ink=Ink(gray)
    for h in page.heads:
        if h.line is not None and h.line.beam<0:groups[id(h.line)].append(h)
    for hs in groups.values():
        if any(h.grace or h.kind not in OLD for h in hs):continue
        if terminal and (len(hs)<2 or min(OLD[h.kind] for h in hs)!=2 or max(OLD[h.kind] for h in hs)>3):continue
        s=hs[0].line;row=page.systems[hs[0].system].staves[hs[0].staff];sp=row.space
        # Downward return strokes form extra vertical intersections; the current
        # slice counter is not a reliable count for that flag orientation.
        if terminal and s.way != 1:continue
        nearest=min(h.y for h in hs) if s.way>0 else max(h.y for h in hs)
        boxes=[d for d in flags if abs(d['xyxy'][0]-s.x)<.5*sp and
               (abs(d['xyxy'][1]-s.top)<(.95 if terminal else .6)*sp if s.way>0 else abs(d['xyxy'][3]-s.low)<(.95 if terminal else .6)*sp)]
        if len(boxes)!=1:continue
        d=boxes[0];n=count(ink,s,d['xyxy'],sp,nearest)
        if n not in NAMES or (n!=3 if terminal else n<=max(OLD[h.kind] for h in hs)):continue
        out.append(dict(x=s.x,staff=hs[0].staff,system=hs[0].system,bar=hs[0].bar,original=[h.kind for h in hs],value=NAMES[n],flag_box=d['xyxy'],score=d['conf']))
    return out

def apply_anchored(pages,items,lengths,evidence,terminal=False):
    """Only shorten a proven isolated flagged event into its existing next attack.

    Keep the following anchor, every head, and all other onsets fixed; abstain
    when any overlapping voice or ambiguity would need redecoding.
    """
    where={(pg,i,j):n for n,(pg,i,j) in enumerate((pg,i,j) for pg,p in enumerate(pages)
                for i,sy in enumerate(p.systems) for j in range(len(sy.bars)-1))}
    out={}
    for pg,proofs in evidence.items():
        for proof in proofs:
            n=where.get((pg,proof['system'],proof['bar']))
            if n is None:continue
            ev,sp=items[n]
            options=[e for e in ev if not e.skipped and e.staff==proof['staff'] and e.heads
                    and all(h.line and abs(h.line.x-proof['x'])<.2*sp for h in e.heads)]
            if len(options)!=1:continue
            e=options[0];unit=Q//(2**OLD[proof['value']])
            # 3 flags denote 32nds (Q/8), 4 denote 64ths (Q/16).
            if e.ratio!='none' or not unit<e.duration<=Q//2:continue
            end=e.on+e.duration
            if end>round(lengths[n]*Q):continue
            followers=[x for x in ev if x is not e and not x.skipped and x.staff==e.staff and x.voice==e.voice and x.on>=e.on]
            if terminal:
                # Only a shared chord, an independently counted third flag,
                # and an otherwise complete lane ending at the barline.
                # Do not move a real next attack, invent rests or shorten a
                # genuine two-flag chord.
                if len(e.heads)<2 or e.duration!=Q//4 or unit!=Q//8 or followers or end!=round(lengths[n]*Q):continue
                if any(x is not e and not x.skipped and x.staff==e.staff and x.voice==e.voice and x.x>e.x+.25*sp for x in ev):continue
            elif not followers or min(x.on for x in followers)!=end:continue
            if any(x is not e and not x.skipped and x.staff==e.staff and x.voice==e.voice and x.on<e.on and x.on+x.duration>e.on for x in ev):continue
            old=(e.on,e.duration)
            e.on,e.duration=end-unit,unit
            e.values={unit:1.}
            for h in e.heads:h.kind=proof['value']
            out.setdefault(n,[]).append(dict(**proof,old_on=old[0],old_duration=old[1],new_on=e.on,new_duration=unit))
    return out
