"""Recover constant objects and data spans. Unknown boundaries stay explicit."""
import json
import re
from struct import unpack_from
from tools.recover import BASE, END, DATA, literal_words

# Only layouts supported by consumer code have specific types. Read/write
# callback values remain guest addresses, never native function pointers.
OBJECTS = {
    0xc0000: (256*8, "fft_twiddles", "FftRotation"),
    0xc17a4: (226, "fft_permutation_128", "int16_t"),
    0xc1888: (50, "fft_permutation_32", "int16_t"),
    DATA + 0x411500 - 0x400020: (4, "dsp_initial_bytes", "uint8_t"),
    DATA + 0x411504 - 0x400020: (28, "fft_scale_initial", "U"),
    DATA + 0x411520 - 0x400020: (55*4, "dsp_address_table", "U"),
    0xc1034: (256, "byte_weight", "uint8_t"),
    0xc148c: (7, "voice_payload_bits", "uint8_t"),
    0xd1714: (24, "voice_parity_masks", "int16_t"),
    0xd172c: (12, "voice_puncture_positions", "int16_t"),
    0xd287c: (130, "fir65", "int16_t"),
    0x159de0: (100, "fixed_partitions", "PartitionDescriptor"),
    0x15ab18: (104, "storage_devices", "StorageDevice"),
    DATA + 0x401044 - 0x400020: (34, "fir17_initial", "int16_t"),
}
TYPES = """
typedef struct { int16_t re, im, neg_re, neg_im; } FftRotation;
_Static_assert(sizeof(FftRotation)==8, "FFT rotation layout");
typedef struct { U field0, name, offset, size, flags; } PartitionDescriptor;
typedef struct { char name[24]; U base, size, granularity, init, read, op2, op3; } StorageDevice;
_Static_assert(sizeof(PartitionDescriptor) == 20, "partition layout");
_Static_assert(sizeof(StorageDevice) == 52, "storage layout");
"""


def emit_object(out, name, kind, data):
    if kind == "char":
        literal=json.dumps(data[:-1].decode("ascii")).replace("?",r"\?")
        print(f"static const char {name}[] = {literal};",file=out)
        return
    if kind == "FftRotation":
        rows = ['{' + ', '.join(map(str, unpack_from("<4h", data, i))) + '}'
                for i in range(0,len(data),8)]
    elif kind == "StorageDevice":
        rows = []
        for i in range(0, len(data), 52):
            label, *values = unpack_from("<24s7I", data, i)
            label = label.rstrip(b"\0").decode("ascii")
            assert label.replace("_", "").isalnum()
            rows.append('{"' + label + '", ' + ', '.join(map(hex, values)) + '}')
    elif kind == "PartitionDescriptor":
        rows = ['{' + ', '.join(map(hex, unpack_from("<5I", data, i))) + '}'
                for i in range(0, len(data), 20)]
    else:
        if kind == "int16_t":
            items = list(map(str, unpack_from(f"<{len(data)//2}h", data)))
        elif kind == "U":
            items = [f"0x{x:08x}u" for x in unpack_from(f"<{len(data)//4}I", data)]
        else:
            items = [f"0x{x:02x}" for x in data]
        rows = [", ".join(items[i:i+8]) for i in range(0,len(items),8)]
    print(f"static const {kind} {name}[] = {{", file=out)
    for row in rows:
        print("    " + row + ",", file=out)
    print("};", file=out)


def emit_constants(app, code, folder):
    end = BASE + len(app)
    cuts = {END, DATA, end}
    for start, (size, _, _) in OBJECTS.items():
        cuts.update((start, start+size))
    # Treat literal targets as navigation boundaries only. An address may
    # reference a member inside a larger array.
    for pc in literal_words(app, code):
        if BASE <= pc <= end-4:
            target = unpack_from("<I", app, pc-BASE)[0]
            if 0x400020 <= target < 0x411bf0:
                target += DATA - 0x400020
            if END <= target < end and not any(a < target < a+s for a,(s,_,_) in OBJECTS.items()):
                cuts.add(target)
    # Only split text if a literal points to it. Retain overlapping
    # substring references as offsets within the enclosing string.
    strings={}
    for target in sorted(cuts):
        if target>=end or any(a<=target<a+n for a,(n,_,_) in OBJECTS.items()):
            continue
        match=re.match(rb"[ -~\r\n\t]{5,512}\0",app[target-BASE:target-BASE+513])
        if not match or not re.search(rb"[A-Za-z]{3}",match[0]):
            continue
        limit=target+len(match[0])
        if any(target<a<limit for a in OBJECTS) or target<DATA<limit:
            continue
        if any(a<=target<a+n for a,(n,_,_) in strings.items()):
            continue
        strings[target]=(limit-target,f"text_{target:x}","char")
        cuts.difference_update([a for a in cuts if target<a<limit])
        cuts.add(limit)
    spans = []
    for i in range(BASE, END, 4):
        if i in code:
            continue
        if not spans or spans[-1][1] != i:
            spans.append([i, i+4])
        else:
            spans[-1][1] += 4
    cuts = sorted(cuts)
    spans.extend(zip(cuts, cuts[1:]))
    assert len(code)*4 + sum(b-a for a,b in spans) == len(app)
    with (folder / "constants.c").open("w") as out, (folder / "objects.tsv").open("w") as index:
        print('#include "machine.h"', TYPES, sep="\n", file=out)
        print("start\tend_exclusive\tname\ttype\tram_destination", file=index)
        rows = []
        for a,b in spans:
            default = "U" if (a|b)%4 == 0 else "uint8_t"
            size,name,kind = OBJECTS.get(a,strings.get(a,(b-a,f"data_{a:x}",default)))
            assert size == b-a
            ram = hex(a-DATA+0x400020) if a >= DATA else ""
            print(hex(a), hex(b), name, kind, ram, sep="\t", file=index)
            emit_object(out,name,kind,app[a-BASE:b-BASE])
            rows.append(f"    {{0x{a:x}u, sizeof {name}, {name}}},")
        print("static const struct { U addr, size; const void *src; } objects[] = {", file=out)
        print(*rows, sep="\n", file=out)
        print("""};
void load_constants(Cpu *s) {
    for (size_t i=0; i<sizeof objects / sizeof objects[0]; ++i) {
        const uint8_t *src = objects[i].src;
        for (U j=0; j<objects[i].size; ++j)
            write_mem(s, objects[i].addr+j, src[j], 1);
    }
}""", file=out)
