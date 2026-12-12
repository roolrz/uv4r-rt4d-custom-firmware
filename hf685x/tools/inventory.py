"""Account for every aligned word of the FM100B application, in ARM address order."""
from collections import Counter
from pathlib import Path
from struct import unpack_from
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

from .port import SLOTS
from .recover import BASE, START, END, DATA, NAMES, PARTS, classify, disassemble, literal_words


def kernel_ranges(elf):
    folder = Path("src/kernel")
    definitions = {}
    for source in folder.glob("*.c"):
        for name in re.findall(r"^\w+[ *]+(\w+)\([^;{}]*\)\s*\{", source.read_text(), re.M):
            definitions[name] = str(source)
    symbols = subprocess.check_output(["arm-none-eabi-nm", "-n", elf], text=True)
    linked = set(re.findall(r"^[0-9a-f]+ T (\w+)$", symbols, re.M))
    rows = []
    for line in (folder / "stock.ld").read_text().splitlines():
        name, addr = line.rstrip(";").split(" = ")
        if name not in linked or name not in definitions:
            raise ValueError(f"unmapped kernel implementation {name}")
        rows.append((int(addr, 16), name))
    ends = {"board_start": 0x9ad34, "first_set": 0x9c034, "system_calloc": 0xa0b1c,
            "make_stack": 0x9c0e0, "ms_ticks": 0x9e508, "system_entry": 0x9e5f4,
            "event_wait": 0x9f2a0, "mq_recv": 0x9f9c0, "timer_worker_init": 0xa1ef4}
    for i, (start, name) in enumerate(rows):
        end = ends[name] if name in ends else rows[i+1][0]
        yield start, end, "model-c", definitions[name], name


