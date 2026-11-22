#!/usr/bin/env python3
"""Bridge the resident xnuloader's Ethernet rings to a Linux TAP interface."""
import argparse
from array import array
from collections import deque
from contextlib import ExitStack, contextmanager
import fcntl
from itertools import islice
import os
from pathlib import Path
import re
import select
import signal
import struct
import subprocess
import time

SLOTS = 256
BATCH_FRAMES = 128
MIN_FRAME = 14
MAX_FRAME = 1514
HEADER = struct.Struct("<HHHH")
DATA, STOP, ERROR = range(3)
WIRE_MAX = HEADER.size + BATCH_FRAMES * (2 + MAX_FRAME) + 1
USB_BUFFER = (WIRE_MAX + 1023) & ~1023
ETHERNET_MTU = MAX_FRAME - MIN_FRAME
TABLET_MAC = bytes.fromhex("02484b770002")
HOST_MAC = bytes.fromhex("02484b770001")
TABLET_IP = bytes((10, 77, 0, 2))
HOST_IP = bytes((10, 77, 0, 1))
BROADCAST = b"\xff" * 4
COOKIE = bytes.fromhex("63825363")


def encode(frames, op=DATA):
    batch = array("B", HEADER.pack(len(frames), 0, 0, op))
    for frame in frames:
        batch.frombytes(struct.pack("<H", len(frame)))
        batch.frombytes(frame)
    if len(batch) % 64 == 0:
        batch.append(0)
    return batch


def decode(batch):
    if not HEADER.size <= len(batch) <= WIRE_MAX:
        raise ValueError("invalid USB Ethernet message size")
    count, accepted, credits, op = HEADER.unpack_from(batch)
    if count > BATCH_FRAMES:
        raise ValueError("too many Ethernet frames")
    frames = []
    offset = HEADER.size
    for _ in range(count):
        if len(batch) - offset < 2:
            raise ValueError("truncated Ethernet frame length")
        length, = struct.unpack_from("<H", batch, offset)
        offset += 2
        if not MIN_FRAME <= length <= MAX_FRAME or offset + length > len(batch):
            raise ValueError("invalid Ethernet frame length")
        frames.append(bytes(batch[offset:offset + length]))
        offset += length
    if offset % 64 == 0 and offset + 1 == len(batch) and batch[offset] == 0:
        offset += 1
    elif offset % 64 == 0:
        raise ValueError("missing USB Ethernet pad")
    if offset != len(batch):
        raise ValueError("trailing USB Ethernet data")
    return op, accepted, credits, frames


def checksum(header):
    total = sum(struct.unpack(f"!{len(header) // 2}H", header))
    total = (total & 0xffff) + (total >> 16)
    return (~((total & 0xffff) + (total >> 16))) & 0xffff


def dhcp_options(data):
    options = {}
    offset = 0
    while offset < len(data):
        code = data[offset]
        offset += 1
        if code == 0:
            continue
        if code == 255:
            return options
        if offset == len(data) or offset + 1 + data[offset] > len(data):
            return {}
        length = data[offset]
        offset += 1
        options[code] = data[offset:offset + length]
        offset += length
    return {}


def dhcp_reply(frame):
    """Answer DISCOVER and REQUEST for the tablet's fixed MAC and lease."""
    if frame[6:14] != TABLET_MAC + b"\x08\x00" or len(frame) < 42:
        return None
    ip = frame[14:]
    ihl = 4 * (ip[0] & 15)
    total, = struct.unpack_from("!H", ip, 2)
    if (ip[0] >> 4 != 4 or ihl < 20 or ip[9] != 17 or
            (ip[6] & 0x3f) or ip[7] or not ihl + 8 <= total <= len(ip)):
        return None
    source, dest, length = struct.unpack_from("!HHH", ip, ihl)
    if (source, dest) != (68, 67) or not 248 <= length <= total - ihl:
        return None
    request = ip[ihl + 8:ihl + length]
    if (request[:3] != b"\x01\x01\x06" or request[24:28] != bytes(4) or
            request[28:34] != TABLET_MAC or request[236:240] != COOKIE):
        return None
    options = dhcp_options(request[240:])
    kind = options.get(53)
    current = request[12:16]
    if kind == b"\x01":
        reply_type = 2
    elif kind == b"\x03" and options.get(54, HOST_IP) == HOST_IP:
        reply_type = 5 if options.get(50, current) == TABLET_IP else 6
    else:
        return None

    bootp = bytearray(240)
    bootp[:3] = b"\x02\x01\x06"
    bootp[4:8] = request[4:8]
    bootp[10:12] = request[10:12]
    bootp[28:34] = TABLET_MAC
    bootp[236:] = COOKIE
    options = bytes((53, 1, reply_type, 54, 4)) + HOST_IP
    destination, mac = BROADCAST, b"\xff" * 6
    if reply_type != 6:
        bootp[16:20] = TABLET_IP
        options += b"\x01\x04\xff\xff\xff\x00"   # /24
        options += b"\x03\x04" + HOST_IP              # default route
        options += b"\x06\x04\x01\x01\x01\x01"   # DNS
        options += b"\x33\x04" + struct.pack("!I", 3600)
        if current == TABLET_IP and not (request[10] & 0x80):
            bootp[12:16] = current
            destination, mac = TABLET_IP, TABLET_MAC
    payload = bytes(bootp) + options + b"\xff"
    payload = payload.ljust(300, b"\0")
    udp = struct.pack("!HHHH", 67, 68, 8 + len(payload), 0)
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp) + len(payload),
                     0, 0, 64, 17, 0, HOST_IP, destination)
    ip = ip[:10] + struct.pack("!H", checksum(ip)) + ip[12:]
    return reply_type, mac + HOST_MAC + b"\x08\x00" + ip + udp + payload


