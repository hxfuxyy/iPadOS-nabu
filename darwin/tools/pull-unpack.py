#!/usr/bin/env python3
"""Validate HKPULL1 framing, then extract regular files without following symlinks."""
import os
import struct
import sys
import uuid
from pathlib import Path

MAX = 64 * 1024 * 1024


def records(data):
    if len(data) > MAX or not data.startswith(b"HKPULL1\n"):
        raise ValueError("invalid pull archive magic or size")
    at, result, seen = 8, [], set()
    while True:
        if len(data) - at < 12:
            raise ValueError("truncated record")
        n, size = struct.unpack_from("<IQ", data, at)
        at += 12
        if n == 0:
            if size or at != len(data):
                raise ValueError("invalid end record or trailing bytes")
            return result
        if n >= 512 or n + size > len(data) - at:
            raise ValueError("invalid path or file size")
        name = os.fsdecode(data[at:at+n])
        parts = name.split("/")
        if any(p in ("", ".", "..") for p in parts) or "\0" in name or "\\" in name:
            raise ValueError("unsafe archive path")
        if name in seen or len(result) >= 100000:
            raise ValueError("duplicate path or too many files")
        seen.add(name)
        at += n
        result.append((parts, at, size))
        at += size


def unpack(data, destination):
    entries = records(data)  # validate the entire stream before creating anything
    names = {"/".join(parts) for parts, _, _ in entries}
    for parts, _, _ in entries:
        if any("/".join(parts[:i]) in names for i in range(1, len(parts))):
            raise ValueError("file used as a directory")
    Path(destination).mkdir(parents=True, exist_ok=True)
    root = os.open(destination, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        for parts, at, size in entries:
            parent = os.dup(root)
            temp = ".hakios-pull-" + uuid.uuid4().hex
            try:
                for part in parts[:-1]:
                    try:
                        os.mkdir(part, 0o755, dir_fd=parent)
                    except FileExistsError:
                        pass
                    child = os.open(part, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=parent)
                    os.close(parent)
                    parent = child
                fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=parent)
                with os.fdopen(fd, "wb") as output:
                    output.write(memoryview(data)[at:at+size])
                os.replace(temp, parts[-1], src_dir_fd=parent, dst_dir_fd=parent)
            finally:
                try:
                    os.unlink(temp, dir_fd=parent)
                except FileNotFoundError:
                    pass
                os.close(parent)
    finally:
        os.close(root)
    return len(entries)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: pull-unpack.py ARCHIVE OUTDIR")
    try:
        with open(sys.argv[1], "rb") as source:
            data = source.read(MAX + 1)
        print(f"pull: {unpack(data, sys.argv[2])} files into {sys.argv[2]}")
    except (OSError, ValueError) as error:
        sys.exit(f"pull: {error}")
