#!/bin/bash
set -e
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$RN/userland/env.sh"
T=$IOS/root26-darwin-tree
JOBS=${JOBS-"
	com.apple.notifyd com.apple.cfprefsd.xpc.daemon com.apple.cfprefsd.xpc.daemon.system com.apple.logd
	com.apple.syslogd com.apple.distnoted.xpc.daemon com.apple.diagnosticd com.apple.fseventsd
	com.apple.containermanagerd com.apple.containermanagerd.system com.apple.runningboardd
	com.apple.backboardd com.apple.mobile.usermanagerd com.apple.mobilegestalt.xpc com.apple.lsd
	com.apple.powerd com.apple.analyticsd com.apple.logd_helper
	com.apple.iconservices.iconservicesagent com.apple.pluginkit.pkd
	com.apple.SpringBoard
	com.apple.wifid
"}
[ -f "$OBJ/libhakios.dylib" ] || { echo "root26-darwin.sh: no libraries in $OBJ: darwin/userland/inj26.sh first" >&2; exit 1; }
[ "$HAKIOS_STAGE" = compile ] || [ -s "$IOS/var.skel" ] || { echo "root26-darwin.sh: no $IOS/var.skel: darwin/tools/unpack.sh makes it" >&2; exit 1; }
if [ "$BOARD" = nabu ]; then
	[ -f "$OBJ/libhakios-autojoin.dylib" ] || { echo "rebuild libhakios-autojoin with inj26.sh" >&2; exit 1; }
fi
if [ "$BOARD" = nabu ] && [ -z "${SETTINGS_NUDE:-}" ] &&
    { [ ! -f "$OBJ/libhakios-identity.dylib" ] || [ ! -f "$OBJ/libhakios-wifi-settings.dylib" ]; }; then
	echo "root26-darwin.sh: rebuild the Nabu Settings libraries with darwin/userland/inj26.sh" >&2
	exit 1
fi
if [ "$BOARD" = nabu ] && { [ ! -f "$OBJ/libhakios-bt-address.dylib" ] || [ ! -f "$OBJ/libhakios-bt-hid.dylib" ] ||
    [ ! -f "$OBJ/libhakios-audio-bt.dylib" ] || [ ! -f "$OBJ/libhakios-files.dylib" ]; }; then
	echo "root26-darwin.sh: rebuild the Nabu Bluetooth and Files libraries with darwin/userland/inj26.sh" >&2
	exit 1
fi

if [ "$HAKIOS_STAGE" != compile ]; then
	case $APPLE_ID in
	1) apple_id_files=("$OBJ"/libhakios-{iauth,appleauth}.dylib "$OBJ"/apple-id/hakios-{anisetted,nacd}); apple_id_build=iauth ;;
	unixnu) apple_id_files=("$OBJ/libhakios-appleauth.dylib" "$OBJ"/system-extra/usr/local/libexec/unixnu-{anisetted,sapd}); apple_id_build=unixnu ;;
	*) apple_id_files=() ;;
	esac
	for f in "${apple_id_files[@]}"; do
		[ -f "$f" ] || { echo "root26-darwin.sh: no $f: components/apple-id/$apple_id_build/build.sh first, or APPLE_ID=0" >&2; exit 1; }
	done
fi

if [ "$HAKIOS_STAGE" != assemble ]; then
	CC="xnu-clang -arch arm64 -Os -static -nostdlib -ffreestanding -fno-stack-protector -fno-builtin -Wall -Wextra"
	LD="-Wl,-e,_start -Wl,-pagezero_size,0x100000000"
	$CC -I"$RN/../lib/libmini" -c "$RN/../lib/libmini/mini.c" -o "$OBJ/mini.o"
	$CC -c "$RN/../lib/libmini/start.S" -o "$OBJ/start.o"
	for prog in init stage0 stage0dsu child; do
		$CC -I"$RN/../lib/libmini" $LD -o "$OBJ/$prog" "$RN/../init/$prog.c" "$OBJ/mini.o" "$OBJ/start.o"
	done
	$DYN -fobjc-arc -framework Foundation -framework SystemConfiguration -framework Network -o "$OBJ/net_test" "$US/src/net_test.m"
	"$PACSTRIP" macho "$OBJ/net_test" "$OBJ/net_test.strip" > /dev/null && mv "$OBJ/net_test.strip" "$OBJ/net_test"
	$DYN -o "$OBJ/rwtouch" "$US/src/rwtouch.c"
	"$PACSTRIP" macho "$OBJ/rwtouch" "$OBJ/rwtouch.strip" > /dev/null && mv "$OBJ/rwtouch.strip" "$OBJ/rwtouch"
	$DYN -framework CoreFoundation -framework Foundation -framework AVFAudio -lobjc -o "$OBJ/record_test" "$RN/../components/audio/record_test.c"
	"$PACSTRIP" macho "$OBJ/record_test" "$OBJ/record_test.strip" > /dev/null && mv "$OBJ/record_test.strip" "$OBJ/record_test"
	"$LDID" -S"$RN/../components/audio/record_test.entitlements" "$OBJ/record_test"

	$DYN -Wall -Wextra -o "$OBJ/hakios-pull" "$RN/userland/hakios-pull.c"
	"$PACSTRIP" macho "$OBJ/hakios-pull" "$OBJ/hakios-pull.strip" > /dev/null && mv "$OBJ/hakios-pull.strip" "$OBJ/hakios-pull"
	"$LDID" -Cadhoc -S "$OBJ/hakios-pull"
	$DYN -Wall -Wextra -o "$OBJ/hakios-mtp" "$RN/userland/hakios-mtp.c"
	$DYN -Wall -Wextra -o "$OBJ/hakios-logd" "$RN/userland/hakios-logd.c"
	"$PACSTRIP" macho "$OBJ/hakios-mtp" "$OBJ/hakios-mtp.strip" > /dev/null && mv "$OBJ/hakios-mtp.strip" "$OBJ/hakios-mtp"
	"$PACSTRIP" macho "$OBJ/hakios-logd" "$OBJ/hakios-logd.strip" > /dev/null && mv "$OBJ/hakios-logd.strip" "$OBJ/hakios-logd"
	"$LDID" -Cadhoc -S "$OBJ/hakios-mtp"
	"$LDID" -Cadhoc -S "$OBJ/hakios-logd"

	$DYN -Wall -Wextra -o "$OBJ/hakios-usbmount" "$RN/userland/usb_automount.c"
	"$PACSTRIP" macho "$OBJ/hakios-usbmount" "$OBJ/hakios-usbmount.strip" > /dev/null && mv "$OBJ/hakios-usbmount.strip" "$OBJ/hakios-usbmount"
	"$LDID" -Cadhoc -S "$OBJ/hakios-usbmount"

	$DYN -Wall -Wextra -o "$OBJ/hakios-hotspotd" "$RN/userland/hakios-hotspotd.c"
	"$PACSTRIP" macho "$OBJ/hakios-hotspotd" "$OBJ/hakios-hotspotd.strip" > /dev/null && mv "$OBJ/hakios-hotspotd.strip" "$OBJ/hakios-hotspotd"
	"$LDID" -Cadhoc -S "$OBJ/hakios-hotspotd"
