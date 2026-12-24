/*
 * faceunlockd: the face engine behind the lock screen and Settings (faceunlock.m). A root daemon that owns the front camera only
 * while asked to. RAW10 frames of /dev/hakios-camera -> 512x384 grey -> Vision's faces and Apple's faceprint, on the CPU ->
 * the cosine against the enrolled prints. It answers MATCH or NOMATCH and unlocks nothing itself. The prints stay in
 * STORE_PATH (0600, root). There is no depth camera: a good photo may pass, so it opens the lock screen and nothing else.
 *
 * One text line each way, then more lines for ENROLL:
 *   SCAN <ms>                -> MATCH <score> | NOMATCH <best score> | NOFACE | NOTENROLLED | ERROR <why>
 *   ENROLL                   -> READY, TURN <right> <down> in percent, SIDE <0..3> four times, ENROLLED <N> | ERROR <why>; ENOUGH may be sent meanwhile
 *   RESET -> OK, STATUS -> STATUS <enrolled prints> <threshold>
 *
 * From ios-hyper (melvincarroz), APSL-2.0: NOTICE.md.
 */
#import <objc/message.h>
#import <objc/runtime.h>
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <Vision/Vision.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <mach/mach_time.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#include "board/camera.h"       /* /dev/hakios-camera (userland/userland/src/board/camera.h = include/board/camera.h) */

#define SOCKET_PATH     "/var/run/com.hakios.faceunlockd.sock"
#define STORE_PATH      "/var/mobile/Library/Preferences/com.hakios.faceunlock.plist"
#define SELFTEST_MARK   "/var/run/com.hakios.faceunlockd.selftest"
#define OUT_W           512
#define OUT_H           384
#define PRINT_FLOATS    128
#define DEFAULT_THRESH  0.90
#define WANT_REVISION   3737841667UL    /* 16.5's faceprint (VNCreateFaceprintRequest private revision 0xDECAF003) */

int proc_pidpath(int pid, void *buffer, uint32_t buffersize);
#ifndef LOCAL_PEERPID
#define LOCAL_PEERPID   0x002
#endif
#ifndef SOL_LOCAL
#define SOL_LOCAL       0
#endif

static void
say(const char *fmt, ...)
{
	char line[400];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	if (n < 0) {
		return;
	}
	n = n > (int)sizeof(line) - 2 ? (int)sizeof(line) - 2 : n;
	line[n++] = '\n';
	static int console = -2;
	if (console == -2) {
		console = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK);
	}
	if (console >= 0) {
		write(console, "faceunlockd: ", 13);
		write(console, line, (size_t)n);
	}
}

static double
ms_since(uint64_t t)
{
	static mach_timebase_info_data_t tb;
	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	return (double)(mach_absolute_time() - t) * tb.numer / tb.denom / 1e6;
}

/* an NSError in one short line (its domain, code and text) */
static const char *
err_text(NSError *e, char *buf, size_t size)
{
	if (e == nil) {
		snprintf(buf, size, "no error object");
	} else {
		snprintf(buf, size, "%s %ld: %s", e.domain.UTF8String ?: "?", (long)e.code, e.localizedDescription.UTF8String ?: "?");
	}
	return buf;
}

/* ---- the picture (faceprobe's shrink, unchanged) ---------------------------------------------------------------- */

static BOOL
shrink(const struct hakios_camera_frame *h, const uint8_t *px, uint8_t *out)
{
	static uint16_t lin[OUT_W * OUT_H];
	const unsigned bx = h->width / OUT_W, by = h->height / OUT_H;
	const unsigned g0 = (h->bayer == 0 || h->bayer == 3) ? 1 : 0, g1 = 1 - g0;
	const int black = (int)(h->black >> 2);
	uint32_t hist[256] = { 0 };

	if (bx < 2 || by < 2 || h->format != 1) {
		return NO;      /* (a mode under 1024 x 768, or not RAW10: not what this was made for) */
	}
	for (unsigned oy = 0; oy < OUT_H; oy++) {
		for (unsigned ox = 0; ox < OUT_W; ox++) {
			unsigned r = oy * by, c = ox * bx, acc = 0;
			const unsigned rr[4] = { r, r + 1, r + by / 2, r + by / 2 + 1 };
			const unsigned cc[4] = { c + g0, c + g1, c + bx / 2 + g0, c + bx / 2 + g1 };
			for (int k = 0; k < 4; k++) {
				unsigned x = cc[k];
				acc += px[(size_t)rr[k] * h->stride + (x / 4) * 5 + (x % 4)];
			}
			int v = (int)(acc / 4) - black;
			v = v < 0 ? 0 : v > 255 ? 255 : v;
			lin[oy * OUT_W + ox] = (uint16_t)v;
			hist[v]++;
		}
	}
	const uint32_t n = OUT_W * OUT_H;
	uint32_t cum = 0;
	int lo = 0, hi = 255;
	for (int i = 0; i < 256; i++) {
		cum += hist[i];
		if (cum < n / 100) {
			lo = i;
		}
		if (cum <= n - n / 100) {
			hi = i;
		}
	}
	if (hi <= lo) {
		hi = lo + 1;
	}
	uint8_t lut[256];
	for (int i = 0; i < 256; i++) {
		double t = (double)(i - lo) / (hi - lo);
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		lut[i] = (uint8_t)lrint(255.0 * pow(t, 1 / 2.2));
	}
	for (uint32_t i = 0; i < n; i++) {
		out[i] = lut[lin[i]];
	}
	return YES;
}

