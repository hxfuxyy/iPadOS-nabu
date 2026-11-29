#!/var/jb/bin/sh
/var/jb/usr/libexec/firmware

app_is_registered() (
	requested=$1
	resolved=$(/var/jb/usr/bin/readlink -f "$requested" 2>/dev/null) || resolved=$requested
	entries=$(/var/jb/usr/bin/uicache -l) || return 1
	while IFS= read -r entry; do
		case "$entry" in
			*' : '*) registered=${entry#* : } ;;
			*) continue ;;
		esac
		if [ "$registered" = "$requested" ] || [ "$registered" = "$resolved" ]; then
			return 0
		fi
	done <<REGISTRATIONS
$entries
REGISTRATIONS
	return 1
)

for app in /var/jb/Applications/*.app; do
	[ -d "$app" ] || continue
	[ -d "/Applications/${app##*/}" ] && continue
	real=
	if [ -L "$app/Info.plist" ]; then
		plist=$(/var/jb/usr/bin/readlink -f "$app/Info.plist" 2>/dev/null) || plist=
		case "$plist" in
			*/Info.plist) real=${plist%/Info.plist} ;;
		esac
		[ "$real" != "$app" ] || real=
	fi
	(
		for path in "$app" ${real:+"$real"}; do
			app_is_registered "$path" && exit 0
		done
		for try in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24; do
			for path in "$app" ${real:+"$real"}; do
				registration=$(OS_ACTIVITY_DT_MODE=YES ACTIVITY_LOG_STDERR=1 CFLOG_FORCE_STDERR=1 \
					/var/jb/usr/bin/uicache -p "$path" 2>&1) || :
				case "$registration" in
					*'cannot use -[LSApplicationWorkspace registerApplicationDictionary:]'*)
						echo "prep.sh: LaunchServices disabled the registration API used for ${app##*/}"
						exit 1
						;;
				esac
				if app_is_registered "$path"; then
					echo "prep.sh: ${app##*/} registered from $path (try $try)"
					exit 0
				fi
			done
			sleep 5
		done
		echo "prep.sh: ${app##*/} could not be registered"
		exit 1
	) &
done
/var/jb/usr/sbin/pwd_mkdb -p /var/jb/etc/master.passwd 2>/dev/null
for package in debianutils apt dash bash zsh vi; do
	[ -x "/var/jb/Library/dpkg/info/$package.postinst" ] &&
		"/var/jb/Library/dpkg/info/$package.postinst" configure 99999 >/dev/null 2>&1
done
exit 0
