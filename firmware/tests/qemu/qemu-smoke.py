"""Run the FreeRTOS Cortex-M4F port without pretending to emulate the radio board."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile


elf, cross = sys.argv[1:]
timeout = int(os.getenv("QEMU_TIMEOUT", "90"))
with tempfile.TemporaryDirectory() as directory:
    binary = Path(directory) / "app.bin"
    image = Path(directory) / "qemu.bin"
    subprocess.run([f"{cross}objcopy", "-O", "binary", elf, str(binary)], check=True)
    app = binary.read_bytes()
    # The substitute board boots at the flash base. Use the application's two
    # reset words there and keep the application's actual VTOR/address intact.
    image.write_bytes(app[:8].ljust(0x2800, b"\xff") + app)
    subprocess.run([
        "qemu-system-arm", "-icount", "shift=0,sleep=off", "-M", "netduinoplus2",
        "-display", "none", "-monitor", "none",
        "-serial", "none", "-semihosting-config", "enable=on,target=native",
        "-kernel", str(image),
    ], timeout=timeout, check=True)
