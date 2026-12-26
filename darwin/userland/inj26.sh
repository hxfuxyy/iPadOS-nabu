#!/bin/bash
set -e
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$RN/userland/env.sh"
BUILD=${BUILD:-$(python3 -c "import plistlib, sys; print(plistlib.load(open(sys.argv[1], 'rb'))['ProductBuildVersion'])" "$IOS/BuildManifest.plist")}
O=$OBJ
mkdir -p "$O" "$O/src"
cp "$US"/src/*.c "$US"/src/*.h "$O/src/"
cp -r "$US/src/board" "$O/src/"
PRODUCT=${PRODUCT:-$(python3 -c "import plistlib, sys; print(plistlib.load(open(sys.argv[1], 'rb'))['SupportedProductTypes'][0])" "$IOS/BuildManifest.plist")}
case $BUILD in
22G100)	SB_ACTIVATION=0x1d87cca2c SB_SETUP=0x1d89226f4 SB_SNAPSHOT_FORMAT=0x222cc4e90 SB_LONG_PRESS=0x1d8c6467c SB_POSTER=0x1d8de0840 ;;
23G90)	SB_ACTIVATION=0x22450fdc0 SB_SETUP=0x224675b68 SB_SNAPSHOT_FORMAT='' SB_LONG_PRESS='' SB_POSTER='' ;;
24B119)	SB_ACTIVATION=0x2274356b8 SB_SETUP=0x22757d3fc SB_SNAPSHOT_FORMAT=0x2b42c8d38 SB_LONG_PRESS=0x227922350 SB_POSTER=0x2272817c4 ;;
*)	echo "inj26.sh: no SpringBoard addresses for $BUILD: those hooks will be left alone" >&2
	SB_ACTIVATION='' SB_SETUP='' SB_SNAPSHOT_FORMAT='' SB_LONG_PRESS='' SB_POSTER='' ;;
esac
case $BUILD/$PRODUCT in
22G100/iPad*)
	DYN="$DYN -DHAKIOS_CA_IOMFB"
	sed -i \
	    -e 's/0x1d5b44520UL/0x1ef8cd7d8UL/; s/CA::WindowServer::AppleCLCDDisplay/CA::WindowServer::IOMFBDisplay/' \
	    -e 's/0x1d5b45c58UL/0x1ef8cc9e8UL/; s/CA::WindowServer::EAGLServer/CA::WindowServer::AccelServer/' \
	    -e 's/state + 0x4b0/state + 0x320/; s/state\[0x61f\]/state[0x3f6]/g' \
	    -e 's/0x1e22584b8UL/0x1ef8ccc58UL/; s/0x1e2258720UL/0x1ef8cc9e8UL/' \
	    -e 's/VSLOT(tables\[i\], 0xd0)/VSLOT(tables[i], 0xc0)/; s/0x184367e00UL/0x1847a6b24UL/' \
	    -e 's/VSLOT(tables\[i\], 0x1e0)/VSLOT(tables[i], 0x190)/; s/0x184676ba8UL/0x1849dc498UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0xb0), 0x1882f0908UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0xd8), 0x184769974UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x138), 0x1882e0c90UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x160), 0x184767f78UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x170), 0x1882ddda4UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x1b0), 0x184767fd0UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x178), 0x1882c8568UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x1b8), 0x18479c274UL/' \
	    -e 's/VSLOT(VT_EAGL_SERVER, 0x1a0), 0x1882e2548UL/VSLOT(VT_EAGL_SERVER, 0x188), 0x1847677c4UL/' \
	    -e 's/VSLOT(VT_EAGL_SERVER, 0x178), 0x18835770cUL/VSLOT(VT_EAGL_SERVER, 0x1a8), 0x1847679a0UL/' \
	    -e 's/0x1884da264UL/0x1849b757cUL/' \
	    -e 's/0x1e1efe9a0UL/0x1ed701998UL/' \
	    -e 's/0x1c3ea6298UL/0x1d75a47c4UL/' "$O/src/inject.c"
	sed -i \
	    -e 's/0x1f0144c30UL/0x220f1a80cUL/' \
	    -e 's/0x1c4af7860UL/0x1d86d92c0UL/' \
	    -e 's/0x1897021b0UL/0x186277c08UL/' \
	    -e 's/0x189209794UL/0x1859cc570UL/' \
	    -e 's/0x189a9370cUL/0x1857ea768UL/' \
	    -e 's/0x18926e150UL/0x1859502c8UL/' \
	    -e 's/0x189203e28UL/0x1857ea66cUL/' \
	    -e 's/0x189a935d8UL/0x1857ea7a8UL/' \
	    -e 's/0x18928d310UL/0x185545324UL/' \
	    -e 's/0x1c48c2cf4UL/0x1d82d1f38UL/' "$O/src/inject_sb.c"
	;;
24B119/iPad*)
	SB_SNAPSHOT_FORMAT=0x2b38bbd38
	DYN="$DYN -DHAKIOS_CA_IOMFB"
	sed -i \
	    -e 's/0x1d5b44520UL/0x1e2256f00UL/; s/CA::WindowServer::AppleCLCDDisplay/CA::WindowServer::IOMFBDisplay/' \
	    -e 's/0x1d5b45c58UL/0x1e2258720UL/; s/CA::WindowServer::EAGLServer/CA::WindowServer::AccelServer/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0xb0), 0x1882f0908UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0xf8), 0x18430bc1cUL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x138), 0x1882e0c90UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x170), 0x184348d80UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x170), 0x1882ddda4UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x1c0), 0x1843472a0UL/' \
	    -e 's/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x178), 0x1882c8568UL/VSLOT(VT_APPLE_CLCD_DISPLAY, 0x1c8), 0x18435d61cUL/' \
	    -e 's/VSLOT(VT_EAGL_SERVER, 0x1a0), 0x1882e2548UL/VSLOT(VT_EAGL_SERVER, 0x1d0), 0x184301bb4UL/' \
	    -e 's/VSLOT(VT_EAGL_SERVER, 0x178), 0x18835770cUL/VSLOT(VT_EAGL_SERVER, 0x1f8), 0x1843442ecUL/' \
	    -e 's/0x1884da264UL/0x18465272cUL/' \
	    -e 's/0x1e1efe9a0UL/0x1ee051c38UL/' \
	    -e 's/0x1c3ea6298UL/0x2089f966cUL/' "$O/src/inject.c"
	sed -i \
	    -e 's/0x1f0144c30UL/0x226749a6cUL/' \
	    -e 's/0x1c4af7860UL/0x2272a7ef8UL/' \
	    -e 's/0x1897021b0UL/0x1855c6becUL/' \
	    -e 's/0x189209794UL/0x184c6c448UL/' \
	    -e 's/0x189a9370cUL/0x184dd3838UL/' \
	    -e 's/0x18926e150UL/0x1847a8908UL/' \
	    -e 's/0x189203e28UL/0x184d8deacUL/' \
	    -e 's/0x189a935d8UL/0x184a90bbcUL/' \
	    -e 's/0x18928d310UL/0x184e58184UL/' \
	    -e 's/0x1c48c2cf4UL/0x226d6d274UL/' "$O/src/inject_sb.c"
	;;
esac
[ -z "$SB_ACTIVATION" ] || sed -i -e "s/0x1c4bc8dfcUL/${SB_ACTIVATION}UL/" -e "s/0x1c4cdd3a4UL/${SB_SETUP}UL/" "$O/src/inject_sb.c"
[ -z "$SB_SNAPSHOT_FORMAT" ] || sed -i -e "s/0x1f1c91480UL/${SB_SNAPSHOT_FORMAT}UL/" "$O/src/inject_sb.c"
[ -z "$SB_LONG_PRESS" ] || sed -i -e "s/0x1c4f6ab44UL/${SB_LONG_PRESS}UL/" "$O/src/inject_sb.c"
if [ -n "$SB_POSTER" ]; then
	if [ "$BUILD" = "22G100" ]; then
		sed -i -e "s/0x1c507e0fcUL/${SB_POSTER}UL/" "$O/src/inject_sb.c"
	else
		sed -i -e "s/0x1c507e0fcUL/${SB_POSTER}UL/" -e 's/"SBMainDisplayPolicyAggregator"/"SBPolicyAggregator"/' "$O/src/inject_sb.c"
	fi
fi
$DYN -dynamiclib -install_name /hakios/lib/libhakios.dylib -framework CoreFoundation -framework IOKit -lobjc -o "$O/libhakios.dylib" "$O/src/inject.c"
"$RN/../tools/boards.py" gen --out "$O/boards" > /dev/null
$DYN -DHAKIOS_TWEAKS_EXEC_INJECT -DHAKIOS_POSTER_SWITCHER=1 -dynamiclib -install_name /hakios/lib/libhakios-sb.dylib -framework CoreFoundation -framework IOKit -lobjc -o "$O/libhakios-sb.dylib" "$O/src/inject_sb.c" -I"$O/boards" "$RN/../components/statusbar/inject_statusbar.c" \
	-fblocks "$RN/../components/power/sb_lowpower.c" "$RN/../components/bluetooth/sb_bluetooth.c" "$RN/../components/photos/networks_on_cpu.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-storage.dylib -o "$O/libhakios-storage.dylib" "$RN/../components/storage/storage_sizes.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-photos.dylib -lobjc -o "$O/libhakios-photos.dylib" "$RN/../components/photos/photos_save.c"
$DYN -fobjc-arc -fblocks -dynamiclib -install_name /hakios/lib/libhakios-passcode.dylib -framework Foundation -lobjc \
	-o "$O/libhakios-passcode.dylib" "$RN/../components/passcode/passcode.m"
$DYN -fobjc-arc -fblocks -dynamiclib -install_name /hakios/lib/libhakios-faceunlock.dylib -framework Foundation -framework UIKit \
	-framework QuartzCore -framework CoreGraphics -framework AVFoundation -lobjc -o "$O/libhakios-faceunlock.dylib" "$RN/../components/faceunlock/faceunlock.m"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-camapp.dylib -lobjc -o "$O/libhakios-camapp.dylib" "$RN/../components/camera/src/inject_camera_app.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-mescal.dylib -framework Foundation -lobjc -fobjc-arc -o "$O/libhakios-mescal.dylib" "$RN/../components/apple-id/src/inject_mescal.m"
$DYN -O2 -fblocks -dynamiclib -install_name /hakios/lib/libhakios-kc.dylib -framework CoreFoundation \
	-framework Security -lobjc -o "$O/libhakios-kc.dylib" "$RN/../components/apple-id/src/inject_kc.c"
$DYN -fblocks -dynamiclib -install_name /hakios/lib/libhakios-store.dylib -framework CoreFoundation -lobjc -lc++abi -framework Foundation -o "$O/libhakios-store.dylib" "$RN/../components/apple-id/src/inject_store.c"
$DYN -fblocks -dynamiclib -install_name /hakios/lib/libhakios-mad.dylib -framework CoreFoundation -lobjc -Wl,-undefined,dynamic_lookup -o "$O/libhakios-mad.dylib" "$RN/../components/apple-id/src/inject_mad.c"
$DYN -DHAKIOS_TWEAKS_EXEC_INJECT -dynamiclib -install_name /hakios/lib/libhakios-layers.dylib -framework CoreFoundation -framework IOKit -lobjc -o "$O/libhakios-layers.dylib" "$O/src/inject_sb.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-statusbar.dylib -framework CoreFoundation -framework IOKit -lobjc -o "$O/libhakios-statusbar.dylib" -I"$O/boards" "$RN/../components/statusbar/inject_statusbar.c" "$RN/userland/uncaught.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-bt-address.dylib -framework CoreFoundation -framework IOKit \
	-o "$O/libhakios-bt-address.dylib" "$RN/userland/bt_address.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-bt-hid.dylib -framework CoreFoundation -framework IOKit \
	-o "$O/libhakios-bt-hid.dylib" "$RN/userland/bt_hid.c" "$RN/userland/bt_hid_parser.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-audio-bt.dylib -framework CoreFoundation \
	-o "$O/libhakios-audio-bt.dylib" "$RN/../components/audio/audio_bt_loader.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-notifications.dylib -lobjc \
	-o "$O/libhakios-notifications.dylib" "$RN/userland/notification_bundles.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-vpn.dylib -lobjc \
	-o "$O/libhakios-vpn.dylib" "$RN/userland/vpn_consent.c"
$DYN -fblocks -dynamiclib -install_name /hakios/lib/libhakios-files.dylib -framework CoreFoundation -lobjc -lc++abi \
	-o "$O/libhakios-files.dylib" "$RN/userland/files.c"
AUDIO_PROFILE=()
BACKLIGHT_PROFILE=()
case "$PRODUCT" in
	iPad12,1|iPad12,2) AUDIO_PROFILE=(-DHAKIOS_AUDIO_IPAD9) ;;
esac
if [ "$BOARD" = nabu ]; then
	AUDIO_PROFILE+=(-DHAKIOS_AUDIO_NABU)
	BACKLIGHT_PROFILE=(-DHAKIOS_BACKLIGHT_NABU)
fi
$DYN -DHAKIOS_IOS27 "${AUDIO_PROFILE[@]}" -bundle -framework CoreFoundation -o "$O/HakiosAudio" "$RN/../components/audio/audio_plugin.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-app.dylib -lobjc -o "$O/libhakios-app.dylib" "$O/src/inject_app.c"
$DYN -F"$SDK/System/Library/PrivateFrameworks" -fblocks -fobjc-arc -dynamiclib \
	-install_name /hakios/lib/libhakios-identity.dylib -framework Foundation -framework IOKit \
	-framework Preferences -lMobileGestalt -o "$O/libhakios-identity.dylib" \
	"$US/src/inject_identity.m" "$RN/userland/storage.m"
$DYN -fblocks -fobjc-arc -dynamiclib -install_name /hakios/lib/libhakios-autojoin.dylib -framework Foundation -lobjc \
	-o "$O/libhakios-autojoin.dylib" "$RN/userland/wifi_autojoin.m"
$DYN -fblocks -dynamiclib -install_name /hakios/lib/libhakios-wifi-settings.dylib -framework Foundation -lobjc -Wl,-undefined,dynamic_lookup \
	-o "$O/libhakios-wifi-settings.dylib" "$RN/userland/wifi_settings.m"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-tweaks.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-tweaks.dylib" "$RN/../components/tweaks/inject_tweaks.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-fullscreen.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-fullscreen.dylib" "$RN/../components/tweaks/inject_fullscreen.c"
$DYN -fblocks -dynamiclib -install_name /hakios/lib/libhakios-animations.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-animations.dylib" "$RN/../components/tweaks/inject_animations.c"
$DYN -dynamiclib -install_name /var/jb/usr/lib/TweakInject/hakios-tweaktest.dylib -lobjc -o "$O/hakios-tweaktest.dylib" "$RN/../components/tweaks/tweak_test.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-console.dylib -o "$O/libhakios-console.dylib" "$RN/userland/console_log.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-poster.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-poster.dylib" "$RN/../components/wallpaper/inject_poster.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-wallpaper.dylib -framework Foundation -framework QuartzCore -framework CoreGraphics -lobjc -o "$O/libhakios-wallpaper.dylib" "$RN/../components/wallpaper/inject_wallpaper.m"
$DYN "${BACKLIGHT_PROFILE[@]}" -dynamiclib -install_name /hakios/lib/libhakios-backlight.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-backlight.dylib" "$RN/../components/brightness/inject_backlight.c"
CAMERA_PROFILE=()
case "$PRODUCT" in
	iPad12,1|iPad12,2) CAMERA_PROFILE=(-DHAKIOS_CAMERA_IPAD9) ;;
esac
$DYN -O2 -DHAKIOS_IOS27 "${CAMERA_PROFILE[@]}" -dynamiclib -install_name /hakios/lib/libhakios-capture.dylib -framework CoreFoundation \
	-framework CoreMedia -framework CoreVideo -framework IOSurface -lobjc -o "$O/libhakios-capture.dylib" \
	"$RN/../components/camera/src/inject_capture.c" "$RN/../components/camera/src/camera_device.c" "$RN/../components/camera/src/camera_isp.c"
$DYN -dynamiclib -install_name /hakios/lib/libhakios-brightness.dylib -framework CoreFoundation -lobjc -o "$O/libhakios-brightness.dylib" "$RN/../components/brightness/inject_brightness.c"
$DYN -O2 -dynamiclib -install_name /hakios/lib/libhakios-venus-vt.dylib -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreFoundation -o "$O/libhakios-venus-vt.dylib" "$RN/../components/videotoolbox/HakiosVenusDecoder.c"
for f in "$O"/*.dylib "$O/HakiosAudio"; do
	"$PACSTRIP" macho "$f" "$f.strip" > /dev/null && mv "$f.strip" "$f"
	"$LDID" -S "$f"
	echo "  $(basename "$f"): $(file -b "$f" | cut -c1-60)"
done
