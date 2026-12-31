"""Run the actual page against an in-memory Web Serial device in headless Chrome."""
import base64
import os
from contextlib import nullcontext
import threading
from unittest.mock import patch
from test_local import MockLink, local
from test_hf import FakeHF
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
chrome = os.getenv("CHROME") or shutil.which("chromium") or shutil.which("google-chrome") or (
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
def run(url, work):
    cmd = [chrome, "--headless", "--disable-gpu", "--disable-background-networking",
           "--no-first-run", "--user-data-dir=" + str(work / "profile"),
           "--virtual-time-budget=600000" if os.getenv("HF_STOCK") else "--virtual-time-budget=90000", "--dump-dom"]
    if os.getenv("CI"):
        cmd.append("--no-sandbox")
    cmd.append(url)
    timeout = int(os.getenv("WEB_CPS_TIMEOUT", "90"))
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, check=True)
    log = result.stdout.split("<body>")[-1].split("</body>")[0]
    if "PASS Web CPS" not in log:
        raise SystemExit(log[-800:])
    message, _, profile = log.strip().partition("\nPROFILE ")
    print(message)
    if url.startswith("file:"):
        src = root.parent / 'firmware' / 'src'
        exe = work / 'dmr-profile'
        subprocess.run([os.getenv('CC', 'cc'), '-std=c11', '-Iboard', '-Iservice', '-Iradio', '-Istorage',
                        root / 'tests/dmr_profile.c', 'radio/dmr.c', 'radio/digital_voice.c', 'radio/hf6853.c',
                        'storage/codeplug.c', 'storage/packet_store.c', 'radio/aprs.c', 'radio/fm.c', 'radio/tone.c', '-o', exe],
                       cwd=src, check=True)
        subprocess.run([exe], input=base64.b64decode(profile, validate=True), check=True)


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name in ("i18n.js", "codeplug.js", "directory.js", "serial.js", "maintenance.js", "hf-delta.js", "hf.js", "hf-wizard.js", "editing.js", "bulk.js", "workspace.js", "app.js", "style.css", "tests/hf_browser.js", "tests/browser.js"):
        shutil.copy(local.HF_PATCH if name == 'hf-delta.js' else root / name, work)
    # Optional offline acceptance fixtures. Never serve these over HTTP.
    data = {}
    for key in ("HF_STOCK", "HF_STREAM", "HF_STREAM2", "HF_STREAM_SYNC", "HF_STREAM_YSF", "HF_STREAM_DN", "HF_STREAM_DRIVE", "HF_STREAM_REDUCED",
                "HF_STREAM_DIGITAL", "HF_STREAM_CONVENTIONAL", "HF_STREAM_DSTAR", "HF_STREAM_M17", "HF_STREAM_MULTI"):
        if os.getenv(key):
            data[key] = base64.b64encode(Path(os.environ[key]).read_bytes()).decode()
    (work / "fixtures.js").write_text('const hfFixtures = ' + repr(data) + ';')
    tests = ''.join(f'<script src="{f}.js"></script>' for f in ("fixtures", "hf_browser", "browser"))
    html = (root / "index.html").read_text().replace("</html>", tests+'</html>')
    page = work / "index.html"
    page.write_text(html)
    run(page.as_uri(), work)

    # Exercise the full browser -> loopback HTTP -> mock serial path.
    ports = ['/dev/cu.test-A', '/dev/cu.test-B']
    script = (root / 'tests/local_browser.js').read_bytes()
    respond = local.Handler.respond

    def inject(handler, code, body, mime='text/plain'):
        if handler.path.endswith('/app.js'):
            body += b'\n' + script
        respond(handler, code, body, mime)

    link = MockLink()
    hf_device = FakeHF()
    link.version = 3
    with local.create(None, True) as server, patch.object(local.Handler, 'respond', inject), \
            patch.object(local, 'serial_ports', return_value=ports), \
            patch.object(local, 'open_serial', side_effect=[nullcontext(link), nullcontext(hf_device)]) as opened:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            run('http://' + server.host + server.prefix, work)
            assert opened.call_count == 2 and all(c.args == (ports[1],) for c in opened.call_args_list)
            assert hf_device.commands == [b'\x15\r', b'version\r']
            assert link.closed == 1 and not link.writes
        finally:
            server.shutdown()
            thread.join()
