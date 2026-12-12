"""Run a bounded UART-only simulation with a separately loaded application."""
from pathlib import Path
import selectors
import subprocess
import sys
import time


def run(elf, app, samples=None, timeout=15):
    command = ["qemu-system-arm", "-M", "versatilepb", "-cpu", "arm926", "-nographic",
               "-monitor", "none", "-nic", "none", "-audio", "none", "-kernel", elf,
               "-device", f"loader,file={app},addr=0x10000,force-raw=on"]
    if samples:
        command.extend(["-device", f"loader,file={samples},addr=0x500000,force-raw=on"])
    with subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as process, selectors.DefaultSelector() as poll:
        try:
            poll.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + timeout
            output = bytearray()
            while time.monotonic() < deadline and poll.select(deadline-time.monotonic()):
                block = process.stdout.read1(4096)
                if not block:
                    break
                output.extend(block)
                if output.endswith(b"done\n") or (b"FAIL" in output and output.endswith(b"\n")):
                    break
            if b"FAIL" in output or not output.endswith(b"done\n"):
                raise SystemExit("ARM simulation failed: " + output[:512].decode(errors="replace"))
            return output.decode().splitlines()
        finally:
            process.kill()
            process.wait()


if __name__ == "__main__":
    print(*run(*map(Path, sys.argv[1:])), sep="\n")