/*
 * The grey picture turned upright into a BGRA buffer, which the caller releases. TURN: how many quarters clockwise the
 * sensor's picture has to go, which depends on how the tablet is held.
 */
static int turn = 1;

static CVPixelBufferRef
upright_buffer(const uint8_t *grey)
{
	const size_t w = OUT_W, h = OUT_H, bw = turn & 1 ? h : w, bh = turn & 1 ? w : h;
	CVPixelBufferRef pb = NULL;
	if (CVPixelBufferCreate(NULL, bw, bh, kCVPixelFormatType_32BGRA, NULL, &pb) != kCVReturnSuccess) {
		return NULL;
	}
	CVPixelBufferLockBaseAddress(pb, 0);
	uint8_t *base = CVPixelBufferGetBaseAddress(pb);
	const size_t row = CVPixelBufferGetBytesPerRow(pb);
	for (size_t y = 0; y < bh; y++) {
		uint32_t *out = (uint32_t *)(base + y * row);
		for (size_t x = 0; x < bw; x++) {
			size_t sx = turn == 0 ? x : turn == 1 ? y : turn == 2 ? w - 1 - x : w - 1 - y;
			size_t sy = turn == 0 ? y : turn == 1 ? h - 1 - x : turn == 2 ? h - 1 - y : x;
			out[x] = 0xff000000u | grey[sy * w + sx] * 0x010101u;
		}
	}
	CVPixelBufferUnlockBaseAddress(pb, 0);
	return pb;
}

/* ---- Vision ------------------------------------------------------------------------------------------------------- */

/* a request's private revisions, newest first (+privateRevisionsSet, else +supportedPrivateRevisions) */
static NSArray *
private_revisions(Class c)
{
	NSMutableArray *a = [NSMutableArray array];
	static const char *const names[] = { "privateRevisionsSet", "supportedPrivateRevisions" };
	for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
		SEL s = sel_registerName(names[k]);
		id set = [c respondsToSelector:s] ? ((id (*)(id, SEL))objc_msgSend)(c, s) : nil;
		if ([set isKindOfClass:NSIndexSet.class]) {
			[(NSIndexSet *)set enumerateIndexesWithOptions:NSEnumerationReverse usingBlock:^(NSUInteger i, BOOL *stop) {
				if (![a containsObject:@(i)]) {
					[a addObject:@(i)];
				}
			}];
		}
	}
	return a;
}

static NSString *
revision_name(Class c, NSUInteger rev)
{
	SEL s = sel_registerName("descriptionForPrivateRevision:");
	id d = nil;
	@try {
		d = [c respondsToSelector:s] ? ((id (*)(id, SEL, NSUInteger))objc_msgSend)(c, s, rev) : nil;
	} @catch (NSException *e) {
		d = nil;
	}
	return [d isKindOfClass:NSString.class] ? d : @"?";
}

static BOOL
set_revision(VNRequest *rq, NSUInteger rev, NSError *__autoreleasing *e)
{
	SEL s = sel_registerName("setRevision:error:");
	@try {
		return [rq respondsToSelector:s] &&
		    ((BOOL (*)(id, SEL, NSUInteger, NSError *__autoreleasing *))objc_msgSend)(rq, s, rev, e);
	} @catch (NSException *x) {
		return NO;
	}
}

/* the face detector: 0 = Vision's default; else the private revision (the legacy FaceCore one) */
static NSUInteger detector_rev;
static BOOL detector_fixed;

static NSUInteger
legacy_detector(void)
{
	static NSUInteger found;
	static BOOL looked;
	if (!looked) {
		looked = YES;
		Class c = VNDetectFaceRectanglesRequest.class;
		for (NSNumber *r in private_revisions(c)) {
			if ([revision_name(c, r.unsignedIntegerValue) rangeOfString:@"FaceCore"].location != NSNotFound) {
				found = r.unsignedIntegerValue;
				break;
			}
		}
		say("vision: the legacy FaceCore face detector is %s%lu", found ? "revision " : "not there ", (unsigned long)found);
	}
	return found;
}