fi
[ "$HAKIOS_STAGE" != compile ] || exit 0

rm -rf "$T"
mkdir -p "$T/sbin" "$T/bin" "$T/etc" "$T/lib" "$T/share" "$T/LaunchDaemons"
cp "$OBJ/init" "$T/sbin/init"
cp "$OBJ/hakios-pull" "$T/bin/hakios-pull"
cp "$OBJ/hakios-mtp" "$T/bin/hakios-mtp"
cp "$OBJ/hakios-logd" "$T/bin/hakios-logd"
cp "$OBJ/hakios-usbmount" "$T/bin/hakios-usbmount"
if [ -n "${FACE_MODELS:-}" ]; then
	$DYN -fobjc-arc -fblocks -I"$US/src" -framework Foundation -framework CoreGraphics -framework CoreVideo -framework Vision \
		-o "$OBJ/faceunlockd" "$RN/../components/faceunlock/faceunlockd.m"
	"$PACSTRIP" macho "$OBJ/faceunlockd" "$OBJ/faceunlockd.strip" > /dev/null && mv "$OBJ/faceunlockd.strip" "$OBJ/faceunlockd"
	"$LDID" -S"$RN/../components/faceunlock/faceunlockd.entitlements" "$OBJ/faceunlockd"
	install -m 755 "$OBJ/faceunlockd" "$T/bin/faceunlockd"
fi
cp "$OBJ/hakios-hotspotd" "$T/bin/hakios-hotspotd"
cp "$OBJ/child" "$T/bin/child"
cp "$OBJ/net_test" "$T/bin/net_test"
for f in ${EXTRA_BIN:-}; do
	"$PACSTRIP" macho "$f" "$T/bin/$(basename "$f")" > /dev/null && chmod 755 "$T/bin/$(basename "$f")"
done
cp "$OBJ/rwtouch" "$T/bin/rwtouch"
cp "$OBJ/record_test" "$T/bin/record_test"
for p in dropbear scp sh; do
	[ -f "$OBJ/$p" ] && cp "$OBJ/$p" "$T/bin/$p"
done
if [ -z "$SHARE" ] && [ -d "$OBJ/ssh-keys" ] && [ -f "$T/bin/dropbear" ]; then
	mkdir -p "$T/etc/ssh"
	cp "$OBJ/ssh-keys/authorized_keys" "$OBJ/ssh-keys/dropbear_ed25519_host_key" "$T/etc/ssh/"
	chmod 700 "$T/etc/ssh"
	chmod 600 "$T/etc/ssh/"*
	echo "  ssh: the server, its shell and this machine's keys"
