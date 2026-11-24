#!/bin/bash
set -euo pipefail
[ $# -eq 1 ] || { echo "usage: tools/kernel-view.sh DIR" >&2; exit 2; }
source "$(dirname "${BASH_SOURCE[0]}")/../kernel/lib.sh"
overlay_view "$1"
