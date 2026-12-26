#!/usr/bin/env python3
import argparse
from dataclasses import dataclass, field
from hashlib import sha256
from pathlib import Path
import shlex
import struct
import sys
from uuid import UUID
from zlib import crc32


SECTOR = 4096
WINDOW = 6 * SECTOR
HEADER = struct.Struct("<8sIIIIQQQQ16sQIII")
ENTRY = struct.Struct("<16s16sQQQ72s")
EMPTY = bytes(ENTRY.size)
COUNT = 64
TABLE_SIZE = COUNT * ENTRY.size
GEOMETRIES = ((64, 2), (32, 4))
SLOT_ENTRIES = (23, 24)
ALIGN = (1 << 20) // SECTOR
USER_START = 2654272
USER_TYPE = UUID("0fc63daf-8483-4772-8e79-3d69d8477de4")
PROTECTED = "05d4070e56f4cb6a41e870f756762a5007d9f212e7f6f6ad0a172cb961f61201"


def require(condition, message):
    if not condition:
        raise ValueError(message)


@dataclass(frozen=True)
class Partition:
    number: int
    name: str
    start: int
    end: int
    kind: UUID
    guid: UUID
    attrs: int

    @property
    def sectors(self):
        return self.end - self.start + 1


@dataclass(frozen=True)
class GPT:
    last: int
    last_usable: int
    guid: bytes
    entries: bytes
    slots: int = field(default=COUNT, compare=False)

    def partitions(self):
        parts = []
        for index in range(COUNT):
            raw = self.entries[index * ENTRY.size:(index + 1) * ENTRY.size]
            if raw == EMPTY:
                continue
            kind, guid, start, end, attrs, name = ENTRY.unpack(raw)
            require(any(kind) and any(guid), f"invalid GUID in entry {index + 1}")
            require(4 <= start <= end <= self.last_usable, f"invalid LBAs in entry {index + 1}")
            parts.append(Partition(index + 1, name.decode("utf-16le").rstrip("\0"), start, end,
                                   UUID(bytes_le=kind), UUID(bytes_le=guid), attrs))
        require(len({p.guid for p in parts}) == len(parts), "duplicate partition GUID")
        require(len({p.name for p in parts}) == len(parts), "duplicate partition name")
        ordered = sorted(parts, key=lambda part: part.start)
        require(all(a.end < b.start for a, b in zip(ordered, ordered[1:])), "overlapping partitions")
        return parts

    def layout(self):
        base = bytearray(self.entries[:30 * ENTRY.size])
        for index in range(30):
            pos = index * ENTRY.size
            base[pos + 16:pos + 32] = bytes(16)
            if index in SLOT_ENTRIES:
                base[pos + 48:pos + 56] = bytes(8)
        swapped = bytearray(base)
        a, b = (index * ENTRY.size for index in SLOT_ENTRIES)
        swapped[a:a + 16], swapped[b:b + 16] = swapped[b:b + 16], swapped[a:a + 16]
        require(PROTECTED in (sha256(base).hexdigest(), sha256(swapped).hexdigest()),
                "entries 1–30 differ from the stock nabu layout")
        tail = self.partitions()[30:]
        pattern = [(p.number, p.name) for p in tail]
        stock = [(31, "userdata")]
        dual = stock + [(32, "hakios_system"), (33, "hakios_data")]
        replace = [(31, "hakios_system"), (32, "hakios_data")]
        require(tail and tail[0].start == USER_START and 0 <= self.last_usable - tail[-1].end < (1 if pattern == stock else ALIGN)
                and all(p.attrs == 0 for p in tail)
                and (pattern != dual or all(p.start % ALIGN == 0 for p in tail[1:]))
                and all(p.kind == USER_TYPE for p in tail)
                and all(a.end + 1 == b.start for a, b in zip(tail, tail[1:])),
                "unexpected userdata or HakiOS partition geometry/type")
        for mode, expected in (("stock", stock), ("dual", dual), ("replace", replace)):
            if pattern == expected:
                return mode
        raise ValueError("unexpected partitions after entry 30")


def switched_slot(region, entries, size, array_crc, primary):
    if crc32(region[SECTOR:SECTOR + size]) != array_crc:
        return False
    expected = bytearray(primary.entries)
    for index in SLOT_ENTRIES:
        pos = index * ENTRY.size
        for part in (slice(pos, pos + 16), slice(pos + 48, pos + 56)):
            expected[part] = entries[part]
    return bytes(expected) == entries


