import gzip
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from uuid import UUID
from zlib import crc32


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("nabu_gpt", ROOT / "tools/nabu-gpt.py")
gpt = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = gpt
SPEC.loader.exec_module(gpt)
SECTOR = gpt.SECTOR
WINDOW = gpt.WINDOW


def header(last, guid, entries, backup=False):
    own, other, array = (last, 1, last - 2) if backup else (1, last, 2)
    data = bytearray(gpt.HEADER.pack(b"EFI PART", 0x10000, gpt.HEADER.size, 0, 0,
                                     own, other, 4, last - 3, guid, array, 64, 128, crc32(entries)))
    struct.pack_into("<I", data, 16, crc32(data))
    return data.ljust(SECTOR, b"\0")


def stock_primary():
    if os.environ.get("NABU_GPT_DUMP"):
        return Path(os.environ["NABU_GPT_DUMP"]).read_bytes()
    entries = bytearray()
    for number, line in enumerate((ROOT / "workbench/nabu-gpt-layout.txt").read_text().splitlines(), 1):
        kind, first, last, attrs, name = line.split()
        entries += gpt.ENTRY.pack(bytes.fromhex(kind), UUID(int=number).bytes_le,
                                  int(first), int(last), int(attrs, 16), name.encode("utf-16le"))
    last = 30670847
    mbr = bytearray(SECTOR)
    mbr[450] = 0xEE
    struct.pack_into("<II", mbr, 454, 1, last)
    mbr[510:512] = b"\x55\xaa"
    entries = entries.ljust(gpt.TABLE_SIZE, b"\0")
    return bytes(mbr) + header(last, UUID(int=0x100).bytes_le, entries) + entries + bytes(2 * SECTOR)


