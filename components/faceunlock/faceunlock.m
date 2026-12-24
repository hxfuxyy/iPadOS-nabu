/*
 * Unlocking with the front camera (libhakios-faceunlock.dylib), as iOS 27.3 has it on the iPhone Duo: a convenience without a
 * depth camera, not Face ID. In SpringBoard a scan is asked of faceunlockd when the screen comes on locked and while the
 * passcode pad is up; a match goes to libhakios-passcode, which refuses it until the passcode was typed since the start.
 * In Settings it is a switch on the Passcode pane and the screens that set it up. It opens the lock screen and nothing else.
 *
 * The SpringBoard part is from ios-hyper (melvincarroz), APSL-2.0: NOTICE.md.
 */
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <AVFoundation/AVFoundation.h>
#import <objc/message.h>
#import <objc/runtime.h>
#import <mach-o/dyld.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <notify.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SOCKET_PATH     "/var/run/com.hakios.faceunlockd.sock"
#define SCAN_MS         4000
#define PAD_SECONDS     20
#define UI_PREFS        @"/var/mobile/Library/Preferences/com.hakios.faceunlock.ui.plist"
#define PASSCODE_FILE   "/var/mobile/Library/Preferences/com.hakios.passcode.plist"
#define PASSCODE_NOTE   "com.hakios.passcode.changed"
#define UI_CHANGED      "com.hakios.faceunlock.ui-changed"

static BOOL in_sb, in_prefs;

static void
say(const char *fmt, ...)
{
	static int said;
	char line[320];
	int n = snprintf(line, sizeof(line), "hakios-faceunlock: %s: ", in_sb ? "SpringBoard" : "Settings");
	va_list ap;
	if (said++ > 600) {
		return;
	}
	va_start(ap, fmt);
	n += vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 2) {
		n = sizeof(line) - 2;
	}
	line[n++] = '\n';
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK);
	if (fd >= 0) {
		write(fd, line, (size_t)n);
		close(fd);
	}
}

/* ---- the runtime hooks (libhakios-passcode's replace(): a method of the class itself, added when inherited) ---------- */

static int hooks_done, hooks_missing;

static BOOL
replace(Class cls, const char *name, IMP mine, IMP *orig)
{
	SEL sel = sel_registerName(name);
	Method m = cls != Nil ? class_getInstanceMethod(cls, sel) : NULL;
	if (m == NULL) {
		hooks_missing++;
		say("NOT FOUND: %c[%s %s]: left alone", cls != Nil && class_isMetaClass(cls) ? '+' : '-',
		    cls != Nil ? class_getName(cls) : "?", name);
		return NO;
	}
	IMP old = method_getImplementation(m);
	if (orig) {
		*orig = old;    /* (before: another thread may call the new one at once) */
	}
	if (!class_addMethod(cls, sel, mine, method_getTypeEncoding(m))) {
		method_setImplementation(class_getInstanceMethod(cls, sel), mine);
	}
	hooks_done++;
	return YES;
}

/* ---- the engine (faceunlockd) ------------------------------------------------------------------------------------------- */

static int
engine_connect(void)
{
	int s = socket(AF_UNIX, SOCK_STREAM, 0);
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	strlcpy(a.sun_path, SOCKET_PATH, sizeof(a.sun_path));
	if (s >= 0 && connect(s, (struct sockaddr *)&a, sizeof(a)) == 0) {
		int on = 1;
		setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
		return s;
	}
	if (s >= 0) {
		close(s);
	}
	return -1;
}

static NSString *
engine_line(int s)
{
	char buf[128];
	size_t n = 0;
	while (n < sizeof(buf) - 1) {
		ssize_t r = recv(s, buf + n, 1, 0);
		if (r <= 0) {
			if (!n) {
				return nil;
			}
			break;
		}
		if (buf[n] == '\n') {
			break;
		}
		n++;
	}
	return [[NSString alloc] initWithBytes:buf length:n encoding:NSUTF8StringEncoding];
}

static NSString *
engine_ask(NSString *request)
{
	int s = engine_connect();
	if (s < 0) {
		return nil;
	}
	struct timeval tv = { .tv_sec = 3 };    /* (RESET / STATUS answer at once unless a scan holds the engine) */
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	NSString *line = [request stringByAppendingString:@"\n"];
	send(s, line.UTF8String, strlen(line.UTF8String), 0);
	NSString *answer = engine_line(s);
	close(s);
	return answer;
}

static NSUserDefaults *
ui_prefs(void)
{
	static NSUserDefaults *d;
	if (!d) {
		d = [[NSUserDefaults alloc] initWithSuiteName:UI_PREFS];
		[d registerDefaults:@{ @"unlockEnabled": @NO }];
	}
	return d;
}

/* =========================================== SpringBoard ================================================================= */

