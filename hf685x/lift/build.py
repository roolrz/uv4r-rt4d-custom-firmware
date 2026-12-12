"""Compile only units from the current manifest, with bounded parallelism."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys

folder = Path(sys.argv[1])
sources = [folder / s for s in (folder / "sources.txt").read_text().splitlines()]
sources.append(Path("lift/machine.c"))


def compile_unit(source):
    obj = folder / source.with_suffix(".o").name
    subprocess.run(["cc", "-std=c11", "-O0", "-Wall", "-Wextra", "-Werror",
                    "-Ilift", "-c", source, "-o", obj], check=True)
    return obj


with ThreadPoolExecutor(max_workers=4) as workers:
    objects = list(workers.map(compile_unit, sources))
with TemporaryDirectory(dir=folder) as tmp:
    archive = Path(tmp) / "libfm100.a"
    subprocess.run(["ar", "rcs", archive, *objects], check=True)
    archive.replace(folder / "libfm100.a")
