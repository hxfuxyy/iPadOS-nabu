# Apple HFS+ built-in

Imported from apple-oss-distributions/hfs **hfs-715.100.10**, commit
`d1bac2f062e6e9c0dfcce302d9aacb10173d0eea`. See `APPLE_LICENSE` and
`MANIFEST.json` (upstream and local SHA-256 per imported file, selected units).
Upstream copyright notices remain in every file. HakiOS modifications dated
2026-11-18 are described below. No network fetch is part of this build.

## Integration and policy

`kernel/lib.sh` maps core/, port/ and the required encoding header into
`bsd/hfs/`. `kernel/patches/0001-build.patch` compiles all **37 core C files**
and `port/hfs_builtin.c` as standard built-in XNU units. No kext bundle, IOKit
matching, HAKIOS_OBJECTS environment variable or kernel/build.sh change is
required. The standalone build additionally produces `out/libhfs.a`.

`0007-vfs.patch` calls `hakios_hfs_init()` at the end of `vfsinit()`, after the
vnode vectors, static filesystem list, type-number allocator state, and decmpfs
initialization. The shim calls **vfs_fsadd** with the three upstream vnode-op
vectors and initializes HFS zones. Only **hfs=1** registers the filesystem;
missing, zero, or other values leave HFS unavailable. Init separately selects
HFS+ for /private/var when `hfs=1 dsudata=1 ufs_write=1`.

Writable mounts require the loader-authorized DSU block device and an
unprotected, non-journaled HFS+ v4 or HFSX v5 volume. Dirty writable volumes
run fsck-lite before HFS opens its metadata vnodes. It validates the
extents overflow, catalog and attributes B-trees, then rebuilds the bitmap
from the system and file forks and refreshes catalog counters. An extent of a
user file, attribute fork or overflow record that lands on blocks another file
already holds gets its own copy in free space, and the extent is pointed at it
(up to 32 per mount); cross-links in system files still refuse the mount. A
volume carrying the runtime Inconsistent mark is checked the same way, clean or
not, and the mark is cleared when no tree node is damaged. Update mounts,
content protection, journal replay and legacy HFS ioctl/fsctl controls are disabled.

## KPI/configuration changes and stubs

- Each core C unit includes `port/config.h` first, overriding the kernel's global
  protection/feature options only for HFS. CONFIG_PROTECT, QUOTA, SEARCHFS and
  secluded rename are off; FIFO, named streams, directory-hardlink code and
  compression interfaces are compiled. Compression providers/actual compressed
  files are not validated. No AppleKeyStore headers or crypto services required.
- `hfs_iokit.cpp` is retained as reference but not linked. No IOService startup,
  kext unload, kext load-tag retain/release, or sysctl constructors are used.
  HFS sysctls use XNU's built-in SYSCTL startup set. XNU initializes decmpfs once.
- UPL allocation uses `ubc_create_upl_external`, the implementation backing the
  old kext KPI. Journal memory sizing uses `kernel_sysctlbyname`, the built-in
  implementation behind the sysctlbyname KPI, with its real signature declared.
- `hfs_is_ejectable` returns 0 for the board's fixed storage. IOMedia external
  journal iteration does nothing; platform serial-number queries return
  KERN_NOT_SUPPORTED and an empty string. These are **explicit stubs**, irrelevant
  to the admitted non-journaled fixture. AppleKeyStore entry points are excluded,
  not success-stubbed. The vnode interface reports class D and accepts
  protection-class hints without storing them. Legacy encoding kexts are not
  built; HFS+ Unicode tables/wrappers are compiled in core/.
- A fresh mount enables the XNU extended-security fallback for HFS+ ACLs.
  The vnode ioctl entry accepts the advisory purgeable mark the wallpaper store asks for
  and handles full and barrier fsync through HFS and the block device.
- Rename supports `RENAME_EXCL` and `RENAME_SWAP`. Swap exchanges the catalog
  names of two files or two directories, keeping their CNIDs, data, children and
  xattrs attached to the original objects. It rejects hard-link entries and
  cross-parent directory swaps involving directory hard-link ancestry.
- `panic_on_assert` is supplied by the shim. The upstream assertion/debug paths
  otherwise remain. No missing block, vnode, UBC, allocation or journal KPI was
  replaced with a success stub.

## Offline checks (no shared-tree writes or kernel build)

From the repository root, using the existing assembled XNU tree and SDK headers:

```sh
XNU_SRC=/path/to/xnu-nabu components/hfs/build.sh
python3 workbench/hfs_check.py \
  --xnu /path/to/xnu-nabu \
  --kernel /path/to/xnu-nabu/BUILD/obj/mach.development.bcm2837 \
  --kernel-command /path/to/xnu-nabu/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/vfs_conf.o.json \
  --ld64 /path/to/xnu-nabu-deps/host/bin/ld64
python3 workbench/hfs_image_test.py
# Optional on a host that can handle a full 30 GiB image:
HFS_LARGE_TEST=1 python3 workbench/hfs_image_test.py
```

