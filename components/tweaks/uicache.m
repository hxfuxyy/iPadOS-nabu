#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <getopt.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void
log_err(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	fputs(buf, stderr);
	FILE *con = fopen("/dev/console", "w");
	if (con) {
		fputs(buf, con);
		fclose(con);
	}
}

static void
load_frameworks(void)
{
	dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW);
	dlopen("/System/Library/PrivateFrameworks/InstalledContentLibrary.framework/InstalledContentLibrary", RTLD_NOW);
}

static id
default_workspace(void)
{
	Class cls = NSClassFromString(@"LSApplicationWorkspace");
	if (!cls) return nil;
	return ((id (*)(Class, SEL))objc_msgSend)(cls, sel_registerName("defaultWorkspace"));
}

static id
make_request_context(void)
{
	Class cls = NSClassFromString(@"LSOperationRequestContext");
	if (!cls) return nil;
	id ctx = [[cls alloc] init];
	SEL setUID = sel_registerName("setTargetUserID:");
	if ([ctx respondsToSelector:setUID]) {
		((void (*)(id, SEL, id))objc_msgSend)(ctx, setUID, @(501));
	}
	return ctx;
}

static NSSet<NSString *> *
primary_personas(void)
{
	Class umCls = NSClassFromString(@"MIUserManagement");
	if (!umCls) return nil;
	SEL sharedSel = sel_registerName("sharedInstance");
	if (![umCls respondsToSelector:sharedSel]) return nil;
	id um = ((id (*)(Class, SEL))objc_msgSend)(umCls, sharedSel);
	if (!um) return nil;

	NSError *err = nil;
	NSString *p = nil;
	SEL priSel = sel_registerName("primaryPersonaUniqueStringWithError:");
	if ([um respondsToSelector:priSel]) {
		p = ((id (*)(id, SEL, NSError **))objc_msgSend)(um, priSel, &err);
	}
	if (!p) {
		err = nil;
		SEL sysSel = sel_registerName("systemPersonaUniqueStringWithError:");
		if ([um respondsToSelector:sysSel]) {
			p = ((id (*)(id, SEL, NSError **))objc_msgSend)(um, sysSel, &err);
		}
	}
	if (p && [p isKindOfClass:[NSString class]] && p.length > 0) {
		return [NSSet setWithObject:p];
	}
	return nil;
}

static NSString *
bundle_id_at(NSString *path)
{
	NSString *plistPath = [path stringByAppendingPathComponent:@"Info.plist"];
	NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:plistPath];
	id bid = info[@"CFBundleIdentifier"];
	return [bid isKindOfClass:[NSString class]] ? (NSString *)bid : nil;
}

static BOOL
is_containerized_path(NSString *path)
{
	NSString *resolved = [path stringByStandardizingPath];
	return [resolved hasPrefix:@"/private/var/containers/Bundle/Application/"] ||
	    [resolved hasPrefix:@"/var/containers/Bundle/Application/"];
}

static NSArray *
normalize_records(id raw, NSString *bid)
{
	NSMutableArray *all = [NSMutableArray array];
	if ([raw isKindOfClass:[NSArray class]]) {
		[all addObjectsFromArray:(NSArray *)raw];
	} else if ([raw isKindOfClass:[NSSet class]]) {
		[all addObjectsFromArray:[(NSSet *)raw allObjects]];
	} else if ([raw isKindOfClass:[NSDictionary class]]) {
		[all addObjectsFromArray:[(NSDictionary *)raw allValues]];
	} else if (raw != nil) {
		[all addObject:raw];
	}
	if (all.count <= 1) return all;

	NSUInteger appIdx = NSNotFound;
	SEL bidSel = sel_registerName("bundleIdentifier");
	for (NSUInteger i = 0; i < all.count; i++) {
		id rec = all[i];
		if (bid && [rec respondsToSelector:bidSel]) {
			NSString *rbid = ((id (*)(id, SEL))objc_msgSend)(rec, bidSel);
			if ([rbid isEqualToString:bid]) {
				appIdx = i;
				break;
			}
		}
	}
	if (appIdx != NSNotFound && appIdx != 0) {
		id mainRec = all[appIdx];
		[all removeObjectAtIndex:appIdx];
		[all insertObject:mainRec atIndex:0];
	}
	return all;
}

