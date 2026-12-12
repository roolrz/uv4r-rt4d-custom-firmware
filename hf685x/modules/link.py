"""Build a fixed-address ELF and check the original bytes outside C regions."""
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

from tools.unpack import BASE
from .layout import C_SOURCES, MODULES, PARTS, SYMBOLS, profile
from .stock import read_stock


def script(selected):
    lines = ["OUTPUT_ARCH(arm)", "ENTRY(vectors)", "SECTIONS {"]
    for region, end in PARTS:
        start = region.start
        label = f".part_{start:x}"
        body = f"KEEP(*(.stock_{start:x}))"
        limit = "=="
        if region.module in selected:
            names = (region.entry, region.extra)
            body = " ".join(f"KEEP(*(.text.{name}))" for name in names if name)
            limit = "<="
        address = f"{start:#x} :"
        if region.module == "ram_init":
            address = f"0x400020 : AT({start:#x})"
        lines.append(f"  {label} {address} {{ {body} }}")
        lines.append(f'  ASSERT(SIZEOF({label}) {limit} {end-start} && SIZEOF({label}) > 0, '
                     f'"{region.module} extent at {start:#x}")')
    lines.extend(["  .bss 0x411bf0 (NOLOAD) : { . += 0x26c48; }",
                  "  /DISCARD/ : { *(.comment) *(.note*) *(.ARM.attributes) }", "}"])
    for addr, name in SYMBOLS.items():
        lines.append(f'ASSERT({name} == {addr:#x}, "{name} moved")')
    return "\n".join(lines) + "\n"


def verify(raw, stock, selected):
    if len(raw) != len(stock):
        raise ValueError("unexpected link extent")
    changed = 0
    for region, end in PARTS:
        part = slice(region.start - BASE, end - BASE)
        if region.module in selected:
            changed += sum(a != b for a, b in zip(raw[part], stock[part]))
        elif raw[part] != stock[part]:
            raise ValueError(f"unexpected changes in {region.module} at {region.start:#x}")
    return changed


def link(folder, selected):
    tag = profile(selected)
    stock = read_stock(folder)
    inputs = [folder / f"{name}.o" for name in sorted(MODULES - selected)]
    inputs.extend(folder.parent / f"{C_SOURCES[name]}.o" for name in sorted(selected))
    out = folder / tag
    out.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=out) as temp:
        stage = Path(temp)
        ld = stage / "layout.ld"
        ld.write_text(script(selected))
        run(["arm-none-eabi-ld", "--gc-sections", "-T", ld, "-Map", stage / "app.map",
             "-o", stage / "app.elf", *inputs], check=True)
        run(["arm-none-eabi-objcopy", "-O", "binary", stage / "app.elf", stage / "app.bin"],
            check=True)
        changed = verify((stage / "app.bin").read_bytes(), stock, selected)
        for path in stage.iterdir():
            path.replace(out / path.name)
    print(f"{tag}: {changed} changed bytes, all outside selected modules identical")
    return out