static VNDetectFaceRectanglesRequest *
detector_request(NSUInteger rev)
{
	VNDetectFaceRectanglesRequest *rq = [[VNDetectFaceRectanglesRequest alloc] init];
	rq.usesCPUOnly = YES;
	NSError *e = nil;
	if (rev && !set_revision(rq, rev, &e)) {
		return nil;
	}
	return rq;
}

/* the faces of a picture, or nil with *why set when the detector itself failed (not: no face) */
static NSArray *
detect(CVPixelBufferRef pb, NSUInteger rev, NSError *__autoreleasing *why)
{
	VNDetectFaceRectanglesRequest *rq = detector_request(rev);
	if (rq == nil) {
		return nil;
	}
	VNImageRequestHandler *hd = [[VNImageRequestHandler alloc] initWithCVPixelBuffer:pb orientation:kCGImagePropertyOrientationUp
	    options:@{}];
	NSError *e = nil;
	BOOL ok = NO;
	@try {
		ok = [hd performRequests:@[ rq ] error:&e];
	} @catch (NSException *x) {
		ok = NO;
	}
	if (!ok) {
		if (why) {
			*why = e;
		}
		return nil;
	}
	return rq.results ?: @[];
}

static VNFaceObservation *
find_face(CVPixelBufferRef pb)
{
	VNFaceObservation *face = nil;
	@autoreleasepool {
		NSError *e = nil;
		NSArray *faces = detect(pb, detector_rev, &e);
		if (faces == nil && !detector_fixed) {
			/* (24A437's default detector has no CPU model here: the legacy one, once and for all) */
			char b[240];
			NSUInteger legacy = legacy_detector();
			say("vision: face detector %lu failed (%s)%s", (unsigned long)detector_rev, err_text(e, b, sizeof(b)),
			    legacy && detector_rev != legacy ? ": the legacy FaceCore one from now on" : "");
			detector_fixed = YES;
			if (legacy && detector_rev != legacy) {
				detector_rev = legacy;
				faces = detect(pb, detector_rev, NULL);
			}
		} else if (faces != nil && !detector_fixed) {
			detector_fixed = YES;
			say("vision: face detector %lu works", (unsigned long)detector_rev);
		}
		/* the biggest face: the one holding the phone */
		for (VNFaceObservation *f in faces) {
			if (!face || f.boundingBox.size.width * f.boundingBox.size.height >
			    face.boundingBox.size.width * face.boundingBox.size.height) {
				face = f;
			}
		}
	}
	return face;
}

/* the faceprint's request: WANT_REVISION first, then the others newest first; the revision it was made for */
static NSUInteger fp_revision;

static VNImageBasedRequest *
faceprint_request(void)
{
	static NSArray *cands;
	Class C = NSClassFromString(@"VNCreateFaceprintRequest");
	if (!C) {
		return nil;
	}
	if (!cands) {
		NSMutableArray *a = [NSMutableArray arrayWithObject:@(WANT_REVISION)];
		for (NSNumber *r in private_revisions(C)) {
			if (r.unsignedIntegerValue != WANT_REVISION) {
				[a addObject:r];
			}
		}
		cands = a;
	}
	for (NSNumber *r in cands) {
		VNImageBasedRequest *rq = [[C alloc] init];
		NSError *se = nil;
		if (set_revision(rq, r.unsignedIntegerValue, &se)) {
			if (fp_revision != r.unsignedIntegerValue) {
				fp_revision = r.unsignedIntegerValue;
				say("faceprint revision %lu (%s)", (unsigned long)fp_revision, revision_name(C, fp_revision).UTF8String);
			}
			rq.usesCPUOnly = YES;
			return rq;
		}
	}
	return nil;
}