static NSArray *
gather_records(NSString *path, BOOL containerized, NSSet<NSString *> *personas, NSError **outErr)
{
	Class gathererCls = NSClassFromString(@"MILaunchServicesDatabaseGatherer");
	if (!gathererCls) {
		log_err("uicache: MILaunchServicesDatabaseGatherer class not found\n");
		return nil;
	}
	SEL fetchSel = sel_registerName("fetchInfoForBundle:forPersonas:inContainer:withError:");
	if (![gathererCls respondsToSelector:fetchSel]) {
		log_err("uicache: MILaunchServicesDatabaseGatherer missing fetchInfoForBundle:forPersonas:inContainer:withError:\n");
		return nil;
	}

	NSString *bid = bundle_id_at(path);
	id bundle = nil;
	id container = nil;
	NSError *err = nil;

	if (containerized) {
		Class ctrCls = NSClassFromString(@"MIBundleContainer");
		SEL ctrSel = sel_registerName("appBundleContainerForIdentifier:inDomain:withError:");
		if (bid && ctrCls && [ctrCls respondsToSelector:ctrSel]) {
			container = ((id (*)(Class, SEL, id, NSUInteger, NSError **))objc_msgSend)(
			    ctrCls, ctrSel, bid, 2, &err);
			if (container) {
				bundle = ((id (*)(id, SEL))objc_msgSend)(container, sel_registerName("bundle"));
			}
		}
	}
	if (!bundle) {
		Class bndCls = NSClassFromString(@"MIExecutableBundle");
		if (!bndCls) {
			log_err("uicache: MIExecutableBundle class not found\n");
			return nil;
		}
		NSURL *url = [NSURL fileURLWithPath:path isDirectory:YES];
		err = nil;
		bundle = ((id (*)(id, SEL, id, NSError **))objc_msgSend)(
		    [bndCls alloc], sel_registerName("initWithBundleURL:error:"), url, &err);
	}
	if (!bundle) {
		if (outErr) *outErr = err;
		return nil;
	}
	err = nil;
	id raw = ((id (*)(Class, SEL, id, id, id, NSError **))objc_msgSend)(
	    gathererCls, fetchSel, bundle, personas, container, &err);
	if (!raw && outErr) *outErr = err;
	if (!raw) return nil;
	return normalize_records(raw, bid);
}

static BOOL
register_path(NSString *path)
{
	NSString *resolved = [path stringByResolvingSymlinksInPath];
	BOOL isDir = NO;
	if (![[NSFileManager defaultManager] fileExistsAtPath:resolved isDirectory:&isDir] || !isDir) {
		log_err("Error: Unable to register %s (not a directory)\n", path.UTF8String);
		return NO;
	}

	BOOL containerized = is_containerized_path(resolved);
	NSSet<NSString *> *personas = primary_personas();
	NSError *err = nil;
	NSArray *records = gather_records(resolved, containerized, personas, &err);
	if (!records || records.count == 0) {
		log_err("Error: Unable to register %s (gather failed, personas=%s: %s)\n",
		    path.UTF8String, personas ? personas.description.UTF8String : "nil",
		    err ? err.description.UTF8String : "nil");
		return NO;
	}

	id ws = default_workspace();
	id ctx = make_request_context();
	NSUUID *opUUID = [NSUUID UUID];
	id appRecord = records[0];
	NSArray *extRecords = records.count > 1 ?
	    [records subarrayWithRange:NSMakeRange(1, records.count - 1)] : @[];

	SEL ctrRegSel = sel_registerName(
	    "registerContainerizedApplicationWithInstallationRecord:extensionInstallationRecords:"
	    "personaUniqueStrings:operationUUID:requestContext:saveObserver:registrationError:");
	SEL biRegSel = sel_registerName(
	    "registerBuiltinApplicationWithInstallationRecord:extensionInstallationRecords:"
	    "personaUniqueStrings:operationUUID:requestContext:saveObserver:registrationError:");

	BOOL ok = NO;
	err = nil;
	if (containerized && [ws respondsToSelector:ctrRegSel]) {
		id promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
		    ws, ctrRegSel, appRecord, extRecords, personas, opUUID, ctx, nil, &err);
		ok = (promise != nil);
		if (!ok && personas) {
			NSError *err2 = nil;
			promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
			    ws, ctrRegSel, appRecord, extRecords, [personas allObjects], [NSUUID UUID], ctx, nil, &err2);
			if (promise != nil) {
				ok = YES;
				err = nil;
			} else if (err2) {
				err = err2;
			}
		}
	} else if ([ws respondsToSelector:biRegSel]) {
		ok = ((BOOL (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
		    ws, biRegSel, appRecord, extRecords, personas, opUUID, ctx, nil, &err);
		if (!ok && [ws respondsToSelector:ctrRegSel]) {
			NSError *err2 = nil;
			id promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
			    ws, ctrRegSel, appRecord, extRecords, personas, [NSUUID UUID], ctx, nil, &err2);
			if (promise != nil) {
				ok = YES;
				err = nil;
			} else if (err2) {
				log_err("uicache: containerized fallback also failed: %s\n",
				    err2.description.UTF8String);
			}
		}
	}

	if (!ok) {
		log_err("Error: Unable to register %s (%s)\n",
		    path.UTF8String, err ? err.description.UTF8String : "unknown error");
	} else {
		log_err("uicache: registered %s\n", path.UTF8String);
	}
	return ok;
}

