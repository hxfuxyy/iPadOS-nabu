apfs_src_find() {
	local root=$1 d
	for d in "$root/../fs/apfs" "$root/xnu-src/xnu-8796.121.2/bsd/miscfs/apfs" \
		"$root/xnu/files/bsd/miscfs/apfs"; do
		if [ -f "$d/apfs_lib.c" ]; then
			(cd "$d" && pwd)
			return 0
		fi
	done
	echo "apfs-src.sh: apfs_lib.c is not in fs/apfs, an xnu-8796 tree or xnu/files" >&2
	return 1
}
