# shellcheck shell=bash disable=SC2034
KERNEL_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
OVERLAY=$KERNEL_DIR/overlay
REPO_DIR=$(cd "$KERNEL_DIR/.." && pwd)
OVERLAY_PLACES=(
	"arch/arm64/kernel:osfmk/arm64"
	"crypto:osfmk/minicrypto"
	"fs/apfs:bsd/miscfs/apfs"
	"fs/ramfs:bsd/miscfs/ramfs"
	"components/hfs/core:bsd/hfs/core"
	"components/hfs/port:bsd/hfs/port"
	"components/hfs/hfs_encodings:bsd/hfs/hfs_encodings"
	"arch/arm64/include/pexpert:pexpert/pexpert/arm64"
	"arch/arm64/configs/xnu:config"
	"security/amfi:libkern/amfi"
	"drivers/board:bsd/dev/board"
	"drivers/iokit:iokit/Kernel"
	"include/board:bsd/sys/board"
	"include/external:EXTERNAL_HEADERS"
)

overlay_view() {
	local view=$1 file tree
	mkdir -p "$view"
	while IFS=$'\t' read -r file tree; do
		mkdir -p "$view/$(dirname "$tree")"
		ln -sfn "$REPO_DIR/$file" "$view/$tree"
	done < <(overlay_files)
}

overlay_files() {
	local place dir prefix
	(cd "$OVERLAY" && find . -type f | sed 's|^\./||' | LC_ALL=C sort) | awk '{ printf "kernel/overlay/%s\t%s\n", $0, $0 }'
	for place in "${OVERLAY_PLACES[@]}"; do
		dir=${place%%:*} prefix=${place#*:}
		[ -d "$REPO_DIR/$dir" ] || continue
		(cd "$REPO_DIR/$dir" && find . -type f ! -name README.md | sed 's|^\./||' | LC_ALL=C sort) |
			awk -v d="$dir" -v p="$prefix" '{ printf "%s/%s\t%s/%s\n", d, $0, p, $0 }'
	done
}

place_of() {
	local place
	for place in "${OVERLAY_PLACES[@]}"; do
		case "$1" in "${place#*:}"/*) echo "$place"; return 0 ;; esac
	done
	return 1
}
PATCHES=$KERNEL_DIR/patches
SERIES=$PATCHES/series
# shellcheck source=UPSTREAM
source "$KERNEL_DIR/UPSTREAM"

log() { echo "${0##*/}: $*"; }
die() { echo "${0##*/}: $*" >&2; exit 1; }

TREE_EXCLUDES=(/BUILD/ /bsd/dev/board/nt36523_fw.h /bsd/dev/board/board_table.h '*.orig' '*.rej')

tree_excludes() {
	mkdir -p "$1/.git/info"
	{
		echo "# kernel/lib.sh (TREE_EXCLUDES): what the build makes in this tree"
		printf '%s\n' "${TREE_EXCLUDES[@]}"
	} > "$1/.git/info/exclude"
}

nt36523_stub() {
	printf '%s\n' '/* No NT36523 firmware; see tools/mk-nt36523-fw.py. */' \
		'#ifndef _HAKIOS_NT36523_FW_H' '#define _HAKIOS_NT36523_FW_H' '#define NT36523_FW_LENGTH 0' \
		'static const unsigned char nt36523_fw[1] = { 0 };' '#endif'
}

series_patches() {
	awk '!/^[[:space:]]*(#|$)/ && !seen[$1]++ { print $1 }' "$SERIES"
}

patch_for() {
	local file=$1 patch pattern
	while read -r patch patterns; do
		case "$patch" in ''|'#'*) continue ;; esac
		for pattern in $patterns; do
			[ "${pattern%/}" = "$pattern" ] || pattern="$pattern*"
			# shellcheck disable=SC2254
			case "$file" in
			$pattern) echo "$patch"; return 0 ;;
			esac
		done
	done < "$SERIES"
	return 1
}

tree_git() {
	local tree=$1
	shift
	git -C "$tree" -c core.quotepath=false -c diff.noprefix=false -c diff.mnemonicPrefix=false \
		-c diff.algorithm=myers -c core.autocrlf=false -c user.name=hakios -c user.email=hakios@localhost "$@"
}

assembled_tree() {
	local D=$1 patch
	export GIT_INDEX_FILE=$D/.git/hakios-assemble-index
	rm -f "$GIT_INDEX_FILE"
	tree_git "$D" read-tree upstream
	local list=$D/.git/hakios-overlay-list
	overlay_files > "$list"
	cut -f1 "$list" | sed "s|^|$REPO_DIR/|" | git --git-dir="$D/.git" hash-object -w --stdin-paths > "$list.hashes"
	cut -f1 "$list" | while IFS= read -r file; do
		if [ -x "$REPO_DIR/$file" ]; then echo 100755; else echo 100644; fi
	done > "$list.modes"
	paste -d ' ' "$list.modes" "$list.hashes" | paste - <(cut -f2 "$list") |
		git --git-dir="$D/.git" update-index --add --index-info
	rm -f "$list" "$list.hashes" "$list.modes"
	for patch in $(series_patches); do
		[ -f "$PATCHES/$patch" ] || continue
		tree_git "$D" apply --cached --whitespace=nowarn "$PATCHES/$patch" ||
			die "patches/$patch does not apply to $UPSTREAM_TAG"
	done
	tree_git "$D" write-tree
	rm -f "$GIT_INDEX_FILE"
	unset GIT_INDEX_FILE
}

is_assembled_tree() {
	[ -d "$1/.git" ] && git -C "$1" rev-parse -q --verify refs/tags/upstream > /dev/null 2>&1
}