static BOOL (*ep_is_locked)(void);
static BOOL (*ep_unlock_by_face)(BOOL open_now);

static BOOL
find_passcode(void)
{
	if (!ep_is_locked) {
		ep_is_locked = (BOOL (*)(void))dlsym(RTLD_DEFAULT, "EnablePasscodeIsLocked");
		ep_unlock_by_face = (BOOL (*)(BOOL))dlsym(RTLD_DEFAULT, "EnablePasscodeUnlockByFace");
	}
	return ep_is_locked && ep_unlock_by_face;
}

/* the padlock -- on the lock screen and in the Dynamic Island -- as Face ID moves it: SpringBoardUIServices'
 * SBUIProudLockContainerViewController (one per padlock) is told the scan started, the face matched (its icon drawn
 * again from "authenticated?"), or a face was seen but not matched (its shake) */
static NSHashTable *locks, *island_locks;

static void
find_locks_in(UIView *v, Class icon, Class container, NSMutableSet *out)
{
	if ([v isKindOfClass:icon]) {
		for (UIResponder *r = v.nextResponder; r; r = r.nextResponder) {
			if ([r isKindOfClass:container]) {
				[out addObject:r];
				break;
			}
		}
	}
	for (UIView *sub in v.subviews) {
		find_locks_in(sub, icon, container, out);
	}
}

static NSArray *
find_locks(void)
{
	Class icon = NSClassFromString(@"SBUIProudLockIconView"), container = NSClassFromString(@"SBUIProudLockContainerViewController");
	NSMutableSet *out = [NSMutableSet setWithArray:locks.allObjects ?: @[]];
	if (icon && container) {
		for (UIScene *sc in [UIApplication sharedApplication].connectedScenes) {
			if ([sc isKindOfClass:UIWindowScene.class]) {
				for (UIWindow *w in ((UIWindowScene *)sc).windows) {
					find_locks_in(w, icon, container, out);
				}
			}
		}
	}
	return out.allObjects;
}

static void
locks_do(SEL sel, int arg)
{
	for (id c in find_locks()) {
		if (![c respondsToSelector:sel]) {
			continue;
		}
		if (arg < 0) {
			((void (*)(id, SEL))objc_msgSend)(c, sel);
		} else {
			((void (*)(id, SEL, BOOL))objc_msgSend)(c, sel, arg != 0);
		}
	}
}

/* the Dynamic Island's padlock is SpringBoard's SBLockElementViewProvider: -setAuthenticated:, -shake, -_setAcquiring: */
static void
island_do(SEL sel, int arg)
{
	for (id e in island_locks.allObjects) {
		if (![e respondsToSelector:sel]) {
			continue;
		}
		if (arg < 0) {
			((void (*)(id, SEL))objc_msgSend)(e, sel);
		} else {
			((void (*)(id, SEL, BOOL))objc_msgSend)(e, sel, arg != 0);
		}
	}
}

static void
lock_scanning(void)
{
	island_do(sel_registerName("_setAcquiring:"), 1);
	locks_do(sel_registerName("setCanShowScanningState:"), 1);
	locks_do(sel_registerName("_updateLockForMatchStarted"), -1);
}

static void
lock_matched(void)
{
	island_do(sel_registerName("_setAcquiring:"), 0);
	island_do(sel_registerName("setAuthenticated:"), 1);
	locks_do(sel_registerName("_updateIconViewStateAnimated:"), 1);
	say("padlock: %lu + island %lu told: matched", (unsigned long)find_locks().count, (unsigned long)island_locks.allObjects.count);
}

static void
lock_failed(void)
{
	island_do(sel_registerName("_setAcquiring:"), 0);
	island_do(sel_registerName("shake"), -1);
	locks_do(sel_registerName("updateLockForBiometricMatchFailure"), -1);
}

static int scan_fd = -1;                /* the request under way, -1 if none (main thread only) */
static unsigned scan_number;
static CFAbsoluteTime pad_since;        /* 0: no PIN pad scanning */
static int pads_up;                     /* PIN pad views in a window now */

static int misses;                      /* faces refused since the last unlock */
#define MISSES_MOST     5

static void start_scan(void);

static void
cancel_scan(void)
{
	if (scan_fd >= 0) {
		shutdown(scan_fd, SHUT_RDWR);   /* (closed by the scan's own block) */
		scan_fd = -1;
	}
}

static void
pad_retry(void)
{
	if (!pad_since || CFAbsoluteTimeGetCurrent() - pad_since > PAD_SECONDS || pads_up <= 0 || !find_passcode() ||
	    !ep_is_locked()) {
		pad_since = 0;
		return;
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
		if (pad_since && pads_up > 0) {
			start_scan();
		}
	});
}

