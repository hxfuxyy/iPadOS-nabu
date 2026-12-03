#!/var/jb/bin/sh
export PATH=/var/jb/usr/bin:/var/jb/bin:/var/jb/usr/sbin:/var/jb/sbin:/usr/bin:/bin
export HOME=/var/root
[ -d /var/jb ] || exit 0
exec >>/dev/console 2>&1
echo 'jb-boot: configuring the Procursus prefix'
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
