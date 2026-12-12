"""Fixed application load addresses for FM100B V1.2.0.32, never flash offsets."""
from typing import NamedTuple

class Region(NamedTuple):
    start: int
    module: str
    entry: str = ""
    extra: str = ""

# Each row ends at the following start. Discontiguous pieces with the same
# module name are assembled into a single object, retaining all original gaps.
REGIONS = [
    Region(0x10000, "startup", "vectors"),
    Region(0x10220, "exceptions"),
    Region(0x105e8, "dsp_primitives", "fir17"),
    Region(0x10a88, "vocoder", "codec_analyze"),
    Region(0x260f4, "voice_frames", "voice_best"),
    Region(0x273dc, "dsp_support"),
    Region(0x27dbc, "arithmetic"),
    Region(0x29510, "commands"),
    Region(0x33750, "checksum", "frame_checksum"),
    Region(0x33804, "commands"),
    Region(0x33974, "dispatch", "route_message"),
    Region(0x3b248, "call_control", "ccl_dispatch"),
    Region(0x3e55c, "capture", "frame_ready"),
    Region(0x3e5c0, "capture_support"),
    Region(0x3e71c, "capture", "frame_push", "compact_samples"),
    Region(0x3e840, "capture", "frame_take"),
    Region(0x3e904, "capture", "frame_rx_task"),
    Region(0x3ea08, "capture_support"),
    Region(0x3f2ec, "audio", "codec_ad"),
    Region(0x3f5c0, "workers", "process_message"),
    Region(0x3f5f4, "workers", "process_ccl"),
    Region(0x3f610, "workers", "process_sp"),
    Region(0x3f62c, "workers", "process_key"),
    Region(0x3f648, "uart", "uart_receive"),
    Region(0x3f698, "audio"),
    Region(0x40000, "radio"),
    Region(0x4cab8, "serial", "stream_init"),
    Region(0x4d9d4, "key", "key_dispatch"),
    Region(0x4e434, "frames", "slot_five"),
    Region(0x5079c, "demod", "rx_filter"),
    Region(0x60000, "services"),
    Region(0x70eb8, "sp", "sp_dispatch"),
    Region(0x7e9c4, "workers", "worker_sp"),
    Region(0x7e9fc, "workers", "worker_msgproc"),
    Region(0x7ea34, "workers", "worker_ccl"),
    Region(0x7ea6c, "workers", "worker_app"),
    Region(0x7eaa4, "workers", "worker_atc"),
    Region(0x7eadc, "workers", "worker_key"),
    Region(0x7eb14, "workers", "worker_flag"),
    Region(0x7eb24, "workers", "queue_lookup"),
    Region(0x7eb60, "workers", "queue_post"),
    Region(0x7eb88, "task_setup"),
    Region(0x80000, "drivers"),
    Region(0x84158, "settings"),
    Region(0x8598c, "application", "app_dispatch"),
    Region(0x9acdc, "board"),
    Region(0x9c41c, "storage", "env_cache"),
    Region(0x9e464, "kernel", "get_ticks"),
    Region(0xa1ef4, "runtime"),
    Region(0xb8d9c, "constants"),
    Region(0xd0000, "tables"),
    Region(0x15bbf8, "ram_init"),
]
LIMIT = 0x16d7c8
C_SOURCES = {"checksum":"receive", "capture":"frame", "workers":"workers", "uart":"uart"}
# Interior entry points used by C and by the offline harness.
EXPORTS = {
    0x10040:"reset", 0x109f8:"irq_save", 0x10a08:"irq_restore",
    0x10c34:"codec_encode", 0x10e54:"encoder_init",
    0x110f4:"codec_report", 0x11148:"codec_decode", 0x112d0:"decoder_init",
    0x262cc:"voice_reference", 0x26370:"voice_decode", 0x26b44:"voice_report",
    0x26c10:"voice_enabled", 0x26cc8:"voice_init", 0x26cf0:"voice_encode",
    0x27eb0:"__aeabi_uidivmod", 0x27ff8:"__aeabi_idivmod",
    0x45c00:"slot_five_prepare", 0x46480:"msg_900",
    0x4e438:"slot_one", 0x4e43c:"msg_700", 0x52ac8:"stock_detect_sync",
    0x9eba4:"sem_take", 0x9ec90:"sem_give", 0x9f73c:"mq_send",
    0x9f81c:"mq_recv", 0xa03e8:"frame_log", 0xa09fc:"frame_alloc",
    0xa0a6c:"message_release", 0xae510:"frame_copy",
}

PARTS = tuple(zip(REGIONS, [r.start for r in REGIONS[1:]] + [LIMIT]))
SYMBOLS = {**EXPORTS, **{r.start: r.entry for r in REGIONS if r.entry}}
MODULES = frozenset(r.module for r in REGIONS)
APP_HASH = "56aec0c49ac8a8c8948eb9f0bc787fafee15a2efd57e26d3135dbe6a5267891f"


def validate_layout():
    from tools.unpack import BASE

    if REGIONS[0].start != BASE or REGIONS[-1].module != "ram_init":
        raise ValueError("invalid application boundaries")
    if len(SYMBOLS) != len(EXPORTS) + sum(bool(r.entry) for r in REGIONS):
        raise ValueError("conflicting entry addresses")
    if len(SYMBOLS) != len(set(SYMBOLS.values())):
        raise ValueError("duplicate entry name")
    if not C_SOURCES.keys() <= MODULES:
        raise ValueError("adapter without a region")
    for region, end in PARTS:
        if region.start % 4 or region.start >= end:
            raise ValueError(region)
        if region.module in C_SOURCES and not region.entry:
            raise ValueError(f"missing C entry for {region.module}")
    for addr in SYMBOLS:
        if addr % 4 or not BASE <= addr < LIMIT:
            raise ValueError(f"invalid symbol address {addr:#x}")


def profile(selected):
    unknown = set(selected) - C_SOURCES.keys()
    if unknown:
        raise ValueError(f"no C adapter for {sorted(unknown)}")
    return "-".join(sorted(set(selected))) or "stock"


if __name__ == "__main__":
    # Make reads these assignments only for modular build targets.
    print(" ".join(f"{name}={unit}" for name, unit in sorted(C_SOURCES.items())))
