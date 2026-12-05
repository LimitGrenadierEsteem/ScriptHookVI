"""Read-only, hash-pinned PE/RTTI inventory; not native ABI authorization.

Only aggregate metadata is emitted. No game strings, addresses, or dumps.
This intentionally limited MSVC x64 heuristic is not a full symbol parser.
"""
import argparse
import hashlib
import json
import mmap
import pathlib
import re
import struct
import sys

TYPE = re.compile(rb"\.\?A[UV][A-Za-z0-9_?$@]{2,240}@@\x00")
SIG = re.compile(rb"\x01\x00\x00\x00")
CATEGORIES = {
    "entity": rb"entity|entitymanager|entitypool",
    "pool_or_allocator": rb"pool|allocator",
    "player": rb"player|pedestrian|cped",
    "world": rb"world|scene",
    "simulation": rb"simulation|scheduler|scriptthread|gamethread|jobmanager",
    "script_vm": rb"script|virtualmachine|bytecode|interpreter|nativehandler|scrthread|scrprogram",
    "game_events": rb"event|dispatcher|notification|messagebus|observer",
}
MARKERS = {
    "std": rb"std@@|@std@", "rage": rb"@rage@@|@rage@",
    "middleware": rb"bink|fidelity|fmod|wwise|akmem|xaudio|xbox|directx|physx|havok|microsoft|boost",
    "xbox_multiplayer": rb"multiplayer.*xbox",
    "pool": rb"pool", "allocator": rb"allocator",
}


def inventory(data):
    def unpack(fmt, off):
        if off < 0 or off + struct.calcsize(fmt) > len(data):
            raise ValueError("truncated PE metadata")
        return struct.unpack_from(fmt, data, off)
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError("not a DOS/PE image")
    pe = unpack("<I", 60)[0]
    if pe + 24 > len(data) or data[pe:pe+4] != b"PE\0\0":
        raise ValueError("invalid PE signature")
    machine, count = unpack("<HH", pe+4)
    opt, opt_size = pe+24, unpack("<H", pe+20)[0]
    if machine != 0x8664 or not 1 <= count <= 96:
        raise ValueError("expected AMD64 image and bounded section table")
    if opt_size < 112 or opt+opt_size+40*count > len(data):
        raise ValueError("invalid optional header")
    if unpack("<H", opt)[0] != 0x20b:
        raise ValueError("expected PE32+")
    base = unpack("<Q", opt+24)[0]
    dirs = unpack("<I", opt+108)[0]
    exception_bytes = unpack("<I", opt+140)[0] if dirs >= 4 and opt_size >= 144 else 0
    sections = []
    for i in range(count):
        o = opt+opt_size+40*i
        _, va, size, raw = unpack("<4I", o+8)
        flags = unpack("<I", o+36)[0]
        if size:
            if raw+size > len(data) or va+size > 1<<32:
                raise ValueError("invalid section range")
            sections.append((va, size, raw, flags))
    for key in (0, 2):
        ranges = sorted((s[key], s[key]+s[1]) for s in sections)
        if any(a[1] > b[0] for a, b in zip(ranges, ranges[1:])):
            raise ValueError("overlapping sections")
    readable = [s for s in sections if s[3]&0x40000000 and not s[3]&0x20000000]

    def offset(rva, size):
        for va, sz, raw, _ in sections:
            if va <= rva and rva-va+size <= sz:
                return raw+rva-va
        return None

    def executable(rva):
        return any(va <= rva < va+sz and flags&0x20000000
                   for va, sz, _, flags in sections)

    types = {}
    for va, sz, raw, _ in readable:
        for m in TYPE.finditer(data, raw, raw+sz):
            pos = m.start()
            if pos >= raw+16 and (pos-raw-16)%8 == 0:
                types[va+pos-raw-16] = m.group()[:-1]
    tags = {r: {k for k, pat in CATEGORIES.items() if re.search(pat, n, re.I)}
            for r, n in types.items()}
    candidates = {r for r, t in tags.items() if t}
    locators = {}
    for va, sz, raw, _ in readable:
        for m in SIG.finditer(data, raw, raw+sz):
            o = m.start()
            if (o-raw)%4 or o+24 > raw+sz:
                continue
            _, _, _, td, hierarchy, self_rva = unpack("<6I", o)
            r = va+o-raw
            if self_rva != r or td not in candidates:
                continue
            h = offset(hierarchy, 16)
            if h is None:
                continue
            sig, _, n, arr = unpack("<4I", h)
            if sig == 0 and 1 <= n <= 4096 and offset(arr, 4*n) is not None:
                locators[r] = td
    if len(locators) > 4096:
        raise ValueError("locator candidate limit exceeded")
    linked = set()
    for col, td in locators.items():
        key = struct.pack("<Q", base+col)
        for va, sz, raw, _ in readable:
            pos = raw
            while True:
                pos = data.find(key, pos, raw+sz)
                if pos < 0:
                    break
                if ((pos-raw)%8 == 0 and pos+16 <= raw+sz
                        and executable(unpack("<Q", pos+8)[0]-base)):
                    linked.add(td)
                    break
                pos += 1
            if td in linked:
                break
    locator_types = set(locators.values())
    counts = {k: {"descriptor_candidates": sum(k in tags[t] for t in candidates),
                  "locator_candidates": sum(k in tags[t] for t in locator_types),
                  "vtable_linked_types": sum(k in tags[t] for t in linked)}
              for k in CATEGORIES}
    return {
        "machine": "AMD64", "section_count": count,
        "non_executable_readable_sections": len(readable),
        "exception_directory_bytes": exception_bytes,
        "all_descriptor_candidates": len(types),
        "unique_candidates": len(candidates),
        "unique_locator_types": len(locator_types),
        "unique_vtable_linked_types": len(linked),
        "candidate_type_counts": counts,
        "linked_marker_counts": {k: sum(bool(re.search(pat, types[t], re.I))
                                        for t in linked) for k, pat in MARKERS.items()},
        "marker_counts_overlap": True,
        "gameplay_abi_verified": False, "capability_authorization": False,
    }