/* 128 float32, unit length (so the dot product is the cosine), or nil (*why: Vision's error, if it gave one) */
static NSData *
faceprint(CVPixelBufferRef pb, VNFaceObservation *face, NSError *__autoreleasing *why)
{
	NSData *out = nil;
	@autoreleasepool {
		VNImageBasedRequest *rq = faceprint_request();
		if (!rq) {
			return nil;
		}
		@try {
			[rq setValue:@[ face ] forKey:@"inputFaceObservations"];
			VNImageRequestHandler *hd = [[VNImageRequestHandler alloc] initWithCVPixelBuffer:pb
			    orientation:kCGImagePropertyOrientationUp options:@{}];
			NSError *e = nil;
			if (![hd performRequests:@[ rq ] error:&e]) {
				if (why) {
					*why = e;
				}
				return nil;
			}
			id r = rq.results.firstObject, fp = nil;
			if ([r respondsToSelector:@selector(faceprint)]) {
				fp = [r performSelector:@selector(faceprint)];
			}
			if (!fp || ![fp respondsToSelector:@selector(descriptorData)]) {
				return nil;
			}
			NSData *d = [fp valueForKey:@"descriptorData"];
			NSUInteger count = [[fp valueForKey:@"elementCount"] unsignedIntegerValue];
			if (count != PRINT_FLOATS || ![d isKindOfClass:NSData.class] || d.length != count * sizeof(float)) {
				say("faceprint of %lu values, %lu bytes: not the expected %d floats", (unsigned long)count,
				    (unsigned long)d.length, PRINT_FLOATS);
				return nil;
			}
			float v[PRINT_FLOATS];
			memcpy(v, d.bytes, sizeof(v));
			double n2 = 0;
			for (int i = 0; i < PRINT_FLOATS; i++) {
				n2 += (double)v[i] * v[i];
			}
			if (!(n2 > 0)) {
				return nil;
			}
			float inv = (float)(1 / sqrt(n2));
			for (int i = 0; i < PRINT_FLOATS; i++) {
				v[i] *= inv;
			}
			out = [NSData dataWithBytes:v length:sizeof(v)];
		} @catch (NSException *x) {
			say("faceprint threw: %s", x.reason.UTF8String ?: "?");
			out = nil;
		}
	}
	return out;
}

static double
cosine(NSData *a, NSData *b)
{
	const float *x = a.bytes, *y = b.bytes;
	double s = 0;
	for (int i = 0; i < PRINT_FLOATS; i++) {
		s += (double)x[i] * y[i];
	}
	return s;
}

/* ---- the store: root's own file, 0600, written in one piece -------------------------------------------------------- */

static NSMutableArray *prints;
static double threshold = DEFAULT_THRESH;
static NSUInteger store_revision;       /* the faceprint revision the prints were made with (0: unknown, 16.5's file) */

static void
load_store(void)
{
	NSData *data = [NSData dataWithContentsOfFile:@STORE_PATH];
	id d = data.length ? [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:NULL] : nil;
	prints = [NSMutableArray array];
	if (![d isKindOfClass:NSDictionary.class]) {
		d = @{};
	}
	id list = d[@"prints"];
	for (id p in [list isKindOfClass:NSArray.class] ? list : @[]) {
		if ([p isKindOfClass:NSData.class] && [p length] == PRINT_FLOATS * sizeof(float)) {
			[prints addObject:p];
		}
	}
	threshold = [d[@"threshold"] isKindOfClass:NSNumber.class] ? [d[@"threshold"] doubleValue] : DEFAULT_THRESH;
	if (threshold < 0.5 || threshold > 0.999) {
		threshold = DEFAULT_THRESH;
	}
	store_revision = [d[@"revision"] isKindOfClass:NSNumber.class] ? [d[@"revision"] unsignedIntegerValue] : 0;
	struct stat st;
	if (stat(STORE_PATH, &st) == 0 && (st.st_mode & 0777) != 0600) {
		chmod(STORE_PATH, 0600);        /* (a file of 16.5's tweak could be 0644 for a moment) */
	}
}

static BOOL
save_store(void)
{
	NSMutableDictionary *d = [@{ @"prints": prints, @"threshold": @(threshold) } mutableCopy];
	if (fp_revision) {
		d[@"revision"] = @(fp_revision);
	}
	NSData *data = [NSPropertyListSerialization dataWithPropertyList:d format:NSPropertyListBinaryFormat_v1_0 options:0 error:NULL];
	const char *tmp = STORE_PATH ".new";
	unlink(tmp);
	int fd = data ? open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600) : -1;
	BOOL ok = NO;
	if (fd >= 0) {
		ok = fchmod(fd, 0600) == 0 && write(fd, data.bytes, data.length) == (ssize_t)data.length && fsync(fd) == 0;
		close(fd);
		ok = ok && rename(tmp, STORE_PATH) == 0;
	}
	if (!ok) {
		say("the store cannot be written: %s", strerror(errno));
		unlink(tmp);
	} else {
		store_revision = fp_revision;
	}
	return ok;
}

/* the prints usable with this Vision: made with the revision it gives now (16.5's file has none: taken as 3737841667) */
static BOOL
prints_usable(void)
{
	NSUInteger made = store_revision ? store_revision : WANT_REVISION;
	if (prints.count && fp_revision && made != fp_revision) {
		static BOOL said;
		if (!said) {
			said = YES;
			say("the faces were enrolled with faceprint revision %lu, this Vision gives %lu: set up Face ID again",
			    (unsigned long)made, (unsigned long)fp_revision);
		}
		return NO;
	}
	return prints.count > 0;
}

/* ---- the camera -------------------------------------------------------------------------------------------------------- */

static uint32_t last_e, last_g;         /* the exposure of the last frame that had a face: the next open starts there */