fi
SEED=${METAL_CACHE_SEED:-$OBJ/metal-cache-seed}
if [ -d "$SEED" ] && [ -n "$(ls "$SEED"/*.stage "$SEED"/*.kernel 2> /dev/null)" ]; then
	mkdir -p "$T/share/hakios-metal-cache"
	if [ -n "$(ls "$SEED"/*.stage 2> /dev/null)" ]; then
		install -m 0644 -- "$SEED"/*.stage "$T/share/hakios-metal-cache/"
	fi
	if [ -n "$(ls "$SEED"/*.kernel 2> /dev/null)" ]; then
		install -m 0644 -- "$SEED"/*.kernel "$T/share/hakios-metal-cache/"
	fi
	if [ -n "$(ls "$SEED"/*.keys 2> /dev/null)" ]; then
		install -m 0644 -- "$SEED"/*.keys "$T/share/hakios-metal-cache/"
	fi
	echo "  Metal: $(ls "$SEED"/*.stage 2> /dev/null | wc -l) compiled stages, $(ls "$SEED"/*.kernel 2> /dev/null | wc -l) kernels and $(ls "$SEED"/*.keys 2> /dev/null | wc -l) specialisation indexes from an earlier boot ($(du -sh "$SEED" | cut -f1))"
fi
cp "$OBJ"/*.dylib "$T/lib/"
cp "$RN/../components/tweaks/tweak_test.plist" "$T/lib/hakios-tweaktest.plist"
cp "$US/rc.launchd" "$T/etc/rc"
python3 -c "import plistlib, sys; m = plistlib.load(open(sys.argv[1], 'rb')); print('Darwin with iOS', m['ProductVersion'], m['ProductBuildVersion'], 'user space, HakiOS')" \
	"$IOS/BuildManifest.plist" > "$T/etc/motd"
python3 -c "import sys; sys.stdout.buffer.write(bytes((i*31 + (i>>8)) & 0xff for i in range(300000)))" > "$T/share/pattern.bin"
cp "$IOS/var.skel" "$T/etc/var.skel"
zone=$(timedatectl show -p Timezone --value 2> /dev/null || readlink /etc/localtime 2> /dev/null | sed 's#.*/zoneinfo/##' || true)
zone=${zone:-UTC}
sed -i -e 's|^l\t/usr/share/zoneinfo\t/private/var/db/timezone/zoneinfo$|l\t/usr/share/zoneinfo.default\t/private/var/db/timezone/zoneinfo|' \
	-e "s|^l\t/var/db/timezone/zoneinfo/[^\t]*\t/private/var/db/timezone/localtime\$|l\t/var/db/timezone/zoneinfo/$zone\t/private/var/db/timezone/localtime|" "$T/etc/var.skel"
cp -r "$US/var" "$T/var"
python3 - "$T/var/mobile/Library/Preferences/com.apple.purplebuddy.plist" <<'PY'
import datetime, plistlib, sys
p = sys.argv[1]
d = plistlib.load(open(p, 'rb'))
d.update(SetupDone=True, SetupFinishedAllSteps=True, SetupVersion=99, ForceNoBuddy=True,
         SetupState='SetupUsingAssistant', SetupLastExit=datetime.datetime(2026, 10, 1))