def inventory(app, elf, unknown=None):
    with TemporaryDirectory() as tmp:
        ops = disassemble(app, Path(tmp))
        code, labels = classify(app, ops)
    spans = [(BASE, START, "manual-asm", "src/reset.S", "startup"),
             (0x10574, 0x105c4, "manual-asm", "src/layout.S", "layout")]
    sources = {
        "fir17": ("receive", "filter_block"),
        "L_10a88": ("codec","pcm_codec"),
        "L_11a9c": ("profile","codec_control"),
        "L_15840": ("fixed","signed_divisions"),
        "L_15f3c": ("fixed","voice_root"),
        "L_15940": ("fixed", "fixed_arithmetic"),
        "L_16730": ("fixed", "quotient16"),
        "L_16cd4": ("fft","normalize_samples"),
        "L_16f54": ("fixed", "copy_fill"),
        "L_1d41c": ("conditioning","codec_condition"),
        "L_23f90": ("fft","fft_transform"),
        "L_255e4": ("voice", "bits_pack"),
        "L_260f4": ("voice","voice_decode"),
        "L_26b44": ("voice","voice_report"),
        "L_26c10": ("voice","voice_enabled"),
        "L_26c18": ("voice", "voice_layout"),
        "L_26e14": ("voice","voice_correct"),
        "L_27068": ("voice","voice_weak_bits"),
        "L_27334": ("voice","voice_distance"),
        "L_26f88": ("voice", "append_parity"),
        "L_27388": ("voice", "voice_whiten"),
        "L_276e8": ("fft","dsp_table_init"),
        "L_27b20": ("startup_data","load_reference"),
        "L_29614": ("message","atc_channel"),
        "L_29b40": ("message","atc_monitor"),
        "L_2d39c": ("message", "post_empty"),
        "L_3071c": ("message", "post_payload"),
        "uart_checksum": ("receive", "frame_checksum"),
        "L_3e55c": ("frame", "frame_ready"),
        "L_3ec44": ("startup_data","find_record"),
        "L_3ef78": ("startup_data","unavailable_frame"),
        "L_3f098": ("startup_data","read_record"),
        "L_3f1c8": ("startup_data","init_3f1c8"),
        "L_3f5c0": ("workers", "message_adapters"),
        "L_9c2ec": ("environment","env_state"),
        "L_9c32c": ("environment","env_update_end"),
        "L_9c3b4": ("environment","env_sector_next"),
        "L_9c41c": ("environment","env_cache"),
        "L_9c514": ("environment","env_match"),
        "L_9c614": ("environment","env_next"),
        "L_9c870": ("environment","env_lookup"),
        "L_9caa8": ("environment","env_entry"),
        "L_9cc1c": ("environment","env_sector"),
        "L_9d314": ("environment","env_visit"),
        "L_9d794": ("environment","read_setting"),
        "L_9dbf8": ("environment","env_crc"),
        "L_9dc68": ("environment","env_read"),
        "L_a848c": ("partitions", "discover_partitions"),
        "L_7eb88": ("services", "start_services"),
        "L_7e9c4": ("workers", "queue_workers"),
        "L_3e71c": ("frame", "frame_push"),
        "L_3e840": ("frame", "frame_take"),
        "frame_rx_task": ("frame", "frame_rx_task"),
        "uart_receive": ("uart", "uart_receive"),
        "L_3f698": ("audio", "audio"),
        "L_40364": ("stream", "standard_ready"),
        "L_4cab8": ("stream", "stream_init"),
        "L_4cb44": ("stream", "serial_close"),
        "L_4cb00": ("stream", "stream_reset"),
        "L_4cbf8": ("stream", "serial_parse"),
        "L_4d0d0": ("serial", "serial_task_and_io"),
        "L_aa1c4": ("ring", "ring_operations"),
        "rx_filter": ("abi", "rx_filter"),
        "detect_sync": ("receive", "detect_sync"),
    }
    for symbol, _, lo, hi in SLOTS:
        source, name = sources[symbol]
        spans.append((lo, hi, "linked-c", f"src/{source}.c", name))
    spans.append((0x33ad8, 0x3446c, "route-model", "src/at/commands.c", "dispatch_standard"))
    vectors = []
    for line in Path("src/vector.ld").read_text().splitlines():
        name, addr = line.rstrip(";").split(" = ")
        vectors.append((int(addr,16), name))
    for (lo,name), (hi,_) in zip(vectors, vectors[1:]+[(0x16cd0,None)]):
        spans.append((lo, min(hi,0x1681c) if lo == 0x167f8 else hi,
                      "vector-c", "src/vector.c", name))
    spans.extend(kernel_ranges(elf))
    special = {}
    for lo, hi, kind, source, name in spans:
        if not BASE <= lo < hi <= END or (lo | hi) & 3:
            raise ValueError(name)
        for addr in range(lo, hi, 4):
            if addr in special:
                raise ValueError(f"overlap at {addr:x}")
            special[addr] = kind, source, name

    pools = literal_words(app, code)
    if unknown is not None:
        # Independent of replacement slots. Retain unresolved words even
        # where a tested implementation replaces the enclosing function.
        by_value = {}
        for addr in sorted(pools):
            if BASE <= addr < END:
                by_value.setdefault(unpack_from("<I",app,addr-BASE)[0],[]).append(addr)
        for addr in range(0x105e8,0x29510,4):
            value = unpack_from("<I",app,addr-BASE)[0]
            if (addr in code or addr in pools or value in code or not value or
                ops[addr]=="nop" or 0x294b4 <= addr < 0x294c4):
                continue
            copies = [hex(a) for a in by_value.get(value,[]) if abs(a-addr)<4096]
            owner = special[addr][2] if addr in special else ""
            unknown.append(f"{addr:#x}\t{value:#x}\t{owner}\t{','.join(copies)}")
    part = "startup"
    previous = None
    for addr in range(BASE, BASE + len(app), 4):
        if addr in PARTS:
            part = PARTS[addr]
        if addr in special:
            row = special[addr]
        else:
            if addr >= DATA:
                kind = "initialized-data"
            elif addr >= END:
                kind = "read-only-data"
            elif addr in code:
                kind = "arm-candidate"
            elif addr in pools:
                kind = "literal-pool"
            elif 0x294b4 <= addr < 0x294c4:
                kind = "clz-table"
            elif 0xb4930 <= addr < 0xb4948:
                kind = "double-constants"
            elif 0xb8d60 <= addr < 0xb8d68:
                kind = "decimal-limit"
            elif unpack_from("<I", app, addr-BASE)[0] in code:
                kind = "possible-code-pointer"
            elif ops[addr] == "nop" or not unpack_from("<I", app, addr-BASE)[0]:
                kind = "possible-padding"
            else:
                kind = "unclassified-word"
            if addr in labels or addr in PARTS or addr - 4 in special:
                name = NAMES.get(addr, "")
            row = kind, part, name
        if row != previous or (addr in labels and addr not in special):
            if previous:
                yield start, addr, *previous
            start, previous = addr, row
    yield start, BASE + len(app), *previous


def main(binary, elf, output):
    app = binary.read_bytes()
    if len(app) != 0x16d7c8 - BASE:
        raise ValueError("unexpected application length")
    cursor = BASE
    counts = Counter()
    lines = ["start\tend_exclusive\tbytes\tkind\tsource_or_region\tname"]
    unknown = ["address\tvalue\tcovered_by\tequal_literals_within_4k"]
    for lo, hi, kind, source, name in inventory(app, elf, unknown):
        if lo != cursor or hi <= lo:
            raise ValueError(f"invalid partition near {lo:x}")
        cursor = hi
        counts[kind] += hi-lo
        lines.append(f"0x{lo:06x}\t0x{hi:06x}\t{hi-lo}\t{kind}\t{source}\t{name}")
    if cursor != BASE + len(app):
        raise ValueError("missing application tail")
    output.with_name("dsp-unknown.tsv").write_text("\n".join(unknown)+"\n")
    output.write_text("\n".join(lines) + "\n")
    print(f"{output}: {len(lines)-1} intervals, {sum(counts.values())} bytes")
    for kind, size in counts.items():
        print(f"{kind:22} {size:8d}")


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
