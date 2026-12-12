"""Import the original package and assemble its private binary slices."""
from collections import defaultdict
from hashlib import sha256
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

from tools.unpack import BASE, KNOWN, parse
from .layout import APP_HASH, LIMIT, PARTS, SYMBOLS, validate_layout


def checked(app):
    validate_layout()
    if len(app) != LIMIT - BASE or sha256(app).hexdigest() != APP_HASH:
        raise ValueError("expected the original FM100B V1.2.0.32 application")
    return app


def filename(region):
    return f"{region.module}_{region.start:06x}.bin"


def read_stock(folder):
    return checked(b"".join((folder / filename(r)).read_bytes() for r, _ in PARTS))


def assemble(folder, app):
    lines = ["module\tstart\tend_exclusive\tsize\tfile\tsha256\tentry"]
    assembly = defaultdict(list)
    for region, end in PARTS:
        start = region.start
        data = app[start - BASE:end - BASE]
        path = folder / filename(region)
        path.write_bytes(data)
        lines.append(f"{region.module}\t{start:#x}\t{end:#x}\t{len(data)}\t"
                     f"{path.name}\t{sha256(data).hexdigest()}\t{region.entry}")
        flags = {"ram_init": "aw", "constants": "a", "tables": "a"}.get(region.module, "ax")
        code = assembly[region.module]
        code.append(f'.section .stock_{start:x},"{flags}",%progbits')
        for addr, name in sorted(SYMBOLS.items()):
            if start <= addr < end:
                code.extend([f".global {name}", f".set {name}, . + {addr - start}"])
        code.append(f'.incbin "{path.name}"')

    for module, source in assembly.items():
        run(["arm-none-eabi-as", "-mcpu=arm926ej-s", "-o", module + ".o", "-"],
            input="\n".join(source) + "\n", text=True, check=True, cwd=folder)
    return "\n".join(lines) + "\n"


def extract(folder, image):
    data = image.read_bytes()
    if sha256(data).hexdigest() != KNOWN:
        raise ValueError("expected original FM100B V1.2.0.32 update")
    app = checked(parse(data)[0])
    folder.mkdir(parents=True, exist_ok=True)
    # Publish the manifest last so a failed assembler cannot mark a build complete.
    with TemporaryDirectory(dir=folder) as temp:
        stage = Path(temp)
        manifest = assemble(stage, app)
        for path in stage.iterdir():
            path.replace(folder / path.name)
        index = stage / "regions.tsv"
        index.write_text(manifest)
        index.replace(folder / index.name)
    print(f"{len(set(r.module for r, _ in PARTS))} stock objects, "
          f"{len(PARTS)} ranges, {len(app)} bytes")
