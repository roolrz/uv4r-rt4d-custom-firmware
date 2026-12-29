"""Generate the controller version reported by the serial console."""
import os
from pathlib import Path
import re
import subprocess
import sys


def build_version():
    version = os.getenv('FW_VERSION')
    if not version:
        try:
            version = subprocess.check_output(
                ['git', 'describe', '--tags', '--always', '--dirty'],
                text=True, stderr=subprocess.DEVNULL).strip()
        except (OSError, subprocess.CalledProcessError):
            version = 'dev'
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._+-]{0,62}', version):
        raise SystemExit('Invalid FW_VERSION')
    return version


if __name__ == '__main__':
    path = Path(sys.argv[1])
    text = f'#define FW_VERSION "{build_version()}"\n'
    if not path.exists() or path.read_text() != text:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
