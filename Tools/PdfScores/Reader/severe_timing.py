"""Rescue physically impossible collapsed attack columns without guessing pitches.

Every accepted path retains the observed events. Use a measured shared beam,
paired beam groups or independently printed nested triplets before allowing
a longer, unmeasured clock search. The old meter is never inflated merely
because a bar is expensive. Deliberately independent of reference and title.
"""
from collections import Counter, defaultdict
from statistics import median
import clock

Q = clock.Q

def written(e):
    return max(e.values, key=e.values.get) if e.values else 0

def columns(events, sp, reach=.65):
    out = []
    for e in sorted((e for e in events if not e.skipped), key=lambda e: e.x):
        if not out or e.x-out[-1][0].x > reach*sp:
            out.append([])
        out[-1].append(e)
    return out

def collapsed(events, sp):
    on = defaultdict(list)
    for e in events:
        if e.heads and not e.skipped:
            on[e.on].append(e)
    return sum(sum(len(e.heads) for e in row)>=8 and
               max(e.x for e in row)-min(e.x for e in row)>2.5*sp
               for row in on.values())

def capture(events):
    return [(e, e.on, e.duration, e.ratio, e.voice, e.skipped, e.values, e.onset, e.tuplet) for e in events]

def restore(saved):
    for e, *fields in saved:
        e.on,e.duration,e.ratio,e.voice,e.skipped,e.values,e.onset,e.tuplet=fields

def set_path(path):
    for e, on, dur, ratio in path:
        e.on, e.duration, e.ratio = round(on), round(dur), ratio

def tuplet_ink(page, sy, l, r, sp, x):
    return any(d['cls'].startswith('tuplet') and d['conf']>=.65
               and l < (d['xyxy'][0]+d['xyxy'][2])/2 < r
               and abs((d['xyxy'][0]+d['xyxy'][2])/2-x)<1.5*sp
               and sy.staves[0].mid()-7*sp < (d['xyxy'][1]+d['xyxy'][3])/2 < sy.staves[-1].mid()+7*sp
               for d in page.dets)