static void
finished(unsigned number, NSString *answer)
{
	if (number != scan_number) {
		return;                 /* an old scan, cancelled meanwhile */
	}
	scan_fd = -1;
	say("scan %u: %s", number, answer.UTF8String ?: "(no answer)");
	if (![answer hasPrefix:@"MATCH "] || !find_passcode() || !ep_is_locked()) {
		island_do(sel_registerName("_setAcquiring:"), 0);
		if ([answer hasPrefix:@"NOMATCH"]) {
			misses++;
			lock_failed();
		}
		if (answer && ![answer hasPrefix:@"NOTENROLLED"] && ![answer hasPrefix:@"ERROR"]) {
			pad_retry();
		}
		return;
	}
	pad_since = 0;
	BOOL pad = pads_up > 0;
	BOOL done = ep_unlock_by_face(pad);         /* (the one thing done to the lock; refused before the first PIN) */
	if (done) {
		misses = 0;
		lock_matched();
	}
	say("unlocked by face: %d (PIN pad %s)", done, pad ? "up: opened" : "not up: swipe up to open");
}

static void
start_scan(void)
{
	if (scan_fd >= 0 || !find_passcode() || !ep_is_locked()) {
		return;
	}
	/* (12-11) no scan before the first passcode since the start: its misses shook the island at every boot */
	static BOOL (*face_allowed)(void);
	if (!face_allowed) {
		face_allowed = (BOOL (*)(void))dlsym(RTLD_DEFAULT, "EnablePasscodeFaceAllowed");
	}
	if (face_allowed && !face_allowed()) {
		static BOOL said;
		if (!said) {
			said = YES;
			say("no scan before the first passcode since the start (as iOS after a restart)");
		}
		return;
	}
	if (![ui_prefs() boolForKey:@"unlockEnabled"]) {
		static BOOL said;
		if (!said) {
			said = YES;
			say("off in Settings: no scan");
		}
		return;
	}
	if (misses >= MISSES_MOST) {
		say("%d faces refused: the passcode is needed", misses);
		return;
	}
	int s = engine_connect();
	if (s < 0) {
		say("no face engine (%s)", SOCKET_PATH);
		return;
	}
	scan_fd = s;
	unsigned number = ++scan_number;
	lock_scanning();
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
		char req[32], buf[96];
		int n = snprintf(req, sizeof(req), "SCAN %d\n", SCAN_MS);
		size_t got = 0;
		if (send(s, req, (size_t)n, 0) == n) {
			while (got < sizeof(buf) - 1) {
				ssize_t r = recv(s, buf + got, 1, 0);
				if (r <= 0 || buf[got] == '\n') {
					break;
				}
				got++;
			}
		}
		buf[got] = 0;
		close(s);
		NSString *answer = got ? [NSString stringWithUTF8String:buf] : nil;
		dispatch_async(dispatch_get_main_queue(), ^{
			finished(number, answer);
		});
	});
}

/* -[SBLockElementViewProvider init] (SpringBoard.framework): the island's padlocks, kept (weakly) */
static IMP o_island_init;

static id __attribute__((ns_returns_retained))
my_island_init(__attribute__((ns_consumed)) id self, SEL _cmd)
{
	void *raw = ((void *(*)(void *, SEL))o_island_init)((__bridge_retained void *)self, _cmd);
	id r = (__bridge_transfer id)raw;
	if (r) {
		if (!island_locks) {
			island_locks = [NSHashTable weakObjectsHashTable];
		}
		[island_locks addObject:r];
	}
	return r;
}

/* -[SBUIProudLockContainerViewController viewDidLoad] (SpringBoardUIServices) */
static IMP o_lock_load;

static void
my_lock_load(id self, SEL _cmd)
{
	((void (*)(id, SEL))o_lock_load)(self, _cmd);
	if (!locks) {
		locks = [NSHashTable weakObjectsHashTable];
	}
	[locks addObject:self];
}

/* -[SBUIPasscodeLockViewBase didMoveToWindow] (SpringBoardUIServices): the PIN pad's views counted (16.5: SpringBoard's
 * -isPasscodeLockVisible said NO with the pad up) */
static IMP o_pad_move;

static void
my_pad_move(id self, SEL _cmd)
{
	((void (*)(id, SEL))o_pad_move)(self, _cmd);
	static NSHashTable *shown;
	if (!shown) {
		shown = [NSHashTable weakObjectsHashTable];
	}
	UIWindow *w = [(UIView *)self window];
	if (w) {
		[shown addObject:self];
	} else {
		[shown removeObject:self];
	}
	pads_up = (int)shown.allObjects.count;
	if (w && find_passcode() && ep_is_locked()) {
		if (!pad_since) {
			say("PIN pad up: looking for the face");
		}
		pad_since = CFAbsoluteTimeGetCurrent();
		if (scan_fd < 0) {
			start_scan();
		}
	} else if (!w && pads_up == 0) {
		pad_since = 0;
	}
}

