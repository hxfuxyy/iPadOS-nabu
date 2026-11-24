#!/bin/bash
set -eo pipefail
SUITE=1800
SILEO=org.coolstar.sileo_2.5.1_iphoneos-arm64.deb
MIRROR=https://apt.procurs.us
ROOT=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
OUT=$ROOT/jb
mkdir -p "$OUT/debs"

get() {
	if [ ! -s "$OUT/debs/$2" ]; then
		curl -sL --fail -o "$OUT/debs/$2.part" "$1"
		mv "$OUT/debs/$2.part" "$OUT/debs/$2"
	fi
}
get "$MIRROR/bootstraps/$SUITE/bootstrap-iphoneos-arm64.tar.zst" bootstrap.tar.zst
get "$MIRROR/pool/main/iphoneos-arm64-rootless/$SUITE/sileo/$SILEO" sileo.deb

rm -rf "$OUT/root"
mkdir -p "$OUT/root"
zstd -dc "$OUT/debs/bootstrap.tar.zst" | tar --no-same-owner -C "$OUT/root" -xf -
[ -d "$OUT/root/var/jb" ] || { echo "mk-jb.sh: the bootstrap has no var/jb in it" >&2; exit 1; }
zstd -dc "$OUT/debs/bootstrap.tar.zst" | tar -tvf - | awk '$1 ~ /^-/ && ($1 ~ /^-..[sS]/ || $1 ~ /^-.....[sS]/) {
	print substr($1, 4, 1) substr($1, 7, 1), $NF }' | while read -r bits path; do
	[ -f "$OUT/root/$path" ] || continue
	case $bits in [sS]?) chmod u+s "$OUT/root/$path" ;; esac
	case $bits in ?[sS]) chmod g+s "$OUT/root/$path" ;; esac
	echo "mk-jb.sh: set-ID bits back on ${path#./}"
done

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
(cd "$TMP" && ar x "$OUT/debs/sileo.deb")
tar --no-same-owner -C "$OUT/root" -xf "$TMP"/data.tar.* 2>/dev/null ||
	zstd -dc "$TMP/data.tar.zst" | tar --no-same-owner -C "$OUT/root" -xf -
[ -d "$OUT/root/var/jb/Applications/Sileo.app" ] || { echo "mk-jb.sh: no Sileo.app in the package" >&2; exit 1; }

chmod 4755 "$OUT/root/var/jb/Applications/Sileo.app/giveMeRoot"

mkdir -p "$TMP/control" && tar --no-same-owner -C "$TMP/control" -xf "$TMP"/control.tar.* 2>/dev/null ||
	zstd -dc "$TMP/control.tar.zst" | tar --no-same-owner -C "$TMP/control" -xf -
{
	sed '/^$/d' "$TMP/control/control"
	echo "Status: install ok installed"
	echo
} >> "$OUT/root/var/jb/Library/dpkg/status"

EK=ellekit_${ELLEKIT:-0.4.5}_iphoneos-arm64.deb
get "https://ellekit.space/pool/$EK" "$EK"
EKTMP=$(mktemp -d); trap 'rm -rf "$TMP" "$EKTMP"' EXIT
(cd "$EKTMP" && ar x "$OUT/debs/$EK")
mkdir -p "$EKTMP/data" && { tar --no-same-owner -C "$EKTMP/data" -xf "$EKTMP"/data.tar.* 2>/dev/null ||
	zstd -dc "$EKTMP"/data.tar.zst | tar --no-same-owner -C "$EKTMP/data" -xf -; }
cp -a "$EKTMP/data/var/jb/." "$OUT/root/var/jb/"
mkdir -p "$OUT/root/var/jb/usr/lib/TweakInject"
mkdir -p "$OUT/root/var/jb/Library/MobileSubstrate"
rm -rf "$OUT/root/var/jb/Library/MobileSubstrate/DynamicLibraries"
ln -s /var/jb/usr/lib/TweakInject "$OUT/root/var/jb/Library/MobileSubstrate/DynamicLibraries"
{
	mkdir -p "$EKTMP/control" && { tar --no-same-owner -C "$EKTMP/control" -xf "$EKTMP"/control.tar.* 2>/dev/null ||
		zstd -dc "$EKTMP"/control.tar.zst | tar --no-same-owner -C "$EKTMP/control" -xf -; }
	sed '/^$/d' "$EKTMP/control/control"
	echo "Status: install ok installed"
	echo
} >> "$OUT/root/var/jb/Library/dpkg/status"

PREINSTALL=${PREINSTALL-"debianutils launchctl preferenceloader openssh-server openssh-client openssh-sftp-server libssl3 libmd0 ldid libplist3"}
if [ -n "$PREINSTALL" ]; then
	curl -sL --fail -o "$OUT/debs/Packages.new" "$MIRROR/dists/iphoneos-arm64-rootless/$SUITE/main/binary-iphoneos-arm64/Packages"
	mv "$OUT/debs/Packages.new" "$OUT/debs/Packages"
	MIRROR="$MIRROR" python3 "$ROOT/tools/jb-preinstall.py" "$OUT/root" "$OUT/debs/Packages" "$OUT/debs" $PREINSTALL
fi