static BOOL
unregister_path(NSString *path)
{
	NSString *resolved = [path stringByResolvingSymlinksInPath];
	BOOL containerized = is_containerized_path(resolved);
	id ws = default_workspace();
	id ctx = make_request_context();
	NSUUID *opUUID = [NSUUID UUID];
	NSError *err = nil;
	BOOL ok = NO;

	SEL ctrUnregSel = sel_registerName(
	    "unregisterContainerizedApplicationWithBundleIdentifier:operationUUID:"
	    "unregistrationOperation:precondition:requestContext:saveObserver:unregistrationError:");
	SEL biUnregSel = sel_registerName(
	    "unregisterBuiltinApplicationAtURL:operationUUID:requestContext:saveObserver:error:");

	if (containerized && [ws respondsToSelector:ctrUnregSel]) {
		NSString *bid = bundle_id_at(resolved);
		if (bid) {
			ok = ((BOOL (*)(id, SEL, id, id, NSUInteger, id, id, id, NSError **))objc_msgSend)(
			    ws, ctrUnregSel, bid, opUUID, 0, nil, ctx, nil, &err);
		}
	} else if ([ws respondsToSelector:biUnregSel]) {
		NSURL *url = [NSURL fileURLWithPath:resolved isDirectory:YES];
		ok = ((BOOL (*)(id, SEL, id, id, id, id, NSError **))objc_msgSend)(
		    ws, biUnregSel, url, opUUID, ctx, nil, &err);
	}

	if (!ok) {
		log_err("Error: Unable to unregister %s (%s)\n",
		    path.UTF8String, err ? err.description.UTF8String : "unknown error");
	}
	return ok;
}

static int
list_apps(void)
{
	id ws = default_workspace();
	NSArray *apps = ((id (*)(id, SEL))objc_msgSend)(ws, sel_registerName("allInstalledApplications"));
	for (id proxy in apps) {
		NSString *bid = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("applicationIdentifier"));
		NSURL *url = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("bundleURL"));
		if (bid && url.path) {
			printf("%s : %s\n", bid.UTF8String, url.path.UTF8String);
		}
	}
	return 0;
}

static BOOL
register_dir(NSString *dir)
{
	NSArray<NSString *> *entries = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:nil];
	BOOL allOk = YES;
	for (NSString *name in entries) {
		if (![name hasSuffix:@".app"]) continue;
		if (!register_path([dir stringByAppendingPathComponent:name])) {
			allOk = NO;
		}
	}
	return allOk;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const struct option opts[] = {
			{ "all",          no_argument,       NULL, 'a' },
			{ "path",         required_argument, NULL, 'p' },
			{ "unregister",   required_argument, NULL, 'u' },
			{ "list",         no_argument,       NULL, 'l' },
			{ "force",        no_argument,       NULL, 'f' },
			{ "force-system", no_argument,       NULL, 's' },
			{ "respring",     no_argument,       NULL, 'r' },
			{ "verbose",      no_argument,       NULL, 'v' },
			{ "help",         no_argument,       NULL, 'h' },
			{ NULL, 0, NULL, 0 },
		};

		BOOL doAll = NO, doList = NO;
		NSMutableArray<NSString *> *regPaths = [NSMutableArray array];
		NSMutableArray<NSString *> *unregPaths = [NSMutableArray array];
		int ch;
		while ((ch = getopt_long(argc, argv, "ap:u:lfsrvh", opts, NULL)) != -1) {
			switch (ch) {
			case 'a': doAll = YES; break;
			case 'p': [regPaths addObject:[NSString stringWithUTF8String:optarg]]; break;
			case 'u': [unregPaths addObject:[NSString stringWithUTF8String:optarg]]; break;
			case 'l': doList = YES; break;
			case 'f':
			case 's':
			case 'r':
			case 'v': break;
			case 'h':
				printf("Usage: uicache [-a] [-p path] [-u path] [-l]\n");
				return 0;
			default:
				return 1;
			}
		}

		load_frameworks();

		if (doList) {
			return list_apps();
		}

		BOOL ok = YES;
		for (NSString *p in unregPaths) {
			if (!unregister_path(p)) ok = NO;
		}
		for (NSString *p in regPaths) {
			if (!register_path(p)) ok = NO;
		}
		if (doAll) {
			if (!register_dir(@"/var/jb/Applications")) ok = NO;
		}
		return ok ? 0 : 1;
	}
}
