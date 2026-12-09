/*
 * libhakios-camapp.dylib: Camera.app's preview given a size (iOS 26/27; etc/inject.conf names Camera).
 *
 * The preview is an AVSpatialOverCaptureVideoPreviewLayer whose one sublayer shows the session's image queue
 * (contents a CASlotProxy). AVFoundation sizes that sublayer from the over-capture geometry: the wide camera's
 * frame within the ultra wide's, from their base zoom factors -- and there is one camera here, whose camera
 * information has no base zoom factor (cameracaptured's preview stitcher reads it as 0 too). The size came out
 * 0x0 at the layer's centre (a layer dump on com.hakios.layers, logs/041316-run.log in hakios-sm7325): the frames
 * reached the image queue about 8 a second, cameracaptured and the window server did their work, and the preview
 * was black. A sublayer of the preview layer given an empty or NaN size takes the preview layer's bounds instead:
 * the picture fills the preview, as AVLayerVideoGravityResizeAspectFill would with one camera.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

typedef struct { double x, y, w, h; } rect;

static void
say(const char *format, ...)
{
	char line[600];
	va_list ap;
	int fd;

	va_start(ap, format);
	vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	if (fd >= 0) {
		write(fd, line, strlen(line));
		close(fd);
	}
}

static Class preview_class;

static bool
usable(rect r)
{
	return isfinite(r.x) && isfinite(r.y) && isfinite(r.w) && isfinite(r.h) && r.w > 0 && r.h > 0;
}

static void (*original_set_bounds)(id, SEL, rect);
static void (*original_set_frame)(id, SEL, rect);

static bool
is_preview(id layer)
{
	for (Class c = object_getClass(layer); c != Nil; c = class_getSuperclass(c)) {
		if (c == preview_class) {
			return true;
		}
	}
	return false;
}

static bool
fix(id self, rect *r, const char *what)
{
	static int told;
	id super;
	rect bounds;

	if (usable(*r) || preview_class == Nil) {
		return false;
	}
	super = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("superlayer"));
	if (super == nil || !is_preview(super)) {
		return false;
	}
	bounds = ((rect (*)(id, SEL))objc_msgSend)(super, sel_registerName("bounds"));
	if (!usable(bounds)) {
		return false;
	}
	if (!told) {
		told = 1;
		say("hakios: Camera: the preview's picture layer was given %s %g,%g %gx%g: the preview layer's %gx%g instead\n", what,
		    r->x, r->y, r->w, r->h, bounds.w, bounds.h);
	}
	*r = bounds;
	return true;
}

static void
set_bounds(id self, SEL sel, rect r)
{
	(void)fix(self, &r, "bounds");
	original_set_bounds(self, sel, r);
}

static void
set_frame(id self, SEL sel, rect r)
{
	(void)fix(self, &r, "frame");
	original_set_frame(self, sel, r);
}

/*
 * And where AVFoundation gives the sublayer no size at all (it stays at its first, 0x0), at the preview layer's
 * layout: each sublayer without a usable size gets the preview layer's bounds, centred.
 */
typedef void (*layout_fn)(id, SEL);
static layout_fn original_layouts[2];
static Class layout_classes[2];

static void
fix_sublayers(id self)
{
	static int told;
	rect bounds = ((rect (*)(id, SEL))objc_msgSend)(self, sel_registerName("bounds"));
	id sublayers = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("sublayers"));
	long count = sublayers != nil ? ((long (*)(id, SEL))objc_msgSend)(sublayers, sel_registerName("count")) : 0;

	if (!usable(bounds)) {
		return;
	}
	for (long i = 0; i < count; i++) {
		id sub = ((id (*)(id, SEL, long))objc_msgSend)(sublayers, sel_registerName("objectAtIndex:"), i);
		rect b = ((rect (*)(id, SEL))objc_msgSend)(sub, sel_registerName("bounds"));
		struct { double x, y; } centre = { bounds.x + bounds.w / 2, bounds.y + bounds.h / 2 };

		if (usable(b)) {
			continue;
		}
		if (told < 3) {
			told++;
			say("hakios: Camera: the preview's sublayer %s had bounds %g,%g %gx%g at layout: the preview's %gx%g instead\n",
			    object_getClassName(sub), b.x, b.y, b.w, b.h, bounds.w, bounds.h);
		}
		original_set_bounds(sub, sel_registerName("setBounds:"), (rect){ 0, 0, bounds.w, bounds.h });
		((void (*)(id, SEL, typeof(centre)))objc_msgSend)(sub, sel_registerName("setPosition:"), centre);
	}
}

