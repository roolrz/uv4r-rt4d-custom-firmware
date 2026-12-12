"""Compare every supported C module selection with the stock application."""
from bisect import bisect_right
from collections import defaultdict
from itertools import combinations
from pathlib import Path
from tempfile import TemporaryDirectory

from tools.recover import BASE, BRANCH, classify, disassemble, literal_words
from tools.simulate import run
from tests.application import exercise as application
from tests.workers import exercise as workers
from .layout import C_SOURCES, PARTS, SYMBOLS
from .link import link
from .stock import checked


def interfaces(folder, stock, scratch):
    starts = [region.start for region, _ in PARTS]

    def owner(pc):
        return PARTS[bisect_right(starts, pc) - 1][0].module

    ops = disassemble(stock, scratch)
    code, _ = classify(stock, ops)
    sites = defaultdict(set)
    edges = []
    for pc in sorted(code):
        source = owner(pc)
        sites[source].add(pc)
        match = BRANCH.match(ops[pc])
        if not match:
            continue
        dest = int(match[2], 16)
        if not BASE <= dest < BASE + len(stock) or source == owner(dest):
            continue
        if owner(dest) in C_SOURCES and dest not in SYMBOLS:
            raise ValueError(f"direct branch to interior {pc:#x} -> {dest:#x}")
        edges.append((source, hex(pc), match[1], owner(dest), hex(dest), SYMBOLS.get(dest, "")))
    with (folder / "branches.tsv").open("w") as out:
        print("source", "site", "operation", "destination", "target", "symbol", sep="\t", file=out)
        for row in edges:
            print(*row, sep="\t", file=out)
    print(f"{len(edges)} cross-module direct branches")
    return {name: literal_words(stock, pcs) for name, pcs in sites.items()}


def check_literals(pools, choice, stock, raw):
    for name, addresses in pools.items():
        if name in choice:
            continue
        for addr in addresses:
            i = addr - BASE
            if 0 <= i < len(stock) and stock[i:i+4] != raw[i:i+4]:
                raise ValueError(f"{name} external literal changed at {addr:#x}")


def check(folder):
    build = folder.parent
    stock_path = folder / "stock/app.bin"
    stock = checked(stock_path.read_bytes())
    with TemporaryDirectory() as temp:
        scratch = Path(temp)
        pools = interfaces(folder, stock, scratch)

        def exercise(path):
            return (application(folder / "application.elf", path, scratch),
                    workers(build / "workers.elf", path, scratch),
                    run(build / "differential.elf", path))

        baseline = exercise(stock_path)
        for n in range(1, len(C_SOURCES) + 1):
            for choice in combinations(C_SOURCES, n):
                path = link(folder, set(choice)) / "app.bin"
                check_literals(pools, choice, stock, path.read_bytes())
                if exercise(path) != baseline:
                    raise ValueError(f"QEMU trace mismatch for {choice}")
        for trace in baseline:
            print(*trace, sep="\n")
        print(f"{2**len(C_SOURCES)} selections agree with stock QEMU traces")