def nested(events, length, sp, page, sy, j):
    """Printed quarter-note triplet line with a subdivided eighth-note line.
    The coarse voice fixes the finer rhythm; no invented extra beats. Require
    two independent simultaneous staves, matching row anchors and printed signs.
    """
    if length != 4*Q:
        return
    cols=columns(events,sp)
    if len(cols) not in (15,17):
        return
    # Lead chord and printed eighth rest, then the nested triplet line.
    if not all(e.heads and len(e.heads)>=2 and written(e)==Q//2 for e in cols[0]) or len(cols[0])!=2:
        return
    if not all(not e.heads and written(e)==Q//2 for e in cols[1]) or len(cols[1])!=2:
        return
    staves={e.staff for e in cols[0]}
    if len(staves)!=2:return
    compact=len(cols)==15
    anchors=(2,5,8,12) if compact else (2,5,8,11,14)
    for k in anchors[:-1]:
        row=cols[k]
        if {e.staff for e in row if written(e)==Q and len(e.heads)==1 and not e.beams} != staves:
            return
        if {e.staff for e in row if written(e)==Q//2 and len(e.heads)==1 and e.beams} != staves:
            return
        if any({e.staff for e in cols[f] if written(e)==Q//2 and len(e.heads)==1 and e.beams} != staves for f in (k+1,k+2)):
            return
    l,r=sy.bars[j:j+2]
    if not all(tuplet_ink(page,sy,l,r,sp,cols[k][0].x) for k in (2,11)):
        return
    if not any(written(e)==Q and len(e.heads)==1 for e in cols[anchors[-1]]):
        return
    if compact:
        if not all(written(e)==Q//2 and e.heads and not e.beams for e in cols[11]) or len(cols[11])!=4:
            return
        if cols[12][0].x-cols[11][0].x < 1.8*median(cols[k+1][0].x-cols[k][0].x for k in range(2,10)):
            return
    path=[]
    for k,row in enumerate(cols):
        if k<2: on=k*Q/3
        elif compact and k>=12:on=(10/3+2*(k-12)/9)*Q
        else:on=(2/3+2*(k-2)/9)*Q
        for e in row:
            v=written(e)
            if v not in (Q//2,Q) or e.shake:return
            if k<2 or compact and k==11 or k==anchors[-1] and len(e.heads)>1:
                dur=Q/3; ratio='3/2'
            elif v==Q:dur=2*Q/3;ratio='3/2'
            else:dur=2*Q/9;ratio='9/4'
            if on+dur>length+2: return
            path.append((e,on,dur,ratio))
    return length,path,'source-confirmed nested triplet columns'

def stem_position(e):
    lines=[h.line for h in e.heads if h.line]
    return median(h.x for h in lines) if lines else None

def alternating(events, length, sp, page, sy, j):
    """Interleaving octave dyads on a shared central beam. Notehead centres
    may appear aligned because opposite stems sit on opposite sides."""
    es=[e for e in events if not e.skipped]
    if len(sy.staves)!=2 or len(es)<20 or any(not e.heads or e.shake for e in es):return
    if any(stem_position(e) is None for e in es):return
    es.sort(key=stem_position)
    stems=[]
    for e in es:
        if not stems or stems[-1][0].staff!=e.staff or abs(stem_position(e)-stem_position(stems[-1][0]))>.30*sp:
            stems.append([])
        stems[-1].append(e)
    run=[]; tail=[]
    for row in stems:
        hs=[h for e in row for h in e.heads]
        if not tail and all(written(e)==Q//4 and e.values[Q//4]>=.75 for e in row):
            run.append(row)
        else:tail.append(row)
        if len(hs)!=2 or abs(hs[0].pos-hs[1].pos)!=7 or len({h.staff for h in hs})!=1:return
    if len(run)<20 or len(tail) not in (0,3):return
    if any(a[0].staff==b[0].staff for a,b in zip(run,run[1:])):return
    if any(any(e.stem!=(1 if e.staff==1 else -1) for e in row) for row in run):return
    gaps=[(stem_position(b[0])-stem_position(a[0]))/sp for a,b in zip(run,run[1:])]
    if min(gaps)<.5 or max(gaps)>4.5 or max(gaps)>3.2*median(gaps):return
    if sum(any(e.beams for e in row) for row in run)<.8*len(run):return
    tips=[]
    for a,b in zip(run,run[1:]):
        la=[h.line.tip for e in a if e.beams for h in e.heads if h.line and h.line.beam>=0]
        lb=[h.line.tip for e in b if e.beams for h in e.heads if h.line and h.line.beam>=0]
        if la and lb:tips.append(abs(median(la)-median(lb))/sp)
    if len(tips)<len(run)*.6 or median(tips)>2 or max(tips)>3:return
    # Reject a picture with no timing conflict: do not re-interpret established music.
    if all(max(e.on for e in a)<min(e.on for e in b) for a,b in zip(run,run[1:])):return
    total=len(run)*Q//4
    path=[(e,k*Q//4,Q//4,'none') for k,row in enumerate(run) for e in row]
    if tail:
        if not all(written(e)==Q and e.values[Q]>=.8 and not e.beams for row in tail for e in row):return
        l,r=sy.bars[j:j+2]
        if not tuplet_ink(page,sy,l,r,sp,tail[1][0].x):return
        path.extend((e,total+k*2*Q//3,2*Q//3,'3/2') for k,row in enumerate(tail) for e in row)
        total+=2*Q
    if total<=length*1.25:return
    return total,path,'alternating octave stems on measured central beam'

def paired(events,length,sp,page,sy,j):
    """Aligned octave columns. Independently measured groups of three/six
    eighths give triplet spans; two-note groups end the run in duplets."""
    cols=columns(events,sp)
    if len(cols)<12 or any(not e.heads or e.shake or written(e)!=Q//2 for c in cols for e in c):return
    if any(sum(len(e.heads) for e in c)!=4 for c in cols):return
    if any(len({e.staff for e in c})<2 for c in cols):return
    # Each column is two observed equal-pitch-class octave dyads (can cross a staff).
    if any(sorted(Counter(h.midi%12 for e in c for h in e.heads).values()) not in ([2,2],[4]) for c in cols):return
    groups=defaultdict(set)
    for k,col in enumerate(cols):
        for e in col:
            if e.group>=0 and e.beams:groups[e.group].add(k)
    group_kind={}
    for g,at in groups.items():
        if len(at) in (2,3,6) and max(at)-min(at)+1==len(at):
            group_kind[g]=len(at)
    modes=[]
    for k,col in enumerate(cols):
        seen={group_kind[e.group] for e in col if e.group in group_kind}
        if not seen or 2 in seen and seen & {3,6}:return
        modes.append(Q//2 if 2 in seen else Q//3)
    # No silently forced compound interpretation; real beam-group sequence
    # and a long overfull passage are required.
    if sum(modes)<=length*1.25:return
    path=[];at=0
    for col,d in zip(cols,modes):
        path.extend((e,at,d,'3/2' if d==Q//3 else 'none') for e in col)
        at+=d
    return at,path,'paired measured octave columns and beam-group rhythm'

def repair(items,lengths,costs,pages,C,unmeasured,signs):
    edits={}
    places=[(page,sy,j) for page in pages for sy in page.systems for j in range(len(sy.bars)-1)]
    for n,((events,sp),(page,sy,j)) in enumerate(zip(items,places)):
        old=round(lengths[n]*Q); prior=collapsed(events,sp)
        if not prior:
            found=alternating(events,old,sp,page,sy,j)
            if not found:continue
        else:
            found=nested(events,old,sp,page,sy,j) or alternating(events,old,sp,page,sy,j) or paired(events,old,sp,page,sy,j)
        saved=capture(events); previous_cost=costs[n]
        if found:
            new,path,reason=found
            set_path(path)
        elif prior and costs[n]>45 and not signs[n][1]:
            # Do not select arbitrary expanded lengths when a time signature
            # is actually printed in this bar. Preserve every note head.
            candidate=unmeasured(events,old,sp,C,costs[n])
            if not candidate:
                restore(saved);continue
            costs[n],new=candidate;reason='severe separated-column collapse; free-length search'
        else:continue
        if (collapsed(events,sp) or any(e.heads and (e.skipped or e.on<0 or e.duration<=0 or e.on+e.duration>new+2) for e in events)
            or any(e.heads and skip!=e.skipped for e,_,_,_,_,skip,*_ in saved)):
            restore(saved); costs[n]=previous_cost;continue
        clock.number(events)
        lengths[n]=new/Q
        edits[n]=dict(kind=reason,why=['separate observed source columns retain independent attacks; no note head added or removed'],old_length=old/Q,new_length=new/Q,prior_collapsed=prior,prior_regular_cost=float(previous_cost))
    return edits

def recover_wide_ottava(items,pages,pngs,gray_of):
    """Confirm a new, long octave line on a page with severe octave-column
    collapse. The original reader missed wide italic digits. Never change
    an unrelated system solely because a weak detector sign exists.
    """
    from dashes import octave_lines
    from layout import Ink
    import cv2
    places=[(pn,p,i,sy,j) for pn,p in enumerate(pages) for i,sy in enumerate(p.systems) for j in range(len(sy.bars)-1)]
    by=defaultdict(list)
    for n,((es,sp),(pn,p,i,sy,j)) in enumerate(zip(items,places)):
        if collapsed(es,sp) and sum(len(e.heads) for e in es)>=48:
            by[pn].append((n,i,j,sy))
    edits={}
    for pn,rows in by.items():
        p=pages[pn];gray=gray_of(pngs[pn])
        if p.zoom!=1:gray=cv2.resize(gray,None,fx=p.zoom,fy=p.zoom,interpolation=cv2.INTER_CUBIC)
        raw=[]; lines=octave_lines(Ink(gray),p.systems,p.dets,p.heads,raw=raw,extended=True,wide_recovery=True)
        old=p.lines
        def existing(o):return any(t[:2]==o[:2] and t[4]==o[4] and min(t[3],o[3])-max(t[2],o[2])>.8*(o[3]-o[2]) for t in old)
        added=[o for o in lines if o[4]==1 and o[5]>=1.3 and not existing(o) and
               any(o[0]==i and min(o[3],sy.bars[j+1])-max(o[2],sy.bars[j])>.75*(sy.bars[j+1]-sy.bars[j]) for _,i,j,sy in rows)]
        if not added:continue
        p.lines=lines
        for n,i,j,sy in rows:
            if any(o[0]==i for o in added):
                edits[n]=dict(kind='wide printed ottava recovered',why=['detached dotted line with two-counter italic 8 spans the measured octave columns'])
    return edits