struct camera {
	int fd;
	uint8_t *buf;
	size_t size;
	int frames;
	uint32_t want;                  /* the front sensor's number in the frames' header */
};

static BOOL
camera_open(struct camera *c)
{
	memset(c, 0, sizeof(*c));
	c->want = 1;
	c->fd = open(HAKIOS_CAMERA_DEVICE, O_RDWR);
	if (c->fd < 0) {
		say("camera: %s: %s", HAKIOS_CAMERA_DEVICE, strerror(errno));
		return NO;
	}
	/* a header-sized read: the newest frame's header (which sensor is Darwin's front one), nothing taken */
	struct hakios_camera_frame h;
	for (int tries = 0; tries < 4; tries++) {
		ssize_t r = read(c->fd, &h, sizeof(h));
		if (r == (ssize_t)sizeof(h) && memcmp(h.magic, HAKIOS_CAMERA_MAGIC, 8) == 0) {
			if (h.darwin_front != HAKIOS_CAMERA_NONE) {
				c->want = h.darwin_front;
			}
			break;
		}
		if (!(r < 0 && errno == EAGAIN)) {
			break;
		}
	}
	struct hakios_camera_command sc = { .command = HAKIOS_CAMERA_SENSOR, .a = c->want, .b = ~0u };
	if (write(c->fd, &sc, sizeof(sc)) != (ssize_t)sizeof(sc)) {
		say("camera: front camera %u refused: %s", c->want, strerror(errno));
	}
	return YES;
}

static void
camera_close(struct camera *c)
{
	if (c->fd >= 0) {
		close(c->fd);
	}
	free(c->buf);
	c->fd = -1;
	c->buf = NULL;
}

/* the next front frame shrunk into grey; NO when the camera stops answering */
static BOOL
camera_frame(struct camera *c, uint8_t *grey)
{
	int waits = 0, others = 0;
	for (;;) {
		struct hakios_camera_frame h;
		ssize_t r = read(c->fd, &h, sizeof(h));
		if (r < 0 && errno == EAGAIN) {
			if (++waits > 5) {
				say("camera: no frame for %d s", waits);
				return NO;
			}
			continue;
		}
		if (r != (ssize_t)sizeof(h) || memcmp(h.magic, HAKIOS_CAMERA_MAGIC, 8) || h.header_bytes < sizeof(h)) {
			return NO;
		}
		size_t want = h.header_bytes + (size_t)h.stride * h.height;
		if (want > c->size) {
			free(c->buf);
			c->buf = malloc(want);
			c->size = c->buf ? want : 0;
			if (!c->buf) {
				return NO;
			}
		}
		r = read(c->fd, c->buf, want);
		if (r < 0 && errno == EAGAIN) {
			if (++waits > 5) {
				return NO;
			}
			continue;
		}
		if (r != (ssize_t)want) {
			return NO;
		}
		const struct hakios_camera_frame *fh = (const void *)c->buf;
		if (fh->sensor != c->want) {
			if (++others > 90) {
				say("camera: the frames stay camera %u's, not the front one (%u)", fh->sensor, c->want);
				return NO;
			}
			continue;
		}
		if (++c->frames == 1 && last_e) {
			struct hakios_camera_command ec = { .command = HAKIOS_CAMERA_EXPOSURE, .a = last_e, .b = last_g, .c = 0 };
			(void)write(c->fd, &ec, sizeof(ec));
		}
		if (!shrink(fh, c->buf + fh->header_bytes, grey)) {
			say("camera: a %ux%u frame of format %u: not usable", fh->width, fh->height, fh->format);
			return NO;
		}
		return YES;     /* (the frame's header stays in buf: remember_exposure reads it) */
	}
}

static void
remember_exposure(struct camera *c)
{
	const struct hakios_camera_frame *fh = (const void *)c->buf;
	if (fh && fh->exposure_lines) {
		last_e = fh->exposure_lines;
		last_g = fh->gain;
	}
}

/* the tablet may be held any way round: without a face the next quarter is tried, the likely ones first */
static void
face_seen(BOOL seen)
{
	static int misses, said = -1;
	static const int next[4] = { 1, 3, 1, 2 };

	if (!seen) {
		if (++misses % 2 == 0) {
			turn = misses % 16 == 0 ? 0 : next[turn];
		}
		return;
	}
	misses = 0;
	if (said != turn) {
		said = turn;
		say("faces upright after %d quarters", turn);
	}
}

/* ---- the client ---------------------------------------------------------------------------------------------------------- */

static BOOL
client_gone(int s)
{
	struct pollfd p = { .fd = s, .events = POLLIN };
	if (poll(&p, 1, 0) <= 0) {
		return NO;
	}
	char ch;
	ssize_t r = recv(s, &ch, 1, MSG_PEEK | MSG_DONTWAIT);
	return r == 0 || (p.revents & (POLLHUP | POLLERR));
}