static BOOL sb_hooked;

static void
hook_springboard(void)
{
	Class island = objc_getClass("SBLockElementViewProvider"), lock = objc_getClass("SBUIProudLockContainerViewController");
	Class pad = objc_getClass("SBUIPasscodeLockViewBase");
	if (sb_hooked || island == Nil || lock == Nil || pad == Nil) {
		return;
	}
	sb_hooked = YES;
	int before = hooks_done;
	replace(island, "init", (IMP)my_island_init, &o_island_init);
	replace(lock, "viewDidLoad", (IMP)my_lock_load, &o_lock_load);
	replace(pad, "didMoveToWindow", (IMP)my_pad_move, &o_pad_move);
	say("%d of 3 hooked; asks %s when the screen comes on, locked, and while the PIN pad is up", hooks_done - before, SOCKET_PATH);
}

/* ============================================= Settings ================================================================== */

/* the port's own words, in the languages of its guides */
static NSString *
words(NSString *en, NSString *uk, NSString *ru)
{
	NSString *l = NSLocale.preferredLanguages.firstObject;

	return [l hasPrefix:@"uk"] ? uk : [l hasPrefix:@"ru"] ? ru : en;
}

static void
set_enabled(BOOL on)
{
	[ui_prefs() setBool:on forKey:@"unlockEnabled"];
	[ui_prefs() synchronize];
	notify_post(UI_CHANGED);
	say("unlock with the front camera %s", on ? "on" : "off");
}

/* the camera's picture in a rounded square, a ring of four arcs over it: one for each way the head is turned */
@interface HKFaceRing : UIView
@property (nonatomic, strong) AVCaptureVideoPreviewLayer *picture;
- (void)turned:(int)right down:(int)down;
- (void)fill:(int)side;
@end

@implementation HKFaceRing {
	CAShapeLayer *_shade, *_arcs[4], *_blue[4];
	CGFloat _part[4];
	BOOL _full[4];
}

- (instancetype)initWithFrame:(CGRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		self.backgroundColor = UIColor.blackColor;
		self.clipsToBounds = YES;
		self.layer.cornerRadius = 44;
		self.layer.cornerCurve = kCACornerCurveContinuous;
		self.isAccessibilityElement = NO;
		_shade = [CAShapeLayer layer];
		_shade.fillRule = kCAFillRuleEvenOdd;
		_shade.fillColor = [UIColor colorWithWhite:0 alpha:0.5].CGColor;
		[self.layer addSublayer:_shade];
		for (int i = 0; i < 4; i++) {
			_arcs[i] = [CAShapeLayer layer];
			_arcs[i].fillColor = UIColor.clearColor.CGColor;
			_arcs[i].strokeColor = [UIColor colorWithWhite:1 alpha:0.4].CGColor;
			_arcs[i].lineWidth = 12;
			_arcs[i].lineCap = kCALineCapRound;
			[self.layer addSublayer:_arcs[i]];
			_blue[i] = [CAShapeLayer layer];
			_blue[i].fillColor = UIColor.clearColor.CGColor;
			_blue[i].strokeColor = UIColor.systemBlueColor.CGColor;
			_blue[i].lineWidth = 14;
			_blue[i].lineCap = kCALineCapRound;
			_blue[i].strokeStart = _blue[i].strokeEnd = 0.5;
			_blue[i].opacity = 0;
			[self.layer addSublayer:_blue[i]];
		}
	}
	return self;
}

- (void)setPicture:(AVCaptureVideoPreviewLayer *)picture
{
	_picture = picture;
	picture.videoGravity = AVLayerVideoGravityResizeAspectFill;
	[self.layer insertSublayer:picture atIndex:0];
	[self setNeedsLayout];
}

- (void)layoutSubviews
{
	[super layoutSubviews];
	CGRect b = self.bounds;
	CGPoint c = CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b));
	CGFloat r = MIN(b.size.width, b.size.height) * 0.38;
	UIBezierPath *hole = [UIBezierPath bezierPathWithRect:b];

	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	_picture.frame = b;
	UIInterfaceOrientation way = self.window.windowScene.interfaceOrientation;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (way != UIInterfaceOrientationUnknown && _picture.connection.isVideoOrientationSupported) {
		_picture.connection.videoOrientation = (AVCaptureVideoOrientation)way;
	}
