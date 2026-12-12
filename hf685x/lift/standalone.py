"""Prepare a private host-only C build without ARM inputs or generated objects."""
from pathlib import Path
import shutil
import sys


def prepare(root, dest):
    src=root/"lift"
    names=(src/"sources.txt").read_text().splitlines()
    if not names or any(Path(n).name!=n or not n.endswith(".c") for n in names):
        raise ValueError("invalid generated source manifest")
    dest.mkdir(parents=True,exist_ok=True)
    files={name:src/name for name in names+["sources.txt","functions.tsv","units.tsv",
                                           "objects.tsv","stops.tsv"]}
    for name in ["machine.c","machine.h"]:
        files[name]=Path("lift")/name
    files.update({"Makefile":Path("lift/standalone.mk"),"expected.trace":root/"pcm-stock.trace",
                  "pcm.c":Path("tests/pcm.c"),"boot.c":Path("tests/boot.c"),
                  "storage.c":Path("src/storage.c"),"storage.h":Path("src/storage.h"),
                  "storage-test.c":Path("tests/storage.c")})
    files.update({"startup_data.c":Path("tests/startup_data.c"),
                  "host_commands.c":Path("tests/host_commands.c"),
                  "commands.inc":root/"commands.inc"})
    # The private C-only build uses a flat directory. Reject collisions.
    for group in ("at", "nv", "session", "tasks"):
        for path in sorted((Path("src") / group).glob("*.[ch]")):
            if path.name in files and files[path.name] != path:
                raise ValueError(f"duplicate standalone input: {path.name}")
            files[path.name] = path
    for name in ("receive.c", "receive.h", "timer_ops.h"):
        files[name] = Path("src") / name
    files.update({"events.inc":root/"events.inc","events.tsv":root/"events.tsv",
                  "prompts.inc":root/"prompts.inc","services.inc":root/"services.inc","services.tsv":root/"services.tsv",
                  "call-test.c":Path("tests/call_path.c"),
                  "settings-test.c":Path("tests/settings.c"),
                  "image-test.c":Path("tests/kv_image.c"),
                  "kv40-test.c":Path("tests/kv40.c"),
                  "nv-test.c":Path("tests/nv.c"),
                  "profile-test.c":Path("tests/channel_profile.c"),
                  "codeplug-test.c":Path("tests/codeplug.c"),
                  "msgproc-test.c":Path("tests/msgproc.c"),
                  "app_events-test.c":Path("tests/app_events.c"),
                  "task_timers-test.c":Path("tests/task_timers.c"),
                  "radio_controls-test.c":Path("tests/radio_controls.c"),
                  "audio_controls-test.c":Path("tests/audio_controls.c"),
                  "indicators-test.c":Path("tests/indicators.c"),
                  "ccl-test.c":Path("tests/ccl.c"),
                  "session-test.c":Path("tests/session.c"),
                  "router-test.c":Path("tests/router.c"),
                  "flows.h":Path("tests/flows.h"),
                  "events-test.c":Path("tests/events.c"),
                  "requests-test.c":Path("tests/requests.c")})
    for name,source in files.items():
        target=dest/name
        if not target.exists() or source.read_bytes()!=target.read_bytes():
            shutil.copyfile(source,target)


if __name__=="__main__":
    root=Path(sys.argv[1])
    prepare(root,root/"c-only")
