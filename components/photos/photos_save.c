/*
 * assetsd moves a finished screen recording into the library with renamex_np(..., RENAME_SECLUDE) when
 * -[PLFileSystemCapabilities isSecludeRenameCapable] says the volume can do it, which it takes from RENAME_EXCL.
 * HFS+ here has the second and not the first: Photos gave up ("Failed due to Photos failure"). Found by ios-hyper.
 */
#include <dispatch/dispatch.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static bool
no_seclude(id self, SEL _cmd)
{
	(void)self;
	(void)_cmd;
	return false;
}

static void
install(void *context)
{
	const intptr_t tries = (intptr_t)context;
	Class c = objc_getClass("PLFileSystemCapabilities");
	Method m = c != Nil ? class_getInstanceMethod(c, sel_registerName("isSecludeRenameCapable")) : NULL;

	if (m != NULL) {
		method_setImplementation(m, (IMP)no_seclude);
		fprintf(stderr, "hakios: photos: files are moved into the library with a plain rename\n");
	} else if (tries < 30) {
		dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
		    (void *)(tries + 1), install);
	} else {
		fprintf(stderr, "hakios: photos: PLFileSystemCapabilities not found\n");
	}
}

__attribute__((constructor))
static void
photos_save_start(void)
{
	install((void *)0);
}