#pragma clang diagnostic pop
	[hole appendPath:[UIBezierPath bezierPathWithArcCenter:c radius:r startAngle:0 endAngle:2 * M_PI clockwise:YES]];
	_shade.path = hole.CGPath;
	for (int i = 0; i < 4; i++) {
		/* left, right, up, down */
		static const double middle[4] = { M_PI, 0, -M_PI_2, M_PI_2 };
		_arcs[i].path = [UIBezierPath bezierPathWithArcCenter:c radius:r + 14 startAngle:middle[i] - 0.55 endAngle:middle[i] + 0.55
		    clockwise:YES].CGPath;
		_blue[i].path = _arcs[i].path;
	}
	[CATransaction commit];
}

/* an arc grows from its middle as far as the head is turned that way; it follows the head back until its side is taken */
- (void)show:(int)side part:(CGFloat)part
{
	part = MAX(0, MIN(1, part));
	if (fabs(part - _part[side]) < 0.02) {
		return;
	}
	_part[side] = part;
	[CATransaction begin];
	[CATransaction setAnimationDuration:0.18];
	[CATransaction setAnimationTimingFunction:[CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseOut]];
	_blue[side].opacity = part > 0.08 ? 1 : 0;
	_blue[side].strokeStart = 0.5 - part / 2;
	_blue[side].strokeEnd = 0.5 + part / 2;
	[CATransaction commit];
}

- (void)turned:(int)right down:(int)down
{
	const int way[4] = { -right, right, -down, down };

	for (int i = 0; i < 4; i++) {
		if (!_full[i]) {
			[self show:i part:MIN(way[i], 92) / 100.0];
		}
	}
}

- (void)fill:(int)side
{
	if (side < 0 || side > 3 || _full[side]) {
		return;
	}
	_full[side] = YES;
	[self show:side part:1];
	_blue[side].lineWidth = 17;
	[[[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight] impactOccurred];
}

@end

/* what it is, the four turns of the head, done */
@interface HKFaceSetup : UIViewController <UIAdaptivePresentationControllerDelegate>
@property (nonatomic, copy) void (^ended)(BOOL set_up);
@end

@implementation HKFaceSetup {
	UIStackView *_stack;
	UIButton *_main, *_close;
	UILabel *_title, *_text;
	UIImageView *_mark;
	HKFaceRing *_ring;
	AVCaptureSession *_camera;
	int _socket;
	BOOL _done, _over;
}

- (UILabel *)labelOf:(UIFontTextStyle)style bold:(BOOL)bold
{
	UILabel *l = [[UILabel alloc] init];

	l.font = bold ? [UIFont systemFontOfSize:[UIFont preferredFontForTextStyle:style].pointSize weight:UIFontWeightBold] :
	    [UIFont preferredFontForTextStyle:style];
	l.numberOfLines = 0;
	l.textAlignment = NSTextAlignmentCenter;
	return l;
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	_socket = -1;
	self.view.backgroundColor = UIColor.systemBackgroundColor;
	self.presentationController.delegate = self;

	_close = [UIButton buttonWithType:UIButtonTypeClose];
	[_close addTarget:self action:@selector(cancel) forControlEvents:UIControlEventTouchUpInside];
	_mark = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"person.crop.circle"
	    withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:88 weight:UIImageSymbolWeightLight]]];
	_mark.contentMode = UIViewContentModeScaleAspectFit;
	_title = [self labelOf:UIFontTextStyleTitle1 bold:YES];
	_title.text = words(@"Unlock with Front Camera", @"Розблокування фронтальною камерою", @"Разблокировка фронтальной камерой");
	_text = [self labelOf:UIFontTextStyleBody bold:NO];
	_text.text = words(@"Look at the iPad to unlock it. It is convenient, but not as secure as a passcode: someone who looks like you, or a good photo of you, may unlock it too.\n\nIt opens the lock screen only. After a restart the passcode comes first.",
	    @"Подивіться на iPad, щоб розблокувати його. Це зручно, але не так надійно, як код: його може розблокувати схожа на вас людина або ваше якісне фото.\n\nТак відкривається лише екран блокування. Після перезапуску спершу потрібен код.",
	    @"Посмотрите на iPad, чтобы разблокировать его. Это удобно, но не так надёжно, как код: его может разблокировать похожий на вас человек или ваше хорошее фото.\n\nТак открывается только экран блокировки. После перезапуска сначала нужен код.");
	_stack = [[UIStackView alloc] initWithArrangedSubviews:@[ _mark, _title, _text ]];
	_stack.axis = UILayoutConstraintAxisVertical;
	_stack.alignment = UIStackViewAlignmentCenter;
	_stack.spacing = 20;
	_main = [UIButton buttonWithConfiguration:[UIButtonConfiguration filledButtonConfiguration] primaryAction:nil];
	[self nameMain:words(@"Get Started", @"Почати", @"Начать") filled:YES action:@selector(start)];
	for (UIView *v in @[ _close, _stack, _main ]) {
		v.translatesAutoresizingMaskIntoConstraints = NO;
		[self.view addSubview:v];
	}
	UILayoutGuide *g = self.view.safeAreaLayoutGuide;
	NSLayoutConstraint *wide = [_stack.widthAnchor constraintEqualToAnchor:g.widthAnchor constant:-64];
	wide.priority = UILayoutPriorityDefaultHigh;
	[NSLayoutConstraint activateConstraints:@[
		[_close.topAnchor constraintEqualToAnchor:g.topAnchor constant:16],
		[_close.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-16],
		[_stack.centerXAnchor constraintEqualToAnchor:g.centerXAnchor],
		[_stack.topAnchor constraintGreaterThanOrEqualToAnchor:_close.bottomAnchor constant:8],
		[_stack.bottomAnchor constraintLessThanOrEqualToAnchor:_main.topAnchor constant:-16],
		[_stack.centerYAnchor constraintEqualToAnchor:g.centerYAnchor constant:-24],
		[_stack.widthAnchor constraintLessThanOrEqualToConstant:420], wide,
		[_main.centerXAnchor constraintEqualToAnchor:g.centerXAnchor],
		[_main.bottomAnchor constraintEqualToAnchor:g.bottomAnchor constant:-28],
		[_main.widthAnchor constraintEqualToAnchor:_stack.widthAnchor],
		[_main.heightAnchor constraintGreaterThanOrEqualToConstant:50],
	]];
}

