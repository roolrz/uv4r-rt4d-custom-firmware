"""Run the actual page against an in-memory Web Serial device in headless Chrome."""
import base64
import os
from contextlib import nullcontext
import threading
from unittest.mock import patch
from test_local import MockLink, local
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
           "--virtual-time-budget=30000", "--dump-dom"]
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
        subprocess.run([os.getenv('CC', 'cc'), '-std=c11', '-Iboard', '-Iradio', '-Istorage',
                        root / 'tests/dmr_profile.c', 'radio/dmr.c', 'radio/hf6853.c',
                        'storage/codeplug.c', 'radio/fm.c', 'radio/tone.c', '-o', exe],
                       cwd=src, check=True)
        subprocess.run([exe], input=base64.b64decode(profile, validate=True), check=True)


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name in ("i18n.js", "codeplug.js", "directory.js", "serial.js", "maintenance.js", "editing.js", "bulk.js", "workspace.js", "app.js", "style.css", "tests/browser.js"):
        shutil.copy(root / name, work)
    html = (root / "index.html").read_text().replace("</html>", '<script src="browser.js"></script></html>')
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
    link.version = 3
    with local.create(None, True) as server, patch.object(local.Handler, 'respond', inject), \
            patch.object(local, 'serial_ports', return_value=ports), \
            patch.object(local, 'open_serial', return_value=nullcontext(link)) as opened:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            run('http://' + server.host + server.prefix, work)
            opened.assert_called_once_with(ports[1])
            assert link.closed == 1 and not link.writes
        finally:
            server.shutdown()
            thread.join()
