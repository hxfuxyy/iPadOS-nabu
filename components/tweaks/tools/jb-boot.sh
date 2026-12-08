#!/var/jb/bin/sh
export PATH=/var/jb/usr/bin:/var/jb/bin:/var/jb/usr/sbin:/var/jb/sbin:/usr/bin:/bin
export HOME=/var/root
[ -d /var/jb ] || exit 0
exec >>/dev/console 2>&1
echo 'jb-boot: configuring the Procursus prefix'

repair_dpkg_lists() (
    db=/var/jb/Library/dpkg
    seed=/jb/Library/dpkg
    [ -d /jb ] || seed=/private/preboot/jb/Library/dpkg
    query=/var/jb/usr/bin/dpkg-query
    "$query" --admindir="$db" -W -f='${db:Status-Status} ${Package} ${Version}\n' | while read -r state package version; do
        [ "$state" = installed ] || continue
        list=$db/info/$package.list
        [ ! -e "$list" ] && [ ! -L "$list" ] || continue
        temporary=$(mktemp "$list.XXXXXX") || exit 1
        how=empty
        if [ -s "$seed/info/$package.list" ] &&
            [ "$("$query" --admindir="$seed" -W -f='${Version}' "$package" 2>/dev/null)" = "$version" ]; then
            cat "$seed/info/$package.list" > "$temporary" || { rm -f "$temporary"; exit 1; }
            how=seed
        fi
        chmod 0644 "$temporary" && mv -f "$temporary" "$list" || { rm -f "$temporary"; exit 1; }
        echo "jb-boot: dpkg file list for $package $version restored ($how)"
    done
)
repair_dpkg_lists || echo 'jb-boot: could not restore dpkg file lists'

if [ -x /hakios/bin/uicache ] && [ -d /var/jb/usr/bin ]; then
    if [ -L /var/jb/usr/bin ]; then
        target=$(readlink /var/jb/usr/bin)
        rm -f /var/jb/usr/bin && mkdir -p /var/jb/usr/bin
        for f in "$target"/*; do
            ln -s "$f" "/var/jb/usr/bin/${f##*/}"
        done
    fi
    rm -f /var/jb/usr/bin/uicache && ln -s /hakios/bin/uicache /var/jb/usr/bin/uicache && \
        echo 'jb-boot: linked /var/jb/usr/bin/uicache -> /hakios/bin/uicache'
fi
/var/jb/usr/libexec/firmware
for package in debianutils dash bash zsh vi; do
    script=/var/jb/Library/dpkg/info/$package.postinst
    [ ! -x "$script" ] || "$script" configure 99999
done
mkdir -p /var/jb/etc/sudoers.d
printf 'mobile ALL=(ALL) NOPASSWD: ALL\n' > /var/jb/etc/sudoers.d/mobile
chown 0:0 /var/jb/etc/sudoers.d/mobile && chmod 0440 /var/jb/etc/sudoers.d/mobile
if [ -f /var/jb/usr/lib/libellekit.dylib ]; then
    chmod 0755 /var/jb/usr/lib/libellekit.dylib
fi
if [ -x /hakios/bin/uicache ]; then
    for app in /Applications/Sileo.app /Applications/TrollStore.app; do
        if [ -d "$app" ]; then
            /hakios/bin/uicache -p "$app" || { sleep 2; /hakios/bin/uicache -p "$app" || echo "jb-boot: uicache failed for $app"; }
        fi
    done
    if [ -d /var/jb/Applications ]; then
        /hakios/bin/uicache --repair-registered || echo 'jb-boot: uicache execute-bit scan failed'
    fi
fi
