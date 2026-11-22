# Confined DSU data block device (experimental)

`dsudata=1` with `ufs=2` exposes `/dev/ufs_dsudata` and `/dev/rufs_dsudata`.
Default off. This is a block device only: no formatting, filesystem mount,
`/private/var` migration, or installer modification is included.

Read-only discovery needs no write arguments. Writes require **all three**:
`dsudata=1 ufs_write=1 dsudata_id=64_LOWERCASE_HEX_DIGITS` in the loader's
command line, and `dsudata=1 ufs_write=1` on the kernel command line.
The loader and kernel must both understand ABI 4. ABI 3 remains the default
when the feature is off; the kernel can still use ABI 3 for existing devices.
The existing darwin archive capability/claim is separate and unchanged.

The identity must come from the **installer-selected active slot's**
`/metadata/gsi/dsu/SLOT/lp_metadata`, verified against gsid's active slot and
installation. Do not authorize an identity merely copied from a raw scan log:
identical stale exports are not evidence of current ownership. Run
`python3 tools/dsudata-lp-id.py ACTIVE_SLOT_LP_METADATA` on the exported file.
This hashes exactly geometry block + header + tables (excluding file-tail
padding), the same prefix as the loader. Check both sizes and every physical
extent against the current installer/gsid mapping before passing the identity.
Discard the argument after DSU wipe/reinstall/resize; obtain fresh evidence.
The helper checks hashes/bounds for inspection; the loader independently
performs complete validation and physical-device/overlap checks every boot.

With the feature enabled, strict discovery accepts supported LP 10.0–10.2
export files with authenticated geometry/header/tables, one physical device
named userdata with exact firmware size, 4096-byte logical blocks, linear
source 0 extents, and no physical overlap. It checks all partitions, not just
the two named maps: names, descriptor shapes/ranges, group limits, extent
ownership, alignment, checked sizes, duplicate names, and complete-copy
agreement. Geometry limits: metadata <=128 KiB, slots 1–3; <=4096 total
extents. Unsupported layouts/flags fail closed. A missing data partition can
leave the validated system device readable. Malformed candidates are logged and
skipped; they cannot veto a valid map. Candidate maps are private; publication
happens after the entire scan, only if at least one valid map exists and all
valid system/data maps agree (including every extent). Different export hashes
with identical maps are duplicates; the first export identity is retained and
logged, and the existing identity gate still controls writes. LP exports have
no generation counter: neither disk offset nor scan order proves recency, so
two valid conflicting maps are refused. Rebuilt every boot.
The established system-only parser/discovery remains in `dsu_legacy.c` for
feature-off boots and existing OEM system commands; it cannot grant data I/O.

All data requests use the loader mailbox, including reads. Native UFS is
disabled for the whole feature-enabled run, even if requested, and its runtime
sysctl cannot turn it back on. No raw userdata capability is exported.
Bounds are checked before a write begins, and every map piece is preflighted.
Each write piece must flush and read back correctly before success. A failed
write/flush/readback reports failure; it may already have changed earlier
pieces, but never reports the whole request as successful. Explicit cache
synchronization is serialized through the mailbox and propagates firmware
flush errors. A write outside the data map is refused and logged.

The kernel supports 512-byte logical blocks with serialized 4096-byte RMW for
partial writes. Raw write offset/length must be multiples of 512; raw reads
can use arbitrary byte ranges. Full write requests crossing EOF are rejected
before any I/O. Strategy buffers use buf_map/buf_unmap, complete once, and
report errors/residuals. Writes currently issue one 4096-byte mailbox request
at a time, with flush/readback; this favors validation over throughput.

## Offline checks

From the worktree, run:

```sh
XNU_TREE=$XNU_SRC bash workbench/dsudata-check.sh
```

This runs the real parser, map helpers, mailbox dispatcher and kernel driver
under ASan/UBSan; optionally arm64 host tests under qemu if installed. It then
compiles the complete loader C translation unit for AArch64 UEFI with warnings
as errors, and checks the modified kernel driver against existing XNU headers
for arm64 syntax/types/formats. It neither assembles nor links XNU and does not
update the shared tree. All scratch files are inside the worktree and removed.
LeakSanitizer is disabled for the sandbox's ptrace limitation.

## Owner's tablet acceptance, in order

These are future checks, not performed by the implementation agent.
First save Android `gsi_tool status`, identify the current gsid slot using the
installer/gsid records, and export that slot's lp_metadata read-only. Example
commands for the owner, with `SLOT` replaced by the evidenced active slot:

```sh
adb shell su -c 'gsi_tool status'
adb exec-out su -c 'cat /metadata/gsi/dsu/SLOT/lp_metadata' > /tmp/nabu-active-lp_metadata
python3 tools/dsudata-lp-id.py /tmp/nabu-active-lp_metadata
```

Also compare the mapping with Android's current `userdata_gsi` device-mapper
map/size and the installer-selected size; `gsi_tool status` alone does not
supply extent evidence. The 16 GiB selection should report **17179869184 bytes**,
4194304 blocks of 4096. If the installer used decimal GB, use its actual byte
count instead; do not infer writable bounds from the UI label.

Integrate the worktree's changes and rebuild both kernel and loader using the
owner's existing build environment. An ordinary loader build is:

