"""Join actual AT observations to the decoded SP trees, with no inferred ACK pairs."""
import csv
from functools import lru_cache
import re
from pathlib import Path
import sys


# These entries have implementations beyond the SP dispatch tree.
SESSION = {
    (2, 0x1286): ("src/tasks/router.c", "sleep_check", 0x70364),
    (1, 0x1000): ("src/session/session.c", "analog_call", 0x6d600),
    (1, 0x1001): ("src/session/session.c", "call", 0x6ca28),
    (1, 0x1002): ("src/session/session.c", "release_call", 0x6a160),
    (1, 0x1004): ("src/session/call_events.c", "link_request", 0x54c64),
    (1, 0x1005): ("src/session/session.c", "submit", 0x6d3b8),
    (1, 0x1006): ("src/session/session.c", "submit", 0x6d3b8),
    (1, 0x1007): ("src/session/session.c", "submit", 0x6d3b8),
    (1, 0x12bd): ("src/session/session.c", "session_primary", 0x7bfd4),
    (1, 0x132a): ("src/session/session.c", "submit", 0x6d3b8),
    (2, 0x1111): ("src/session/session.c", "change", 0x5c0e4),
    (2, 0x1112): ("src/session/session.c", "power_request", 0x60048),
    (2, 0x111b): ("src/session/session.c", "permission_request", 0x601e0),
    (2, 0x111d): ("src/session/session.c", "scan_request", 0x71cfc),
    (2, 0x111f): ("src/session/scan.c", "scan_call_request", 0x71f64),
}


@lru_cache(maxsize=1)
def dispatch_ids():
    root = Path(__file__).resolve().parents[1]
    symbols = {}
    for header in ("src/at/frame_format.h", "src/tasks/service_pc.h"):
        symbols.update(re.findall(r"^#define\s+((?:PC|MSG)_\w+)\s+(0x[0-9a-f]+)\b",
                                  (root/header).read_text(), re.MULTILINE))
    return symbols


def symbolic_source(path):
    """Resolve literal message and service IDs without expanding dispatch macros."""
    root = Path(__file__).resolve().parents[1]
    symbols = dispatch_ids()
    return re.sub(r"\b(?:PC|MSG)_\w+\b", lambda m: symbols[m[0]], (root/path).read_text())


# The two SP trees also receive internal events with no AT origin.
def entries_for(routes):
    entries = dict(SESSION)
    switches = (
        (1, "call_events", "session_event"),
        (2, "channel_events", "session_control"),
        (2, "options", "session_options"), (2, "options", "session_query"),
        (2, "parameter_records", "session_records"), (2, "parameter_records", "session_serial"),
        (2, "record_actions", "session_action"), (2, "table_requests", "session_tables"),
        (2, "radio_settings", "session_radio_settings"), (2, "radio_settings", "session_internal"),
        (2, "directory", "session_directory"), (2, "channel_events", "session_tune"),
        (2, "channel_events", "session_channel_edit"),
    )
    deep = {0x128f: 0x627d0, 0x1291: 0x62b80, 0x12c4: 0x63938, 0x12c6: 0x63e38}
    for category, source, handler in switches:
        path = f"src/session/{source}.c"
        body = symbolic_source(path).split(f"int {handler}(", 1)[1]
        body = body.split("\n}", 1)[0].split("switch(id) {", 1)[1]
        for code in re.findall(r"case (0x[0-9a-f]+):", body):
            key = (category, int(code, 16))
            if key in SESSION:
                continue
            if key in entries:
                raise ValueError(f"duplicate SP handler {key}")
            pc = int(routes[key]["first_effect_or_tail"], 16)
            entries[key] = (path, handler, deep.get(key[1], pc))
    for key, route in routes.items():
        category, code = key
        if category not in (1, 2) or key in entries:
            continue
        if 200 <= code <= 222 and int(route["local"]):
            name = "timeout"
        elif key in ((1, 0x1003), (1, 0x1126)):
            name = "traffic"
        elif key == (2, 0x113c):
            name = "control"
        elif key in ((2, 0x1118), (2, 0x113b)):
            entries[key] = ("src/session/session.c", "session_message", int(route["first_effect_or_tail"], 16))
            continue
        elif key == (2, 0x122d):
            entries[key] = ("src/session/prompt.c", "prompt_stop", 0x5bf5c)
            continue
        else:
            raise ValueError(f"unmapped SP route {key}")
        entries[key] = ("src/tasks/router.c", name, int(route["first_effect_or_tail"], 16))
    # 0x70eb8 handles these directly, outside the two service trees.
    direct = {3: {0x1176: 0x7722c, 0x1178: 0x772a0, 0x202a: 0x79b9c, 0x202c: 0x79acc,
                  0x202e: 0x79d6c, 0x2030: 0x79cb8, 0x2032: 0x79f14, 0x2034: 0x79e74,
                  0x2036: 0x79748, 0x2038: 0x79574, 0x203a: 0x798cc, 0x203c: 0x79998},
              10: {0x2af8: 0x3edc8, 0x2afa: 0x3f0e0, 0x2afd: 0x3ef44}}
    for category, handlers in direct.items():
        for code, target in handlers.items():
            key = category, code
            routes[key] = {"local": "0", "first_effect_or_tail": hex(target)}
            name = "codec_transfer" if category == 3 else "module_transfer"
            entries[key] = ("src/session/parameter_records.c", name, target)
    for key, (path, name, pc) in entries.items():
        route = routes[key]
        if not int(route["local"]) and int(route["first_effect_or_tail"], 16) != pc:
            raise ValueError(f"SP target changed for {key}")
        if not re.search(rf"\b(?:void|int) {name}\(", (Path(__file__).resolve().parents[1]/path).read_text()):
            raise ValueError(f"missing {name} in {path}")
    return entries


