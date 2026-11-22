/* HakiOS static HFS+ registration. Runs after vfsinit has initialized VFS. */
#include "config.h"
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <pexpert/pexpert.h>
#include <os/atomic_private.h>
#include "../core/hfs.h"
#include "../core/hfs_iokit.h"

bool panic_on_assert;
static bool hfs_registered;
extern void hfs_checkpoint_all_for_exit(const char *reason);

void
hakios_hfs_sync_for_exit(const char *reason)
{
    if (os_atomic_load(&hfs_registered, acquire))
        hfs_checkpoint_all_for_exit(reason);
}
extern const struct vfsops hfs_vfsops;
extern const struct vnodeopv_desc hfs_vnodeop_opv_desc;
extern const struct vnodeopv_desc hfs_specop_opv_desc;
extern const struct vnodeopv_desc hfs_fifoop_opv_desc;

void
hakios_hfs_init(void)
{
    int enabled = 0;
    static vfstable_t handle;
    if (!PE_parse_boot_argn("hfs", &enabled, sizeof(enabled)) || enabled != 1)
        return;
    struct vnodeopv_desc *ops[] = {
        (struct vnodeopv_desc *)&hfs_vnodeop_opv_desc,
        (struct vnodeopv_desc *)&hfs_specop_opv_desc,
        (struct vnodeopv_desc *)&hfs_fifoop_opv_desc,
    };
    struct vfs_fsentry entry = {
        .vfe_vfsops = (struct vfsops *)&hfs_vfsops,
        .vfe_vopcnt = sizeof(ops) / sizeof(ops[0]),
        .vfe_opvdescs = ops,
        .vfe_fsname = "hfs",
        .vfe_flags = VFS_TBLNOTYPENUM | VFS_TBLLOCALVOL |
            VFS_TBL64BITREADY | VFS_TBLTHREADSAFE | VFS_TBLNATIVEXATTR |
            VFS_TBLREADDIR_EXTENDED | VFS_TBLVNOP_PAGEOUTV2 | VFS_TBLVNOP_PAGEINV2,
    };
    /* vfs_fsadd invokes hfs_init; publish no filesystem when gate is off. */
    int error = vfs_fsadd(&entry, &handle);
    if (error) {
        printf("hfs: built-in registration failed: %d\n", error);
        return;
    }
    hfs_init_zones();
    os_atomic_store(&hfs_registered, true, release);
    printf("hfs: registered (non-journaled HFS+, writes gated by DSU capability)\n");
}

/* Board storage has no IOMedia registry. External journals are refused above. */
int hfs_is_ejectable(const char *name __unused) { return 0; }
void hfs_iterate_media_with_content(const char *uuid __unused,
    int (*callback)(const char *, const char *, void *) __unused,
    void *arg __unused) { }
kern_return_t hfs_get_platform_serial_number(char *serial, uint32_t len)
{
    if (len) serial[0] = '\0';
    return KERN_NOT_SUPPORTED;
}

/* HFS+ mount diagnostics into the loader's log as well (the live log the host reads). */
extern void loader_log_line(const char *line);
int
hfs_say(const char *format, ...)
{
	char line[300];
	va_list list;

	va_start(list, format);
	int length = vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	loader_log_line(line);
	printf("%s", line);
	return length;
}
