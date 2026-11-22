#!/usr/bin/env python3
"""Host-only USB Ethernet tests. No USB device, TAP, or privilege needed."""
from array import array
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("usbnet_host", HERE.parent / "usbnet-host.py")
net = importlib.util.module_from_spec(spec)
spec.loader.exec_module(net)


def dhcp_request(kind, options=b"", current=bytes(4)):
    bootp = bytearray(240)
    bootp[:3] = bytes((1, 1, 6))
    bootp[4:8] = b"TEST"
    bootp[12:16] = current
    bootp[28:34] = net.TABLET_MAC
    bootp[236:] = net.COOKIE
    data = bytes(bootp) + bytes((53, 1, kind)) + options + b"\xff"
    udp = struct.pack("!HHHH", 68, 67, 8 + len(data), 0)
    header = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp) + len(data),
                         0, 0, 64, 17, 0, current, net.BROADCAST)
    return b"\xff" * 6 + net.TABLET_MAC + b"\x08\x00" + header + udp + data


class USB:
    def __init__(self, replies):
        self.replies = iter(replies)
        self.writes = []

    def write(self, endpoint, data, timeout):
        assert endpoint == 1
        self.writes.append(bytes(data))
        return len(data)

    def read(self, endpoint, length, timeout):
        assert endpoint == 0x81
        data = next(self.replies)
        if isinstance(length, array):
            assert len(data) <= len(length)
            length[:len(data)] = array("B", data)
            return len(data)
        assert len(data) <= length
        return data


