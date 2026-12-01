#!/usr/bin/env python3
"""Inventory an APFS system image and compile its static default AIR variants for Nabu."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools/apfs"))
import apfs

SUFFIXES = {".metallib", ".metal", ".air", ".metalar", ".metallibsym"}
COVERAGE = re.compile(r"vertex (\d+) of (\d+), fragment (\d+) of (\d+), kernel (\d+) of (\d+) compiled")


def archive_members(blob):
    """Get AIR metallibs from the __TEXT,__metallib section of a Metal binary archive."""
    if len(blob) < 32 or blob[:4] != b"\xcf\xfa\xed\xfe" or struct.unpack_from("<I", blob, 12)[0] != 13:
        return []
    count, size = struct.unpack_from("<II", blob, 16)
    position, end = 32, 32 + size
    if end > len(blob) or count > size // 8:
        raise ValueError("invalid Metal binary archive load commands")
    members = []
    for _ in range(count):
        if position + 8 > end:
            raise ValueError("short Metal binary archive load command")
        kind, size = struct.unpack_from("<II", blob, position)
        if size < 8 or position + size > end:
            raise ValueError("invalid Metal binary archive load command size")
        if kind == 0x19:
            if size < 72:
                raise ValueError("short Metal binary archive segment command")
            sections = struct.unpack_from("<I", blob, position + 64)[0]
            if 72 + 80 * sections > size:
                raise ValueError("invalid Metal binary archive section table")
            for section in range(sections):
                at = position + 72 + 80 * section
                name, segment, _, length, offset = struct.unpack_from("<16s16sQQI", blob, at)
                if (name.rstrip(b"\0"), segment.rstrip(b"\0")) != (b"__metallib", b"__TEXT"):
                    continue
                limit = offset + length
                if limit > len(blob):
                    raise ValueError("truncated embedded Metal library section")
                while (at := blob.find(b"MTLB", offset, limit)) >= 0:
                    if at + 88 > limit:
                        raise ValueError("short embedded Metal library header")
                    length = struct.unpack_from("<Q", blob, at + 16)[0]
                    if length < 88 or at + length > limit:
                        raise ValueError("invalid embedded Metal library size")
                    members.append((at, blob[at:at + length]))
                    offset = at + length
        position += size
    return members


def runtime_modules(blob):
    """Count AIR modules in an indexed Metal runtime support library."""
    if len(blob) < 24:
        return 0
    count = struct.unpack_from("<I", blob)[0]
    if count == 0 or count > len(blob) // 24:
        return 0
    offsets = []
    position = 4
    for _ in range(count):
        stop = blob.find(b"\0", position)
        if stop <= position or stop + 5 > len(blob):
            return 0
        offsets.append(struct.unpack_from("<I", blob, stop + 1)[0])
        position = stop + 5
    for offset, end in zip(offsets, offsets[1:] + [len(blob)]):
        if offset != position or end > len(blob) or end - position < 28:
            return 0
        length, magic, _, bitcode, bitcode_length = struct.unpack_from("<IIIII", blob, offset)
        if length != end - offset - 4 or magic != 0x0B17C0DE or bitcode + bitcode_length > length:
            return 0
        if blob[offset + 4 + bitcode:offset + 8 + bitcode] != b"BC\xc0\xde":
            return 0
        position = end
    return count


def scan(image, source_dir):
    container = apfs.Container(str(image))
    found = []
    libraries, sources = {}, {}
    written = 0
    budget = shutil.disk_usage(source_dir).free
    try:
        for volume in container.volumes():
            for path, _, inode_id, kind in apfs.walk(volume, apfs.ROOT_DIR_INO_NUM):
                suffix = Path(path).suffix.lower()
                if suffix not in SUFFIXES or kind == 4:
                    continue
                item = {"volume": volume.volname, "path": path, "kind": suffix[1:]}
                found.append(item)
                inode = volume.inode(inode_id)
                if inode is None or not inode.is_reg:
                    item["status"] = "not a regular file"
                    continue
                item["bytes"] = inode.size
                if suffix != ".metallib":
                    item["status"] = "outside the metallib sweep"
                    continue
                if inode.size > budget:
                    raise RuntimeError(f"static library exceeds scratch budget: {path}")
                data = inode.contents()
                item["sha256"] = hashlib.sha256(data).hexdigest()
                if item["sha256"] in sources:
                    item["duplicate_of"] = sources[item["sha256"]]
                    continue
                sources[item["sha256"]] = path
                if count := runtime_modules(data):
                    item.update(status="runtime support modules", modules=count)
                    continue
                embedded = archive_members(data)
                item["air_libraries"] = []
                if embedded:
                    item["status"] = "binary archive"
                for offset, library in embedded or [(None, data)]:
                    digest = hashlib.sha256(library).hexdigest()
                    item["air_libraries"].append({"offset": offset, "sha256": digest})
                    if digest in libraries:
                        continue
                    written += len(library)
                    if written > budget:
                        raise RuntimeError("insufficient scratch space for static libraries")
                    libraries[digest] = {"path": path, "offset": offset}
                    (source_dir / f"{digest}.metallib").write_bytes(library)
    finally:
        container.close()
    return found, libraries


def compile_library(sweep, file, env, log):
    with file.open("rb") as stream:
        header = stream.read(88)
    if len(header) == 88 and header.startswith(b"MTLB") and struct.unpack_from("<Q", header, 0x50)[0] == 0:
        log.write("No AIR module payload.\n")
        return {"status": "no AIR payload"}
    run = subprocess.run([str(sweep), "--a640", "--coverage", "-v", str(file)],
                         env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, errors="replace", check=False)
    output = run.stdout.replace(str(file), file.name)
    log.write(output)
    if run.returncode:
        raise RuntimeError(f"sweep exited {run.returncode}, see {log.name}")
    if match := re.search(r"not read as a metallib: (.*)", output):
        return {"status": "unreadable AIR", "reason": match[1]}
    match = COVERAGE.search(output)
    if match is None:
        raise RuntimeError(f"sweep produced no coverage report, see {log.name}")
    counts = list(map(int, match.groups()))
    return {
        "status": "compiled eligible functions",
        **{kind: {"compiled": counts[2 * i], "total": counts[2 * i + 1]}
           for i, kind in enumerate(("vertex", "fragment", "kernel"))},
        "excluded_function_kinds": {int(kind): int(count) for count, kind in
                                    re.findall(r"excluded (\d+) function\(s\) of kind (\d+)", output)},
    }


def cache_manifest(cache):
    manifest = {}
    for path in sorted(cache.iterdir()):
        if not re.fullmatch(r"[0-9a-f]{32}\.stage", path.name):
            raise RuntimeError(f"unexpected output in stage cache: {path}")
        data = path.read_bytes()
        if len(data) < 8 or data[:4] != b"HMCS":
            raise RuntimeError(f"invalid stage cache header: {path}")
        manifest[path.name] = {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="installed system APFS image")
    parser.add_argument("output", type=Path, help="new directory for the reports and host cache")
    parser.add_argument("--sweep", required=True, type=Path, help="host sweep built with Mesa")
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    sweep = args.sweep.resolve(strict=True)
    args.output.mkdir()
    cache = (args.output / "host-stage-cache").resolve()
    cache.mkdir()
    env = dict(os.environ, HAKIOS_METAL_CACHE=str(cache), HAKIOS_METAL_LISTING="0")
    env.pop("HAKIOS_METAL_CACHE_SEED", None)
    with tempfile.TemporaryDirectory(prefix="hakios-metal-") as scratch:
        source_dir = Path(scratch)
        inventory, libraries = scan(args.image, source_dir)
        print(f"Found {len(inventory)} shader files and {len(libraries)} unique AIR libraries.", flush=True)
        with (args.output / "sweep.log").open("w") as log:
            for index, (digest, library) in enumerate(libraries.items(), 1):
                log.write(f"\n# {library['path']} (offset {library['offset']}, {digest})\n")
                library.update(compile_library(sweep, source_dir / f"{digest}.metallib", env, log))
                if index % 25 == 0:
                    print(f"Processed {index}/{len(libraries)} metallibs.", flush=True)
    report = {
        "gpu": "Adreno 640 (0x06040001)",
        "scope": "default compiler variants of static AIR, without runtime specialization",
        "sweep_sha256": hashlib.sha256(sweep.read_bytes()).hexdigest(),
        "inventory": inventory,
        "libraries": libraries,
        "host_stage_cache": cache_manifest(cache),
    }
    (args.output / "coverage.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    print(f"{len(report['host_stage_cache'])} host stage cache entries; report: {args.output / 'coverage.json'}")


if __name__ == "__main__":
    main()