def scan(path, expected, payload_expected=None):
    if not re.fullmatch(r"[a-fA-F0-9]{64}", expected):
        raise ValueError("expected SHA-256 must contain exactly 64 hex digits")
    path = pathlib.Path(path)
    before = path.stat()
    if not 64 <= before.st_size <= 512*1024*1024:
        raise ValueError("unsupported file size")
    with path.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        actual = hashlib.sha256(data).hexdigest()
        if actual != expected.lower():
            raise ValueError("SHA-256 mismatch; discovery refused")
        payload_sha = None
        payload_size = None
        if payload_expected is not None:
            if not re.fullmatch(r"[a-fA-F0-9]{64}", payload_expected):
                raise ValueError("invalid expected payload SHA-256")
            if len(data)<96 or data[-32:-16]!=b"SUNWARD-GUARD-V1":
                raise ValueError("expected guarded executable footer")
            start,size=struct.unpack_from("<QQ",data,len(data)-16)
            if start<64 or size<64 or start+size!=len(data)-32:
                raise ValueError("invalid guarded image bounds")
            payload=data[start:start+size]
            payload_sha=hashlib.sha256(payload).hexdigest()
            if payload_sha!=payload_expected.lower():
                raise ValueError("payload SHA-256 mismatch; discovery refused")
            payload_size=len(payload)
            result=inventory(payload)
        else:
            result = inventory(data)
        if hashlib.sha256(data).hexdigest() != actual:
            raise ValueError("image changed during scan")
    after = path.stat()
    if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
        raise ValueError("file changed during scan")
    return {"schema": "sunward.native_entity_discovery.v1",
            "sha256": actual, "size_bytes": before.st_size,
            "payload_sha256": payload_sha, "payload_size_bytes": payload_size, **result}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=pathlib.Path)
    parser.add_argument("--expected-sha256", required=True)
    parser.add_argument("--expected-payload-sha256")
    args = parser.parse_args()
    try:
        print(json.dumps(scan(args.executable, args.expected_sha256, args.expected_payload_sha256), indent=2))
    except (OSError, ValueError, struct.error) as error:
        print(f"discovery refused: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
