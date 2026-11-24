#!/bin/bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

usage() {
	cat <<'EOF'
Usage: kernel/export.sh [--to OUT] DIR
EOF
}
out=$KERNEL_DIR
while [ $# -gt 0 ]; do
	case "$1" in
	--to) out=${2:?--to needs a directory}; shift ;;
	-h|--help) usage; exit 0 ;;
	-*) die "unknown option $1 (see --help)" ;;
	*) break ;;
	esac
	shift
done
[ $# -eq 1 ] || die "usage: export.sh [--to OUT] DIR"
is_assembled_tree "$1" || die "$1 is not a tree made by assemble.sh"
D=$(cd "$1" && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)

if [ "$out" = "$KERNEL_DIR" ] && [ "$(assembled_tree "$D")" != "$(git -C "$D" rev-parse 'assembled^{tree}')" ]; then
	die "kernel/overlay or kernel/patches changed since $D was assembled: bring the tree up to date first
(kernel/assemble.sh --update $D), then work there and export"
fi

work=$(mktemp -d)
trap 'rm -rf "$work"; rm -f "$D/.git/hakios-export-index"' EXIT

tree_excludes "$D"
export GIT_INDEX_FILE=$D/.git/hakios-export-index
rm -f "$GIT_INDEX_FILE"
tree_git "$D" read-tree upstream
tree_git "$D" add -A .

mkdir -p "$work/overlay" "$work/patches"
unclaimed=
declare -A files_of
while IFS=$'\t' read -r status file; do
	case "$status" in
	A)
		if place=$(place_of "$file"); then
			to=$work/places/${place%%:*}/${file#"${place#*:}"/}
		else
			to=$work/overlay/$file
		fi
		mkdir -p "$(dirname "$to")"
		cp -p "$D/$file" "$to"
		;;
	*)
		if patch=$(patch_for "$file"); then
			files_of[$patch]+="$file"$'\n'
		else
			unclaimed+="  $file"$'\n'
		fi
		;;
	esac
done < <(tree_git "$D" diff --cached --no-renames --name-status upstream)
[ -z "$unclaimed" ] || die "changed files of Apple's that no line of kernel/patches/series claims:
$unclaimed"

for patch in $(series_patches); do
	[ -n "${files_of[$patch]:-}" ] || continue
	mapfile -t files < <(printf '%s' "${files_of[$patch]}")
	tree_git "$D" diff --cached --no-color --no-ext-diff --no-textconv --no-renames -U3 \
		--src-prefix=a/ --dst-prefix=b/ upstream -- "${files[@]}" |
		sed -E '/^index [0-9a-f]+\.\.[0-9a-f]+( [0-7]+)?$/d' > "$work/patches/$patch"
done
exported=$(tree_git "$D" write-tree)
unset GIT_INDEX_FILE

rm -rf "$out/overlay"
mv "$work/overlay" "$out/overlay"
for place in "${OVERLAY_PLACES[@]}"; do
	dir=${place%%:*}
	if [ "$out" = "$KERNEL_DIR" ]; then
		to=$REPO_DIR/$dir
		[ -d "$to" ] && find "$to" -type f ! -name README.md -delete
	else
		to=$out/places/$dir
		rm -rf "$to"
	fi
	if [ -d "$work/places/$dir" ]; then
		mkdir -p "$to"
		cp -pR "$work/places/$dir/." "$to/"
	fi
	[ -d "$to" ] && find "$to" -mindepth 1 -type d -empty -delete
done
mkdir -p "$out/patches"
rm -f "$out"/patches/*.patch
for patch in "$work"/patches/*.patch; do
	[ -e "$patch" ] && mv "$patch" "$out/patches/"
done
if [ "$out" = "$KERNEL_DIR" ]; then
	commit=$(tree_git "$D" commit-tree "$exported" -p upstream -m "$UPSTREAM_TAG + HakiOS (exported to the repository)")
	git -C "$D" symbolic-ref HEAD refs/heads/hakios
	git -C "$D" update-ref refs/heads/hakios "$commit"
	git -C "$D" read-tree "$commit"
	git -C "$D" tag -f assembled "$commit" > /dev/null
else
	cp "$SERIES" "$out/patches/series"
fi
log "$(find "$out/overlay" -type f | wc -l) files in overlay, $(find "$work/places" -type f 2> /dev/null | wc -l) in the places of the top, $(find "$out/patches" -name '*.patch' | wc -l) patches in $out"
