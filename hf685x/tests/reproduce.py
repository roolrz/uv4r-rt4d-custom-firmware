"""Run a fresh import followed by two builds with the original input absent."""
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


def make(folder, *targets, image="no-vendor-input.bin"):
    subprocess.run(["make", "-s", f"BUILD={folder}", f"IMAGE={image}", *targets], check=True)


if __name__ == "__main__":
    image = Path(sys.argv[1]).resolve()
    with TemporaryDirectory() as tmp:
        first = Path(tmp) / "first"
        second = Path(tmp) / "second"
        make(first, "import", image=image)
        shutil.copytree(first / "local", second / "local")
        make(first, "all", str(first/"lift/sources.txt"),str(first/"commands.inc"),str(first/"events.inc"),str(first/"services.inc"))
        make(second, "research", "standalone")
        for table in ("commands","events","services"):
            for suffix in ("inc","tsv"):
                name=f"{table}.{suffix}"
                if (first/name).read_bytes()!=(second/name).read_bytes():
                    raise SystemExit(f"generated table differs: {name}")
        manifest=(first/"lift/sources.txt").read_text().splitlines()
        for name in manifest+["sources.txt","units.tsv","objects.tsv","functions.tsv","stops.tsv"]:
            if (first/"lift"/name).read_bytes()!=(second/"lift"/name).read_bytes():
                raise SystemExit(f"generated source or index differs: {name}")
        print(f"{len(manifest)} generated C files and all five indexes agree")
        original = image.read_bytes()
        for tree in [first, second]:
            if (tree / "FM100B-reproduced.bin").read_bytes() != original:
                raise SystemExit("reconstructed update differs")
        if (first / "app.bin").read_bytes() != (second / "app.bin").read_bytes():
            raise SystemExit("applications differ across builds")
        print("Both fresh builds match the vendor update byte for byte")
