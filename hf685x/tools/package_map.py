"""Join the private FM100B file layout to the offline C and step indexes."""
from bisect import bisect_right
from collections import Counter
from csv import DictReader
from hashlib import sha256
from pathlib import Path
from struct import unpack_from
import sys

from .unpack import BASE, KNOWN, SIZE, parse


def rows(path):
    with path.open() as stream:
        yield from DictReader(stream, delimiter="\t")


def application(root, size):
    # Function extents may span literal pools. Assign instructions individually
    # and require data objects to cover exactly the complementary bytes.
    sites = {int(row["pc"], 16) for row in rows(root / "steps.tsv")}
    spans = []
    for row in rows(root / "lift/functions.tsv"):
        start, end = (int(row[k], 16) for k in ("start", "end_exclusive"))
        count = 0
        for pc in range(start, end, 4):
            if pc in sites:
                sites.remove(pc)
                count += 1
                spans.append((pc, pc+4, "arm", row["symbol"]))
        if count != int(row["instructions"]):
            raise ValueError(f"inconsistent function at {start:#x}")
    if sites:
        raise ValueError(f"unclaimed instruction at {min(sites):#x}")
    for row in rows(root / "lift/objects.tsv"):
        spans.append((int(row["start"], 16), int(row["end_exclusive"], 16),
                      "data", row["name"]))
    cursor = BASE
    for left, right, kind, name in sorted(spans):
        if cursor != left or right <= left:
            raise ValueError(f"application overlap or gap at {cursor:#x}")
        yield left-BASE, right-BASE, kind, name
        cursor = right
    if cursor != BASE+size:
        raise ValueError("incomplete application")


def layout(root, image):
    if sha256(image).hexdigest() != KNOWN:
        raise ValueError("unknown input")
    app, header = parse(image)
    if app != (root / "app.bin").read_bytes():
        raise ValueError("application mismatch")
    packed = unpack_from("<I", header, 88)[0]
    body = (packed+31)//32*32
    spans = list(application(root, len(app)))
    spans.extend([(len(app), packed, "packed-padding", ""),
                  (packed, body, "record-padding", "")])
    tail = SIZE-102
    cursor = 0
    for start, end, kind, name in spans:
        while start < end:
            stop = min(end, (start//32+1)*32)
            length = stop-start
            if kind in ("arm", "data") and image[cursor:cursor+length] != app[start:stop]:
                raise ValueError(f"incorrect file mapping at {cursor:#x}")
            address = hex(BASE+start) if kind in ("arm", "data") else ""
            yield cursor, cursor+length, kind, address, name
            cursor += length
            start = stop
            if start%32 == 0:
                yield cursor, cursor+2, "body-crc16", "", ""
                cursor += 2
    yield cursor, tail, "erased-gap", "", ""
    fields = [(0, "magic"), (4, "encoding"), (8, "timestamp"), (12, "partition"),
              (28, "version"), (52, "serial-field"), (76, "payload-crc32"),
              (80, "fnv1a"), (84, "raw-size"), (88, "packed-size"), (92, "header-crc32")]
    for i in range(96):
        pos = tail+i+i//32*2
        name = fields[bisect_right([k for k, _ in fields], i)-1][1]
        yield pos, pos+1, "rbl", "", name
        if i%32 == 31:
            yield pos+1, pos+3, "rbl-crc16", "", ""


def write(root, image):
    totals = Counter()
    lines = ["file_start\tfile_end_exclusive\tkind\tarm_start\tsymbol_or_field\n"]
    cursor = 0
    for left, right, kind, address, name in layout(root, image):
        if left != cursor or right <= left:
            raise ValueError(f"file overlap or gap at {cursor:#x}")
        totals[kind] += right-left
        lines.append(f"{left:#x}\t{right:#x}\t{kind}\t{address}\t{name}\n")
        cursor = right
    if cursor != SIZE:
        raise ValueError("incomplete file map")
    (root / "package.tsv").write_text("".join(lines))
    print(f"{cursor} file bytes mapped exactly once", dict(totals))


if __name__ == "__main__":
    write(Path(sys.argv[1]), Path(sys.argv[2]).read_bytes())
