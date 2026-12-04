#!/var/jb/bin/sh
export PATH=/var/jb/usr/bin:/var/jb/bin:/var/jb/usr/sbin:/var/jb/sbin:/usr/bin:/bin
export HOME=/var/root
[ -d /var/jb ] || exit 0
exec >>/dev/console 2>&1
echo 'jb-boot: configuring the Procursus prefix'

repair_ellekit_list() (
    db=/var/jb/Library/dpkg
    list=$db/info/ellekit.list
    [ ! -e "$list" ] && [ ! -L "$list" ] || exit 0
    seed=/jb/Library/dpkg
    [ -d /jb ] || seed=/private/preboot/jb/Library/dpkg
    [ -s "$seed/info/ellekit.list" ] || exit 0

    query=/var/jb/usr/bin/dpkg-query
    format='${Status} ${Version}'
    staged=$("$query" --admindir="$seed" -W -f="$format" ellekit) || exit 1
    installed=$("$query" --admindir="$db" -W -f="$format" ellekit 2>/dev/null) || exit 0
    case "$installed" in
        'install ok installed '*) [ "$installed" = "$staged" ] || exit 0 ;;
        *) exit 0 ;;
    esac

    temporary=$(mktemp "$list.XXXXXX") || exit 1
    trap 'rm -f "$temporary"' EXIT
    cat "$seed/info/ellekit.list" > "$temporary" && chmod 0644 "$temporary" || exit 1
    if ln "$temporary" "$list"; then
        echo 'jb-boot: restored ElleKit dpkg file list'
    else
        [ -f "$list" ]
    fi
)
repair_ellekit_list || echo 'jb-boot: could not restore ElleKit dpkg file list'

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
if [ -x /hakios/bin/uicache ] && [ -d /var/jb/Applications ]; then
    /hakios/bin/uicache --repair-registered || echo 'jb-boot: uicache execute-bit scan failed'
fi