class GPTTest(unittest.TestCase):
    def setUp(self):
        self.primary = stock_primary()
        self.table = gpt.read_copy(self.primary)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        self.disk = self.directory / "sda.gpt"
        self.disk.write_bytes(self.primary)
        self.backup = self.directory / "sda-backup.gpt"
        self.backup.write_bytes(self.secondary(self.table.entries))

    def secondary(self, entries):
        return bytes(3 * SECTOR) + entries + header(self.table.last, self.table.guid, entries, backup=True)

    def updated(self, rows):
        result = bytearray(self.table.entries)
        for number, name, first, end in rows:
            guid = self.table.partitions()[30].guid if name == "userdata" else UUID(int=0x100 + number)
            gpt.ENTRY.pack_into(result, (number - 1) * 128, gpt.USER_TYPE.bytes_le, guid.bytes_le,
                                first, end, 0, name.encode("utf-16le"))
        return bytes(result)

    def test_copies_and_stock(self):
        table = gpt.load(self.disk, self.backup)
        self.assertEqual(table.layout(), "stock")
        self.assertEqual(len(table.partitions()), 31)
        self.assertEqual(table.partitions()[-1].start, 2654272)
        self.assertEqual(table.partitions()[-1].end, 30670844)
        self.disk.write_bytes(self.primary + self.backup.read_bytes())
        self.assertEqual(gpt.load(self.disk), table)
        with os.fdopen(os.memfd_create("nabu-gpt-test"), "w+b") as disk:
            disk.write(self.primary)
            disk.seek((table.last + 1) * SECTOR - WINDOW)
            disk.write(self.backup.read_bytes())
            disk.flush()
            self.assertEqual(gpt.load(Path(f"/proc/self/fd/{disk.fileno()}")), table)

    def small_table(self, array=None):
        entries = bytearray(self.table.entries[:32 * 128])
        struct.pack_into("<Q", entries, 30 * 128 + 40, self.table.last - 5)
        last, guid = self.table.last, self.table.guid

        def sealed(own, other, at):
            data = bytearray(gpt.HEADER.pack(b"EFI PART", 0x10000, gpt.HEADER.size, 0, 0, own, other, 6, last - 5,
                                             guid, at, 32, 128, crc32(entries)))
            struct.pack_into("<I", data, 16, crc32(data))
            return bytes(data).ljust(SECTOR, b"\0")

        self.disk.write_bytes(self.primary[:SECTOR] + sealed(1, last, 2) + entries + bytes(3 * SECTOR))
        self.backup.write_bytes(b"u" * SECTOR + entries + bytes(3 * SECTOR) + sealed(last, 1, array or last - 4))

    def test_table_of_32_entries(self):
        for array in (None, 2):
            self.small_table(array)
            table = gpt.load(self.disk, self.backup)
            self.assertEqual((table.layout(), table.slots, table.last - table.last_usable), ("stock", 32, 5))
        rows = gpt.plan(table, "replace", 8 << 30, 0)
        self.assertEqual([row[0] for row in rows], [31, 32])
        self.assertLessEqual(rows[-1][3], table.last_usable)
        with self.assertRaisesRegex(ValueError, "room for 32 partitions"):
            gpt.plan(table, "dual", 8 << 30, 24)
        for path, offset in ((self.disk, 2 * SECTOR), (self.backup, SECTOR)):
            good = path.read_bytes()
            broken = bytearray(good)
            broken[offset] ^= 1
            path.write_bytes(broken)
            with self.assertRaisesRegex(ValueError, "CRC"):
                gpt.load(self.disk, self.backup)
            path.write_bytes(good)

    def test_backup_patched_by_a_slot_switch(self):
        good = self.backup.read_bytes()

        def switched(at):
            region = bytearray(good)
            region[SECTOR:SECTOR + 16] = b"x" * 16
            region[3 * SECTOR + at] ^= 1
            sealed = header(self.table.last, self.table.guid, bytes(region[SECTOR:3 * SECTOR]), backup=True)
            return bytes(region[:5 * SECTOR]) + sealed

        self.backup.write_bytes(switched(23 * 128 + 48))
        self.assertEqual(gpt.load(self.disk, self.backup), self.table)
        for at in (23 * 128 + 32, 30 * 128 + 40, 22 * 128):
            self.backup.write_bytes(switched(at))
            with self.assertRaisesRegex(ValueError, "CRC"):
                gpt.load(self.disk, self.backup)

    def test_checksums_in_each_copy(self):
        for path, offsets in ((self.disk, (SECTOR + 16, 2 * SECTOR)), (self.backup, (5 * SECTOR + 16, 3 * SECTOR))):
            good = path.read_bytes()
            for offset in offsets:
                with self.subTest(path=path.name, offset=offset):
                    broken = bytearray(good)
                    broken[offset] ^= 1
                    path.write_bytes(broken)
                    with self.assertRaisesRegex(ValueError, "CRC"):
                        gpt.load(self.disk, self.backup)
            path.write_bytes(good)

    def test_protected_entries_include_guid_and_attributes(self):
        for offset in (16, 48):
            updated = bytearray(self.table.entries)
            updated[offset] ^= 1
            changed = gpt.GPT(self.table.last, self.table.last_usable, self.table.guid, bytes(updated))
            with self.assertRaisesRegex(ValueError, "entries 1–30 changed"):
                gpt.compare(self.table, changed)
            self.backup.write_bytes(self.secondary(changed.entries))
            with self.assertRaisesRegex(ValueError, "copies disagree"):
                gpt.load(self.disk, self.backup)

    def test_unexpected_layout_refused(self):
        updated = bytearray(self.table.entries)
        updated[56] ^= 1
        foreign = gpt.GPT(self.table.last, self.table.last_usable, self.table.guid, bytes(updated))
        with self.assertRaisesRegex(ValueError, "stock nabu layout"):
            foreign.layout()
        with self.assertRaisesRegex(ValueError, "leave at least 4 GiB"):
            gpt.plan(self.table, "dual", 8 << 30, 107)
        with self.assertRaisesRegex(ValueError, "multiple of 4096"):
            gpt.plan(self.table, "replace", 123, 0)

    def test_stock_accepts_swapped_vbmeta_slot_types(self):
        entries = bytearray(self.table.entries)
        a, b = (index * 128 for index in gpt.SLOT_ENTRIES)
        entries[a:a + 16], entries[b:b + 16] = entries[b:b + 16], entries[a:a + 16]
        slot_a = gpt.GPT(self.table.last, self.table.last_usable, self.table.guid, bytes(entries))
        self.assertEqual(slot_a.layout(), "stock")
        entries[a] ^= 1
        broken = gpt.GPT(self.table.last, self.table.last_usable, self.table.guid, bytes(entries))
        with self.assertRaisesRegex(ValueError, "stock nabu layout"):
            broken.layout()

    def test_plan_and_readback(self):
        for mode, system_number in (("dual", 32), ("replace", 31)):
            with self.subTest(mode=mode):
                size = (8 << 30) + SECTOR
                rows = gpt.plan(self.table, mode, size, 24)
                self.assertIn(f"--change-name={system_number}:hakios_system", gpt.command(self.table, rows))
                _, _, first, last = rows[-2]
                self.assertEqual((last - first + 1) * SECTOR, (8 << 30) + (513 << 20))
                if mode == "dual":
                    self.assertEqual((rows[-1][3] - rows[-1][2] + 1) * SECTOR, 24 << 30)
                    self.assertIn(f"--partition-guid=31:{self.table.partitions()[30].guid}", gpt.command(self.table, rows))
                else:
                    self.assertGreaterEqual(self.table.last_usable - rows[-1][3], 2)
                entries = self.updated(rows)
                self.disk.write_bytes(self.primary[:SECTOR] + header(self.table.last, self.table.guid, entries)
                                      + entries + bytes(2 * SECTOR))
                self.backup.write_bytes(self.secondary(entries))
                found = gpt.load(self.disk, self.backup)
                self.assertEqual(found.layout(), mode)
                gpt.matches_plan(self.table, found, rows)
                with self.assertRaisesRegex(ValueError, "differs from the plan"):
                    gpt.matches_plan(self.table, found, gpt.plan(self.table, mode, size + (1 << 20), 24))

    def test_dry_runs_do_not_execute_device_tools(self):
        for command in ("adb", "fastboot"):
            executable = self.directory / command
            executable.write_text("#!/bin/sh\nprintf 'unexpected device call\\n' >&2\nexit 91\n")
            executable.chmod(0o755)
        env = {**os.environ, "PATH": f"{self.directory}:{os.environ['PATH']}"}
        for mode, system_number in (("dual", 32), ("replace", 31)):
            backup = self.directory / mode
            result = subprocess.run(
                ["bash", str(ROOT / "get-hakios.sh"), "--dir", str(ROOT), "--dry-run",
                 "--method", mode, "--serial", "nabu-test", "--backup", str(backup),
                 "--gpt-primary", str(self.disk), "--gpt-backup", str(self.backup),
                 "--system-bytes", str(8 << 30), "--boot", "flash" if mode == "replace" else "ram"],
                env=env, capture_output=True, text=True, check=True,
            )
            self.assertIn(f"--change-name={system_number}:hakios_system", result.stderr)
            self.assertEqual("mkfs.f2fs" in result.stderr, mode == "dual")
            self.assertEqual("flash boot_b" in result.stderr, mode == "replace")
            self.assertNotIn("unexpected device call", result.stderr)
            self.assertFalse(backup.exists())

    def test_restore_dry_run_bounds(self):
        (self.directory / "primary.gpt").write_bytes(self.primary)
        (self.directory / "backup.gpt").write_bytes(self.backup.read_bytes())
        (self.directory / "slot").write_text("a\n")
        (self.directory / "flashed-slot").write_text("b\n")
        command = ["bash", str(ROOT / "scripts/hakios-restore.sh"), "--dry-run",
                   "--serial", "nabu-test", "--backup", str(self.directory)]
        result = subprocess.run(command, capture_output=True, text=True, check=True)
        self.assertIn("bs=4096 skip=3 count=3", result.stderr)
        self.assertIn(f"seek={self.table.last - 2}", result.stderr)
        self.assertIn("bs=4096 skip=0 count=4", result.stderr)
        self.assertIn("boot_b.bin", result.stderr)
        self.assertIn("set_active a", result.stderr)
        self.small_table()
        (self.directory / "primary.gpt").write_bytes(self.disk.read_bytes())
        (self.directory / "backup.gpt").write_bytes(self.backup.read_bytes())
        result = subprocess.run(command, capture_output=True, text=True, check=True)
        self.assertIn("bs=4096 skip=1 count=5", result.stderr)
        self.assertIn(f"seek={self.table.last - 4}", result.stderr)

    def test_restore_checks_surviving_copy_and_refuses_foreign_layout(self):
        current = self.directory / "current.gpt"
        secondary = self.directory / "current-backup.gpt"
        command = [
            sys.executable, SPEC.origin, "recover", str(self.disk), "--backup", str(self.backup),
            str(current), "--current-backup", str(secondary),
        ]
        current.write_bytes(bytes(WINDOW))
        secondary.write_bytes(self.backup.read_bytes())
        self.assertEqual(subprocess.run(command, capture_output=True).returncode, 0)
        extra = bytearray(self.table.entries)
        gpt.ENTRY.pack_into(extra, 30 * 128, gpt.USER_TYPE.bytes_le, UUID(int=99).bytes_le,
                            2654272, 30670844, 0, "other_system".encode("utf-16le"))
        current.write_bytes(self.primary[:SECTOR] + header(self.table.last, self.table.guid, extra)
                            + extra + bytes(2 * SECTOR))
        result = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unexpected partitions after entry 30", result.stderr)

    def test_boot_image_preflight(self):
        system = self.directory / "system.fixture"
        boot = self.directory / "boot.fixture"
        system.write_bytes(bytes(32) + b"NXSB" + bytes(SECTOR - 36))
        for loader, valid in ((b"MZhakios_system\0hakios_data\0", True), (b"MZsuper\0userdata\0", False)):
            body = struct.pack("<16sII", b"loader.efi", len(loader), 0) + loader
            body += bytes(-len(loader) % 16 + 24)
            payload = b"XNUP" + struct.pack("<I", len(body)) + body
            kernel = gzip.compress(payload)
            header = bytearray(2048)
            struct.pack_into("<8sI", header, 0, b"ANDROID!", len(kernel))
            struct.pack_into("<I", header, 36, len(header))
            boot.write_bytes(header + kernel)
            result = subprocess.run(
                ["bash", "-eu", "-c", '''
                    source "$1"
                    die() { printf '%s\\n' "$*" >&2; exit 1; }
                    hp_tool=$2 hp_system=$3 hp_boot=$4
                    hp_check_images
                ''', "_", str(ROOT / "scripts/hakios-partition.sh"), str(SPEC.origin), str(system), str(boot)],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode == 0, valid, result.stderr)


if __name__ == "__main__":
    unittest.main()
