# System and data storage

With the packaged `ufs=2` boot arguments, the loader checks these backends in order on every boot.

1. **Dedicated GPT partitions.** LUN0 must have one `hakios_system` and one `hakios_data`,
   with exact, case-sensitive names and non-overlapping 4096-byte GPT geometry.
   Stream the raw APFS system image into `hakios_system`. Its container must fit inside the partition.
   Allocate 8 MiB to 1 TiB for `hakios_data`. The loader logs `storage: hakios partitions system ...`
   when it selects this pair. A partial pair, invalid geometry, or a missing or oversized APFS container
   causes the loader to log the reason and continue detection.
2. **Standalone.** If the loader reads an APFS `NXSB` header from the start of `super`, it uses that
   partition for the system and `userdata` for HFS+. The log shows `storage: standalone super system ...`.
   The [TWRP standalone procedure](twrp-flashing.md#mode-2-standalone-ipados-vol--full-storage-no-dsu)
   writes this layout and replaces Android.
3. **DSU.** The loader uses the existing Android LP metadata discovery and logs `storage: DSU system ...`
   on success. An incomplete dedicated pair with Android's usual `super` layout falls back here.

All three backends present the system as `/dev/ufs_dsu` and available data as `/dev/ufs_dsudata`
(and `/dev/rufs_dsudata` for raw access). On the two GPT-backed paths, writable data requires
`ufs_write=1` and first-boot HFS+ provisioning requires `hfs=1`, both packaged defaults.
The loader can provision a volume without an HFS+ signature and preserves an existing healthy volume.
On the dedicated path HakiOS storage writes are confined to `hakios_data`, including provisioning.
The loader keeps boot logs in RAM on this path. The two GPT-backed paths are selected independently of
`dsudata` and `dsudata_id`.

## DSU data volume

Android's DSU installation creates two dynamic partitions in `userdata`: `system_gsi`, which holds the iPadOS
system image, and `userdata_gsi`, sized in HakiOS Installer. HakiOS keeps its `/private/var` on `userdata_gsi`
as an HFS+ volume, so user data survives reboots. Android's own data is never written.

The loader owns the storage controller. The kernel reaches the data partition through the loader's mailbox
(`ufs=2`), and the loader checks every request against the validated partition map.

## Modes

| Boot arguments | Behaviour |
| --- | --- |
| `dsudata=auto ufs_write=1 hfs=1` (packaged default) | The loader validates the active DSU's map, prepares an HFS+ volume on `userdata_gsi` if needed, and allows writes inside it. Init mounts it on `/private/var`. |
| `dsudata=1` | Exposes `userdata_gsi` read-only as `/dev/ufs_dsudata` and `/dev/rufs_dsudata`. |
| `dsudata=1 ufs_write=1 dsudata_id=HASH` | As above, writable only if `HASH` matches the SHA-256 identity of the active slot's LP metadata. |
| `dsudata` absent or `0` | No data device; init has no `/private/var` and halts. |

`darwin/tools/mk-hakios-img.py` adds the packaged defaults to `hakios.img`. To compute the identity for the
explicit mode, export the active slot's metadata from rooted Android and hash it:

```sh
adb shell su -c 'gsi_tool status'
adb exec-out su -c 'cat /metadata/gsi/dsu/SLOT/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata
```

The identity changes whenever the DSU is wiped, reinstalled or resized.

## Partition map validation

The loader rebuilds the map on every boot and fails closed:

- It accepts LP metadata versions 10.0–10.2 with verified geometry, header and table checksums; one physical
  device named `userdata` of the exact firmware size; 4096-byte logical blocks; linear extents; at most
  128 KiB of metadata, 1–3 slots and 4096 extents.
- Every partition is checked, not only the two it uses: names, descriptor ranges, group limits, extent
  alignment and overlap, duplicate names, and agreement between metadata copies.
- Malformed candidates are logged and skipped. The map is published only after the whole scan, if at least
  one valid map exists and all valid maps agree. LP exports have no generation counter, so two valid
  conflicting maps are refused.
- Without the feature, the older system-only parser in `arch/arm64/boot/src/dsu_legacy.c` is used, and it
  cannot grant data access.

## I/O rules

- All data requests, reads included, go through the loader mailbox. The kernel's native UFS driver is
  disabled for the whole run and cannot be re-enabled at run time. No raw `userdata` access is exported.
- Bounds are checked before a write starts, and writes outside the data map are refused and logged.
- Each written piece is flushed and read back before the write is reported as successful. A failed write,
  flush or readback is reported as a failure even if earlier pieces were already written.
- Cache-synchronisation requests (`DKIOCSYNCHRONIZECACHE`) are serialised through the mailbox and return
  firmware flush errors.
- The kernel device uses 512-byte logical blocks with serialised 4096-byte read-modify-write for partial
  writes. Raw writes must be multiples of 512 bytes; writes crossing the end are rejected before any I/O.
  Writes go one 4096-byte request at a time, which favours verification over throughput.

The HFS+ side (fsck-lite, mount policy) is described in [components/hfs](../components/hfs/README.md).

## Host checks

```sh
XNU_TREE=$XNU_SRC bash workbench/dsudata-check.sh
```

This runs the real LP parser, map helpers, mailbox dispatcher and kernel driver under ASan and UBSan, compiles
the whole loader for AArch64 UEFI with warnings as errors, and checks the kernel driver against the XNU headers.
It does not link XNU or touch a device.

## Checking on a tablet

1. Boot once with `dsudata=1` and **without** `ufs_write`. The loader log should show the `system_gsi` and
   `userdata_gsi` sizes and `dsudata: ... writable=0`, and the kernel log `native UFS disabled`. Compare the
   reported size with the size chosen in the installer.
2. Check that `/dev/rufs_dsudata` reads its first and last blocks and refuses writes.
3. Writable modes should log `writable=1` on both the loader and kernel lines. Messages containing `REFUSED`,
   `read back DIFFERENT` or `failed ... status` indicate a problem.

Never test writes against Android or system partitions.
