"""Regrade immutable saved readings with independently adjudicated source references."""
import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from functools import partial
import json
from pathlib import Path
import census
import exact_bars
import reference_overlay as overlay

def evaluate(folder, mapping, workers=4, voice_ties=True):
    run=json.loads((folder/"run.json").read_text())
    setup=(Path(run["reader"]),run["data"],True)
    files=sorted(folder.glob("*.pkl"))
    if not files: raise ValueError("No immutable saved readings")
    before={f.name:overlay.sha(f) for f in files}
    scores,rows={},[]
    with ProcessPoolExecutor(workers,initializer=exact_bars.prepare,initargs=setup) as pool:
        for name,counts,wrong in pool.map(partial(census.examine,version="adjudicated-v1",reference_paths=mapping,voice_ties=voice_ties),files):
            scores[name]=counts
            rows.extend(wrong)
    if any(overlay.sha(f)!=before[f.name] for f in files):
        raise ValueError("Scoring modified saved reader output")
    return dict(yardstick="adjudicated-v1",voice_ties=voice_ties,scores=scores,rows=rows,read_sha256=before)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("readings",type=Path)
    p.add_argument("corpus",type=Path)
    p.add_argument("manifest",type=Path)
    p.add_argument("output",type=Path)
    p.add_argument("--workers",type=int,default=4)
    p.add_argument("--legacy-tie-owner",action="store_true")
    a=p.parse_args()
    a.output.mkdir(parents=True,exist_ok=False)
    manifest=json.loads(a.manifest.read_text(encoding="utf-8-sig"))
    mapping=overlay.materialize(a.corpus,manifest,a.output/"derived-reference")
    result=evaluate(a.readings,mapping,a.workers,not a.legacy_tie_owner)
    result["manifest_sha256"]=overlay.sha(a.manifest)
    result["derived_sha256"]={k:overlay.sha(v) for k,v in mapping.items()}
    (a.output/"census-adjudicated-v1.json").write_text(json.dumps(result,default=lambda v:v.item()),encoding="utf-8")
    total=sum((Counter(c) for c in result["scores"].values()),Counter())
    print(len(result["scores"]),"scores,",total["exact"],"of",total["bars"],"exact;",len(result["rows"]),"residual")
    print(census.figures(total))
if __name__=="__main__": main()