```sh
IDENTITY="$IOS/DeviceTree.bin" bash arch/arm64/boot/build.sh
```

Use the existing iPad loader identity override if that environment has one.
After integrating changes in the owner's main checkout and coordinating sole
access to the shared XNU build tree, the owner (not this worktree agent) can run:

```sh
# Owner only, in the integrated main checkout, using the staged toolchain.
THEOS=$THEOS DARWIN_RENOIR=$DARWIN_RENOIR XNU_SRC=$XNU_SRC XNUDEPS=$XNUDEPS TOOLCHAIN=cctools bash kernel/build.sh -j12
IDENTITY=$IDENTITY bash arch/arm64/boot/build.sh
(cd arch/arm64/boot && python3 mkpayload.py -o $WORK/usb.payload --usb loader.efi=loader.efi && python3 mkboot.py --board nabu -p $WORK/usb.payload -o $WORK/nabu-loader-usb.img)
```

The offline check deliberately does not build/link XNU. No new kernel source
files were added; the loader includes its new files directly. Do not update
the shared tree from a stale parallel checkout.

The usual owner
run command (with their rebuilt loader/kernel artifacts selected) is:

```sh
NOSYS=1 RET=3600 ROOT="$IOS/root26-dsu.apfs" ~/nabu-tb/tools-local/run-ipad.sh dsudata-ro buttons=1 cpufreq=1 ufs=2 battery=1 fb_hz=120 backlight=2 thermal=1 gpu=1 metal=1 camtl=1 gpu_present=1 fb_double=0 dsudata=1 ufs_native=0
```

Do the first boot read-only, with **no ufs_write**. In live.log require:
`dsu: system_gsi ...; userdata_gsi 17179869184 bytes, ...; dsudata_id=...`,
`dsudata: ... writable=0`, and
`ufs: dsudata: ... writable=0; native UFS disabled`.
Compare the complete map/identity to the authoritative export. Verify the two
device nodes exist, raw first/last-block reads work, and FWRITE is refused.
Check the system still boots. With `dsudata` absent, expect no data nodes and
the prior system/archive behavior. Each geometry-magic candidate logs its
metadata offset, geometry/header fields, checksum results, bounded partition
names/sizes, and selection or rejection reason. Rejections include the failed
check, relative/absolute offsets and values. A malformed candidate prints
`skipped WHY:` and scanning continues. Only `no valid LP map` or
`conflicting complete LP maps` prevents publication after a readable scan.
Missing or wrong identity must keep writable=0.

Only after the comparison, repeat the run command changing the name to
`dsudata-rw` and appending `ufs_write=1 dsudata_id=VERIFIED_HASH`.
Require writable=1 on BOTH loader and kernel lines and native UFS still off.
No automatic write probe runs on boot.

On the tablet, unmounted data only, as root, use the **confirmed** byte count:

```sh
bytes=17179869184
last=$((bytes / 4096 - 1))
dd if=/dev/rufs_dsudata of=/tmp/dsudata-tail.saved bs=4096 skip="$last" count=1
# Verify the saved file is exactly 4096 bytes before continuing.
wc -c /tmp/dsudata-tail.saved
dd if=/dev/urandom of=/tmp/dsudata-tail.pattern bs=4096 count=1
dd if=/tmp/dsudata-tail.pattern of=/dev/rufs_dsudata bs=4096 seek="$last" count=1 conv=notrunc
dd if=/dev/rufs_dsudata of=/tmp/dsudata-tail.readback bs=4096 skip="$last" count=1
cmp /tmp/dsudata-tail.pattern /tmp/dsudata-tail.readback
dd if=/tmp/dsudata-tail.saved of=/dev/rufs_dsudata bs=4096 seek="$last" count=1 conv=notrunc
```

Each successful loader write already flushes and verifies its physical piece.
Repeat via the block node while unmounted, check adjacent unchanged blocks,
then restore the saved tail and verify the restoration through the raw node.

```sh
dd if=/tmp/dsudata-tail.pattern of=/dev/ufs_dsudata bs=4096 seek="$last" count=1 conv=notrunc
dd if=/dev/rufs_dsudata of=/tmp/dsudata-tail.readback bs=4096 skip="$last" count=1
cmp /tmp/dsudata-tail.pattern /tmp/dsudata-tail.readback
dd if=/tmp/dsudata-tail.saved of=/dev/rufs_dsudata bs=4096 seek="$last" count=1 conv=notrunc
dd if=/dev/rufs_dsudata of=/tmp/dsudata-tail.restored bs=4096 skip="$last" count=1
cmp /tmp/dsudata-tail.saved /tmp/dsudata-tail.restored
```

Exercise DKIOCSYNCHRONIZECACHE/DKIOCSYNCHRONIZE via an ioctl-capable diagnostic;
plain sync is not evidence that the ioctl reached this driver. Over-end raw
and block writes must fail without modifying the saved tail. Check live.log
for `REFUSED`, `failed ... status`, `read back DIFFERENT`, or
`failed or did not read back`; none are expected on successful in-range I/O.
A forced firmware flush failure is host-tested; hardware fault injection is
still unverified. Compare hashes of system and physical neighbors using the
owner's read-only Android tooling after the test; never test writes to Android
or system devices. No HFS or persistence claim is made by these checks.