- (void)nameMain:(NSString *)name filled:(BOOL)filled action:(SEL)action
{
	UIButtonConfiguration *c = filled ? [UIButtonConfiguration filledButtonConfiguration] : [UIButtonConfiguration grayButtonConfiguration];

	c.title = name;
	c.cornerStyle = UIButtonConfigurationCornerStyleLarge;
	_main.configuration = c;
	[_main removeTarget:self action:NULL forControlEvents:UIControlEventTouchUpInside];
	[_main addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
}

- (void)start
{
	[_mark removeFromSuperview];
	[_title removeFromSuperview];
	_ring = [[HKFaceRing alloc] init];
	_ring.translatesAutoresizingMaskIntoConstraints = NO;
	[_stack insertArrangedSubview:_ring atIndex:0];
	NSLayoutConstraint *big = [_ring.widthAnchor constraintEqualToConstant:380];
	big.priority = UILayoutPriorityDefaultHigh;
	[NSLayoutConstraint activateConstraints:@[ big, [_ring.widthAnchor constraintLessThanOrEqualToAnchor:_stack.widthAnchor],
		[_ring.heightAnchor constraintEqualToAnchor:_ring.widthAnchor] ]];
	_text.font = [UIFont preferredFontForTextStyle:UIFontTextStyleTitle3];
	_text.text = words(@"Put your face in the circle", @"Розмістіть обличчя в колі", @"Поместите лицо в круг");
	[self nameMain:words(@"Accessibility Options", @"Спеціальні можливості", @"Универсальный доступ") filled:NO action:@selector(enough)];
	_main.enabled = NO;
	[self startCamera];
	[self scan];
}

/* only for the picture: faceunlockd reads the camera by itself */
- (void)startCamera
{
	AVCaptureDevice *front = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[ AVCaptureDeviceTypeBuiltInWideAngleCamera,
	    AVCaptureDeviceTypeBuiltInUltraWideCamera ] mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionFront].devices.firstObject;
	AVCaptureDeviceInput *input = front != nil ? [AVCaptureDeviceInput deviceInputWithDevice:front error:NULL] : nil;

	_camera = [[AVCaptureSession alloc] init];
	if (input == nil || ![_camera canAddInput:input]) {
		say("no picture of the front camera");
		return;
	}
	[_camera addInput:input];
	_ring.picture = [AVCaptureVideoPreviewLayer layerWithSession:_camera];
	AVCaptureSession *camera = _camera;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ [camera startRunning]; });
}

- (void)scan
{
	int s = engine_connect();

	if (s < 0) {
		[self failed:@"no engine"];
		return;
	}
	_socket = s;
	send(s, "ENROLL\n", 7, 0);
	__weak HKFaceSetup *me = self;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		NSString *line;

		while ((line = engine_line(s)) != nil) {
			dispatch_async(dispatch_get_main_queue(), ^{ [me heard:line]; });
			if ([line hasPrefix:@"ENROLLED"] || [line hasPrefix:@"ERROR"]) {
				break;
			}
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			[me hungUp:line];
			close(s);
		});
	});
}