static BOOL
reply(int s, const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	if (n < 0) {
		return NO;
	}
	n = n > (int)sizeof(line) - 2 ? (int)sizeof(line) - 2 : n;
	line[n++] = '\n';
	return send(s, line, (size_t)n, 0) == n;
}

static void
do_scan(int s, int ms)
{
	if (!faceprint_request()) {
		reply(s, "ERROR no faceprint");
		return;
	}
	if (!prints_usable()) {
		reply(s, "NOTENROLLED");
		return;
	}
	ms = ms < 500 ? 500 : ms > 10000 ? 10000 : ms;
	struct camera c;
	if (!camera_open(&c)) {
		reply(s, "ERROR camera");
		return;
	}
	static uint8_t grey[OUT_W * OUT_H];
	uint64_t t0 = mach_absolute_time();
	double best = -1;
	int faces = 0, prints_made = 0;
	BOOL matched = NO;
	while (ms_since(t0) < ms && !client_gone(s)) {
		if (!camera_frame(&c, grey)) {
			break;
		}
		@autoreleasepool {
			CVPixelBufferRef pb = upright_buffer(grey);
			VNFaceObservation *face = pb ? find_face(pb) : nil;
			face_seen(face != nil);
			if (face && face.boundingBox.size.width >= 0.15) {
				faces++;
				remember_exposure(&c);
				NSError *e = nil;
				NSData *fp = faceprint(pb, face, &e);
				if (fp) {
					prints_made++;
				} else if (faces == 1) {
					char b[240];
					say("scan: no faceprint (%s)", err_text(e, b, sizeof(b)));
				}
				for (NSData *p in fp ? prints : @[]) {
					double sc = cosine(fp, p);
					best = sc > best ? sc : best;
				}
				matched = best >= threshold;
			}
			if (pb) {
				CVPixelBufferRelease(pb);
			}
		}
		if (matched) {
			break;
		}
	}
	camera_close(&c);
	say("scan: %s, best %.3f (threshold %.2f), %d frames, %d faces, %d prints, %.0f ms", matched ? "MATCH" : faces ? "no match" :
	    "no face", best, threshold, c.frames, faces, prints_made, ms_since(t0));
	if (matched) {
		reply(s, "MATCH %.3f", best);
	} else if (faces) {
		reply(s, "NOMATCH %.3f", best);
	} else {
		reply(s, "NOFACE");
	}
}

/*
 * ENROLL: two prints looking straight, then two with the head turned each way, counted from where it was at first. READY
 * after the first two, TURN <right> <down> for every frame, SIDE <0 left, 1 right, 2 up, 3 down> as the user sees it in a mirror. ENOUGH from the client takes the
 * rest looking straight. The same person throughout: every print against the average of them.
 */
#define ENROLL_STRAIGHT 2
#define ENROLL_SIDE     2
#define ENROLL_PRINTS   (ENROLL_STRAIGHT + 4 * ENROLL_SIDE)
#define TURN_YAW        0.30
#define TURN_PITCH      0.18
#define ENOUGH_GAP_MS   250

static BOOL
client_enough(int s)
{
	char word[16];
	ssize_t r = recv(s, word, sizeof(word), MSG_DONTWAIT);

	return r >= 6 && memcmp(word, "ENOUGH", 6) == 0;
}

static int
side_of(double yaw, double pitch)
{
	if (fabs(yaw) / TURN_YAW >= fabs(pitch) / TURN_PITCH) {
		return yaw <= -TURN_YAW ? 1 : yaw >= TURN_YAW ? 0 : -1;
	}
	return pitch <= -TURN_PITCH ? 2 : pitch >= TURN_PITCH ? 3 : -1;
}

