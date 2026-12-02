#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
[ "$(uname)" = Darwin ] || { echo "metal-plugin-test: needs macOS (its Metal stands in for Darwin's)"; exit 0; }
HAKIOS=${HAKIOS:-../hakios-xnu-kernel}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
clang++ -std=c++17 -O1 -g -fsanitize=address -Wall -Wextra -Werror -Iinclude -c src/boot_args.cpp -o "$tmp/boot_args.o"
gpu=
if [ -n "$GPU" ]; then
	mkdir "$tmp/core"
	for f in src/pm4.cpp src/gpu.cpp src/command.cpp src/compute.cpp src/texture.cpp src/render.cpp src/link.cpp src/compiler.cpp src/metallib.cpp src/c_api.cpp src/fake_gpu.cpp; do
		clang++ -std=c++17 -O1 -g -fsanitize=address -Wall -Wextra -Werror -Iinclude -c "$f" -o "$tmp/core/$(basename "$f" .cpp).o"
	done
	gpu="-DHAKIOS_METAL_GPU $tmp/core/*.o"
	export HAKIOS_METAL_FAKE=1
fi
clang -O1 -g -fsanitize=address -Wall -Wno-unused-parameter -Iplugin -Iinclude -framework Foundation -framework Metal -lobjc \
	plugin/tests/metal_plugin_test.m plugin/HakiosMetal.m plugin/hakios_metallib.c $gpu "$tmp/boot_args.o" -lc++ -o "$tmp/metal_test"
files=
if [ -n "$1" ]; then
	for f in $(find "$1" -name '*.metallib' -type f); do
		if [ ! -f "$HAKIOS/tools/metallib.py" ] || python3 "$HAKIOS/tools/metallib.py" list "$f" >/dev/null 2>&1; then
			files="$files $f"
		fi
	done
fi
"$tmp/metal_test" $files 2>&1 | grep -v '^.*HakiosMetal: ' || true
"$tmp/metal_test" $files >/dev/null 2>&1