static void
layout_0(id self, SEL sel)
{
	original_layouts[0](self, sel);
	fix_sublayers(self);
}

static void
layout_1(id self, SEL sel)
{
	original_layouts[1](self, sel);
	fix_sublayers(self);
}

typedef void (*add_fn)(id, SEL, id);
typedef void (*insert_fn)(id, SEL, id, unsigned);
static add_fn original_add;
static insert_fn original_insert;

static void
add_sublayer(id self, SEL sel, id layer)
{
	original_add(self, sel, layer);
	fix_sublayers(self);
}

static void
insert_sublayer(id self, SEL sel, id layer, unsigned index)
{
	original_insert(self, sel, layer, index);
	fix_sublayers(self);
}

static void
hook_layout(void)
{
	static const char *const names[2] = { "AVCaptureVideoPreviewLayer", "AVSpatialOverCaptureVideoPreviewLayer" };
	static const IMP with[2] = { (IMP)layout_0, (IMP)layout_1 };
	SEL layout = sel_registerName("layoutSublayers");

	for (int i = 0; i < 2; i++) {
		Class c = objc_getClass(names[i]);
		Method m = c != Nil ? class_getInstanceMethod(c, layout) : NULL;

		if (m == NULL) {
			continue;
		}
		/* (a method of its own, or one it inherits: the latter is added to the class, not replaced in CALayer) */
		if (class_addMethod(c, layout, with[i], method_getTypeEncoding(m))) {
			original_layouts[i] = (layout_fn)method_getImplementation(m);
		} else {
			original_layouts[i] = (layout_fn)method_setImplementation(m, with[i]);
		}
		layout_classes[i] = c;
	}
	{
		Class c = objc_getClass("AVCaptureVideoPreviewLayer");
		SEL add = sel_registerName("addSublayer:"), insert = sel_registerName("insertSublayer:atIndex:");
		Method a = c != Nil ? class_getInstanceMethod(c, add) : NULL, n = c != Nil ? class_getInstanceMethod(c, insert) : NULL;

		if (a != NULL) {
			original_add = (add_fn)method_getImplementation(a);
			if (!class_addMethod(c, add, (IMP)add_sublayer, method_getTypeEncoding(a))) {
				original_add = (add_fn)method_setImplementation(a, (IMP)add_sublayer);
			}
		}
		if (n != NULL) {
			original_insert = (insert_fn)method_getImplementation(n);
			if (!class_addMethod(c, insert, (IMP)insert_sublayer, method_getTypeEncoding(n))) {
				original_insert = (insert_fn)method_setImplementation(n, (IMP)insert_sublayer);
			}
		}
	}
}

enum { CAM_POSITION_FRONT = 1 };

typedef double (*default_zoom_fn)(id, SEL, id, long, bool);
static default_zoom_fn original_default_zoom;
static SEL graph_position;

static double
default_zoom(id self, SEL sel, id graph, long orientation, bool external_storage)
{
	double zoom = original_default_zoom(self, sel, graph, orientation, external_storage);

	if (zoom == 2.0 && graph != nil && ((long (*)(id, SEL))objc_msgSend)(graph, graph_position) == CAM_POSITION_FRONT) {
		static bool said;

		if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
			say("hakios: Camera: front camera default zoom 1.00x\n");
		}
		return 1.0;
	}
	return zoom;
}

static void
hook_default_zoom(void)
{
	char model[32];
	size_t size = sizeof(model);

	if (sysctlbyname("hw.machine", model, &size, NULL, 0) != 0 ||
	    (strcmp(model, "iPad12,1") != 0 && strcmp(model, "iPad12,2") != 0)) {
		return;
	}
	Class prefs = objc_getClass("CAMUserPreferences");
	Class graph = objc_getClass("CAMCaptureGraphConfiguration");
	SEL zoom = sel_registerName("defaultZoomFactorForGraphConfiguration:captureOrientation:outputToExternalStorage:");
	Method method = class_getInstanceMethod(prefs, zoom);

	graph_position = sel_registerName("devicePosition");
	Method position = class_getInstanceMethod(graph, graph_position);
	if (method == NULL || position == NULL || strcmp(method_getTypeEncoding(method), "d36@0:8@16q24B32") != 0 ||
	    strcmp(method_getTypeEncoding(position), "q16@0:8") != 0) {
		say("hakios: Camera: front camera default zoom selectors unavailable\n");
		return;
	}
	original_default_zoom = (default_zoom_fn)method_setImplementation(method, (IMP)default_zoom);
}

static signed char
cap_yes(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return 1;
}