Set XNU_SDK for a different Kernel.framework header directory's SDK root.
The second check also recompiles every HFS unit with the **exact existing vfs_conf
compiler arguments**, changing only input/output and adding the SDK header path.
It combines the HFS objects with `ld64 -r`, inventories undefined symbols against
an existing kernel (including localized private externs), checks duplicate
globals, and applies the patch series to a sparse upstream scratch tree inside
this worktree. Inventory is in `out/symbols.json`; per-file compiler logs and
archives are under `out/`. This proves object compilation/relocatable linkage,
not a full kernel link, boot, runtime KPI behavior, or a successful mount.
Upstream warnings remain (packed-member addresses, deprecated min/max and old
prototypes); no warning is being reported as a compile failure or hidden KPI.

## Format and tablet acceptance

Use the exact logical userdata_gsi byte size and installer-verified identity
described in [DSU data access](../../Documentation/dsudata.md). Substitute the
real values for `BYTES` and `VERIFIED_ID`.

```sh
python3 workbench/hfs_image.py userdata-hfs.bin --bytes "$BYTES" --dsudata-id "$VERIFIED_ID"
fastboot oem dsu hfs
fastboot stage userdata-hfs.bin
```

Run these commands with the kernel stopped. The package holds only initialized
filesystem metadata. The loader resolves the verified map again, refuses an
existing HFS signature at the primary header, and writes the metadata and the
two headers through the checked userdata_gsi extents. For volumes of at least
16 GiB, use the updated loader to expand the compact package. It writes the
bitmap and initialized B-tree nodes, then zeroes the unused nodes in each
tree fork. The primary header is
written last. Free space is left as it was on disk, so this is a format and
does not erase old contents. Upload the usual boot payload after staging.

Without `--dsudata-id`, the formatter creates a full empty image at the
requested size. `--fixture` adds the previous read-only test files and xattr to
a full image for separate testing. Both modes refuse existing output paths.
New images use a case-sensitive HFSX catalog. An existing case-folded HFS+
volume can use the rename changes as-is. Switching it to HFSX requires a
fresh format and restoring the data from backup.

Add these arguments to the regular tablet boot and use the same verified ID.

```text
ufs=2 ufs_native=0 hfs=1 dsudata=1 ufs_write=1 dsudata_id=VERIFIED_ID
```

Confirm `dsudata: installed empty HFS+ (BYTES bytes); metadata read back` in the
loader provisioning log. On first boot look for `ufs: dsudata: BYTES bytes
writable=1; native UFS disabled`, `hfs: mounted HakiOSData on device
ufs_dsudata (read-write)`, and `init: HFS+ /private/var mounted (seeded)`.
Run a built and signed `workbench/hfs_mount_probe.c` as
`hfs_mount_probe --writable /private/var`. It reports:

```text
HFS read-write checks passed (rename, symlink, xattr, mmap, fsync)
HFS ENOSPC check passed (over-capacity F_PREALLOCATE)
```

Build and sign `tests/var_compat_probe.c` for Darwin and run it as root on the
booted system. It checks the HFS+ mount type, the ACL capability and directory
round trip with inheritance flags, the strict directory attribute request used by `dirs_cleaner`,
file and cross-parent directory swaps, an extent-backed xattr, case handling,
the class D label, the advisory purgeable mark, and both sync commands.

Write a test file in /private/var and end the run with `oem stop`,
`loader_return_after`, or Darwin shutdown. Look for
`hfs: synced and marked clean for oem stop`,
`hfs: synced and marked clean for loader_return_after`, or
`hfs: synced and marked clean for shutdown unmount` before ending the run.
On the next boot look for `init: HFS+ /private/var mounted (existing data)`
and verify the file contents.

After about two seconds without writes, the worker logs
`hfs: synced and marked clean for idle checkpoint`. The next metadata
transaction logs `hfs: marked dirty before metadata update` after committing
the dirty header. A power cut during an active metadata transaction can
still leave a partially applied operation.

If fsck-lite finds damaged nodes, the kernel refuses the writable mount and
init halts: RESET DATA in the boot menu starts the volume anew. The log reports `hfs: fsck-lite found N damaged nodes;
volume kept read-only (data preserved)`. With `hfs=1 dsudata=1 ufs_write=1`,
`hfs_wipe_damaged=1` explicitly allows fsck-lite to replace the DSU filesystem
with an empty HFSX volume after it confirms B-tree damage. This discards access
to the old filesystem's files. An Inconsistent mark on a volume whose trees
are sound no longer stops the boot; with damaged nodes it still does.

When the primary volume header is lost or damaged and the alternate is sane,
the loader copies the alternate over it with the unmounted bit cleared, so the
mount runs fsck-lite. With both headers damaged nothing is written.

With `hfs=1 dsudata=1 hfs_repair=1`, init requests a read-only HFS+ mount at
/private/var for diagnostics. Successful diagnostics skip seeding. If the
damaged volume cannot mount, init halts.
