"""Source-adjudicated reference overlays. Evaluation only; never imported by decoder.

Manifest contains exact immutable input hashes, source evidence and guarded note
operations. Materialization creates a NEW directory, never edits the corpus.
"""
import argparse
import hashlib
import json
import os
import shutil
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

SCHEMA = "vision-reference-overlay/v1"
FIELDS = {"pitch/step", "pitch/alter", "pitch/octave", "duration", "type", "accidental", "voice", "staff", "dots"}

def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for buf in iter(lambda: f.read(1048576), b""):
            h.update(buf)
    return h.hexdigest()

def note_hash(node):
    return hashlib.sha256(ET.tostring(node, encoding="utf-8")).hexdigest()

def checked_path(root, path, expected):
    if not isinstance(path, str) or not path or Path(path).is_absolute():
        raise ValueError("Path must be corpus-relative")
    p = (root / path).resolve()
    if not p.is_relative_to(root) or not p.is_file():
        raise ValueError("Missing or escaped corpus path")
    if sha(p) != expected:
        raise ValueError("Immutable corpus hash mismatch: " + path)
    return p

def get_note(tree, locator):
    pi, mi, ci = (locator[k] for k in ("part", "measure", "child"))
    if any(type(x) is not int or x < 0 for x in (pi, mi, ci)):
        raise ValueError("Invalid note index")
    try:
        node = tree.getroot().findall("part")[pi].findall("measure")[mi][ci]
    except IndexError as e:
        raise ValueError("Missing note") from e
    if node.tag != "note" or note_hash(node) != locator["note_sha256"]:
        raise ValueError("Stale or ambiguous note fingerprint")
    return node

def change_note(node, fields):
    if not fields or not set(fields) <= FIELDS:
        raise ValueError("Unsupported reference field")
    for field, values in fields.items():
        if set(values) != {"old", "new"}:
            raise ValueError("Missing field guard")
        old = len(node.findall("dot")) if field == "dots" else node.findtext(field)
        if old != values["old"] or old == values["new"]:
            raise ValueError("Field mismatch or no-op")
        new = values["new"]
        if field == "dots":
            if type(new) is not int or not 0 <= new <= 3:
                raise ValueError("Invalid dot count")
            for dot in node.findall("dot"):
                node.remove(dot)
            index = next((i+1 for i, q in enumerate(node) if q.tag == "type"), len(node))
            for k in range(new):
                node.insert(index+k, ET.Element("dot"))
        else:
            parent, tag = (node.find("pitch"), field.split("/")[-1]) if field.startswith("pitch/") else (node, field)
            if parent is None:
                raise ValueError("Cannot assign pitch to a rest by field edit")
            if field == "duration" and (not isinstance(new, str) or not new.isdigit() or int(new) <= 0):
                raise ValueError("Invalid duration")
            if field == "pitch/alter" and new not in ("-2", "-1", "0", "1", "2", None):
                raise ValueError("Invalid alteration")
            if field == "pitch/step" and new not in list("ABCDEFG"):
                raise ValueError("Invalid pitch step")
            if field == "pitch/octave" and (not isinstance(new, str) or not new.isdigit() or int(new)>9):
                raise ValueError("Invalid octave")
            target = parent.find(tag)
            if new is None:
                if target is None:
                    raise ValueError("Missing field")
                parent.remove(target)
            else:
                if target is None:
                    target = ET.Element(tag)
                    if field == "pitch/alter":
                        parent.insert(1, target)
                    elif field == "accidental":
                        index = next((i+1 for i, q in enumerate(parent) if q.tag == "type"), len(parent))
                        parent.insert(index, target)
                    else:
                        raise ValueError("Unsupported missing field")
                target.text = new

def pitch(node):
    p = node.find("pitch")
    if p is None:
        raise ValueError("Tie requires pitched notes")
    return p.findtext("step"), int(p.findtext("alter") or 0), p.findtext("octave")

def tie(node, direction):
    if any(x.get("type") == direction for x in node.findall("tie")+node.findall("notations/tied")):
        raise ValueError("Existing tie endpoint")
    ti = ET.Element("tie", type=direction)
    node.insert(next((i+1 for i, x in enumerate(node) if x.tag=="duration"), len(node)), ti)
    notations = node.find("notations")
    if notations is None:
        notations = ET.SubElement(node, "notations")
    notations.insert(0, ET.Element("tied", type=direction))

