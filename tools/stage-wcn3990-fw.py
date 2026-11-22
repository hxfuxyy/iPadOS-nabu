#!/usr/bin/env python3
"""Stage Nabu's private split MSS image and WLAN files into a prepared root."""
import argparse
from pathlib import Path
import shutil
import struct

MDT = struct.Struct("<16sHHIIIIIHHHHHH")
PHDR = struct.Struct("<8I")
MSS_BASE = 0x8E000000
MSS_END = MSS_BASE + 0x09600000
SYSTEM_FIRMWARE = "wcn3990-fw"


def load_files(source):
    metadata = source / "modem.mdt"
    data = metadata.read_bytes()
    if len(data) < MDT.size or len(data) > 0x4000:
        raise ValueError("invalid modem.mdt size")
    elf, _, _, _, _, offset, _, _, _, entry_size, count, *_ = MDT.unpack_from(data)
    table_end = offset + count * entry_size
    if (elf[:6] != b"\x7fELF\x01\x01" or offset != MDT.size or entry_size != PHDR.size
            or not 3 <= count <= 48 or table_end > len(data)):
        raise ValueError("invalid modem.mdt program header table")
    segments = []
    files = [metadata]
    hash_size = 0
    for index in range(count):
        kind, _, _, address, file_size, memory_size, flags, _ = PHDR.unpack_from(data, offset + index * PHDR.size)
        if (flags >> 24) & 7 == 2:
            hash_size = file_size
            continue
        if kind != 1 or not memory_size:
            continue
        if not MSS_BASE <= address < address + memory_size <= MSS_END or file_size > memory_size:
            raise ValueError(f"segment {index} falls outside the Nabu MSS reservation")
        segments.append((address, address + memory_size))
        if file_size:
            path = source / f"modem.b{index:02d}"
            if path.stat().st_size != file_size:
                raise ValueError(f"{path.name} has the wrong size for modem.mdt")
            files.append(path)
    if table_end + hash_size != len(data) or not segments or min(segments)[0] != MSS_BASE:
        raise ValueError("modem.mdt metadata does not match Nabu's signed split image")
    wlan = [source / name for name in ("wlanmdsp.mbn", "modemr.jsn", "modemuw.jsn", "bdwlan.bin")]
    wlan.extend(path for path in sorted(source.glob("bdwlan.*")) if path.name != "bdwlan.bin")
    for path in wlan:
        if not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"missing or empty firmware file {path}")
    wlan.extend(path for path in sorted(source.glob("*.jsn")) if path.is_file() and path not in wlan)
    qdb = source / "qdsp6m.qdb"
    if qdb.is_file():
        wlan.append(qdb)
    print(f"MSS: {len(segments)} load segments, {len(files) - 1} split files, image end {max(end for _, end in segments):#x}")
    return files, wlan


def stage_system_firmware(source, root):
    """Put the stock image tree on the system volume once, including TQFTP files."""
    if not source.is_dir():
        return
    load_files(source)
    image = root / SYSTEM_FIRMWARE / "image"
    if image.resolve().is_relative_to(source.resolve()):
        raise ValueError("source and destination must be separate directories")
    shutil.copytree(source, image)
    print(f"WCN3990: staged private modem firmware in /{SYSTEM_FIRMWARE}/image")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="prepared root directory that provides /fw at boot")
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[1] / "firmware/nabu/modem/image")
    parser.add_argument("--system-image", action="store_true", help="stage the stock tree on the DSU system volume")
    args = parser.parse_args()
    try:
        if not args.root.is_dir():
            raise ValueError("the destination root directory does not exist")
        if args.system_image:
            stage_system_firmware(args.source, args.root)
            return
        modem, wlan = load_files(args.source)
        fw = args.root / "fw"
        image = fw / "image"
        if args.source.resolve() in (fw.resolve(), image.resolve()):
            raise ValueError("source and destination must be separate directories")
        image.mkdir(parents=True, exist_ok=True)
        for destination, files in ((fw, modem), (image, wlan)):
            for path in files:
                shutil.copyfile(path, destination / path.name)
        print(f"Staged {len(modem)} MSS files and {len(wlan)} WLAN/registry files in {fw}")
    except (OSError, ValueError) as error:
        parser.exit(1, f"stage-wcn3990-fw: {error}\n")


if __name__ == "__main__":
    main()