def service_index(root, routes, entries, observed):
    from collections import Counter
    edges = Counter((kind, dest) for _, _, endpoint, kind, dest in observed if endpoint == "SP")
    if edges.keys() - entries.keys():
        raise ValueError(f"unmapped AT messages {edges.keys() - entries.keys()}")
    tested = {(int(t["type"]), int(t["id"], 16)): t for t in rows(root/"session-observed.tsv")}
    missing = {key for key in entries if key not in tested or int(tested[key]["cases"]) <= 0}
    if missing:
        raise ValueError(f"untested SP handlers {missing}")
    services = {}
    for key in sorted(entries):
        for address in filter(None, tested[key]["service_targets"].split(",")):
            services.setdefault(int(address, 16), []).append(f"{key[0]}/{hex(key[1])}")
    layers = {}
    for unit in ("indicators", "radio_controls", "audio_controls", "task_timers"):
        source = f"src/tasks/{unit}.c"
        code = symbolic_source(source)
        for address in re.findall(r"(?:case\s+|entry\s*==\s*)(0x[0-9a-f]+)", code):
            layers[int(address, 16)] = source
    functions = {int(row["start"], 16): row for row in rows(root/"lift/functions.tsv")}
    missing_services = services.keys() - functions.keys()
    if missing_services:
        raise ValueError(f"service targets without C entries: {sorted(map(hex, missing_services))}")
    with (root/"service-boundaries.tsv").open("w") as f:
        print("address", "handler_count", "tested_separately", "type/id", "unit", "symbol", "instructions", sep="\t", file=f)
        for address, keys in sorted(services.items()):
            fn = functions[address]
            print(hex(address), len(keys), layers.get(address, ""), ",".join(keys),
                  fn["unit"], fn["symbol"], fn["instructions"], sep="\t", file=f)
    with (root/"sp-handlers.tsv").open("w") as f:
        print("type\tid\tsp_pc\tsource\thandler\thandler_pc\tat_edges\tcases\tservice_targets\tboundary", file=f)
        for key, (path, name, pc) in sorted(entries.items()):
            category, code = key
            boundary = {(10, 0x2afa): "memory roundtrip, 16 attempts",
                        (2, 0x1140): "access decision delegated",
                        (2, 0x11cf): "mode 3 delegated",
                        (2, 0x665): "unwritten endpoint and ID bytes normalized outside modes 2 to 4",
                        (2, 0x113c): "requires recovery backend"}.get(key, "")
            print(category, hex(code), routes[key]["first_effect_or_tail"], path,
                  name, hex(pc), edges[key], tested[key]["cases"],
                  tested[key]["service_targets"], boundary, sep="\t", file=f)
    if len(entries) != 248 or len(edges) != 119 or sum(edges.values()) != 129:
        raise ValueError("V1.2.0.32 SP route or observation count changed")


def rows(table):
    with table.open() as f:
        yield from csv.DictReader(f, delimiter="\t")


def generate(root):
    inputs = {("command", int(r["command"], 16)): r for r in rows(root/"commands.tsv")
              if r["form"] != "IGNORE"}
    inputs.update({("event", int(r["event"], 16)): r for r in rows(root/"events.tsv")})
    routes = {(int(r["tree"])-5, int(r["event"], 16)): r for r in rows(root/"services.tsv")}
    entries = entries_for(routes)
    observed = set()
    for name in ("requests", "events"):
        for line in (root/f"{name}-observed.tsv").read_text().splitlines():
            origin, code, endpoint, category, dest = line.split("\t")
            observed.add((origin, int(code, 16), endpoint, int(category), int(dest, 16)))
    covered = {(origin, code) for origin, code, *_ in observed}
    missing = set(inputs)-covered
    if any(origin=="command" for origin, _ in missing):
        raise ValueError(f"missing active commands: {missing}")
    count = 0
    sessions = set()
    service_index(root, routes, entries, observed)
    with (root/"business.tsv").open("w") as f:
        print("input\tcode\tbranch\tcallee\toutput\ttype\tid\tsp_action\tsp_pc\tsession_source\tsession_handler\tsession_pc", file=f)
        for origin, code, endpoint, category, dest in sorted(observed):
            row = inputs[origin, code]
            action = pc = source = handler = address = ""
            if endpoint=="SP":
                route = routes[category, dest]
                action = "local" if int(route["local"]) else "tail"
                pc = route["first_effect_or_tail"]
                count += 1
                if (category,dest) in entries:
                    sessions.add((category,dest))
                    source,handler,entry = entries[category,dest]
                    address = hex(entry)
            print(origin, hex(code), row["branch"], row["callee"], endpoint, category,
                  hex(dest), action, pc, source, handler, address, sep="\t", file=f)
        for origin, code in sorted(missing):
            row = inputs[origin, code]
            print(origin, hex(code), row["branch"], row["callee"], "unobserved",
                  "", "", "", "", "", "", "", sep="\t", file=f)
    if not set(SESSION)<=sessions:
        raise ValueError(f"unobserved session entries: {set(SESSION)-sessions}")
    print(f"{len(covered)} inputs, {len(observed)} distinct observed outputs, "
          f"{count} SP edges to {len(sessions)} of {len(entries)} SP handlers, {len(missing)} inputs without observed output")


if __name__=="__main__":
    generate(Path(sys.argv[1]))
