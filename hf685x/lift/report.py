"""Join static candidate functions, manual port ranges and observed PCM PCs."""
import csv
from bisect import bisect_right
from pathlib import Path
import sys


def rows(path):
    with path.open() as f:
        yield from csv.DictReader(f,delimiter="\t")


def data_uses(root, functions):
    """Resolve literal and initial RAM addresses without guessing indirect calls."""
    objects=list(rows(root/"lift/objects.tsv"))
    obj_starts=[int(row["start"],16) for row in objects]
    starts=[int(row["start"],16) for row in functions]
    app=(root/"app.bin").read_bytes()
    text_sites=set()
    count=0
    with (root/"data-uses.tsv").open("w") as out:
        print("function","site","pool","pointer","object","offset","type","text",
              sep="\t",file=out)
        for ref in rows(root/"literals.tsv"):
            pc=int(ref["site"],16)
            index=bisect_right(starts,pc)-1
            if index<0 or pc>=int(functions[index]["end_exclusive"],16):
                raise ValueError(f"missing function at {pc:#x}")
            addr=int(ref["initial_image_address"] or ref["value"],16)
            j=bisect_right(obj_starts,addr)-1
            if j<0 or addr>=int(objects[j]["end_exclusive"],16):
                continue
            obj=objects[j]
            string=""
            if obj["type"]=="char":
                text_sites.add(pc)
                data=app[addr-0x10000:int(obj["end_exclusive"],16)-0x10000]
                string=repr(data[:-1].decode("ascii"))
            print(functions[index]["symbol"],ref["site"],ref["pool"],ref["value"],
                  obj["name"],addr-obj_starts[j],obj["type"],string,sep="\t",file=out)
            count+=1
    print(f"{count} candidate data references, {len(text_sites)} to text")


def report(root):
    spans=list(rows(root/"coverage.tsv"))
    starts=[int(row["start"],16) for row in spans]
    hits={}
    for line in (root/"pcm-hits.tsv").read_text().splitlines():
        addr,count=line.split()
        hits[int(addr,16)]=int(count)
    seen=set()
    functions=list(rows(root/"lift/functions.tsv"))
    data_uses(root,functions)
    active=0
    with (root/"port-status.tsv").open("w") as out:
        print("start","end_exclusive","symbol","generated_unit","evidence",
              "entry_kind","source","sites","pcm_sites","pcm_steps","direct_targets",
              sep="\t",file=out)
        for row in functions:
            lo,hi=(int(row[key],16) for key in ("start","end_exclusive"))
            span=spans[bisect_right(starts,lo)-1]
            if not int(span["start"],16)<=lo<int(span["end_exclusive"],16):
                raise ValueError(f"missing range at {lo:#x}")
            executed=[pc for pc in range(lo,hi,4) if pc in hits]
            if seen.intersection(executed) or len(executed)>int(row["instructions"]):
                raise ValueError(f"inconsistent trace at {lo:#x}")
            seen.update(executed)
            active+=bool(executed)
            print(hex(lo),hex(hi),row["symbol"],row["unit"],row["evidence"],
                  span["kind"],span["source_or_region"],row["instructions"],
                  len(executed),sum(hits[pc] for pc in executed),row["direct_targets"],
                  sep="\t",file=out)
    if not hits or seen!=hits.keys():
        raise ValueError("empty or unmapped execution trace")
    print(f"PCM and profile probes visited {len(seen)} PCs in {active}/{len(functions)} candidate ranges")


if __name__=="__main__":
    report(Path(sys.argv[1]))
