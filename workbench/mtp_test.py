#!/usr/bin/env python3
"""Drive the real MTP responder over its --stdio transport as an MTP host would."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
XFER = 128 * 1024


def utf16(text):
    if not text:
        return b"\0"
    units = text.encode("utf-16-le")
    return bytes([len(units) // 2 + 1]) + units + b"\0\0"


def read_string(data, at):
    n = data[at]
    at += 1
    if not n:
        return "", at
    text = data[at:at + 2 * (n - 1)].decode("utf-16-le")
    return text, at + 2 * n


class Responder:
    def __init__(self, binary, root):
        self.proc = subprocess.Popen([binary, "--stdio", root], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.tid = 0

    def close(self):
        self.proc.stdin.close()
        assert self.proc.wait(timeout=10) == 0

    def transfer(self):
        data = b""
        while True:
            head = self.proc.stdout.read(8)
            assert len(head) == 8, "responder stopped"
            length, flags = struct.unpack("<II", head)
            assert length <= XFER
            chunk = self.proc.stdout.read(length)
            assert len(chunk) == length
            data += chunk
            if flags & 1:
                return data
            assert length % 1024 == 0, "a transfer continued after a short packet"

    def command(self, code, *params, data=None, expect_data=False):
        self.tid += 1
        out = struct.pack("<IHHI", 12 + 4 * len(params), 1, code, self.tid) + b"".join(struct.pack("<I", p) for p in params)
        if data is not None:
            out += struct.pack("<IHHI", 12 + len(data), 2, code, self.tid) + data
        self.proc.stdin.write(out)
        self.proc.stdin.flush()
        payload = None
        response = self.transfer()
        if expect_data and struct.unpack_from("<H", response, 4)[0] == 2:
            length, kind, rcode, tid = struct.unpack_from("<IHHI", response)
            assert rcode == code and tid == self.tid and length == len(response), (rcode, length, len(response))
            payload = response[12:]
            response = self.transfer()
        length, kind, rc, tid = struct.unpack_from("<IHHI", response)
        assert kind == 3 and tid == self.tid and length == len(response)
        params = struct.unpack_from(f"<{(length - 12) // 4}I", response, 12)
        return rc, params, payload


def object_info(format_code, size, name, parent=0):
    return (struct.pack("<IHHI", 0x00010001, format_code, 0, size) + struct.pack("<HIIIIII", 0, 0, 0, 0, 0, 0, 0) +
            struct.pack("<IHII", parent, 1 if format_code == 0x3001 else 0, 0, 0) +
            utf16(name) + utf16("") + utf16("") + utf16(""))


def handles(payload):
    count = struct.unpack_from("<I", payload)[0]
    return list(struct.unpack_from(f"<{count}I", payload, 4))


def info_name(payload):
    return read_string(payload, 52)[0]


def main():
    with tempfile.TemporaryDirectory(prefix="hakios-mtp-") as work:
        work = Path(work)
        binary = work / "hakios-mtp"
        logs = work / "logs"
        logs.mkdir()
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                        f'-DHK_VAR_LOG_DIR="{logs}"', str(ROOT / "darwin/userland/hakios-mtp.c"), "-o", str(binary)], check=True)
        media = work / "Media"
        (media / "DCIM").mkdir(parents=True)
        big = bytes((i * 7) & 0xff for i in range(300000))
        (media / "DCIM" / "photo.jpg").write_bytes(big)
        edge = bytes(XFER - 12)
        (media / "edge.bin").write_bytes(edge)
        (media / "Привет.txt").write_text("hi")

        mtp = Responder(str(binary), str(media))
        rc, _, info = mtp.command(0x1001, expect_data=True)
        assert rc == 0x2001
        assert mtp.command(0x1007, 0x00010001, 0, 0xffffffff, expect_data=True)[0] == 0x2003
        assert mtp.command(0x1002, 1)[0] == 0x2001
        rc, _, ids = mtp.command(0x1004, expect_data=True)
        assert rc == 0x2001 and handles(ids) == [0x00010001]
        rc, _, storage = mtp.command(0x1005, 0x00010001, expect_data=True)
        assert rc == 0x2001 and read_string(storage, 26)[0] == "Internal storage"

        rc, _, root = mtp.command(0x1007, 0x00010001, 0, 0xffffffff, expect_data=True)
        names = {}
        for h in handles(root):
            rc, _, oi = mtp.command(0x1008, h, expect_data=True)
            assert rc == 0x2001
            names[info_name(oi)] = h
        assert set(names) == {"DCIM", "edge.bin", "Привет.txt"}, names
        assert mtp.command(0x1006, 0x00010001, 0, 0)[1] == (3,)

        rc, _, dcim = mtp.command(0x1007, 0x00010001, 0, names["DCIM"], expect_data=True)
        photo = handles(dcim)[0]
        rc, _, oi = mtp.command(0x1008, photo, expect_data=True)
        assert struct.unpack_from("<IHHI", oi) == (0x00010001, 0x3801, 0, len(big))
        assert struct.unpack_from("<I", oi, 38)[0] == names["DCIM"]
        assert mtp.command(0x1009, photo, expect_data=True)[2] == big
        assert mtp.command(0x1009, names["edge.bin"], expect_data=True)[2] == edge
        rc, params, part = mtp.command(0x101B, photo, 1000, 5000, expect_data=True)
        assert rc == 0x2001 and params == (5000,) and part == big[1000:6000]

        rc, params, _ = mtp.command(0x100C, 0x00010001, names["DCIM"], data=object_info(0x3001, 0, "Saved"))
        assert rc == 0x2001
        folder = params[2]
        assert (media / "DCIM" / "Saved").is_dir()

        upload = os.urandom(200000)
        rc, params, _ = mtp.command(0x100C, 0x00010001, folder, data=object_info(0x3000, len(upload), "new.bin"))
        assert rc == 0x2001 and params[1] == folder
        new = params[2]
        assert mtp.command(0x100D, data=upload)[0] == 0x2001
        assert (media / "DCIM" / "Saved" / "new.bin").read_bytes() == upload
        assert mtp.command(0x1009, new, expect_data=True)[2] == upload

        assert mtp.command(0x100C, 0x00010001, folder, data=object_info(0x3000, 1, "../x"))[0] == 0x201D

        assert mtp.command(0x9804, new, 0xDC07, data=utf16("renamed.bin"))[0] == 0x2001
        assert (media / "DCIM" / "Saved" / "renamed.bin").exists()
        rc, _, value = mtp.command(0x9803, new, 0xDC07, expect_data=True)
        assert read_string(value, 0)[0] == "renamed.bin"

        assert mtp.command(0x1019, new, 0x00010001, 0xffffffff)[0] == 0x2001
        assert (media / "renamed.bin").read_bytes() == upload
        rc, _, oi = mtp.command(0x1008, new, expect_data=True)
        assert info_name(oi) == "renamed.bin" and struct.unpack_from("<I", oi, 38)[0] == 0

        assert mtp.command(0x1019, names["DCIM"], 0x00010001, folder)[0] == 0x201A
        assert mtp.command(0x100B, names["DCIM"], 0)[0] == 0x2001
        assert not (media / "DCIM").exists()
        assert mtp.command(0x1008, photo, expect_data=False)[0] == 0x2009
        (media / "HakiOS Logs").mkdir()
        (logs / "oslog-1.log").write_bytes(big)
        (logs / "console-4.log").write_bytes(edge)
        (logs / "secret").write_bytes(big)
        (logs / "boot-1.log").symlink_to(logs / "secret")
        root = handles(mtp.command(0x1007, 0x00010001, 0, 0xffffffff, expect_data=True)[2])
        folder = next(h for h in root if info_name(mtp.command(0x1008, h, expect_data=True)[2]) == "HakiOS Logs")
        children = handles(mtp.command(0x1007, 0x00010001, 0, folder, expect_data=True)[2])
        assert len(children) == 2
        for h, content in zip(children, (big, edge)):
            assert mtp.command(0x1009, h, expect_data=True)[2] == content
            assert mtp.command(0x100B, h, 0)[0] == 0x200F
            assert mtp.command(0x1019, h, 0x00010001, 0xffffffff)[0] == 0x200F
            assert mtp.command(0x9804, h, 0xDC07, data=utf16("oops"))[0] == 0x200F
        assert mtp.command(0x9999)[0] == 0x2005
        assert mtp.command(0x1003)[0] == 0x2001
        mtp.close()
    print("mtp responder tests passed")


if __name__ == "__main__":
    main()