mkdir -p "$OUT/root/var/jb/etc/apt/sources.list.d"
cat > "$OUT/root/var/jb/etc/apt/sources.list.d/procursus.sources" <<EOF
Types: deb
URIs: $MIRROR
Suites: iphoneos-arm64-rootless/$SUITE
Components: main
EOF

mkdir -p "$OUT/root/var/jb/etc/apt/apt.conf.d"
install -m 0644 "$ROOT/tools/apt.conf" "$OUT/root/var/jb/etc/apt/apt.conf.d/10hakios.conf"

for package in shshd libkrw0 libdimentio0; do
	list=$OUT/root/var/jb/Library/dpkg/info/$package.list
	if [ -f "$list" ]; then
		while IFS= read -r path; do
			[ -f "$OUT/root/var/jb/$path" ] && rm -f "$OUT/root/var/jb/$path"
		done < "$list"
		rm -f "$OUT"/root/var/jb/Library/dpkg/info/$package.*
	fi
	awk -v want="Package: $package" 'BEGIN { RS = ""; FS = "\n" }
		{
			drop = 0
			for (i = 1; i <= NF; i++) {
				if ($i == want) drop = 1
			}
			if (!drop) printf "%s\n\n", $0
		}' "$OUT/root/var/jb/Library/dpkg/status" > "$OUT/root/var/jb/Library/dpkg/status.new"
	mv "$OUT/root/var/jb/Library/dpkg/status.new" "$OUT/root/var/jb/Library/dpkg/status"
done

python3 - "$OUT/root/var/jb/Library/dpkg/status" <<'EOF'
import re, sys

path = sys.argv[1]
stanzas = open(path, encoding='utf-8').read().split('\n\n')
changed = 0
for i, stanza in enumerate(stanzas):
    lines = stanza.split('\n')
    for k, line in enumerate(lines):
        if not line.startswith('Depends: '):
            continue
        groups = [g for g in line[len('Depends: '):].split(', ')
                  if not re.match(r'^\s*firmware\s*[( ]|^\s*firmware$', g.split(' | ')[0])]
        if len(groups) != len(line[len('Depends: '):].split(', ')):
            lines[k] = 'Depends: ' + ', '.join(groups) if groups else None
            changed += 1
    lines = [line for line in lines if line is not None]
    stanzas[i] = '\n'.join(lines)
open(path, 'w', encoding='utf-8').write('\n\n'.join(stanzas))
print(f"mk-jb.sh: the dependency on \"firmware\" taken out of {changed} records")
EOF

cat > "$OUT/root/var/jb/prep.sh" <<'PREP'
#!/var/jb/bin/sh
# Run once per boot, after the prefix has been grafted onto /var/jb (rc.jobs.sileo does it).
/var/jb/usr/libexec/firmware
# The prefix's applications: in the system image they are in /Applications already (userland/userland/build.sh),
# where LaunchServices finds them by itself; with the Darwin volume on the flash as the root they are not,
# and are registered from the prefix as a rootless jailbreak does it (uikittools' uicache) -- by where the
# bundle really is, as there: in /var/jb, grafted, its files are links into the boot volume
# (/private/preboot/jb), and LaunchServices refuses a bundle made of links ("Unable to register").
# Asked again every five seconds, two minutes at most, aside: right after SpringBoard it may be busy.
for app in /var/jb/Applications/*.app; do
	[ -d "/Applications/${app##*/}" ] && continue
	# by its own path in the prefix first: that is the one a later uicache -- the trigger of any package
	# that brings an application -- finds again when it rebuilds the database, and an application
	# registered under some other path is "uninstalled" by that rebuild, which makes SpringBoard kill it
	# (a running Sileo died the moment a tweak was installed). The real path, with the grafted prefix a
	# directory of the boot volume, is only the fallback.
	real=$(/var/jb/usr/bin/readlink "$app/Info.plist" 2>/dev/null)
	real=${real%/Info.plist}
	(
		for try in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24; do
			for path in "$app" ${real:+"$real"}; do
				case "$(/var/jb/usr/bin/uicache -p "$path" 2>&1)" in
				*Error*) ;;
				*) echo "prep.sh: ${app##*/} registered from $path (try $try)"; exit 0 ;;
				esac
			done
			sleep 5
		done
		echo "prep.sh: ${app##*/} could not be registered"
	) &
done
/var/jb/usr/sbin/pwd_mkdb -p /var/jb/etc/master.passwd 2>/dev/null
for package in debianutils apt dash bash zsh vi; do
	[ -x "/var/jb/Library/dpkg/info/$package.postinst" ] &&
		"/var/jb/Library/dpkg/info/$package.postinst" configure 99999 >/dev/null 2>&1
done
exit 0
PREP
chmod 755 "$OUT/root/var/jb/prep.sh"
rm -f "$OUT/root/var/jb/prep_bootstrap.sh"

echo "mk-jb.sh: $OUT/root/var/jb ($(du -sh "$OUT/root/var/jb" | cut -f1), $(find "$OUT/root/var/jb" | wc -l) entries)"
echo "          Sileo $(grep -m1 '^Version:' "$TMP/control/control" | cut -d' ' -f2), $(grep -c '^Package:' "$OUT/root/var/jb/Library/dpkg/status") packages in dpkg's database"
