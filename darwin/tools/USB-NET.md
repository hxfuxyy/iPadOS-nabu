# Internet over the resident loader's USB

Boot with `usbnet=1` and the resident USB loader on a different core from XNU
(on nabu, `bootcpu=7`). Use a kernel and loader built from the same tree. Include
the updated `/hakios/bin/net_test` in the small root image and
`com.hakios.usbnet.plist` in the system image's launchd jobs.
`root26-darwin.sh` produces both inputs. Leave Wi-Fi and the modem off for this
setup.

The kernel attaches wired `en1` with MAC `02:48:4b:77:00:02`. The launchd job
requests a DHCP service from configd. The Linux daemon offers only that MAC the
fixed address `10.77.0.2/24`, gateway `10.77.0.1` and DNS `1.1.1.1`. Configd
publishes the lease for apps. The tunnel is IPv4 for Internet access.

## Linux host

Install Python 3, PyUSB with a libusb backend, iproute2, and iptables. On
Debian/Ubuntu the packages include `python3-pyusb libusb-1.0-0 iproute2 iptables`.
Use a Linux host whose routes do not already use `10.77.0.0/24`. After starting
XNU, run the daemon promptly on the host connected to the tablet.

```sh
UPLINK=$(ip -4 route get 1.1.1.1 | awk '{for (i=1;i<NF;i++) if ($i=="dev") {print $(i+1); exit}}')
sudo python3 darwin/tools/usbnet-host.py --uplink "$UPLINK"
```

The daemon claims fastboot interface 0, creates TAP `hkusb0` with
`10.77.0.1/24`, enables IPv4 forwarding and inserts interface-scoped iptables
FORWARD and MASQUERADE rules for the tablet's address. The TAP uses the smaller of
1500 and the uplink MTU, with IPv6 disabled on the TAP. IPv4 TCP MSS is clamped
to the path MTU in both directions, including when the uplink is Cloudflare WARP.
Ctrl-C or SIGTERM lets
the current bulk exchange finish, closes the USB Ethernet session and TAP, removes those rules and restores the old value of
`net.ipv4.ip_forward` if the daemon changed it. An abrupt kill can leave the
firewall rules and forwarding setting behind. The rules carry the comment
`hakios-usbnet:hkusb0`. Use `--tap NAME` for a different unused TAP name.
Stop the daemon before running another fastboot client for logs, screenshots or
file pull, then start it again to resume networking.

Look for these lines on an enabled boot and connection:

```text
usbnet: shared rings at <address>
usbnet: en1 attached, rings ready
net_test: dhcp: IPConfiguration says of "setservice en1 DHCP": 0 (done), service <id>
usbnet-host: DHCP ACK 10.77.0.2/24 via 10.77.0.1 DNS 1.1.1.1
usbnet-host: frames tablet->host=<count> host->tablet=<count> bytes=<up>/<down> MB/s=<up>/<down> TAP drops=<count>
```

For an end-to-end check, open `https://example.com/` in Safari or run
`/hakios/bin/net_test waitaddr en1 90 resolve example.com fetch https://example.com/`
on the tablet. Require `10.77.0.2`, a resolved address, and an HTTP response.
The DHCP and frame logs alone show setup and bidirectional USB traffic.
If the daemon starts after configd has stopped trying DHCP, run
`/hakios/bin/net_test usbnet` as root on the tablet to request it again.

## Transport

Each shared ring has 256 slots. Producer and consumer indices occupy separate
cache lines. The loader supplies the address through a property in `/chosen`.
Frames contain an Ethernet header with a 1500-byte MTU. Use the loader, kernel,
and host script from the same version. The daemon opens a session with
`oem net-start 2` and expects `OKAYHKN2`. Thereafter each bulk OUT request gets
one bulk IN reply. Each transfer carries up to 128 records, each a little-endian
16-bit length followed by 14–1514 frame bytes.

The eight-byte header contains four little-endian 16-bit fields in order:
record count, number of OUT records accepted, free OUT ring slots, and operation
(`0` for data, `1` for stop, `2` for a loader protocol error). Both credit fields
are zero in requests. If the header and records total a multiple of 64 bytes,
append one zero byte to ensure a short final USB packet. The daemon sends only
as many frames as the loader has credited and retains any unaccepted frames in
order. An empty data request fetches reverse traffic and refreshes credits.

The daemon uses libusb and keeps the interface claimed for the session. A stop
request and reply return the endpoints to fastboot. The loader also exits the
session when a USB transfer stalls for 500 ms or the bus disconnects.

Host-only tests require Python 3 and a C compiler:

```sh
python3 -B darwin/tools/tests/test_usbnet.py
```
