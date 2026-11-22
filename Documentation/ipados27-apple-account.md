# Apple Account and App Store diagnostics on nabu

These checks target iPadOS 27.2 (24B119) on the Xiaomi Pad 5. They assume the boot environment supplies `usbnet=1` and exposes `en1` on the tablet at `10.77.0.2/24`. The current branch has no tracked `usbnet` implementation. A missing interface blocks these checks at the link setup stage.

## Linux host

Connect the tablet over USB and identify the new Ethernet interface with `ip -br link`. Set `USB_IF` to its actual name. The route lookup selects the Internet-facing interface. These commands assume a Linux host using nftables.

```sh
USB_IF=enxREPLACE_ME
WAN_IF=$(ip -4 route get 1.1.1.1 | awk '{for (i=1;i<NF;i++) if ($i=="dev") {print $(i+1); exit}}')
printf 'USB=%s uplink=%s\n' "$USB_IF" "$WAN_IF"
```

Confirm that both interfaces are present and distinct before applying the following commands. Save the current forwarding setting for cleanup. If the host already has a forwarding firewall, its existing policy must allow outgoing traffic from `10.77.0.2` on the USB link and the corresponding return traffic.

```sh
OLD_FORWARD=$(sysctl -n net.ipv4.ip_forward)
sudo ip addr add 10.77.0.1/24 dev "$USB_IF"
sudo ip link set dev "$USB_IF" up
sudo sysctl -w net.ipv4.ip_forward=1
sudo nft -f - <<EOF_NFT
add table ip nabu_usb
add chain ip nabu_usb postrouting { type nat hook postrouting priority srcnat; policy accept; }
add rule ip nabu_usb postrouting iifname "$USB_IF" oifname "$WAN_IF" ip saddr 10.77.0.2 masquerade
EOF_NFT
```

When finished, remove the temporary table and address and restore forwarding from the same shell.

```sh
sudo nft delete table ip nabu_usb
sudo ip addr del 10.77.0.1/24 dev "$USB_IF"
sudo sysctl -w net.ipv4.ip_forward="$OLD_FORWARD"
```

## Tablet

From the tablet shell, check the USB link and route before opening Settings or the App Store. From a root shell, add the default gateway only if the boot environment left it unset. If a default already exists, `route -n get default` should show the intended gateway and interface.

```sh
ifconfig en1
route -n get default
ping -c 3 10.77.0.1
```

```sh
route -n add default 10.77.0.1
```

If the image includes `curl`, this checks DNS, routing, TLS, and HTTP together. An HTTP status line confirms those transport steps reached the endpoint. Check the tablet clock with `date -u` if TLS fails.

```sh
curl -I --max-time 15 https://www.apple.com/
```

If the image includes `/usr/bin/log`, start this stream before opening Settings. The process predicate works independently of private subsystem names.

```sh
/usr/bin/log stream --style compact --level info --predicate 'process IN {"akd", "accountsd", "AppStore", "appstored", "itunesstored", "mobileactivationd"}'
```

Attempt sign-in from Settings, then open the App Store from the Home Screen. If the image includes `uiopen`, `/var/jb/usr/bin/uiopen --bundleid com.apple.AppStore` opens the app from the shell. Capture the timestamp and first explicit error in each stage. Preserve log privacy redactions and omit account identifiers and credentials from shared logs.

| What to look for | What it confirms |
| --- | --- |
| `akd` activity at sign-in, including a challenge, response, or explicit authentication error if logged | The attempt reached the authentication daemon. Verify completion in Settings. |
| `accountsd` activity after authentication, including an account save or an explicit persistence error if logged | The account workflow reached the account service. Reopening Settings verifies persistence. |
| `mobileactivationd` state, if logged | An explicit `Activated` value is evidence of the reported activation state. A daemon start or check alone leaves the state unknown. |
| `AppStore`, `appstored`, or `itunesstored` activity after opening the app | The corresponding process handled activity. Rendered storefront content confirms the storefront loaded. |

If `/usr/bin/log` is absent, use `/bin/ps -A` before and after opening the app to check process launch. The repository’s existing `darwin/userland/rc.jobs.store` probe targets iPhone Wi-Fi and scripted touch input. These USB checks use the tablet UI directly.

These steps were reviewed locally. The 24B119 tablet log messages and end-to-end sign-in remain unverified.
