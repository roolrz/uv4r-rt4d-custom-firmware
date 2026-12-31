"""Generate only compressed sector XOR masks from privately reviewed FM100B files."""
import argparse
import base64
import gzip
import hashlib
import json
from pathlib import Path
import zlib

# SHA-256 over the full physical update range. These are not full NOR dumps.
HASHES = {
    'multi': '4eb97550611fdec07a11a1f8bd183ef46ecc66e3c79e860efca4030b7fa5dea7',
    'readerMulti': 'c6830f49c272a843fce57355d079c8c7eb68b1a207698a59ac589ee69a00e43b',
    'audio': '7017190af07e62876a171dc53a4e13df4b0a20292c5e472a0ed0df02062eb15f',
    'readerAudio': '865d8bd133e025e99202d4d8bbe528e2e8567c24a16561c0f1dbd49e99967af9',
    'bank': '1d85fd25443c6b308db74f37a0e9bb7544dc54db1bbe679050463d1794ffe317',
    'stock': 'f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01',
    'v2': '1f1b9a4276d89e4fef40e0227bd733e1a6ea559a4fc6a4bc5591a4d686256072',
    'sync': 'a5f3616fb08fd7a640c6b36a2d163014c751539ca66624325f12496921593f1e',
    'readerSync': '1f6acca8fecc6527a72af428b0018c25aeee45c6ebc353623cfd05b722a9ecfc',
    'reader': '4d2166e569187bbdc41dd3f35fa34101abe8fb1190bd18c10ad6da157ed0bfee',
    'reader2': '9c0b36e1d62c6cc1606214df235aaa5b72da9a872f1e171ac24e8719c2710faa',
    'ysf': '06c95d218a68499bc7f98825f8632fe27b29137360fcbc27c9e29a48530ea916',
    'readerYsf': '441e8637405bd6abda372e2978a3931382f24c5646292bd13730d2b473063cf3',
    'dn': '77afa0b40b669b9010230cf146b2062904988ba3d2ee157f78120df459108939',
    'readerDn': 'b91d145a1f4ae180142d248a9837cbb47b1df340932a6f3ca70286827952bdf7',
    'drive': '9a7f05493225fb4b2671fd9c801b90caf16b7c1b32babcdfdb15a3ea732766b4',
    'readerDrive': 'a0496ae12c84f4878c368fe47ca4f509f16011cd827a10a5a438118653177aa2',
    'reduced': '591502249a51e292eff8985dc74133b5f17c937244bc26662d1f402acdf36e8d',
    'readerReduced': '996ba3543f4b49fa5ecdffd8b0d40558aad02f8ec10be62542614da88197801b',
    'digital': '069c578367c3191fcdd02892740e11705715ff2819eaeb5ffe3c0f2a353fb0e5',
    'readerDigital': '2cfee8ae0ed5908ef0290670bb317199f6bef775658d3ee322eda3342b075167',
    'conventional': '097c4e7b9da7c5789c507d9c6ea8830815ee29ae36a6e013cc1437c5516cffbb',
    'readerConventional': 'cc8f5a4dcd9a13a4435d9365599c8f9fef386a479b0b8b8f564ce62c685bb182',
    'dstar': '7f2db1284956be7fabf54ae11a0b13da2d2294395b275421514b3216db313fd8',
    'readerDstar': '8e8545bbd21e14813a1cab115c60e96a659be8a18073223d2141af4b149a1176',
    'm17': '17eb0ff31b186bfce01e69f3d4e4a04bb830cc0abb7b50471e303b695e907681',
    'readerM17': 'b84c42a0baea1432ce45f2723c67e36ffa0b46eedba0822a00aec6c229993bee',
}
SECTOR = 4096
FIRST, LAST = 0x11000, 0x185000
APP = [*range(0x28000, 0xc5000, SECTOR), FIRST, LAST]

# Chain the seven changed sectors onto 2.0.0.0 so its reader remains restorable.
PATCHES = {
    'audio': ('sync', [0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerAudio': ('audio', [LAST, FIRST]),
    'multi': ('sync', [0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerMulti': ('multi', [LAST, FIRST]),
    'digital': ('sync', [0x2d000, 0x33000, 0x34000, 0x36000, 0x38000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x185000]),
    'readerDigital': ('digital', [LAST, FIRST]),
    'conventional': ('sync', [0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x59000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerConventional': ('conventional', [LAST, FIRST]),
    'dstar': ('sync', [0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerDstar': ('dstar', [LAST, FIRST]),
    'm17': ('sync', [0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerM17': ('m17', [LAST, FIRST]),
    'v2': ('stock', APP),
    'sync': ('v2', [0x36000, 0x51000, 0x56000, 0x5e000, 0x62000, 0xa1000, 0x185000]),
    'ysf': ('sync', [0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x55000, 0x56000,
                     0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerYsf': ('ysf', [LAST, FIRST]),
    'readerDn': ('dn', [LAST, FIRST]),
    'drive': ('dn', [0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x4d000, 0x4e000, 0x4f000,
                     0x56000, 0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerDrive': ('drive', [LAST, FIRST]),
    'reduced': ('drive', [0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x56000, 0x57000,
                          0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000]),
    'readerReduced': ('reduced', [LAST, FIRST]),
    'readerSync': ('sync', [LAST, FIRST]),
    'reader': ('stock', [LAST, FIRST]),
    'reader2': ('v2', [LAST, FIRST]),
}
PATCHES['dn'] = PATCHES['ysf']  # Independent masks against the same sync sectors.


def build(images):
    patches = {}
    for key, digest in HASHES.items():
        data = images[key]
        if len(data) != (8 if key == "bank" else 373) * SECTOR or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'{key}: unexpected size or SHA-256')
        if key == 'stock':
            continue
        if key == 'bank':
            # Encode the extra 32 KiB against the first eight factory sectors.
            mask = bytes(a ^ b for a, b in zip(images['stock'], data))
            patches[key] = base64.b64encode(gzip.compress(mask, mtime=0)).decode()
            continue
        parent, sectors = PATCHES[key]
        base = images[parent]
        delta = bytes(a ^ b for a, b in zip(base, data))
        blocks = {FIRST+i: delta[i:i+SECTOR] for i in range(0, len(delta), SECTOR)
                  if any(delta[i:i+SECTOR])}
        if set(blocks) != set(sectors):
            raise ValueError('unreviewed sector set')
        mask = b''.join(blocks[addr] for addr in sectors)
        patches[key] = base64.b64encode(gzip.compress(mask, mtime=0)).decode()
        print(key, len(blocks), f'{zlib.crc32(data)^0xffffffff:08x}')
    return '// Generated by hf685x/patches/hf_delta.py. Gzip-compressed XOR masks only.\n' + \
        'const HF_DELTA = Object.freeze(' + json.dumps(patches, indent=2) + ');\n'


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in HASHES:
        p.add_argument(name, type=Path)
    p.add_argument('--out', type=Path, default=Path(__file__).resolve().with_name('hf-delta.js'))
    args = p.parse_args()
    args.out.write_text(build({k: getattr(args, k).read_bytes() for k in HASHES}), encoding='ascii')