def read_copy(region, last=None, primary=None):
    require(len(region) == WINDOW, "expected a six-sector GPT region")
    backup = last is not None
    offset = 5 * SECTOR if backup else SECTOR
    (signature, version, size, checksum, reserved, current, other, first, usable, guid,
     array_lba, count, entry_size, array_crc) = HEADER.unpack_from(region, offset)
    require(signature == b"EFI PART" and version == 0x10000 and size == HEADER.size and reserved == 0,
            "invalid GPT header")
    header = bytearray(region[offset:offset + size])
    struct.pack_into("<I", header, 16, 0)
    require(crc32(header) == checksum, "GPT header CRC mismatch")
    last = last if backup else other
    # stock tablets come with 64 entries in 2 sectors, some with 32 entries and 4 sectors kept for them
    reserved, size = first - 2, count * entry_size
    require(last > USER_START and (count, reserved) in GEOMETRIES and usable == last - 1 - reserved and any(guid)
            and entry_size == ENTRY.size, "unexpected nabu GPT geometry")
    array = last - reserved if backup else 2
    require((current, other) == ((last, 1) if backup else (1, last))
            and (array_lba == array or (backup and count != COUNT and array_lba == 2)),
            "invalid GPT header or entry array location")
    offset = (array - last + 5 if backup else 2) * SECTOR
    entries = region[offset:offset + size]
    if primary is not None and switched_slot(region, entries.ljust(TABLE_SIZE, b"\0"), size, array_crc, primary):
        return primary
    require(crc32(entries) == array_crc, "GPT entry array CRC mismatch")
    table = GPT(last, usable, guid, entries.ljust(TABLE_SIZE, b"\0"), count)
    table.partitions()
    return table



def load(path, backup=None, primary_only=False):
    with path.open("rb") as stream:
        primary = stream.read(WINDOW)
        table = read_copy(primary)
        require(primary[510:512] == b"\x55\xaa" and primary[450] == 0xEE
                and struct.unpack_from("<II", primary, 454) == (1, min(table.last, 0xFFFFFFFF))
                and not any(primary[462:510]), "invalid protective MBR")
        if primary_only:
            require(backup is None, "--primary-only cannot be used with a backup")
            return table
        if backup is None:
            length = stream.seek(0, 2)
            if length == 2 * WINDOW:
                stream.seek(WINDOW)
            else:
                require(length == (table.last + 1) * SECTOR,
                        "supply the backup region or a full disk dump")
                stream.seek(-WINDOW, 2)
            secondary = stream.read(WINDOW)
        else:
            secondary = backup.read_bytes()
    require(read_copy(secondary, table.last, table) == table, "primary and backup GPT copies disagree")
    return table


def compare(original, current):
    require((original.last, original.guid) == (current.last, current.guid), "disk geometry or GUID changed")
    require(original.entries[:30 * ENTRY.size] == current.entries[:30 * ENTRY.size],
            "GPT entries 1–30 changed")


