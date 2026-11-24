#!/bin/bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

usage() {
	cat <<'EOF'
Usage: kernel/import-patch.sh [--tree DIR] [--from SRC] PATCH...
EOF
}
tree='' from=()
while [ $# -gt 0 ]; do
	case "$1" in
	--tree) tree=${2:?--tree needs a directory}; shift ;;
	--from) from=(--from "${2:?--from needs a repository}"); shift ;;
	-h|--help) usage; exit 0 ;;
	-*) die "unknown option $1 (see --help)" ;;
	*) break ;;
	esac
	shift
done
[ $# -ge 1 ] || die "usage: import-patch.sh [--tree DIR] [--from SRC] PATCH..."
for patch in "$@"; do
	[ -f "$patch" ] || die "no such patch: $patch"
done

temporary=''
if [ -z "$tree" ]; then
	default=$(cd "$KERNEL_DIR/../.." && pwd)/${UPSTREAM_TAG%%.*}-hakios
	if is_assembled_tree "${XNU_SRC:-$default}"; then
		tree=${XNU_SRC:-$default}
	else
		temporary=$(mktemp -d)
		trap 'rm -rf "$temporary"' EXIT
		tree=$temporary/xnu
	fi
fi
if [ -n "$temporary" ]; then
	"$KERNEL_DIR/assemble.sh" "${from[@]}" "$tree"
else
	"$KERNEL_DIR/assemble.sh" --update "$tree"
	[ -z "$(git -C "$tree" status --porcelain)" ] ||
		die "$tree has work that is not in the repository: export it first (kernel/export.sh $tree)"
fi

for patch in "$@"; do
	log "applying ${patch##*/}"
	git -C "$tree" apply --whitespace=nowarn "$(cd "$(dirname "$patch")" && pwd)/${patch##*/}" ||
		die "${patch##*/} does not apply to the tree as the repository has it (nothing was exported)"
done
"$KERNEL_DIR/export.sh" "$tree"
log "done: review with git diff, then commit"