def measure_cursor(tree):
    """Exact timing of unchanged XML elements and full measure voice lengths, per part."""
    from fractions import Fraction
    rows = {}
    for pi, part in enumerate(tree.getroot().findall("part")):
        div = 1
        for mi, m in enumerate(part.findall("measure")):
            t = on = Fraction(0)
            mx = t
            for ci, c in enumerate(m):
                if c.tag=="attributes":
                    div=int(c.findtext("divisions") or div)
                elif c.tag=="backup":
                    t-=Fraction(c.findtext("duration"))/div
                elif c.tag=="forward":
                    t+=Fraction(c.findtext("duration"))/div
                elif c.tag=="note":
                    d=Fraction(c.findtext("duration") or 0)/div
                    if c.find("chord") is None and c.find("grace") is None:
                        on=t; t+=d
                    rows[(pi,mi,ci)]=(on, d)
                mx=max(mx,t)
            rows[(pi,mi,-1)]=(mx,t)
    return rows

def transform(path, entries):
    tree = ET.parse(path)
    prior = measure_cursor(tree)
    work, seen = [], set()
    for entry in entries:
        if entry.get("status") != "source_verified" or not entry.get("evidence") or not entry.get("source_region"):
            raise ValueError("Correction requires source adjudication and region")
        ops = entry.get("operations") or []
        if not ops: raise ValueError("Empty correction")
        for op in ops:
            kind=op["kind"]
            locators=[op["note"]] if kind=="fields" else [op["start"],op["stop"]] if kind=="tie" else []
            if not locators: raise ValueError("Unsupported operation")
            nodes=[]
            keys=[]
            for loc in locators:
                key=tuple(loc[x] for x in ("part","measure","child"))
                if key in seen: raise ValueError("Overlapping event edits")
                seen.add(key); keys.append(key); nodes.append(get_note(tree,loc))
            if kind=="tie":
                a,b=keys
                if a[0]!=b[0] or a>=b or pitch(nodes[0])!=pitch(nodes[1]) or nodes[0].findtext("voice") != nodes[1].findtext("voice") or b[1]-a[1]>1:
                    raise ValueError("Invalid tie endpoints")
                t,d=prior[a]; u,_=prior[b]
                if (t+d!=u if a[1]==b[1] else t+d!=prior[(a[0],a[1],-1)][0] or u!=0):
                    raise ValueError("Noncontiguous tie")
            work.append((op, nodes))
    for op,nodes in work:
        if op["kind"]=="fields": change_note(nodes[0],op["fields"])
        else: tie(nodes[0],"start"); tie(nodes[1],"stop")
    after=measure_cursor(tree)
    if prior.keys()!=after.keys() or any(after[k]!=v for k,v in prior.items() if k not in seen):
        raise ValueError("Correction shifted an unlisted event or changed whole-bar timing")
    return tree

def materialize(root, manifest, destination):
    root, destination=Path(root).resolve(),Path(destination).resolve()
    if destination.exists() or destination.is_relative_to(root):
        raise ValueError("Use a new destination outside the immutable corpus")
    if manifest.get("schema")!=SCHEMA or not manifest.get("version"):
        raise ValueError("Unsupported manifest")
    grouped={}
    for entry in manifest["corrections"]:
        ref=checked_path(root,entry["reference"],entry["reference_sha256"])
        if ref.suffix not in (".xml",".musicxml"): raise ValueError("Non-XML corrections unsupported")
        checked_path(root,entry["source"],entry["source_sha256"])
        for context in entry.get("context_sources",[]):
            checked_path(root,context["path"],context["sha256"])
        grouped.setdefault(ref,[]).append(entry)
    destination.parent.mkdir(parents=True,exist_ok=True)
    stage=Path(tempfile.mkdtemp(prefix="adjudication-",dir=destination.parent))
    mapping={}
    try:
        for ref,entries in sorted(grouped.items()):
            out=stage/ref.relative_to(root)
            out.parent.mkdir(parents=True,exist_ok=True)
            transform(ref,entries).write(out,encoding="utf-8",xml_declaration=True)
            mapping[str(ref)]=str(destination/ref.relative_to(root))
        (stage/"manifest.json").write_text(json.dumps(manifest,indent=2),encoding="utf-8")
        (stage/"reference-map.json").write_text(json.dumps(mapping,indent=2),encoding="utf-8")
        os.replace(stage,destination)
    finally:
        if stage.exists(): shutil.rmtree(stage)
    return mapping

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("corpus",type=Path); p.add_argument("manifest",type=Path); p.add_argument("destination",type=Path)
    args=p.parse_args()
    print(len(materialize(args.corpus,json.loads(args.manifest.read_text(encoding="utf-8-sig")),args.destination)),"derived reference files")