def plan(table, mode, system_bytes, data_gib):
    require(table.layout() == "stock", "planning requires the original stock layout")
    require(system_bytes > 0 and system_bytes % SECTOR == 0, "system size must be a positive multiple of 4096")
    system_sectors = ((system_bytes + (1 << 20) - 1) // (1 << 20) + 512) * ALIGN
    end = table.last_usable
    if mode == "dual":
        require(table.slots > 32, "this tablet's GPT has room for 32 partitions, next to Android 33 are needed: "
                "install instead of Android or through DSU")
        require(data_gib >= 4, "HakiOS data needs at least 4 GiB")
        data_sectors = data_gib * (1 << 30) // SECTOR
        data_start = (end + 1 - data_sectors) // ALIGN * ALIGN
        system_start = data_start - system_sectors
        require(system_start - USER_START >= 4 * (1 << 30) // SECTOR,
                "the plan must leave at least 4 GiB for Android userdata")
        end = data_start + data_sectors - 1
        return [(31, "userdata", USER_START, system_start - 1),
                (32, "hakios_system", system_start, data_start - 1),
                (33, "hakios_data", data_start, end)]
    data_start = USER_START + system_sectors
    end = (end + 1) // ALIGN * ALIGN - 1
    require(end + 1 - data_start >= 4 * (1 << 30) // SECTOR, "the plan must leave at least 4 GiB for HakiOS data")
    return [(31, "hakios_system", USER_START, data_start - 1),
            (32, "hakios_data", data_start, end)]


def command(table, rows):
    args = ["sgdisk", "--set-alignment=1", "--delete=31"]
    userdata = table.partitions()[30]
    for number, name, start, end in rows:
        kind = userdata.kind if name == "userdata" else USER_TYPE
        args.extend([f"--new={number}:{start}:{end}", f"--typecode={number}:{kind}",
                     f"--change-name={number}:{name}"])
        if name == "userdata":
            args.append(f"--partition-guid={number}:{userdata.guid}")
    return shlex.join([*args, "/dev/block/sda"])


def matches_plan(original, table, rows):
    compare(original, table)
    tail = table.partitions()[30:]
    table.layout()
    require([(p.number, p.name, p.start, p.end) for p in tail] == rows, "GPT differs from the plan")
    if tail[0].name == "userdata":
        require(tail[0].guid == original.partitions()[30].guid, "userdata GUID changed")


def print_rows(rows, stream=sys.stdout):
    print(f'{"Entry":>5}  {"Name":<18} {"First LBA":>10} {"Last LBA":>10} {"GiB":>8}', file=stream)
    for number, name, start, end in rows:
        print(f"{number:5}  {name:<18} {start:10} {end:10} {(end - start + 1) * SECTOR / (1 << 30):8.2f}",
              file=stream)


def input_args(parser):
    parser.add_argument("primary", type=Path)
    parser.add_argument("--backup", type=Path)


def space(table, system_bytes):
    require(table.layout() == "stock", "sizes are planned from the original stock layout")
    system_sectors = ((system_bytes + (1 << 20) - 1) // (1 << 20) + 512) * ALIGN
    total = table.last_usable + 1 - USER_START
    android_min = 4 * (1 << 30) // SECTOR
    max_data = (total - system_sectors - android_min - ALIGN) * SECTOR // (1 << 30)
    return total * SECTOR, system_sectors * SECTOR, max_data


def main():
    parser = argparse.ArgumentParser(description="Inspect and plan a Xiaomi Pad 5 LUN0 GPT")
    sub = parser.add_subparsers(dest="action", required=True)
    for action in ("print", "check", "compare", "plan", "match", "partition", "recover", "space", "reserved"):
        item = sub.add_parser(action)
        input_args(item)
        if action in ("print", "plan", "check", "space"):
            item.add_argument("--primary-only", action="store_true")
        if action in ("compare", "match", "recover"):
            item.add_argument("current", type=Path)
            item.add_argument("--current-backup", type=Path)
        if action == "space":
            item.add_argument("--system-bytes", type=int, required=True)
        if action in ("plan", "match"):
            item.add_argument("--mode", choices=("dual", "replace"), required=True)
            item.add_argument("--system-bytes", type=int, required=True)
            item.add_argument("--data-gib", type=int, default=24)
        if action == "plan":
            item.add_argument("--rows", action="store_true")
        if action == "partition":
            item.add_argument("--primary-only", action="store_true")
        if action == "compare":
            item.add_argument("--exact", action="store_true")
        if action == "partition":
            item.add_argument("name")
    args = parser.parse_args()
    try:
        table = load(args.primary, args.backup, getattr(args, "primary_only", False))
        if args.action == "space":
            print(*space(table, args.system_bytes))
        elif args.action == "print":
            print_rows((p.number, p.name, p.start, p.end) for p in table.partitions())
        elif args.action == "check":
            print(table.layout(), table.last + 1)
        elif args.action == "reserved":
            print(table.last - table.last_usable)
        elif args.action == "partition":
            part = next((p for p in table.partitions() if p.name == args.name), None)
            require(part is not None, f"missing partition {args.name}")
            print(part.number, part.start, part.sectors)
        elif args.action == "recover":
            require(args.current_backup is not None, "recover requires both current GPT regions")
            valid = []
            for path, last in ((args.current, None), (args.current_backup, table.last)):
                try:
                    candidate = read_copy(path.read_bytes(), last)
                except ValueError as error:
                    print(f"{path}: {error}", file=sys.stderr)
                    continue
                compare(table, candidate)
                if candidate.layout() == "stock":
                    require(table == candidate, "live stock GPT differs from the original")
                valid.append(candidate)
            require(valid, "neither live GPT copy verifies against the original disk")
        elif args.action == "compare":
            current = load(args.current, args.current_backup)
            compare(table, current)
            if args.exact:
                require(table == current, "GPT entries differ")
        else:
            rows = plan(table, args.mode, args.system_bytes, args.data_gib)
            if args.action == "plan":
                if args.rows:
                    for number, name, start, end in rows:
                        print(number, name, start, end - start + 1)
                else:
                    print_rows(rows, stream=sys.stderr)
                    print(command(table, rows))
            else:
                matches_plan(table, load(args.current, args.current_backup), rows)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"nabu-gpt: {error}\n")


if __name__ == "__main__":
    main()