- (void)heard:(NSString *)line
{
	int side = -1, right = 0, down = 0;

	if (_over) {
		return;
	}
	if ([line isEqualToString:@"READY"]) {
		_main.enabled = YES;
		_text.text = words(@"Slowly turn your head left, right, up and down", @"Повільно поверніть голову вліво, вправо, вгору і вниз",
		    @"Медленно поверните голову влево, вправо, вверх и вниз");
	} else if (sscanf(line.UTF8String, "TURN %d %d", &right, &down) == 2) {
		[_ring turned:right down:down];
	} else if (sscanf(line.UTF8String, "SIDE %d", &side) == 1) {
		[_ring fill:side];
	} else if ([line hasPrefix:@"ENROLLED"]) {
		[self finished];
	} else if ([line hasPrefix:@"ERROR"]) {
		[self failed:line];
	}
}

- (void)hungUp:(NSString *)last
{
	_socket = -1;
	if (last == nil && !_done && !_over) {
		[self failed:@"the engine went away"];
	}
}

- (void)enough
{
	_main.enabled = NO;
	if (_socket >= 0) {
		send(_socket, "ENOUGH\n", 7, 0);
	}
}

- (void)stop
{
	AVCaptureSession *camera = _camera;

	if (_socket >= 0) {
		shutdown(_socket, SHUT_RDWR);
	}
	_camera = nil;
	if (camera != nil) {
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ [camera stopRunning]; });
	}
}

- (void)showEnd:(NSString *)symbol color:(UIColor *)color title:(NSString *)title text:(NSString *)text
{
	[self stop];
	[_ring removeFromSuperview];
	_ring = nil;
	_mark.image = [UIImage systemImageNamed:symbol withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:88 weight:UIImageSymbolWeightLight]];
	_mark.tintColor = color;
	[_stack insertArrangedSubview:_mark atIndex:0];
	[_stack insertArrangedSubview:_title atIndex:1];
	_title.text = title;
	_text.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
	_text.text = text;
	_main.enabled = YES;
}

- (void)finished
{
	_done = YES;
	set_enabled(YES);
	for (int i = 0; i < 4; i++) {
		[_ring fill:i];
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
		[self showEnd:@"checkmark.circle" color:UIColor.systemBlueColor title:words(@"Face Recognition Is Now Set Up", @"Розпізнавання обличчя налаштовано",
		    @"Распознавание лица настроено") text:words(@"Lock the iPad and look at it to try", @"Заблокуйте iPad і подивіться на нього, щоб перевірити",
		    @"Заблокируйте iPad и посмотрите на него, чтобы проверить")];
		[self nameMain:words(@"Done", @"Готово", @"Готово") filled:YES action:@selector(cancel)];
	});
}

- (void)failed:(NSString *)why
{
	say("setup failed: %s", why.UTF8String);
	[self showEnd:@"exclamationmark.circle" color:UIColor.secondaryLabelColor title:words(@"Could Not Set Up", @"Не вдалося налаштувати", @"Не удалось настроить")
	    text:words(@"Find a brighter place, hold the iPad level with your face and try again", @"Знайдіть світліше місце, тримайте iPad на рівні обличчя і спробуйте ще раз",
	    @"Найдите место посветлее, держите iPad на уровне лица и попробуйте ещё раз")];
	[self nameMain:words(@"Try Again", @"Спробувати ще раз", @"Попробовать ещё раз") filled:YES action:@selector(start)];
}

- (void)end
{
	if (!_over) {
		_over = YES;
		[self stop];
		if (self.ended != nil) {
			self.ended(_done);
		}
	}
}

- (void)cancel
{
	[self end];
	[self dismissViewControllerAnimated:YES completion:nil];
}

- (void)presentationControllerDidDismiss:(UIPresentationController *)controller { [self end]; }

- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator
{
	[super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
	[coordinator animateAlongsideTransition:^(id<UIViewControllerTransitionCoordinatorContext> c) { [self->_ring setNeedsLayout]; } completion:nil];
}

@end

/* ---- the switch on the Passcode pane ---- */

#define ROW_ID          @"HAKIOS_FRONT_CAMERA_UNLOCK"

@protocol HKPreferences
+ (id)groupSpecifierWithID:(NSString *)name;
+ (id)preferenceSpecifierNamed:(NSString *)name target:(id)target set:(SEL)set get:(SEL)get detail:(Class)detail cell:(long long)cell edit:(Class)edit;
- (void)setProperty:(id)value forKey:(NSString *)key;
- (void)setIdentifier:(NSString *)identifier;
- (NSString *)identifier;
- (long long)cellType;
- (void)reloadSpecifierID:(NSString *)name animated:(BOOL)animated;
@end

@interface HKFaceRow : NSObject
@property (nonatomic, weak) UIViewController *pane;
@end

@implementation HKFaceRow

- (id)value:(id)specifier { return @([ui_prefs() boolForKey:@"unlockEnabled"]); }

- (void)setValue:(id)value specifier:(id)specifier
{
	if (![value boolValue]) {
		set_enabled(NO);
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ engine_ask(@"RESET"); });
		return;
	}
	HKFaceSetup *setup = [[HKFaceSetup alloc] init];
	UIViewController *pane = self.pane;
	setup.modalPresentationStyle = UIModalPresentationFormSheet;
	setup.ended = ^(BOOL done) { [(id<HKPreferences>)pane reloadSpecifierID:ROW_ID animated:YES]; };
	[pane presentViewController:setup animated:YES completion:nil];
}

