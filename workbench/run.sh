#!/bin/bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

for test in repack_xnup_test mkboot_test hakios_img_test identity_test darwin_tools_test nabu_gpt_test bootargs_test wcn3990_services_test mtp_test gpu_admission_test; do
    python3 "workbench/$test.py"
done
workbench/apfs_image_test.sh
workbench/qmi/run.sh

scratch=$(mktemp -d)
trap 'rm -r "$scratch"' EXIT
cc_bin=${CC:-clang}
flags=(-std=c11 -Wall -Wextra -Werror -O2)
"$cc_bin" "${flags[@]}" -pthread workbench/fault_trace_test.c -o "$scratch/fault_trace"
"$scratch/fault_trace"
"$cc_bin" -std=gnu11 -O2 -Iarch/arm64/boot workbench/loader_dsu_test.c -o "$scratch/dsu"
"$scratch/dsu" data_confinement
"$scratch/dsu" mailbox_confinement
for scenario in storage_hakios storage_qcom_lun0 storage_incomplete storage_wrong_sizes standalone_detection; do
    "$scratch/dsu" "$scenario"
done
"$cc_bin" "${flags[@]}" -pthread workbench/loader_usb_isolation_test.c -o "$scratch/loader_usb_isolation"
"$cc_bin" "${flags[@]}" workbench/loader_start_test.c -o "$scratch/loader_start"
"$scratch/loader_start" startup
"$scratch/loader_usb_isolation"
"$cc_bin" "${flags[@]}" -Iarch/arm64/boot -Iworkbench workbench/loader_identity_test.c -o "$scratch/loader_identity"
"$scratch/loader_identity"
"$cc_bin" "${flags[@]}" -Iarch/arm64/boot -Iworkbench workbench/loader_window_test.c -o "$scratch/window"
for scenario in $("$scratch/window"); do
    "$scratch/window" "$scenario"
done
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
if command -v mkfs.fat >/dev/null && command -v mcopy >/dev/null; then
    truncate -s 40M "$scratch/volume.fat"
    mkfs.fat -F 32 -s 1 "$scratch/volume.fat" >/dev/null
    mkdir "$scratch/fat-files"
    for ((i = 0; i < 81; i++)); do
        printf -v name 'F%03d.TXT' "$i"
        printf x > "$scratch/fat-files/$name"
    done
    mcopy -i "$scratch/volume.fat" "$scratch/fat-files/"* ::
    "$scratch/fat_fs" "$scratch/volume.fat"
fi
for test in usbhost_pm8150b_test bq25970_test xiaomi_kb_test usb_uac_test usb_msc_recovery_test usb_automount_test venus_hfi_test nabu_torch_test oslog_test ramlog_test wcn3990_ap_test wifi_autojoin_test hotspot_nat_dhcp_test capture_timing_test audio_usb_objects_test; do
    "$cc_bin" "${flags[@]}" "workbench/$test.c" -o "$scratch/$test"
    "$scratch/$test"
done
"$cc_bin" "${flags[@]}" workbench/camera_nv12_test.c components/camera/src/camera_isp.c -lm -o "$scratch/camera_nv12_test"
"$scratch/camera_nv12_test"
"$cc_bin" "${flags[@]}" -Idrivers workbench/sleep_core_test.c -o "$scratch/sleep_core_test"
"$scratch/sleep_core_test"

python3 tools/boards.py --devices workbench/devices gen --out "$scratch/boards" > /dev/null
tools/kernel-view.sh "$scratch/kernel"
fake_flags=(-std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas -O1 -g -pthread -Iworkbench
    -Iworkbench/fakekernel -I"$scratch/kernel/bsd/dev" -I"$scratch/kernel/bsd" -I"$scratch/boards")
for test in apple80211_test station_test ufs_driver_test; do
    "$cc_bin" "${fake_flags[@]}" workbench/fakekernel/fakekernel.c "workbench/$test.c" -o "$scratch/$test"
    scenarios=$("$scratch/$test")
    while IFS= read -r scenario; do
        "$scratch/$test" "$scenario"
    done <<< "$scenarios"
    echo "$test: $(wc -l <<< "$scenarios") scenarios passed"
done

python3 tools/boards.py gen --out "$scratch/boards" > /dev/null
for spec in spmi_test:poll_irq ddr_driver_test:audio_sleep_votes backlight_driver_test:audio_sessions_overlap audio_device_test:io_power_sessions sound_driver_test:nabu_quad_pcm guard_test:gain_is_limited_not_clipped mic_driver_test:ring_and_clock; do
    name=${spec%:*}
    "$cc_bin" "${fake_flags[@]}" workbench/fakekernel/fakekernel.c "workbench/$name.c" -o "$scratch/$name"
    "$scratch/$name" "${spec#*:}"
done

arch/arm64/boot/build.sh
bash arch/arm64/boot/refind/build.sh "$scratch/hakios.efi"
"$cc_bin" "${flags[@]}" workbench/refind_test.c -o "$scratch/refind_test"
"$scratch/refind_test" arch/arm64/boot/loader.efi
