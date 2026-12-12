"""Build a local source browser from the exact generated C manifest."""
from collections import defaultdict
from pathlib import Path
import csv
import re
import sys


def rows(path):
    with path.open() as f:
        yield from csv.DictReader(f,delimiter="\t")


def generate(root):
    folder=root/"lift"
    groups=defaultdict(list)
    owner={}
    for row in rows(root/"port-status.tsv"):
        unit=row["generated_unit"]
        group=unit.rsplit("_",1)[0]
        groups[group].append(row)
        owner[row["start"]]=group
    addresses={}
    for unit in rows(folder/"units.tsv"):
        name=unit["file"]
        if name=="constants.c":
            continue
        for number,line in enumerate((folder/name).read_text().splitlines(),1):
            match=re.match(r"static void (guest_\w+)\(",line)
            if match:
                addresses[match[1]]=number
    with (root/"modules.md").open("w") as out:
        print("# FM100B 本地 C 导航\n",file=out)
        print("分区依据为地址和已知入口。部分区间可能跨函数。命名中的 ref 表示引用线索。语音探针只覆盖部分路径。\n",file=out)
        print("| 分区 | 候选范围 | 指令位置 | 语音探针访问位置 | 直接调用涉及的其他分区 |",file=out)
        print("|---|---:|---:|---:|---|",file=out)
        total=0
        for group,entries in groups.items():
            size=sum(int(r["sites"]) for r in entries)
            total+=size
            active=sum(int(r["pcm_sites"]) for r in entries)
            edges={owner[t] for r in entries for t in r["direct_targets"].split(",") if t in owner}
            links=", ".join(f"[{g}](#{g})" for g in sorted(edges-{group}))
            print(f"| [{group}](#{group}) | {len(entries)} | {size} | {active} | {links} |",file=out)
        if total!=161422 or len(addresses)!=sum(map(len,groups.values())):
            raise ValueError("incomplete source index")
        print("\n[静态数据](lift/constants.c) · [对象边界](lift/objects.tsv) · [数据引用](data-uses.tsv)\n",file=out)
        for group,entries in groups.items():
            print(f"## {group}\n",file=out)
            print("| 地址 | 生成函数 | 入口分类 | 手写源码 | 语音探针访问位置 / 指令位置 |",file=out)
            print("|---|---|---|---|---:|",file=out)
            for row in entries:
                symbol=row["symbol"]
                unit=row["generated_unit"]
                origin=row["source"]
                manual=f"[{origin}](../{origin})" if origin.startswith("src/") else ""
                link=f'[`{symbol}`](lift/{unit}#L{addresses[symbol]})'
                print(f'| {row["start"]} | {link} | {row["entry_kind"]} | {manual} | '
                      f'{row["pcm_sites"]} / {row["sites"]} |',file=out)
            print(file=out)
    print(f"Indexed {len(addresses)} generated functions and fragments in {len(groups)} regions")


if __name__=="__main__":
    generate(Path(sys.argv[1]))