typedef signed char (*cap_pos_fn)(id, SEL, long);
typedef signed char (*cap_mode_pos_fn)(id, SEL, long, long);
static cap_pos_fn orig_flash_for_pos;
static cap_pos_fn orig_torch_for_pos;
static cap_mode_pos_fn orig_flash_mode_pos;

static signed char
cap_flash_for_pos(id self, SEL sel, long pos)
{
	if (pos == 0) {
		return 1;
	}
	return orig_flash_for_pos ? orig_flash_for_pos(self, sel, pos) : 0;
}

static signed char
cap_torch_for_pos(id self, SEL sel, long pos)
{
	if (pos == 0) {
		return 1;
	}
	return orig_torch_for_pos ? orig_torch_for_pos(self, sel, pos) : 0;
}

static signed char
cap_flash_mode_pos(id self, SEL sel, long mode, long pos)
{
	if (pos == 0) {
		return 1;
	}
	return orig_flash_mode_pos ? orig_flash_mode_pos(self, sel, mode, pos) : 0;
}

typedef id (*caps_init_fn)(id, SEL, long);
static caps_init_fn original_caps_init;

static id
caps_init_host(id self, SEL sel, long host)
{
	id obj = original_caps_init(self, sel, host);
	if (obj != nil) {
		Class c = object_getClass(obj);
		Ivar iv = class_getInstanceVariable(c, "_backFlashSupported");
		if (iv != NULL) {
			*(unsigned char *)((char *)obj + ivar_getOffset(iv)) = 1;
		}
		iv = class_getInstanceVariable(c, "_backTorchSupported");
		if (iv != NULL) {
			*(unsigned char *)((char *)obj + ivar_getOffset(iv)) = 1;
		}
	}
	return obj;
}

static void
hook_rear_flash(void)
{
	char model[32];
	size_t size = sizeof(model);

	if (sysctlbyname("hw.machine", model, &size, NULL, 0) != 0 ||
	    (strcmp(model, "iPad12,1") != 0 && strcmp(model, "iPad12,2") != 0)) {
		return;
	}
	Class caps = objc_getClass("CAMCaptureCapabilities");
	if (caps == Nil) {
		say("hakios: Camera: CAMCaptureCapabilities class not found\n");
		return;
	}
	int hooked = 0;
	Method m = class_getInstanceMethod(caps, sel_registerName("isBackFlashSupported"));
	if (m != NULL) {
		method_setImplementation(m, (IMP)cap_yes);
		hooked++;
	}
	m = class_getInstanceMethod(caps, sel_registerName("isBackTorchSupported"));
	if (m != NULL) {
		method_setImplementation(m, (IMP)cap_yes);
		hooked++;
	}
	m = class_getInstanceMethod(caps, sel_registerName("isFlashSupportedForDevicePosition:"));
	if (m != NULL) {
		orig_flash_for_pos = (cap_pos_fn)method_setImplementation(m, (IMP)cap_flash_for_pos);
		hooked++;
	}
	m = class_getInstanceMethod(caps, sel_registerName("isTorchSupportedForDevicePosition:"));
	if (m != NULL) {
		orig_torch_for_pos = (cap_pos_fn)method_setImplementation(m, (IMP)cap_torch_for_pos);
		hooked++;
	}
	m = class_getInstanceMethod(caps, sel_registerName("isFlashOrTorchSupportedForMode:devicePosition:"));
	if (m != NULL) {
		orig_flash_mode_pos = (cap_mode_pos_fn)method_setImplementation(m, (IMP)cap_flash_mode_pos);
		hooked++;
	}
	m = class_getInstanceMethod(caps, sel_registerName("initWithHostProcess:"));
	if (m != NULL) {
		original_caps_init = (caps_init_fn)method_setImplementation(m, (IMP)caps_init_host);
		hooked++;
	}
	say("hakios: Camera: rear flash in CAMCaptureCapabilities (%d hooks)\n", hooked);
}

#define PHOTO_WATCHED 8

static const char *
text_of(id string)
{
	const char *text = string != nil ? ((const char *(*)(id, SEL))objc_msgSend)(string, sel_registerName("UTF8String")) : NULL;

	return text != NULL ? text : "-";
}

typedef void (*photo_event_fn)(id, SEL, id, id, id);
static struct {
	Class cls;
	SEL sel;
	IMP imp;
} photo_was[PHOTO_WATCHED];
static unsigned photo_watched;