class Tests(unittest.TestCase):
    def test_loader(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "usbnet-loader"
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            str(HERE / "usbnet-loader.c"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_framing(self):
        frames = [b"\xaa" * net.MAX_FRAME] * net.BATCH_FRAMES
        batch = net.encode(frames)
        self.assertEqual(len(batch), net.WIRE_MAX - 1)
        self.assertEqual(net.decode(batch), (net.DATA, 0, 0, frames))
        padded = net.encode([bytes(54)])
        self.assertEqual(len(padded), 65)
        self.assertEqual(padded[64], 0)
        for invalid in (batch[:-1], batch + batch, b"\x01", padded[:-1],
                        bytes(padded[:-1]) + b"\xff"):
            with self.assertRaises(ValueError):
                net.decode(invalid)

    def test_session(self):
        frames = [bytes(14), bytes(1514)]
        batch = net.encode(frames)
        batch[2:6] = array("B", struct.pack("<HH", 1, 0))
        stop = net.encode([], net.STOP)
        device = USB([b"FAILusbnet not ready", b"OKAYHKN2", batch, stop])
        loader = net.Loader(device)
        self.assertFalse(loader.start())
        self.assertTrue(loader.start())
        self.assertEqual(loader.exchange(frames), (frames, 1))
        self.assertEqual(loader.credits, 0)
        self.assertEqual(loader.exchange([], net.STOP), ([], 0))
        self.assertEqual(device.writes, [b"oem net-start 2"] * 2 + [bytes(net.encode(frames)), bytes(stop)])
        with self.assertRaises(ValueError):
            net.Loader(USB([batch[:-1]])).exchange(frames)
        for bad_reply in (net.HEADER.pack(0, 0, 0, net.ERROR),
                          net.HEADER.pack(0, 0, net.SLOTS + 1, net.DATA),
                          net.HEADER.pack(0, 3, 0, net.DATA)):
            with self.assertRaises(OSError):
                net.Loader(USB([bad_reply])).exchange(frames)

    def test_dhcp(self):
        kind, response = net.dhcp_reply(dhcp_request(1))
        self.assertEqual(kind, 2)
        self.assertEqual(response[:14], b"\xff" * 6 + net.HOST_MAC + b"\x08\x00")
        self.assertEqual(net.checksum(response[14:34]), 0)
        self.assertEqual(response[46:50], b"TEST")
        self.assertEqual(response[58:62], net.TABLET_IP)
        self.assertEqual(response[70:76], net.TABLET_MAC)
        request = dhcp_request(3, b"\x32\x04" + net.TABLET_IP + b"\x36\x04" + net.HOST_IP)
        kind, response = net.dhcp_reply(request)
        self.assertEqual(kind, 5)
        options = net.dhcp_options(response[282:])
        self.assertEqual(options[1], b"\xff\xff\xff\x00")
        self.assertEqual(options[3], net.HOST_IP)
        self.assertEqual(options[6], b"\x01" * 4)
        self.assertEqual(net.dhcp_reply(dhcp_request(3, b"\x32\x04" + net.HOST_IP))[0], 6)
        self.assertIsNone(net.dhcp_reply(dhcp_request(3, b"\x36\x04" + net.TABLET_IP)))
        self.assertIsNone(net.dhcp_reply(request[:-1]))
        self.assertEqual(net.dhcp_reply(dhcp_request(3, current=net.TABLET_IP))[1][:6], net.TABLET_MAC)

    def test_tunnel_mss_rules_and_cleanup(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            paths = {
                "/sys/class/net/CloudflareWARP/mtu": "1300\n",
                "/proc/sys/net/ipv6/conf/hkusb0/disable_ipv6": "0\n",
                "/proc/sys/net/ipv4/ip_forward": "0\n",
            }
            for path, value in paths.items():
                target = root / path.lstrip("/")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(value)
            with patch.object(net, "Path", side_effect=lambda path: root / path.lstrip("/")), \
                    patch.object(net.os, "open", return_value=42), patch.object(net.os, "close"), \
                    patch.object(net.fcntl, "ioctl"), patch.object(net, "command") as command, \
                    patch.object(net, "cleanup_rule") as cleanup:
                with net.open_tap("hkusb0", "CloudflareWARP") as fd:
                    self.assertEqual(fd, 42)
                    command.assert_any_call("ip", "link", "set", "dev", "hkusb0", "address",
                                            net.HOST_MAC.hex(":"), "mtu", "1300", "up")
                    for path in list(paths)[1:]:
                        self.assertEqual((root / path.lstrip("/")).read_text(), "1\n")

            call = unittest.mock.call
            syn_clamp = ("-p", "tcp", "--tcp-flags", "SYN,RST", "SYN", "-m", "comment",
                         "--comment", "hakios-usbnet:hkusb0", "-j", "TCPMSS", "--clamp-mss-to-pmtu")
            for match in (("-i", "hkusb0", "-o", "CloudflareWARP", "-s", "10.77.0.2/32"),
                          ("-i", "CloudflareWARP", "-o", "hkusb0", "-d", "10.77.0.2/32")):
                command.assert_any_call("iptables", "-w", "-t", "mangle", "-I", "FORWARD", "1",
                                        *match, *syn_clamp)
            inserts = [entry.args for entry in command.call_args_list if entry.args[0] == "iptables"]
            self.assertEqual(cleanup.call_args_list,
                             [call(args[3], args[5], args[7:]) for args in reversed(inserts)])
            self.assertEqual((root / "proc/sys/net/ipv4/ip_forward").read_text(), "0\n")

    def test_bridge_keeps_pending_frames_in_order(self):
        a, b = bytes(60), bytes(61)
        loader = unittest.mock.Mock(credits=0)

        def exchange(_frames, op=net.DATA):
            if op == net.STOP:
                return [], 0
            index = loader.exchange.call_count
            loader.credits = 1 if index < 3 else 0
            return ([a], 0) if index == 1 else ([], 1)

        loader.exchange.side_effect = exchange
        with patch.object(net.os, "read", side_effect=[a, b] + [BlockingIOError] * 3), \
                patch.object(net.os, "write") as write:
            net.bridge(loader, 42, lambda: loader.exchange.call_count == 3)
        write.assert_called_once_with(42, a)
        call = unittest.mock.call
        self.assertEqual(loader.exchange.call_args_list, [call([]), call([a]), call([b]), call([], net.STOP)])

    def test_stop_finishes_exchange_before_releasing_usb(self):
        loader = unittest.mock.Mock(credits=0)
        loader.exchange.return_value = [], 0
        with patch.object(net.os, "read", side_effect=BlockingIOError):
            net.bridge(loader, 42, lambda: loader.exchange.called)
        call = unittest.mock.call
        self.assertEqual(loader.exchange.call_args_list, [call([]), call([], net.STOP)])


if __name__ == "__main__":
    unittest.main()