class Loader:
    def __init__(self, device):
        self.device = device
        self.rx_buffer = array("B", [0]) * USB_BUFFER
        self.credits = 0

    def write(self, data):
        if self.device.write(0x01, data, timeout=1000) != len(data):
            raise OSError("short USB write")

    def start(self):
        self.write(b"oem net-start 2")
        reply = bytes(self.device.read(0x81, 64, timeout=1000))
        if reply == b"FAILusbnet not ready":
            return False
        if reply != b"OKAYHKN2":
            raise OSError(f"net-start 2: {reply!r}")
        # The first exchange fetches credits and any frames already queued.
        self.credits = 0
        return True

    def exchange(self, frames, op=DATA):
        self.write(encode(frames, op))
        size = self.device.read(0x81, self.rx_buffer, timeout=1000)
        reply_op, accepted, credits, incoming = decode(memoryview(self.rx_buffer)[:size])
        if reply_op == ERROR:
            raise OSError("loader rejected the USB Ethernet request")
        if reply_op != op or accepted > len(frames) or accepted + credits > SLOTS:
            raise OSError("invalid USB Ethernet acknowledgement")
        if op == STOP and (accepted or credits or incoming):
            raise OSError("invalid USB Ethernet stop reply")
        self.credits = credits
        return incoming, accepted


@contextmanager
def open_loader(serial):
    import usb.core
    import usb.util

    devices = [device for device in usb.core.find(find_all=True, idVendor=0x18d1, idProduct=0xd00d)
               if device.serial_number == serial]
    if len(devices) != 1:
        raise OSError(f"expected one loader with serial {serial!r}, found {len(devices)}")
    device = devices[0]
    with ExitStack() as cleanup:
        cleanup.callback(usb.util.dispose_resources, device)
        usb.util.claim_interface(device, 0)
        yield Loader(device)


def command(*args):
    subprocess.run(args, check=True)


def cleanup_rule(table, chain, rule):
    result = subprocess.run(("iptables", "-w", "-t", table, "-D", chain, *rule))
    if result.returncode:
        print(f"usbnet-host: failed to remove {table}/{chain} rule", flush=True)


@contextmanager
def open_tap(name, uplink):
    if Path(f"/sys/class/net/{name}").exists():
        raise OSError(f"{name} already exists")
    mtu = min(ETHERNET_MTU, int(Path(f"/sys/class/net/{uplink}/mtu").read_text()))
    with ExitStack() as cleanup:
        fd = os.open("/dev/net/tun", os.O_RDWR | os.O_NONBLOCK)
        cleanup.callback(os.close, fd)
        fcntl.ioctl(fd, 0x400454ca, struct.pack("16sH22x", name.encode(), 0x1002))
        # DHCP and NAT on this link provide IPv4 only. Keep the TAP out of IPv6
        # router discovery, even when the host has IPv6 enabled elsewhere.
        disable_ipv6 = Path(f"/proc/sys/net/ipv6/conf/{name}/disable_ipv6")
        if disable_ipv6.exists():
            disable_ipv6.write_text("1\n")
        command("ip", "link", "set", "dev", name, "address", HOST_MAC.hex(":"),
                "mtu", str(mtu), "up")
        command("ip", "-4", "addr", "add", "10.77.0.1/24", "dev", name)
        outgoing = ("-i", name, "-o", uplink, "-s", "10.77.0.2/32")
        incoming = ("-i", uplink, "-o", name, "-d", "10.77.0.2/32")
        syn = ("-p", "tcp", "--tcp-flags", "SYN,RST", "SYN")
        clamp = ("TCPMSS", "--clamp-mss-to-pmtu")
        # Clamp the tablet's SYN (downloads) and the server's SYN-ACK (uploads).
        # The TAP MTU also bounds the inbound route when the reverse route lookup
        # uses a different policy route from the packet's actual WARP uplink.
        rules = (
            ("mangle", "FORWARD", (*outgoing, *syn), clamp),
            ("mangle", "FORWARD", (*incoming, *syn), clamp),
            ("filter", "FORWARD", outgoing, ("ACCEPT",)),
            ("filter", "FORWARD", (*incoming, "-m", "conntrack",
                                   "--ctstate", "ESTABLISHED,RELATED"), ("ACCEPT",)),
            ("nat", "POSTROUTING", ("-o", uplink, "-s", "10.77.0.2/32"), ("MASQUERADE",)),
        )
        for table, chain, match, target in rules:
            rule = (*match, "-m", "comment", "--comment", f"hakios-usbnet:{name}",
                    "-j", *target)
            command("iptables", "-w", "-t", table, "-I", chain, "1", *rule)
            cleanup.callback(cleanup_rule, table, chain, rule)
        forwarding = Path("/proc/sys/net/ipv4/ip_forward")
        previous = forwarding.read_text()
        if previous.strip() != "1":
            forwarding.write_text("1\n")
            cleanup.callback(forwarding.write_text, previous)
        print(f"usbnet-host: {name} 10.77.0.1/24 MTU {mtu}, NAT via {uplink}", flush=True)
        yield fd