static void
photo_event(id self, SEL sel, id output, id what, id error)
{
	photo_event_fn was = NULL;

	for (Class c = object_getClass(self); c != Nil && was == NULL; c = class_getSuperclass(c)) {
		for (unsigned i = 0; i < photo_watched; i++) {
			if (photo_was[i].cls == c && photo_was[i].sel == sel) {
				was = (photo_event_fn)photo_was[i].imp;
				break;
			}
		}
	}
	if (error != nil) {
		id key = ((id (*)(id, SEL, const char *))objc_msgSend)((id)objc_getClass("NSString"),
		    sel_registerName("stringWithUTF8String:"), "NSUnderlyingError");
		int depth = 0;

		for (id e = error; e != nil && depth < 3; depth++) {
			id info = ((id (*)(id, SEL))objc_msgSend)(e, sel_registerName("userInfo"));

			say("hakios: Camera: -[%s %s] error%s %s %ld, %s\n", object_getClassName(self), sel_getName(sel),
			    depth ? " (underlying)" : "", text_of(((id (*)(id, SEL))objc_msgSend)(e, sel_registerName("domain"))),
			    ((long (*)(id, SEL))objc_msgSend)(e, sel_registerName("code")),
			    text_of(info != nil ? ((id (*)(id, SEL))objc_msgSend)(info, sel_registerName("description")) : nil));
			e = info != nil && key != nil ? ((id (*)(id, SEL, id))objc_msgSend)(info, sel_registerName("objectForKey:"), key) : nil;
		}
	} else {
		say("hakios: Camera: -[%s %s] (%s)\n", object_getClassName(self), sel_getName(sel),
		    what != nil ? object_getClassName(what) : "nil");
	}
	if (was != NULL) {
		was(self, sel, output, what, error);
	}
}

static void
hook_photo_events(void)
{
	static const char *const selectors[] = {
		"captureOutput:didFinishProcessingPhoto:error:",
		"captureOutput:didFinishCaptureForResolvedSettings:error:",
	};
	unsigned classes = 0;
	Class *all = objc_copyClassList(&classes);

	for (unsigned i = 0; i < classes && photo_watched < PHOTO_WATCHED; i++) {
		const char *name = class_getName(all[i]);
		bool related = false;

		if (strncmp(name, "CAM", 3) != 0) {
			continue;
		}
		for (unsigned w = 0; w < photo_watched && !related; w++) {
			for (Class c = all[i]; c != Nil && !related; c = class_getSuperclass(c)) {
				related = c == photo_was[w].cls;
			}
			for (Class c = photo_was[w].cls; c != Nil && !related; c = class_getSuperclass(c)) {
				related = c == all[i];
			}
		}
		if (related) {
			continue;
		}
		unsigned count = 0;
		Method *methods = class_copyMethodList(all[i], &count);

		for (unsigned k = 0; k < count && photo_watched < PHOTO_WATCHED; k++) {
			const char *sel = sel_getName(method_getName(methods[k]));

			for (size_t j = 0; j < sizeof(selectors) / sizeof(selectors[0]); j++) {
				if (strcmp(sel, selectors[j]) == 0 && method_getNumberOfArguments(methods[k]) == 5) {
					photo_was[photo_watched].cls = all[i];
					photo_was[photo_watched].sel = method_getName(methods[k]);
					photo_was[photo_watched].imp = method_setImplementation(methods[k], (IMP)photo_event);
					photo_watched++;
					say("hakios: Camera: -[%s %s] watched\n", name, sel);
				}
			}
		}
		free(methods);
	}
	free(all);
	if (photo_watched == 0) {
		say("hakios: Camera: no photo capture delegate found: its events are not logged\n");
	}
}

__attribute__((constructor))
static void
camera_app_init(void)
{
	const char *name = getprogname();
	Class layer = objc_getClass("CALayer");
	Method bounds, frame;

	if (name == NULL || strcmp(name, "Camera") != 0) {
		return;
	}
	hook_default_zoom();
	hook_rear_flash();
	hook_photo_events();
	if (layer == Nil) {
		return;
	}
	preview_class = objc_getClass("AVCaptureVideoPreviewLayer");
	bounds = class_getInstanceMethod(layer, sel_registerName("setBounds:"));
	frame = class_getInstanceMethod(layer, sel_registerName("setFrame:"));
	if (preview_class == Nil || bounds == NULL || frame == NULL) {
		say("hakios: Camera: no AVCaptureVideoPreviewLayer or CALayer setters here: the preview is left alone\n");
		return;
	}
	original_set_bounds = (void (*)(id, SEL, rect))method_setImplementation(bounds, (IMP)set_bounds);
	original_set_frame = (void (*)(id, SEL, rect))method_setImplementation(frame, (IMP)set_frame);
	hook_layout();
	say("hakios: Camera: a sublayer of the preview layer without a size takes the preview's\n");
}
