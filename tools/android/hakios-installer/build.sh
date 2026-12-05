#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
BT="$SDK/build-tools/36.0.0"
JAR="$SDK/platforms/android-35/android.jar"
for tool in aapt2 d8 zipalign apksigner; do
    [[ -x "$BT/$tool" ]] || { echo "Missing $BT/$tool" >&2; exit 1; }
done
[[ -f "$JAR" ]] || { echo "Missing $JAR" >&2; exit 1; }
mkdir -p build out
rm -rf build/classes build/dex build/generated build/lib
mkdir -p build/classes build/dex build/generated build/lib/arm64-v8a
clang --target=aarch64-linux-gnu -static -nostdlib -ffreestanding -fno-stack-protector -O2 \
    -Wl,--build-id=none -fuse-ld=lld -o build/lib/arm64-v8a/libhakios_bootlun.so native/bootlun.c
"$BT/aapt2" compile --dir res -o build/resources.zip
"$BT/aapt2" link -o build/resources.apk --manifest AndroidManifest.xml -I "$JAR" --java build/generated build/resources.zip
find src build/generated -name '*.java' -print > build/sources.txt
javac --release 11 -encoding UTF-8 -classpath "$JAR" -d build/classes @build/sources.txt
find build/classes -name '*.class' -print > build/classes.txt
"$BT/d8" --release --min-api 30 --lib "$JAR" --output build/dex @build/classes.txt
cp build/resources.apk build/unsigned.apk
(cd build/dex && zip -q -j ../unsigned.apk classes*.dex)
python3 -c '
import zipfile
with zipfile.ZipFile("build/unsigned.apk", "a") as zf:
    zf.write("build/lib/arm64-v8a/libhakios_bootlun.so", "lib/arm64-v8a/libhakios_bootlun.so", compress_type=zipfile.ZIP_STORED)
'
"$BT/zipalign" -f -p 4 build/unsigned.apk build/aligned.apk
if [[ ! -f build/debug.keystore ]]; then
    keytool -genkeypair -keystore build/debug.keystore -storepass android -keypass android \
        -alias androiddebugkey -dname 'CN=Android Debug,O=Android,C=US' -keyalg RSA -keysize 2048 -validity 10000
fi
"$BT/apksigner" sign --ks build/debug.keystore --ks-key-alias androiddebugkey \
    --ks-pass pass:android --key-pass pass:android --out out/hakios-installer.apk build/aligned.apk
"$BT/zipalign" -c -p 4 out/hakios-installer.apk
"$BT/apksigner" verify out/hakios-installer.apk
printf 'Built %s (%s bytes)\n' "$PWD/out/hakios-installer.apk" "$(wc -c < out/hakios-installer.apk)"
