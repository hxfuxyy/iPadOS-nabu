#!/var/jb/bin/sh
# An independent launchd job: no dependency on RC_JOBS, networking or test gestures.
export PATH=/var/jb/usr/bin:/var/jb/bin:/var/jb/usr/sbin:/var/jb/sbin:/usr/bin:/bin
export HOME=/var/root
[ -d /var/jb ] || exit 0
exec >>/dev/console 2>&1
echo 'jb-boot: configuring the Procursus prefix'
/var/jb/usr/libexec/firmware
for package in debianutils dash bash zsh vi; do
    script=/var/jb/Library/dpkg/info/$package.postinst
    [ ! -x "$script" ] || "$script" configure 99999
done