@end

static HKFaceRow *row;
static IMP o_specifiers;

static id
my_specifiers(id self, SEL _cmd)        /* -[PABSPasscodeLockController specifiers], iPadOS 18: PSUIPasscodeLockController */
{
	NSArray *list = ((id (*)(id, SEL))o_specifiers)(self, _cmd);
	Class S = objc_getClass("PSSpecifier");
	Ivar kept = class_getInstanceVariable(object_getClass(self), "_specifiers");
	NSUInteger groups = 0, at = 0;

	if (![list isKindOfClass:NSArray.class] || S == Nil || kept == NULL || access(PASSCODE_FILE, F_OK) != 0) {
		return list;
	}
	for (id<HKPreferences> s in list) {
		if ([[s identifier] isEqual:ROW_ID]) {
			return list;
		}
	}
	for (id<HKPreferences> s in list) {
		if ([s cellType] == 0 && ++groups == 3) {
			break;
		}
		at++;
	}
	row = row ?: [[HKFaceRow alloc] init];
	row.pane = self;
	id<HKPreferences> group = [(id)S groupSpecifierWithID:ROW_ID @"_GROUP"];
	id<HKPreferences> one = [(id)S preferenceSpecifierNamed:words(@"Unlock with Front Camera", @"Розблокування фронтальною камерою", @"Разблокировка фронтальной камерой")
	    target:row set:@selector(setValue:specifier:) get:@selector(value:) detail:Nil cell:6 edit:Nil];
	[one setIdentifier:ROW_ID];
	[group setProperty:words(@"Look at the iPad to unlock it. Not as secure as a passcode.", @"Подивіться на iPad, щоб розблокувати його. Не так надійно, як код.",
	    @"Посмотрите на iPad, чтобы разблокировать его. Не так надёжно, как код.") forKey:@"footerText"];
	NSMutableArray *more = [list mutableCopy];
	[more insertObjects:@[ group, one ] atIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(at, 2)]];
	object_setIvarWithStrongDefault(self, kept, more);
	return more;
}

static void
hook_settings(void)
{
	static BOOL done;
	Class pane = objc_getClass("PABSPasscodeLockController") ?: objc_getClass("PSUIPasscodeLockController");

	if (!done && pane != Nil) {
		done = YES;
		say("the switch on the Passcode pane: %s", replace(pane, "specifiers", (IMP)my_specifiers, &o_specifiers) ? "there" : "no");
	}
}

/* without a passcode there is nothing to unlock: the face is forgotten */
static void
passcode_changed(void)
{
	if (access(PASSCODE_FILE, F_OK) != 0 || [[NSDictionary dictionaryWithContentsOfFile:@PASSCODE_FILE] objectForKey:@"passcodeHash"] == nil) {
		if ([ui_prefs() boolForKey:@"unlockEnabled"]) {
			set_enabled(NO);
		}
		engine_ask(@"RESET");
	}
}

static void
image_added(const struct mach_header *mh, intptr_t slide)
{
	if (in_sb) {
		hook_springboard();
	} else {
		hook_settings();
	}
}

__attribute__((constructor)) static void
hakios_faceunlock_init(void)
{
	in_sb = strcmp(getprogname(), "SpringBoard") == 0;
	in_prefs = strcmp(getprogname(), "Preferences") == 0;
	if (!in_sb && !in_prefs) {
		return;
	}
	@autoreleasepool {
		int token;

		if (in_prefs) {
			hook_settings();
			_dyld_register_func_for_add_image(image_added);
			notify_register_dispatch(PASSCODE_NOTE, &token, dispatch_get_main_queue(), ^(int t) { passcode_changed(); });
			return;
		}
		/* SpringBoard: the screen, state 0 = on, 1 = blanked (backboardd posts it) */
		notify_register_dispatch("com.apple.springboard.hasBlankedScreen", &token, dispatch_get_main_queue(), ^(int t) {
			uint64_t blanked = 0;
			notify_get_state(t, &blanked);
			if (blanked) {
				cancel_scan();
				pad_since = 0;
				island_do(sel_registerName("setAuthenticated:"), 0);
				island_do(sel_registerName("_setAcquiring:"), 0);
			} else {
				start_scan();
			}
		});
		hook_springboard();
		_dyld_register_func_for_add_image(image_added);
		say("passcode functions %s", find_passcode() ? "found" : "not found yet");
	}
}
