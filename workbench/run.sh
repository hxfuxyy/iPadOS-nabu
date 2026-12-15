#!/bin/bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

for test in mkboot_test hakios_img_test identity_test darwin_tools_test bootargs_test wcn3990_services_test mtp_test; do
    python3 "workbench/$test.py"
done
workbench/apfs_image_test.sh
workbench/qmi/run.sh

scratch=$(mktemp -d)
trap 'rm -r "$scratch"' EXIT
cc_bin=${CC:-clang}
flags=(-std=c11 -Wall -Wextra -Werror -O2)
"$cc_bin" "${flags[@]}" -Idrivers workbench/bt_queue_test.c -o "$scratch/bt_queue"
scenarios=$("$scratch/bt_queue")
while IFS= read -r scenario; do
    "$scratch/bt_queue" "$scenario"
done <<< "$scenarios"
"$cc_bin" "${flags[@]}" workbench/slpi_test.c drivers/board/sensors_see.c -o "$scratch/slpi"
"$scratch/slpi"
"$cc_bin" "${flags[@]}" workbench/ab_slot_test.c arch/arm64/boot/src/ab_slot.c -o "$scratch/ab_slot"
"$scratch/ab_slot"
"$cc_bin" "${flags[@]}" workbench/bt_hid_test.c darwin/userland/bt_hid_parser.c -o "$scratch/bt_hid"
"$scratch/bt_hid"
"$cc_bin" "${flags[@]}" workbench/fat_fs_test.c fs/fat/fat_core.c -o "$scratch/fat_fs"
"$scratch/fat_fs"
for test in usbhost_pm8150b_test bq25970_test xiaomi_kb_test usb_uac_test usb_automount_test venus_hfi_test nabu_torch_test ramlog_test wcn3990_ap_test hotspot_nat_dhcp_test capture_timing_test; do
    "$cc_bin" "${flags[@]}" "workbench/$test.c" -o "$scratch/$test"
    "$scratch/$test"
done
"$cc_bin" "${flags[@]}" -Idrivers workbench/sleep_core_test.c -o "$scratch/sleep_core_test"
"$scratch/sleep_core_test"

arch/arm64/boot/build.sh
bash arch/arm64/boot/refind/build.sh "$scratch/hakios.efi"
"$cc_bin" "${flags[@]}" workbench/refind_test.c -o "$scratch/refind_test"
"$scratch/refind_test" arch/arm64/boot/loader.efi