def bridge(loader, tap, stopping):
    deadline = time.monotonic() + 60
    while not stopping():
        if loader.start():
            break
        if time.monotonic() >= deadline:
            raise OSError("timed out waiting for en1 to attach")
        time.sleep(0.02)
    else:
        return

    pending = deque()
    up = down = up_bytes = down_bytes = drops = 0
    prev_up = prev_down = 0
    last_report = last_work = time.monotonic()
    while not stopping():
        while len(pending) < SLOTS:
            try:
                frame = os.read(tap, MAX_FRAME + 1)
            except BlockingIOError:
                break
            if MIN_FRAME <= len(frame) <= MAX_FRAME:
                pending.append((frame, None))

        limit = min(loader.credits, BATCH_FRAMES)
        frames, accepted = loader.exchange([frame for frame, _ in islice(pending, limit)])
        for _ in range(accepted):
            frame, kind = pending.popleft()
            if kind == 5:
                print("usbnet-host: DHCP ACK 10.77.0.2/24 via 10.77.0.1 DNS 1.1.1.1", flush=True)
            down += 1
            down_bytes += len(frame)
        for frame in frames:
            reply = dhcp_reply(frame)
            if reply is not None:
                kind, response = reply
                if len(pending) < SLOTS + BATCH_FRAMES:
                    pending.append((response, kind))
                continue
            try:
                os.write(tap, frame)
                up += 1
                up_bytes += len(frame)
            except BlockingIOError:
                drops += 1

        now = time.monotonic()
        if frames or accepted:
            last_work = now
        interval = now - last_report
        if interval >= 10:
            print(f"usbnet-host: frames tablet->host={up} host->tablet={down} "
                  f"bytes={up_bytes}/{down_bytes} "
                  f"MB/s={(up_bytes - prev_up) / interval / 1e6:.2f}/"
                  f"{(down_bytes - prev_down) / interval / 1e6:.2f} "
                  f"TAP drops={drops}", flush=True)
            last_report, prev_up, prev_down = now, up_bytes, down_bytes
        if not (frames or accepted or (pending and loader.credits)) and not stopping():
            # TAP readability wakes outbound traffic. Briefly poll at full
            # speed after progress, then back off when the link goes quiet.
            quiet = now - last_work
            if quiet >= 0.002:
                wait = 0.00025 if quiet < 0.05 else 0.002
                select.select([tap] if len(pending) < SLOTS else [], [], [], wait)

    loader.exchange([], STOP)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--uplink", required=True, help="Linux Internet interface")
    parser.add_argument("--tap", default="hkusb0", help="name for the new TAP (default hkusb0)")
    parser.add_argument("--serial", default="xnuloader", help="USB serial (default xnuloader)")
    args = parser.parse_args()
    if os.geteuid() != 0:
        parser.error("run with sudo")
    for name in (args.tap, args.uplink):
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,14}", name):
            parser.error(f"invalid interface name {name!r}")
    if args.tap == args.uplink or not Path(f"/sys/class/net/{args.uplink}").exists():
        parser.error("--uplink must name an existing interface other than the TAP")

    stopping = False

    def stop(_signum, _frame):
        nonlocal stopping
        # Finish the bulk exchange and close the session before releasing interface 0.
        stopping = True

    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)
    try:
        with open_loader(args.serial) as loader, open_tap(args.tap, args.uplink) as tap:
            bridge(loader, tap, lambda: stopping)
    except KeyboardInterrupt:
        return 0
    except (ImportError, OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.exit(1, f"usbnet-host: {exc}\n")


if __name__ == "__main__":
    raise SystemExit(main())