static void
do_enroll(int s)
{
	static uint8_t grey[OUT_W * OUT_H];
	NSMutableArray *got = [NSMutableArray array];
	int sides[4] = { 0 }, faces = 0;
	double yaw0 = 0, pitch0 = 0, last = -ENOUGH_GAP_MS;
	BOOL enough = NO, said_noprint = NO;
	struct camera c;

	if (!faceprint_request()) {
		reply(s, "ERROR no faceprint");
		return;
	}
	if (!camera_open(&c)) {
		reply(s, "ERROR camera");
		return;
	}
	uint64_t t0 = mach_absolute_time();
	say("enroll: start");
	while (got.count < ENROLL_PRINTS && ms_since(t0) < 60000) {
		enough = enough || client_enough(s);
		if (client_gone(s) || !camera_frame(&c, grey)) {
			break;
		}
		@autoreleasepool {
			CVPixelBufferRef pb = upright_buffer(grey);
			VNFaceObservation *face = pb ? find_face(pb) : nil;
			double yaw = face.yaw.doubleValue, pitch = face.pitch.doubleValue;
			int side = -1;
			BOOL want = NO;

			face_seen(face != nil);
			if (face != nil && face.boundingBox.size.width >= 0.15) {
				faces++;
				remember_exposure(&c);
				if (got.count < ENROLL_STRAIGHT) {
					want = ms_since(t0) - last >= ENOUGH_GAP_MS;
				} else if (enough) {
					want = ms_since(t0) - last >= ENOUGH_GAP_MS;
				} else {
					side = side_of(yaw - yaw0, pitch - pitch0);
					want = side >= 0 && sides[side] < ENROLL_SIDE;
				}
			}
			if (face != nil && got.count >= ENROLL_STRAIGHT && !enough) {
				/* how far each way, in hundredths of what is wanted */
				reply(s, "TURN %d %d", (int)((yaw - yaw0) / TURN_YAW * -100), (int)((pitch - pitch0) / TURN_PITCH * 100));
			}
			NSError *e = nil;
			NSData *fp = want ? faceprint(pb, face, &e) : nil;
			if (want && fp == nil && !said_noprint) {
				char b[240];
				said_noprint = YES;
				say("enroll: no faceprint (%s)", err_text(e, b, sizeof(b)));
			}
			if (fp != nil) {
				last = ms_since(t0);
				[got addObject:fp];
				if (got.count <= ENROLL_STRAIGHT) {
					yaw0 += yaw / ENROLL_STRAIGHT;
					pitch0 += pitch / ENROLL_STRAIGHT;
					if (got.count == ENROLL_STRAIGHT) {
						say("enroll: straight at yaw %.2f pitch %.2f", yaw0, pitch0);
						reply(s, "READY");
					}
				} else if (side >= 0 && ++sides[side] == ENROLL_SIDE) {
					say("enroll: side %d at yaw %+.2f pitch %+.2f", side, yaw - yaw0, pitch - pitch0);
					reply(s, "SIDE %d", side);
				}
			}
			if (pb) {
				CVPixelBufferRelease(pb);
			}
		}
	}
	camera_close(&c);
	if (got.count < ENROLL_PRINTS) {
		say("enroll: %lu of %d prints (%d frames, %d faces), not kept", (unsigned long)got.count, ENROLL_PRINTS, c.frames, faces);
		reply(s, "ERROR not enough");
		return;
	}
	float mean[PRINT_FLOATS] = { 0 };
	double n2 = 0, worst = 1;
	for (NSData *g in got) {
		const float *v = g.bytes;
		for (int i = 0; i < PRINT_FLOATS; i++) {
			mean[i] += v[i];
		}
	}
	for (int i = 0; i < PRINT_FLOATS; i++) {
		n2 += (double)mean[i] * mean[i];
	}
	for (int i = 0; i < PRINT_FLOATS; i++) {
		mean[i] = (float)(mean[i] / sqrt(n2 > 0 ? n2 : 1));
	}
	NSData *avg = [NSData dataWithBytes:mean length:sizeof(mean)];
	for (NSData *g in got) {
		worst = MIN(worst, cosine(g, avg));
	}
	if (worst < 0.80) {
		say("enroll: prints disagree (to the average %.3f), not kept", worst);
		reply(s, "ERROR the face changed");
		return;
	}
	prints = got;
	BOOL ok = save_store();
	say("enroll: %lu prints kept (to the average %.3f), saved %d", (unsigned long)prints.count, worst, ok);
	reply(s, ok ? "ENROLLED %lu" : "ERROR saving", (unsigned long)prints.count);
}

/* ---- who may ask ------------------------------------------------------------------------------------------------------- */

static BOOL
allowed_peer(int s)
{
	pid_t pid = 0;
	socklen_t len = sizeof(pid);
	if (getsockopt(s, SOL_LOCAL, LOCAL_PEERPID, &pid, &len) != 0 || pid <= 0) {
		return NO;
	}
	char path[1024] = { 0 };
	if (proc_pidpath(pid, path, sizeof(path)) <= 0) {
		return NO;
	}
	/* (both read in 24A437's root file system, 2026-11-26) */
	static const char *const ok[] = {
		"/System/Library/CoreServices/SpringBoard.app/SpringBoard",
		"/Applications/Preferences.app/Preferences",
	};
	for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
		if (strcmp(path, ok[i]) == 0) {
			return YES;
		}
	}
	say("refused a request from %s (pid %d)", path, pid);
	return NO;
}

