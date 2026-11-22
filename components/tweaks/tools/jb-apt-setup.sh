#!/var/jb/bin/sh
# Run before launchd on both fresh and persistent prefixes.
set -eu
PATH=/var/jb/usr/sbin:/var/jb/usr/bin:/var/jb/bin:/usr/bin:/bin
export PATH
cd /var/jb

# Some Procursus snapshots give _apt gid 4294967295. XNU treats that
# number as KAUTH_GID_NONE when changing credentials.
if ! pw groupshow _apt >/dev/null 2>&1; then
    pw groupadd _apt
fi
# pw usermod rejects the inconsistent record before it can fix the GID.
# Rewrite only that exact sentinel in the existing master file, then rebuild.
master=/var/jb/etc/master.passwd
apt_group=$(pw groupshow _apt)
apt_gid=${apt_group#*:*:}
apt_gid=${apt_gid%%:*}
case "$apt_gid" in
    ''|*[!0-9]*|4294967295) exit 1 ;;
esac
if grep -q '^_apt:[^:]*:[0-9]*:4294967295:' "$master"; then
    staged=$(mktemp "${master}.XXXXXX")
    trap 'rm -f "$staged"' EXIT
    sed "s/^\(_apt:[^:]*:[0-9]*:\)4294967295:/\1$apt_gid:/" "$master" > "$staged"
    chmod 0600 "$staged"
    mv -f "$staged" "$master"
    trap - EXIT
    echo "jb-apt: repaired the invalid _apt group ID"
fi
pwd_mkdb -p "$master"
if ! pw usershow _apt >/dev/null 2>&1; then
    pw useradd _apt -g _apt -d /var/jb/var/empty -s /var/jb/usr/sbin/nologin
elif [ "$(id -gn _apt)" != _apt ]; then
    pw usermod _apt -g _apt
fi
[ "$(id -gn _apt)" = _apt ]
[ "$(id -g _apt)" != 4294967295 ]

mkdir -p etc/apt/sources.list.d etc/apt/apt.conf.d etc/apt/trusted.gpg.d \
    var/lib/apt/lists/partial var/cache/apt/archives/partial var/lib/apt/sileolists/partial
chown root:wheel etc/apt/sources.list.d var/lib/apt/lists var/cache/apt/archives
chmod 0755 etc/apt/sources.list.d var/lib/apt/lists var/cache/apt/archives
chown _apt:wheel var/lib/apt/lists/partial var/cache/apt/archives/partial
chmod 0700 var/lib/apt/lists/partial var/cache/apt/archives/partial
chown mobile:mobile var/lib/apt/sileolists var/lib/apt/sileolists/partial
chmod 0755 var/lib/apt/sileolists var/lib/apt/sileolists/partial

# Install the image's managed defaults on an older persistent prefix too.
config=etc/apt/apt.conf.d/10hakios.conf
if ! cmp -s "$1" "$config"; then
    staged=$(mktemp "${config}.XXXXXX")
    trap 'rm -f "$staged"' EXIT
    install -m 0644 "$1" "$staged"
    mv -f "$staged" "$config"
fi

# The system image supplies this bundle in /Applications. Bulk uicache scans
# both directories, so keep a matching bootstrap copy outside its app search.
# A different Sileo bundle may be a package update and is left in place.
if [ -d Applications/Sileo.app ] && [ ! -L Applications/Sileo.app ] &&
    [ -f /Applications/Sileo.app/Info.plist ] &&
    cmp -s Applications/Sileo.app/Info.plist /Applications/Sileo.app/Info.plist; then
    saved=var/lib/hakios/stock-apps/Sileo.app
    if [ ! -e "$saved" ] && [ ! -L "$saved" ]; then
        mkdir -p var/lib/hakios/stock-apps
        if mv Applications/Sileo.app "$saved"; then
            echo "jb-apt: Sileo uses its system application path"
        fi
    fi
fi

test -s etc/ssl/certs/cacert.pem
test -x usr/bin/apt-key
test -x usr/bin/gpgv
echo "jb-apt: writable lists prepared for $(id _apt)"