plistlib.dump(d, open(p, 'wb'), fmt=plistlib.FMT_BINARY)
PY
printf 'd\t755\t0\t0\t/private/var/root/Library/Preferences/ByHost\nd\t755\t501\t501\t/private/var/mobile/Library/Preferences/ByHost\n' >> "$T/etc/var.skel"
(cd "$T/var" && find . -type f | sed 's|^\./||' | sort) | while read -r f; do
	case $f in mobile/*) owner=501 ;; *) owner=0 ;; esac
	printf 'f\t644\t%s\t%s\t/private/var/%s\t/var/%s\n' $owner $owner "$f" "$f"
done >> "$T/etc/var.skel"
printf 'd\t700\t501\t501\t/private/var/mobile/tmp\n' >> "$T/etc/var.skel"
for d in 'IdentityServices' 'IdentityServices/PDS' 'Stickers' 'Application Support/CloudKitMailConversationsFlags'; do
	printf 'd\t755\t501\t501\t/private/var/mobile/Library/%s\n' "$d"
done >> "$T/etc/var.skel"
printf 'd\t755\t0\t0\t/private/var/hakios\n' >> "$T/etc/var.skel"
if [ -n "$BOARD" ] && [ -f "$IOS_REPO/devices/$BOARD/metal.args" ]; then
	cp "$IOS_REPO/devices/$BOARD/metal.args" "$T/etc/metal.args"
fi
cat > "$T/etc/inject.conf" <<'CONF'
/hakios/lib/libhakios.dylib backboardd containermanagerd containermanagerd_system
/hakios/lib/libhakios-sb.dylib SpringBoard
/hakios/lib/libhakios-statusbar.dylib @apps
CONF
if [ "${TWEAK_INJECT:-1}" = 1 ]; then
	echo "/hakios/lib/libhakios-tweaks.dylib @springboard @stockapps @stock:Sileo @stock:TrollStore @installedapp" >> "$T/etc/inject.conf"
fi
cat >> "$T/etc/inject.conf" <<'CONF'
/hakios/lib/libhakios-app.dylib Sileo
CONF
if [ "$BOARD" = nabu ]; then
	echo "/hakios/lib/libhakios-autojoin.dylib SpringBoard wifid" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-identity.dylib Preferences" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-wifi-settings.dylib Preferences" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-bt-address.dylib bluetoothd" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-bt-hid.dylib backboardd bluetoothd BTLEServer" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-audio-bt.dylib audiomxd" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-files.dylib Files DockFolderViewService com.apple.DocumentManager.Service" >> "$T/etc/inject.conf"
fi
[ -z "${INJECT_MORE:-}" ] || echo "$INJECT_MORE" >> $T/etc/inject.conf
[ -z "${LAYERS:-}" ] || echo "/hakios/lib/libhakios-layers.dylib $LAYERS" >> $T/etc/inject.conf
[ -z "${WAITSTACK_SB:-}" ] || echo "/hakios/lib/libhakios.dylib SpringBoard" >> "$T/etc/inject.conf"
PLAIN=()
if [ -n "$BOARD" ] && [ -d "$IOS_REPO/firmware/$BOARD/fw" ]; then
	cp -r "$IOS_REPO/firmware/$BOARD/fw/." "$T/fw"
	if [ "$BOARD" = nabu ] && [ "${NABU_MODEM_FW:-0}" != 1 ]; then
		rm -f "$T/fw/"{adsp,slpi,slpi_nb}.{mdt,b[0-9][0-9]}
	fi
	PLAIN=(--plain fw)
	echo "  firmware of $BOARD: $(find "$T/fw" -type f | wc -l) files"
else
	echo "root26-darwin.sh: no phone's firmware in the image (board: ${BOARD:-none}; firmware/BOARD/fw/): no GPU, no Wi-Fi" >&2
fi
if [ "$BOARD" = nabu ] && [ -d "$IOS_REPO/firmware/nabu/sensors" ]; then
	mkdir -p "$T/fw/sensors"
	cp -pR "$IOS_REPO/firmware/nabu/sensors/." "$T/fw/sensors/"
	python3 - "$T/fw/sensors" <<'PY_SENSOR_MTIME'
from pathlib import Path
import struct
import sys

root = Path(sys.argv[1])
times = root / ".sns_config_mtime"
times.mkdir(exist_ok=True)
for config in (root / "vendor/etc/sensors/config").glob("*.json"):
    if config.is_file() and not config.is_symlink():
        sec, nsec = divmod(config.stat().st_mtime_ns, 10**9)
        (times / config.name).write_bytes(struct.pack("<qQ", sec, nsec))
PY_SENSOR_MTIME
	SNS_SOCINFO="$T/fw/sensors/sys/devices/soc0"
	mkdir -p "$SNS_SOCINFO"
	while read -r prop value; do
		if [ ! -f "$SNS_SOCINFO/$prop" ]; then
			printf '%s\n' "$value" > "$SNS_SOCINFO/$prop"
		fi
	done <<'SNS_NABU_SOCINFO'
hw_platform NABU
platform_subtype Unknown
platform_subtype_id 0
platform_version 589824
soc_id 339
revision 2.2
SNS_NABU_SOCINFO
fi
mkdir -p "$T/lib/HakiosAudio.driver"
cp "$OBJ/HakiosAudio" "$T/lib/HakiosAudio.driver/HakiosAudio"
cp "$RN/../components/audio/audio_plugin.plist" "$T/lib/HakiosAudio.driver/Info.plist"
BT_HAL_SRC="$IOS/rootfs/System/Library/Audio/Plug-Ins/HAL/BTAudioHALPlugin.driver"
if [ "$BOARD" = nabu ] && [ -f "$BT_HAL_SRC/BTAudioHALPlugin" ]; then
	mkdir -p "$T/lib/HAL/BTAudioHALPlugin.driver/en.lproj"
	"$PACSTRIP" macho "$BT_HAL_SRC/BTAudioHALPlugin" "$T/lib/HAL/BTAudioHALPlugin.driver/BTAudioHALPlugin" > /dev/null
	chmod 755 "$T/lib/HAL/BTAudioHALPlugin.driver/BTAudioHALPlugin"
	cp "$BT_HAL_SRC/Info.plist" "$T/lib/HAL/BTAudioHALPlugin.driver/Info.plist"
	if [ -f "$BT_HAL_SRC/SpatialAudio.loctable" ]; then
		cp "$BT_HAL_SRC/SpatialAudio.loctable" "$T/lib/HAL/BTAudioHALPlugin.driver/SpatialAudio.loctable"
	fi
fi
if [ -f "$OBJ/HakiosMetal" ]; then
	mkdir -p "$T/lib/HakiosMetal.bundle"
	cp "$OBJ/HakiosMetal" "$T/lib/HakiosMetal.bundle/HakiosMetal"
	cp "$IOS_REPO/components/metal/plugin/plugin/HakiosMetal.plist" "$T/lib/HakiosMetal.bundle/Info.plist"
	echo "  the Metal plug-in: lib/HakiosMetal.bundle"
fi

S=$IOS/jobsrc
rm -rf "$S"; mkdir -p "$S"
ln -s "$IOS/rootfs" "$S/rootfs"
ln -s "$IOS/cryptex/os" "$S/cryptex"
ln -s "$IOS/cryptex/app" "$S/cryptex-app"

J=$IOS/jobs26
rm -rf "$J"
mkdir -p "$J"
cp "$US/launchd/demo.plist" "$J/"
[ -z "${FACE_MODELS:-}" ] || cp "$RN/../components/faceunlock/com.hakios.faceunlockd.plist" "$J/"
cp "$IOS_REPO/components/tweaks/tools/jb-boot.sh" "$T/etc/jb-boot.sh"
cp "$IOS_REPO/components/tweaks/tools/jb-apt-setup.sh" "$T/etc/jb-apt-setup.sh"
cp "$IOS_REPO/components/tweaks/tools/apt.conf" "$T/etc/jb-apt.conf"
if [ -x "$OBJ/uicache" ]; then
    install -m 04755 "$OBJ/uicache" "$T/bin/uicache"
fi
printf '/var/jb/bin/sh /hakios/etc/jb-boot.sh\n' > "$T/etc/rc.jb"
python3 - "$J/com.hakios.jb.plist" <<'PYJB'
import plistlib, sys
with open(sys.argv[1], 'wb') as f:
    plistlib.dump({'Label': 'com.hakios.jb', 'RunAtLoad': True,
                  'ProgramArguments': ['/hakios/sbin/init', '/hakios/etc/rc.jb'],
                  'ProcessType': 'Background',
                  'StandardOutPath': '/dev/console', 'StandardErrorPath': '/dev/console'}, f)
PYJB

cat > "$J/com.hakios.pull.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.pull</string>
<key>ProgramArguments</key><array><string>/hakios/bin/hakios-pull</string><string>--daemon</string></array>
<key>UserName</key><string>root</string>
<key>RunAtLoad</key><true/>
</dict></plist>
EOF
cat > "$J/com.hakios.mtp.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.mtp</string>
<key>ProgramArguments</key><array><string>/hakios/bin/hakios-mtp</string><string>--daemon</string></array>
<key>UserName</key><string>root</string>
<key>RunAtLoad</key><true/>
<key>KeepAlive</key><dict><key>SuccessfulExit</key><false/></dict>
<key>ThrottleInterval</key><integer>5</integer>
</dict></plist>
EOF
cat > "$J/com.hakios.usbmount.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.usbmount</string>
<key>ProgramArguments</key><array><string>/hakios/bin/hakios-usbmount</string></array>
<key>UserName</key><string>root</string>
<key>RunAtLoad</key><true/>
<key>KeepAlive</key><true/>
<key>StandardOutPath</key><string>/dev/console</string>
<key>StandardErrorPath</key><string>/dev/console</string>
</dict></plist>
EOF
cat > "$J/com.hakios.hotspot.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.hotspot</string>
<key>ProgramArguments</key><array><string>/hakios/bin/hakios-hotspotd</string></array>
<key>UserName</key><string>root</string>
<key>RunAtLoad</key><true/>
<key>KeepAlive</key><true/>
<key>StandardOutPath</key><string>/dev/console</string>
<key>StandardErrorPath</key><string>/dev/console</string>
</dict></plist>
EOF
cat > "$J/com.hakios.usbnet.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.usbnet</string>
<key>ProgramArguments</key><array><string>/hakios/bin/net_test</string><string>usbnet</string></array>
<key>UserName</key><string>root</string>
<key>RunAtLoad</key><true/>
<key>StandardOutPath</key><string>/dev/console</string>
<key>StandardErrorPath</key><string>/dev/console</string>
</dict></plist>
EOF
if [ "$APPLE_ID" = 1 ]; then
	cp "$RN/../components/apple-id/iauth"/com.hakios.{anisetted,nacd}.plist "$J/"
	install -m 755 "$OBJ"/apple-id/hakios-{anisetted,nacd} "$T/bin/"
	if [ -f "$OBJ/apple-id/AppleAccount_26A434" ]; then
		mkdir -p "$T/share/apple-id"
		install -m 644 "$OBJ/apple-id/AppleAccount_26A434" "$T/share/apple-id/"
	fi
elif [ "$APPLE_ID" = unixnu ]; then
	cp "$RN/../components/apple-id/unixnu/anisetted/com.hakios.anisetted.plist" "$RN/../components/apple-id/unixnu/sapd/com.hakios.sapd.plist" "$J/"
fi
ENT=$(mktemp)
python3 - "$T" <<'PY' | while read -r f; do
import os, struct, sys
for d, _, names in os.walk(sys.argv[1]):
    for n in names:
        p = os.path.join(d, n)
        if os.path.islink(p) or not os.path.isfile(p):
            continue
        with open(p, 'rb') as f:
            h = f.read(4)
        if len(h) == 4 and struct.unpack('<I', h)[0] == 0xfeedfacf:
            print(p)
PY
	"$LDID" -e "$f" > "$ENT" 2>/dev/null || : > "$ENT"
	if [ -s "$ENT" ]; then "$LDID" -Cadhoc -S"$ENT" "$f"; else "$LDID" -Cadhoc -S "$f"; fi
	echo "  signed ad hoc: ${f#$T/}"
done
rm -f "$ENT"
if [ -x "$OBJ/trollinstall" ]; then
    install -m 04755 "$OBJ/trollinstall" "$T/bin/trollinstall"
fi
if [ "$BOARD" = nabu ]; then
	export HAKIOS_OSLOG="com.apple.wifid"
	cat > "$J/com.hakios.logd.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>Label</key><string>com.hakios.logd</string>
<key>ProgramArguments</key><array><string>/hakios/bin/hakios-logd</string></array>
<key>UserName</key><string>root</string>
<key>KeepAlive</key><true/>
<key>ThrottleInterval</key><integer>30</integer>
<key>StandardErrorPath</key><string>/dev/console</string>
</dict></plist>
EOF
fi
(cd "$US" && ALLOW="audio bluetooth BTServer duetexpertd mobileassetd bird ${ALLOW:-}" ./mkjobs.py --rest "$S/rootfs" "$J" $JOBS)
if [ "$BOARD" = nabu ] && [ -f "$J/com.apple.audiomxd.plist" ]; then
	python3 - "$J/com.apple.audiomxd.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], 'rb') as f:
    job = plistlib.load(f)
job.setdefault('EnvironmentVariables', {})['AudioRoutingEngine'] = 'virtualaudio'
with open(sys.argv[1], 'wb') as f:
    plistlib.dump(job, f, fmt=plistlib.FMT_BINARY)
PY
fi
for job in "$J"/*audiomxd* "$J"/*bluetooth* "$J"/*BTServer*; do
	if [ -e "$job" ]; then echo "  job $(basename "$job")"; fi
done
python3 - "$J/com.apple.backboardd.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], 'rb') as f:
    job = plistlib.load(f)
if job.get('MachServices', {}).pop('com.apple.libEDR.Notification', None) is not None:
    with open(sys.argv[1], 'wb') as f:
        plistlib.dump(job, f)
    print('  backboardd: no com.apple.libEDR.Notification')
PY
for job in com.apple.ScreenTimeAgent com.apple.PerfPowerServices; do
	rm -f "$J/$job.plist" && echo "  no job $job"
done
python3 - "$T/var/mobile/Library/Preferences/com.apple.migration.plist" "$IOS/rootfs/System/Library/CoreServices/SystemVersion.plist" "${MIGRATION_FROM:-}" <<'PY'
import plistlib, sys
build = plistlib.load(open(sys.argv[2], 'rb'))['ProductBuildVersion']
last = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] else build
with open(sys.argv[1], 'wb') as f:
    plistlib.dump({'LastSystemVersion': last, 'DMLastMigrationResults': {'success': True, 'buildVersion': last}}, f,
                  fmt=plistlib.FMT_BINARY)
PY
if [ -n "${APPSTORED_NO_MIGRATION:-}" ]; then
	python3 - "$T/var/mobile/Library/Preferences/com.apple.appstored.plist" \
	    "$IOS/rootfs/System/Library/CoreServices/SystemVersion.plist" <<'APPSTORED_PY'
import plistlib, sys
build = plistlib.load(open(sys.argv[2], 'rb'))['ProductBuildVersion']
with open(sys.argv[1], 'wb') as f:
    plistlib.dump({'LastOSBuildVersion': build}, f, fmt=plistlib.FMT_BINARY)
print('root26-darwin.sh: appstored is told it has already migrated for build ' + build)
APPSTORED_PY
	printf 'f\t644\t501\t501\t/private/var/mobile/Library/Preferences/com.apple.appstored.plist\t/var/mobile/Library/Preferences/com.apple.appstored.plist\n' >> $T/etc/var.skel
fi

mkdir -p $T/var/keybags
python3 - "$T/var/keybags/persona.kb" <<'PY'
import plistlib, sys
manifest = {'UsePersonaManifestVersion': 1, 'UsePersonaGenerationID': 1, 'UserPersonaDictionary': {}}
with open(sys.argv[1], 'wb') as f:
    plistlib.dump(manifest, f, fmt=plistlib.FMT_BINARY)
PY
printf 'd\t700\t0\t0\t/private/var/keybags\nf\t600\t0\t0\t/private/var/keybags/persona.kb\t/var/keybags/persona.kb\n' >> $T/etc/var.skel
# nehelper asks LocalAuthentication to save a VPN configuration; this tablet has no passcode
# (libhakios-passcode: "passcode not set") and no SEP, so the prompt can never be satisfied.
# ne_vpn_compat opts the guard in (AppleAuthStoreCompat PART 7): nehelper then skips the
# impossible prompt, as a passcode-less real iPad does. Seeded here for a fresh data volume;
# an existing one skips var.skel's copy (init: "existing data") and gets it from rc.jobs below.
mkdir -p $T/var/db/unixnu-auth
printf '1\n' > $T/var/db/unixnu-auth/ne_vpn_compat
printf 'd\t755\t0\t0\t/private/var/db/unixnu-auth\nf\t644\t0\t0\t/private/var/db/unixnu-auth/ne_vpn_compat\t/var/db/unixnu-auth/ne_vpn_compat\n' >> $T/etc/var.skel
# HakiOS: dmd (Duet metrics) floods the console with CoreData "Failed to create file; code=2"
# because /private/var/mobile/Library/dmd/Policies is missing on our memory-fs /private/var.
# Pre-create it so the log stays readable (diagnostics). Harmless if dmd is idle.
printf 'd\t755\t501\t501\t/private/var/mobile/Library/dmd\nd\t755\t501\t501\t/private/var/mobile/Library/dmd/Policies\n' >> $T/etc/var.skel
mkdir -p $T/var/preferences/FeatureFlags/Domain
python3 - "$T" "$IOS/rootfs/System/Library/CoreServices/SystemVersion.plist" "$BOARD" <<'PY'
from pathlib import Path
import plistlib, sys
tree = Path(sys.argv[1])
try:
    with open(sys.argv[2], 'rb') as f:
        major = int(plistlib.load(f)['ProductVersion'].split('.')[0])
except (OSError, KeyError, ValueError):
    major = 26                      # (the version cannot be read: as it always was)
flags = {'MobileTimerFlags': {'core_data': {'Enabled': major >= 27}}}
flags['ReplayKit'] = {'recordingHEVC': {'Enabled': False}}
for domain, features in flags.items():
    with (tree / f'var/preferences/FeatureFlags/Domain/{domain}.plist').open('wb') as f:
        plistlib.dump(features, f)
# Darwin 27's optional local indexer exits with ENODEV on nabu's data volume.
# Init installs the override before launchd.
if major >= 27 and sys.argv[3] == 'nabu':
    with (tree / 'etc/FileIndexer.plist').open('wb') as f:
        plistlib.dump({'IndexerDaemon': {'Enabled': False}}, f)
PY
printf 'd\t755\t0\t0\t/private/var/preferences/FeatureFlags\nd\t755\t0\t0\t/private/var/preferences/FeatureFlags/Domain\n' >> $T/etc/var.skel
for f in $T/var/preferences/FeatureFlags/Domain/*.plist; do
	printf 'f\t644\t0\t0\t/private/var/preferences/FeatureFlags/Domain/%s\t/var/preferences/FeatureFlags/Domain/%s\n' \
		"${f##*/}" "${f##*/}" >> $T/etc/var.skel
done
echo "/hakios/lib/libhakios-poster.dylib PosterBoard" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-wallpaper.dylib CollectionsPoster" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-backlight.dylib SpringBoard" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-storage.dylib spaceattributiond" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-photos.dylib assetsd" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-passcode.dylib SpringBoard Preferences" >> $T/etc/inject.conf
[ -z "${FACE_MODELS:-}" ] || echo "/hakios/lib/libhakios-faceunlock.dylib SpringBoard Preferences" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-fullscreen.dylib SpringBoard" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-animations.dylib SpringBoard" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-brightness.dylib SpringBoard backboardd Preferences" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-capture.dylib cameracaptured" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-camapp.dylib Camera" >> $T/etc/inject.conf
echo "/hakios/lib/libhakios-venus-vt.dylib videocodecd mediaserverd cameracaptured mediaplaybackd replayd" >> "$T/etc/inject.conf"
if [ "$APPLE_ID" = 1 ]; then
	# iauth where somebody signs in, buys and downloads; unixnu's guards in the daemons that iauth leaves alone
	echo "/hakios/lib/libhakios-iauth.dylib mobileactivationd akd accountsd appleaccountd Preferences ind familycircled cdpd identityservicesd AppStore appstored itunesstored amsaccountsd amsengagementd storekitd jetpackassetd" >> "$T/etc/inject.conf"
	echo "/hakios/lib/libhakios-appleauth.dylib cloudd apsd bird cloudphotod photolibraryd dataaccessd calaccessd com.apple.sbd ProtectedCloudKeySyncing ckdiscretionaryd fileproviderd Passwords itunescloudd amsondevicestoraged adprivacyd promotedcontentd absd passd nehelper" >> "$T/etc/inject.conf"
elif [ "$APPLE_ID" = unixnu ]; then
	echo "/hakios/lib/libhakios-appleauth.dylib mobileactivationd akd accountsd appleaccountd Preferences ind familycircled cdpd cloudd bird cloudphotod photolibraryd dataaccessd calaccessd com.apple.sbd ProtectedCloudKeySyncing ckdiscretionaryd fileproviderd identityservicesd apsd Passwords AppStore appstored itunesstored amsaccountsd amsengagementd storekitd jetpackassetd itunescloudd amsondevicestoraged adprivacyd promotedcontentd absd passd nehelper" >> "$T/etc/inject.conf"
elif [ -n "${STOREFRONT:-}" ]; then
	if [ -n "${STORE_FROM_VAR:-}" ]; then
		mkdir -p $T/var/hakios
		cp "$OBJ/libhakios-store.dylib" $T/var/hakios/libhakios-store.dylib
		printf 'd\t755\t0\t0\t/private/var/hakios\n' >> $T/etc/var.skel
		printf 'f\t644\t0\t0\t/private/var/hakios/libhakios-store.dylib\t/var/hakios/libhakios-store.dylib\n' >> $T/etc/var.skel
		echo "/var/hakios/libhakios-store.dylib ${STORE_PROCS:-appstored amsaccountsd AppStore accountsd}" >> $T/etc/inject.conf
	else
		echo "/hakios/lib/libhakios-store.dylib ${STORE_PROCS:-appstored amsaccountsd AppStore accountsd}" >> $T/etc/inject.conf
	fi
	echo "/hakios/lib/libhakios-mescal.dylib appstored itunesstored AppStore" >> $T/etc/inject.conf
	if [ -n "${STORE_CONF:-}" ]; then
		mkdir -p $T/var
		printf '%s\n' "$STORE_CONF" | tr ';' '\n' > $T/var/hakios-store.conf
		printf 'f\t644\t0\t0\t/private/var/hakios-store.conf\t/var/hakios-store.conf\n' >> $T/etc/var.skel
	fi
fi
if [ "$APPLE_ID" = 0 ] && [ "${SIGNIN:-1}" = 1 ]; then
	echo "/hakios/lib/libhakios-kc.dylib akd accountsd" >> $T/etc/inject.conf
fi
python3 - "$T/etc/inject.conf" "${DARWIN_FW:-$IOS}/rootfs" <<'PY'
import pathlib, plistlib, sys
conf, root = map(pathlib.Path, sys.argv[1:])
names = set()
tweak_names = set()
for base in ('Applications', 'private/var/staged_system_apps'):
    for info in (root / base).glob('*.app/Info.plist'):
        with info.open('rb') as f:
            info = plistlib.load(f)
            name = info.get('CFBundleExecutable') if 'hidden' not in info.get('SBAppTags', []) else None
        if name and ' ' not in name:        # (names are separated by blanks in kern.exec_inject)
            names.add(name)
            if (info.get('CFBundlePackageType') == 'APPL'
                    and not info.get('LSBackgroundOnly') and not info.get('LSUIElement')
                    and 'NSExtension' not in info and 'XPCService' not in info):
                tweak_names.add(name)
lines = []
for line in conf.read_text().splitlines():
    words = line.split()
    if '@apps' in words:
        words = [word for word in words if word != '@apps'] + sorted(names)
    if '@stockapps' in words:
        words = [word for word in words if word != '@stockapps'] + [
            f'@stock:{name}' for name in sorted(tweak_names)]
    lines.append(' '.join(words))
text = '\n'.join(lines) + '\n'
if len(text.encode()) >= 4096:
    raise SystemExit('inject.conf exceeds kern.exec_inject capacity')
conf.write_text(text)
PY
if [ -n "${SETTINGS_NUDE:-}" ]; then
	sed -i 's/ Preferences\b//g' "$T/etc/inject.conf"
	sed -i 's/ @installedapp/ @installedapp !Preferences/' "$T/etc/inject.conf"
	sed -i '/\.dylib[[:space:]]*$/d' "$T/etc/inject.conf"
	echo "root26-darwin.sh: Preferences gets none of our libraries (SETTINGS_NUDE)"
fi
printf 'd\t755\t501\t501\t/private/var/mobile/Library/CoreDuet\nd\t755\t501\t501\t/private/var/mobile/Library/CoreDuet/Knowledge\n' >> $T/etc/var.skel
if [ -n "${CONSOLE_LOG:-}" ]; then
	echo "/hakios/lib/libhakios-console.dylib $CONSOLE_LOG" >> $T/etc/inject.conf
fi
if [ -n "${PRIVATE_LOG:-}" ]; then
	mkdir -p $T/var/preferences/Logging
	python3 - "$T/var/preferences/Logging/com.apple.system.logging.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], 'wb') as f:
    plistlib.dump({'Enable-Private-Data': True}, f)
PY
	printf 'f\t644\t0\t0\t/private/var/preferences/Logging/com.apple.system.logging.plist\t/var/preferences/Logging/com.apple.system.logging.plist\n' >> $T/etc/var.skel
fi
for subsystem in ${LOGGING_DEBUG:-}; do
	mkdir -p $T/var/preferences/Logging/Subsystems
	python3 - "$T/var/preferences/Logging/Subsystems/$subsystem.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], 'wb') as f:
    plistlib.dump({'DEFAULT-OPTIONS': {'Level': {'Enable': 'Debug', 'Persist': 'Debug'}}}, f)
PY
	printf 'f\t644\t0\t0\t/private/var/preferences/Logging/Subsystems/%s.plist\t/var/preferences/Logging/Subsystems/%s.plist\n' \
		"$subsystem" "$subsystem" >> $T/etc/var.skel
done
if [ -n "${RC_JOBS:-}" ]; then
	cp "$RC_JOBS" $T/etc/rc.jobs
else
cat > $T/etc/rc.jobs <<'EOF'
# iOS 26/27: towards SpringBoard
/bin/ps -A
# (with wifi=1: en0 configured by configd's own Wi-Fi service, or else DHCP asked for it; without, nothing)
/hakios/bin/net_test wifi
# (with usbnet=1: DHCP on the loader's USB link en1; asked again later for a host daemon started after boot)
/hakios/bin/net_test usbnet
/hakios/bin/net_test waitaddr en0 60
/bin/ps -A
/hakios/bin/net_test usbnet
/hakios/bin/net_test waitaddr en0 60
/bin/ps -A
/hakios/bin/net_test usbnet
EOF
fi
# nehelper asks LocalAuthentication to save a VPN configuration; there is no SEP here, so the
# prompt can never be satisfied (measured: permission denied with and without a passcode).
# ne_vpn_compat opts the guard in (AppleAuthStoreCompat PART 7/7b). A data volume seeded before
# this file existed skips var.skel's copy (init: "existing data"), so write it at every boot.
# init's rc.jobs runner has no ">" redirect (only ">>", which would grow the file to "11").
cat >> $T/etc/rc.jobs <<'EOF'
# VPN guard opt-in flag for nehelper (AppleAuthStoreCompat PART 7/7b)
/bin/mkdir -p /private/var/db/unixnu-auth
/bin/cp /hakios/var/db/unixnu-auth/ne_vpn_compat /private/var/db/unixnu-auth/ne_vpn_compat
/bin/chmod 644 /private/var/db/unixnu-auth/ne_vpn_compat
EOF
# (debug only, uncommitted) HAKIOS_DEBUG_SSH=1 with HAKIOS_SSH_DIR: a dropbear on en0:22 for diagnosing, keys from that dir
if [ "${HAKIOS_DEBUG_SSH:-0}" = 1 ] && [ -n "${HAKIOS_SSH_DIR:-}" ]; then
	mkdir -p "$T/etc/ssh"
	cp "$HAKIOS_SSH_DIR"/{cfg,ak,host} "$T/etc/ssh/"
	cp "$HAKIOS_SSH_DIR/dbgsshd" "$T/bin/dbgsshd"
	chmod 755 "$T/bin/dbgsshd"; chmod 600 "$T/etc/ssh/"*
	{ echo '/hakios/bin/dbgsshd -D -e -f /hakios/etc/ssh/cfg &'; cat "$T/etc/rc.jobs"; } > "$T/etc/rc.jobs.ssh" && mv "$T/etc/rc.jobs.ssh" "$T/etc/rc.jobs"
	echo "root26-darwin.sh: DEBUG SSH on (dbgsshd :22)"
fi
python3 "$IOS_REPO/tools/apfs/mkapfs.py" -z "${PLAIN[@]}" -o "$IOS/root26-darwin.apfs" hakios="$T" | tail -1
ls -la "$IOS/root26-darwin.apfs"

F=$IOS/flashboot-tree
rm -rf "$F"
mkdir -p "$F/sbin" "$F/hakios" "$F/dev" "$F/flash"
cp "$OBJ/stage0" "$F/sbin/launchd"
python3 "$IOS_REPO/tools/apfs/mkapfs.py" -o "$IOS/flashboot.apfs" Boot="$F" | tail -1
D=$IOS/root26-dsu-tree
rm -rf "$D"
cp -a "$T" "$D"
mkdir -p "$D/flash" "$D/dev"
cp "$OBJ/stage0dsu" "$D/sbin/launchd"
"$LDID" -Cadhoc -S "$D/sbin/launchd"
python3 "$IOS_REPO/tools/apfs/mkapfs.py" -z "${PLAIN[@]}" -o "$IOS/root26-dsu.apfs" hakios="$D" | tail -1
if [ ${#PLAIN[@]} = 0 ]; then
	echo "root26-darwin.sh: NO FIRMWARE in this image (board: ${BOARD:-none}; export HAKIOS_DEVICES?): no GPU, no Wi-Fi" >&2
fi
