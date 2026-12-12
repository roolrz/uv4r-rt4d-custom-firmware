"""Split the local assembly at verified function boundaries for the QEMU port."""
from pathlib import Path
import re
import sys

# Intervals include each routine's literal pool. The two DSP kernels are
# private to rx_filter. No other code or initialized data may move.
SLOTS = [
    ("fir17", "L_10870", 0x105e8, 0x10870),
    ("L_10a88", "L_11384", 0x10a88, 0x11384),
    ("L_11a9c", "L_11cb8", 0x11a9c, 0x11cb8),
    ("L_15840", "L_15940", 0x15840, 0x15940),
    ("L_15940", "L_15d38", 0x15940, 0x15d38),
    ("L_15f3c", "L_15fe8", 0x15f3c, 0x15fe8),
    ("L_16730", "L_167d0", 0x16730, 0x167d0),
    ("L_16cd4", "L_16d4c", 0x16cd4, 0x16d4c),
    ("L_16f54", "L_17064", 0x16f54, 0x17064),
    ("L_1d41c", "L_1d5bc", 0x1d41c, 0x1d5bc),
    ("L_23f90", "L_24420", 0x23f90, 0x24420),
    ("L_255e4", "L_25650", 0x255e4, 0x25650),
    ("L_260f4", "L_26b44", 0x260f4, 0x26b44),
    ("L_26b44", "L_26b90", 0x26b44, 0x26b90),
    ("L_26c10", "L_26c18", 0x26c10, 0x26c18),
    ("L_26c18", "L_26e14", 0x26c18, 0x26e14),
    ("L_26e14", "L_26f88", 0x26e14, 0x26f88),
    ("L_26f88", "L_27068", 0x26f88, 0x27068),
    ("L_27068", "L_27334", 0x27068, 0x27334),
    ("L_27334", "L_27388", 0x27334, 0x27388),
    ("L_27388", "L_273dc", 0x27388, 0x273dc),
    ("L_276e8", "L_277d4", 0x276e8, 0x277d4),
    ("L_27b20", "L_27b98", 0x27b20, 0x27b98),
    ("L_29614", "L_29734", 0x29614, 0x29734),
    ("L_29b40", "L_29d3c", 0x29b40, 0x29d3c),
    ("L_2d39c", "L_2d3fc", 0x2d39c, 0x2d3fc),
    ("L_3071c", "L_307d4", 0x3071c, 0x307d4),
    ("uart_checksum", "L_33804", 0x33750, 0x33804),
    ("L_3e55c", "L_3e5c0", 0x3e55c, 0x3e5c0),
    ("L_3e71c", "L_3e840", 0x3e71c, 0x3e840),
    ("L_3e840", "frame_rx_task", 0x3e840, 0x3e904),
    ("frame_rx_task", "L_3ea08", 0x3e904, 0x3ea08),
    ("L_3ec44", "L_3ed04", 0x3ec44, 0x3ed04),
    ("L_3ef78", "L_3effc", 0x3ef78, 0x3effc),
    ("L_3f098", "L_3f0e0", 0x3f098, 0x3f0e0),
    ("L_3f1c8", "L_3f2ec", 0x3f1c8, 0x3f2ec),
    ("L_3f5c0", "uart_receive", 0x3f5c0, 0x3f648),
    ("uart_receive", "L_3f698", 0x3f648, 0x3f698),
    ("L_3f698", "L_3f7e4", 0x3f698, 0x3f7e4),
    ("L_40364", "L_403d8", 0x40364, 0x403d8),
    ("L_4cab8", "L_4cb00", 0x4cab8, 0x4cb00),
    ("L_4cb00", "L_4cb44", 0x4cb00, 0x4cb44),
    ("L_4cb44", "L_4cbf8", 0x4cb44, 0x4cbf8),
    ("L_4cbf8", "L_4d0d0", 0x4cbf8, 0x4d0d0),
    ("L_4d0d0", "L_4d320", 0x4d0d0, 0x4d320),
    ("rx_filter", "L_50950", 0x5079c, 0x50950),
    ("detect_sync", "L_52eec", 0x52ac8, 0x52eec),
    ("L_7e9c4", "L_7eb88", 0x7e9c4, 0x7eb88),
    ("L_7eb88", "L_7f0a0", 0x7eb88, 0x7f0a0),
    ("L_9c2ec", "L_9c32c", 0x9c2ec, 0x9c32c),
    ("L_9c32c", "L_9c3b4", 0x9c32c, 0x9c3b4),
    ("L_9c3b4", "L_9c400", 0x9c3b4, 0x9c400),
    ("L_9c41c", "L_9c514", 0x9c41c, 0x9c514),
    ("L_9c514", "L_9c57c", 0x9c514, 0x9c57c),
    ("L_9c614", "L_9c74c", 0x9c614, 0x9c74c),
    ("L_9c870", "L_9c980", 0x9c870, 0x9c980),
    ("L_9caa8", "L_9cc1c", 0x9caa8, 0x9cc1c),
    ("L_9cc1c", "L_9ce90", 0x9cc1c, 0x9ce90),
    ("L_9d314", "L_9d3d0", 0x9d314, 0x9d3d0),
    ("L_9d794", "L_9d83c", 0x9d794, 0x9d83c),
    ("L_9dbf8", "L_9dc30", 0x9dbf8, 0x9dc30),
    ("L_9dc68", "L_9dc88", 0x9dc68, 0x9dc88),
    ("L_a848c", "L_a86a0", 0xa848c, 0xa86a0),
    ("L_aa1c4", "L_aa524", 0xaa1c4, 0xaa524),
]


def split(folder):
    def inline(match):
        path = folder / match[1]
        return path.read_text() if path.exists() else match[0]

    source = re.sub(r'^\.include "([a-z_]+\.S)"$', inline,
                    (folder / "image.S").read_text(), flags=re.M)
    # Earlier imports wrote the next leaf as raw words.
    if "\nL_16d4c:\n" not in source:
        start=source.index("\nL_16cd4:\n")
        end=source.index("\nL_16d94:\n",start)
        words=list(re.finditer(r"^    .+$",source[start:end],re.M))
        if len(words)*4!=0x16d94-0x16cd4:
            raise ValueError("unexpected normalization extent")
        pos=start+words[30].start()
        source=source[:pos]+"L_16d4c:\n"+source[pos:]
    # Old imports omit labels for the leaf at 26c10 and the preceding
    # literal island. The importer emits exactly one word per code line here.
    begin = source.index("\nL_26b44:\n")
    finish = source.index("\nL_26c18:\n",begin)
    block = source[begin:finish]
    words = list(re.finditer(r"^    .+$",block,re.M))
    if len(words)*4 != 0x26c18-0x26b44:
        raise ValueError("unexpected voice report extent")
    for addr in (0x26c10,0x26b90):
        label = f"L_{addr:x}:\n"
        if label not in block:
            pos = words[(addr-0x26b44)//4].start()
            block = block[:pos] + label + block[pos:]
    source = source[:begin]+block+source[finish:]
    for start, end, _, following in SLOTS:
        first, last = f"\n{start}:\n", f"\n{end}:\n"
        if source.count(first) != 1 or source.count(last) != 1:
            raise ValueError(f"missing or repeated boundaries {start}, {end}")
        a, b = source.index(first), source.index(last)
        if a >= b:
            raise ValueError(f"misordered boundaries {start}, {end}")
        source = source[:a] + f'\n.section .rom_{following:x},"ax",%progbits' + source[b:]
    return source


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(split(Path(sys.argv[1])))