static void
serve(int s)
{
	char line[64];
	size_t n = 0;
	while (n < sizeof(line) - 1) {
		ssize_t r = recv(s, line + n, 1, 0);
		if (r <= 0) {
			return;
		}
		if (line[n] == '\n') {
			break;
		}
		n++;
	}
	line[n] = 0;
	int ms = 0;
	if (sscanf(line, "SCAN %d", &ms) == 1) {
		do_scan(s, ms);
	} else if (strcmp(line, "ENROLL") == 0) {
		do_enroll(s);
	} else if (strcmp(line, "RESET") == 0) {
		[prints removeAllObjects];
		save_store();
		say("reset: no face enrolled");
		reply(s, "OK");
	} else if (strcmp(line, "STATUS") == 0) {
		/* (no faceprint revision known yet: the prints count as they are) */
		reply(s, "STATUS %lu %.2f", (unsigned long)(fp_revision && !prints_usable() ? 0 : prints.count), threshold);
	} else {
		reply(s, "ERROR unknown request");
	}
}

/* ---- the self-test, once per boot, in a child of its own --------------------------------------------------------------- */

static int
selftest(void)
{
	@autoreleasepool {
		static uint8_t grey[OUT_W * OUT_H];
		memset(grey, 128, sizeof(grey));
		CVPixelBufferRef pb = upright_buffer(grey);
		if (!pb) {
			say("selftest: FAIL no picture buffer");
			return 1;
		}
		char b[240];
		int ok = 0;
		NSError *e = nil;
		NSArray *f = detect(pb, 0, &e);
		say("selftest: face detector (default): %s", f ? "ok" : err_text(e, b, sizeof(b)));
		ok |= f ? 1 : 0;
		NSUInteger legacy = legacy_detector();
		if (legacy) {
			e = nil;
			f = detect(pb, legacy, &e);
			say("selftest: face detector (legacy FaceCore %lu): %s", (unsigned long)legacy, f ? "ok" : err_text(e, b, sizeof(b)));
			ok |= f ? 2 : 0;
		}
		VNFaceObservation *fake = [VNFaceObservation observationWithBoundingBox:CGRectMake(0.25, 0.3, 0.5, 0.4)];
		e = nil;
		NSData *fp = fake ? faceprint(pb, fake, &e) : nil;
		say("selftest: faceprint (revision %lu): %s", (unsigned long)fp_revision,
		    fp ? "ok, 128 values" : e ? err_text(e, b, sizeof(b)) : "no print (no error: a blank picture may give none)");
		ok |= fp ? 4 : 0;
		CVPixelBufferRelease(pb);
		say("selftest: %s (detector %s, faceprint %s)", (ok & 3) && fp_revision ? "PASS" : "FAIL",
		    ok & 1 ? "default" : ok & 2 ? "legacy" : "NONE", fp_revision ? (ok & 4 ? "ok" : "revision set") : "NONE");
		return (ok & 3) && fp_revision ? 0 : 1;
	}
}

static void
selftest_once(void)
{
	int fd = open(SELFTEST_MARK, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) {
		return;         /* (done since this boot: /var/run is new at every boot) */
	}
	close(fd);
	char self[1024];
	uint32_t size = sizeof(self);
	if (_NSGetExecutablePath(self, &size) != 0) {
		return;
	}
	char *argv[] = { self, "selftest", NULL };
	extern char **environ;
	pid_t pid;
	if (posix_spawn(&pid, self, NULL, NULL, argv, environ) != 0) {
		say("selftest: not started: %s", strerror(errno));
		return;
	}
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		int st = 0;
		if (waitpid(pid, &st, 0) == pid && WIFSIGNALED(st)) {
			say("selftest: CRASHED (signal %d): Vision cannot run here -- the Metal device (HM_SHOWN) or its models",
			    WTERMSIG(st));
		}
	});
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		signal(SIGPIPE, SIG_IGN);
		if (argc > 1 && strcmp(argv[1], "selftest") == 0) {
			return selftest();
		}
		load_store();
		unlink(SOCKET_PATH);
		int ls = socket(AF_UNIX, SOCK_STREAM, 0);
		struct sockaddr_un a = { .sun_family = AF_UNIX };
		strlcpy(a.sun_path, SOCKET_PATH, sizeof(a.sun_path));
		if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, 4) != 0) {
			say("socket %s: %s", SOCKET_PATH, strerror(errno));
			return 1;
		}
		chmod(SOCKET_PATH, 0666);       /* SpringBoard and Settings run as mobile; who may ask is checked per request */
		say("ready: %lu prints enrolled (revision %lu), threshold %.2f", (unsigned long)prints.count,
		    (unsigned long)store_revision, threshold);
		selftest_once();
		for (;;) {
			int s = accept(ls, NULL, NULL);
			if (s < 0) {
				if (errno != EINTR) {
					sleep(1);
				}
				continue;
			}
			struct timeval tv = { .tv_sec = 40 };
			setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
			int on = 1;
			setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
			if (allowed_peer(s)) {
				@autoreleasepool {
					serve(s);
				}
			}
			close(s);
		}
	}
}
