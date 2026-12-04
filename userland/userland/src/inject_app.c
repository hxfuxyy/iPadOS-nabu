/*
 * libhakios-app.dylib: code of ours inside an application, to find out why it dies (see inject.c
 * for how it gets there; build.sh's INJECT names the programs).
 *
 * An application that is launched and gone again in a third of a second leaves nothing behind here:
 * there is no crash reporter in this system, and what it writes on its standard error goes nowhere.
 * This gives it a standard error -- the console -- so that the Swift runtime's last words are read,
 * and says the frames of the stack when a signal kills it, under the dyld shared cache's slide,
 * which `ipsw dyld a2s <cache> <address>` turns back into names.
 */
#include <dispatch/dispatch.h>
#include <errno.h>
#include <pthread.h>
#include <spawn.h>
#include <stdatomic.h>
#include <sys/mount.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <execinfo.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern const void *_dyld_get_shared_cache_range(size_t *length);

#define CACHE_BASE 0x180000000UL

static uintptr_t slide;
static int console = -1;
static const char *who = "?";
static char sileo_helper_path[] = "/Applications/Sileo.app/giveMeRoot";
static _Atomic int watching_sileo;
static pthread_mutex_t sileo_pipes_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	int reader;
	ino_t reader_inode;
	ino_t writer_inode;
} sileo_pipes[FD_SETSIZE];
static const struct {
	int target;
	const char *prefix;
} sileo_channels[] = {
	{ STDERR_FILENO, "hakios: Sileo: child stderr: " },
	{ 5, "hakios: Sileo: apt status: " },
	{ 6, "hakios: Sileo: apt finish: " },
};
static _Atomic(ino_t) sileo_readers[sizeof(sileo_channels) / sizeof(sileo_channels[0])][FD_SETSIZE];

static void
say(const char *text, size_t length)
{
	if (console < 0) {
		console = open("/dev/console", O_WRONLY | O_CLOEXEC);
	}
	(void)write(console >= 0 ? console : 2, text, length);
}

static int
watched_pipe(int fds[2])
{
	if (!watching_sileo) {
		return pipe(fds);
	}
	pthread_mutex_lock(&sileo_pipes_lock);
	int result = pipe(fds);
	int saved_errno = errno;
	if (result == 0) {
		for (int i = 0; i < 2; i++) {
			if (fds[i] < 7) {
				int moved = fcntl(fds[i], F_DUPFD_CLOEXEC, 7);
				if (moved < 0) {
					result = -1;
					break;
				}
				close(fds[i]);
				fds[i] = moved;
			} else if (fcntl(fds[i], F_SETFD, FD_CLOEXEC) == -1) {
				result = -1;
				break;
			}
		}
		if (result != 0) {
			saved_errno = errno;
			close(fds[0]);
			close(fds[1]);
		} else {
			struct stat reader, writer;
			if (fds[0] < FD_SETSIZE && fds[1] < FD_SETSIZE &&
			    fstat(fds[0], &reader) == 0 && fstat(fds[1], &writer) == 0) {
				for (size_t i = 0; i < sizeof(sileo_channels) / sizeof(sileo_channels[0]); i++) {
					atomic_store(&sileo_readers[i][fds[0]], 0);
				}
				sileo_pipes[fds[1]].reader = fds[0];
				sileo_pipes[fds[1]].reader_inode = reader.st_ino;
				sileo_pipes[fds[1]].writer_inode = writer.st_ino;
			}
		}
	}
	pthread_mutex_unlock(&sileo_pipes_lock);
	errno = saved_errno;
	return result;
}

static int
watched_adddup2(posix_spawn_file_actions_t *actions, int fd, int target)
{
	int result = posix_spawn_file_actions_adddup2(actions, fd, target);
	if (result == 0 && watching_sileo && fd >= 0 && fd < FD_SETSIZE) {
		for (size_t i = 0; i < sizeof(sileo_channels) / sizeof(sileo_channels[0]); i++) {
			if (target != sileo_channels[i].target) {
				continue;
			}
			int saved_errno = errno;
			struct stat st;
			if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) {
				pthread_mutex_lock(&sileo_pipes_lock);
				if (sileo_pipes[fd].writer_inode == st.st_ino) {
					atomic_store(&sileo_readers[i][sileo_pipes[fd].reader], sileo_pipes[fd].reader_inode);
				}
				pthread_mutex_unlock(&sileo_pipes_lock);
			}
			errno = saved_errno;
			break;
		}
	}
	return result;
}

static ssize_t
watched_read(int fd, void *buffer, size_t size)
{
	ssize_t result = read(fd, buffer, size);
	if ((result > 0 || (result < 0 && errno == EINTR)) &&
	    watching_sileo && fd >= 0 && fd < FD_SETSIZE) {
		int saved_errno = errno;
		for (size_t i = 0; i < sizeof(sileo_channels) / sizeof(sileo_channels[0]); i++) {
			ino_t inode = atomic_load(&sileo_readers[i][fd]);
			struct stat st;
			if (inode == 0 || fstat(fd, &st) != 0 || !S_ISFIFO(st.st_mode) || st.st_ino != inode) {
				continue;
			}
			while (result < 0 && saved_errno == EINTR) {
				result = read(fd, buffer, size);
				saved_errno = errno;
			}
			if (result > 0 && console >= 0) {
				const char *prefix = sileo_channels[i].prefix;
				char newline[] = "\n";
				struct iovec parts[] = {
					{ (void *)prefix, strlen(prefix) },
					{ buffer, (size_t)result },
					{ newline, ((char *)buffer)[result - 1] == '\n' ? 0 : 1 },
				};
				(void)writev(console, parts, 3);
			}
			break;
		}
		errno = saved_errno;
	}
	return result;
}

static int
sileo_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	pthread_mutex_lock(&sileo_pipes_lock);
	int status = posix_spawn(pid, path, actions, attr, argv, envp);
	pthread_mutex_unlock(&sileo_pipes_lock);
	return status;
}

static int
report_apt_spawn_failure(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    char *const argv[], int error)
{
	if (actions == NULL || argv == NULL || argv[0] == NULL) {
		return error;
	}
	if (strcmp(path, sileo_helper_path) == 0 && argv[1] != NULL) {
		path = argv[1];
		argv++;
	}
	if (strcmp(path, "/var/jb/usr/bin/apt-get") != 0) {
		return error;
	}
	for (size_t i = 1; argv[i] != NULL; i++) {
		if (strcmp(argv[i], "-oAPT::Status-Fd=5") == 0) {
			char message[256];
			snprintf(message, sizeof(message), "E: Could not start apt-get: %s", strerror(error));
			static char shell[] = "/var/jb/bin/sh";
			char *child[] = { shell, "-c", "printf '%s\\n' \"$1\" >&2; exit 100", "apt-get", message, NULL };
			char *env[] = { NULL };
			int status = sileo_spawn(pid, shell, actions, NULL, child, env);
			return status == 0 ? 0 : error;
		}
	}
	return error;
}

static pid_t
watched_waitpid(pid_t pid, int *status, int options)
{
	if (!watching_sileo || pid <= 0 || options != 0) {
		return waitpid(pid, status, options);
	}
	int ignored_status;
	int *observed_status = status != NULL ? status : &ignored_status;
	pid_t result;
	do {
		result = waitpid(pid, observed_status, options);
	} while (result < 0 && errno == EINTR);

	int saved_errno = errno;
	char line[160];
	int length;
	if (result < 0) {
		length = snprintf(line, sizeof(line), "hakios: Sileo: wait for pid %d failed: %d\n", pid, saved_errno);
	} else {
		int child_status = *observed_status;
		if (WIFEXITED(child_status)) {
			length = snprintf(line, sizeof(line), "hakios: Sileo: pid %d exited %d\n", result, WEXITSTATUS(child_status));
		} else if (WIFSIGNALED(child_status)) {
			length = snprintf(line, sizeof(line), "hakios: Sileo: pid %d killed by signal %d\n", result, WTERMSIG(child_status));
		} else {
			length = snprintf(line, sizeof(line), "hakios: Sileo: pid %d wait status %#x\n", result, (unsigned)child_status);
		}
	}
	if (length > 0) {
		say(line, (size_t)length);
	}
	errno = saved_errno;
	return result;
}

static void
killed(int number, siginfo_t *info, void *context)
{
	void *frames[32];
	char line[900];
	int n = backtrace(frames, 32), k;

	(void)context;
	k = snprintf(line, sizeof(line), "hakios: %s: SIGNAL %d at %p (the cache's slide %#lx), the stack:", who, number,
	    info != NULL ? info->si_addr : NULL, (unsigned long)slide);
	for (int i = 0; i < n && k < (int)sizeof(line) - 24; i++) {
		k += snprintf(line + k, sizeof(line) - (size_t)k, " %#lx", (unsigned long)((uintptr_t)frames[i] - slide));
	}
	line[k++] = '\n';
	say(line, (size_t)k);
	signal(number, SIG_DFL);
	raise(number);
}

/*
 * Two things an application does on its way to a download, said out loud. Sileo queues a package and
 * nothing happens: no connection is made and no error is shown, so the question is how far it gets --
 * does it ask UIKit for a background task (a round trip to another daemon, which can wait for ever if
 * that daemon does not answer), and does it ever start a URL session task, for what address.
 */
static unsigned long (*begin_task)(id, SEL, id);
static void (*resume_task)(id, SEL);

static unsigned long
watched_begin_task(id self, SEL cmd, id handler)
{
	unsigned long task;
	char line[160];
	int n;

	n = snprintf(line, sizeof(line), "hakios: %s: asking UIKit for a background task\n", who);
	say(line, (size_t)(n > 0 ? n : 0));
	task = begin_task(self, cmd, handler);
	n = snprintf(line, sizeof(line), "hakios: %s: the background task is %lu\n", who, task);
	say(line, (size_t)(n > 0 ? n : 0));
	return task;
}

static void
watched_resume_task(id self, SEL cmd)
{
	const char *(*string)(id, SEL) = (const char *(*)(id, SEL))objc_msgSend;
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	const char *url = "?";
	char line[700];
	id request, address, text;
	int n;

	request = get(self, sel_registerName("originalRequest"));
	address = request != NULL ? get(request, sel_registerName("URL")) : NULL;
	text = address != NULL ? get(address, sel_registerName("absoluteString")) : NULL;
	if (text != NULL) {
		url = string(text, sel_registerName("UTF8String"));
	}
	n = snprintf(line, sizeof(line), "hakios: %s: starting a session task for %s\n", who,
	    url != NULL ? url : "?");
	say(line, (size_t)(n > 0 ? n : 0));
	resume_task(self, cmd);
}

/*
 * One setting of Sileo's, set for it at every start: "Show Packages From Canister" (ShowProvisional,
 * on by default). Canister is the search service Sileo asks about packages, and where its servers
 * cannot be reached the asking never stops -- 3810 session tasks in two minutes in one run here,
 * and the download of a package never gets its turn among them. With the setting off Sileo keeps to
 * the repositories themselves, which work. The prefix lives in memory and is new at every boot, so
 * there is nowhere to keep this but here. It is done on the main queue, not here in the library's
 * own initializer: at that point Foundation is loaded but has not run its own initializers yet, and
 * asking it for the defaults then kills the application before it says a word.
 */
static void
keep_to_the_repositories(void)
{
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	id (*from_text)(id, SEL, const char *) = (id (*)(id, SEL, const char *))objc_msgSend;
	void (*set_bool)(id, SEL, signed char, id) = (void (*)(id, SEL, signed char, id))objc_msgSend;
	id defaults = (id)objc_getClass("NSUserDefaults");
	id key = from_text((id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "ShowProvisional");

	if (defaults == NULL || key == NULL) {
		return;
	}
	defaults = get(defaults, sel_registerName("standardUserDefaults"));
	if (defaults != NULL) {
		set_bool(defaults, sel_registerName("setBool:forKey:"), 0, key);
		static const char said[] = "hakios: Sileo: its Canister search is turned off (it is not reachable here)\n";

		say(said, sizeof(said) - 1);
	}
}

/*
 * Sileo also tries a persona-root spawn for package-management commands. Our
 * kernel rejects uid/gid 0 personas from mobile. Retry those commands through
 * Sileo's packaged set-ID helper, which checks the parent executable itself.
 */
static int
spawn_sileo_helper(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr, char *const argv[], char *const envp[], int retry)
{
	static char path_env[] = "PATH=/var/jb/usr/bin:/var/jb/bin:/var/jb/usr/sbin:/var/jb/sbin:/usr/bin:/bin:/usr/sbin:/sbin";
	static const char *const commands[] = {
		"/bin/chmod", "/bin/cp", "/bin/mkdir", "/bin/mv", "/bin/rm",
		"/var/jb/usr/bin/apt-get", "/var/jb/usr/bin/chmod", "/var/jb/usr/bin/chown",
		"/var/jb/usr/bin/cp", "/var/jb/usr/bin/dpkg", "/var/jb/usr/bin/mkdir",
		"/var/jb/usr/bin/mv", "/var/jb/usr/bin/rm", "/var/jb/usr/bin/uicache",
	};
	size_t argc = 0, envc = 0, i;
	struct stat st;
	struct statfs fs;
	short flags = 0;

	if (retry) {
		if (attr == NULL || path == NULL || argv == NULL || argv[0] == NULL ||
		    posix_spawnattr_getflags(attr, &flags) != 0 || flags != 0) {
			return EPERM;
		}
		for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
			if (strcmp(path, commands[i]) == 0) {
				break;
			}
		}
		if (i == sizeof(commands) / sizeof(commands[0])) {
			return EPERM;
		}
	}
	if (lstat(sileo_helper_path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
	    (st.st_mode & 07777) != 04755) {
		static const char message[] = "hakios: Sileo: the system giveMeRoot helper must be root-owned and mode 4755\n";

		say(message, sizeof(message) - 1);
		return EPERM;
	}
	if (statfs(sileo_helper_path, &fs) != 0 || (fs.f_flags & (MNT_NOSUID | MNT_IGNORE_OWNERSHIP)) != 0) {
		static const char message[] = "hakios: Sileo: could not verify set-ID support on the helper volume\n";

		say(message, sizeof(message) - 1);
		return EPERM;
	}
	while (retry && argv[argc] != NULL) {
		argc++;
	}
	while (envp != NULL && envp[envc] != NULL) {
		envc++;
	}
	char **args = retry ? calloc(argc + 2, sizeof(*args)) : NULL;
	char **env = calloc(envc + 2, sizeof(*env));
	int status = ENOMEM;

	if ((!retry || args != NULL) && env != NULL) {
		size_t used = 1;

		if (retry) {
			static const char message[] = "hakios: Sileo: retrying root command through giveMeRoot\n";

			args[0] = sileo_helper_path;
			args[1] = (char *)path;
			for (i = 1; i < argc; i++) {
				args[i + 1] = argv[i];
			}
			say(message, sizeof(message) - 1);
		}
		env[0] = path_env;
		for (i = 0; i < envc; i++) {
			if (strncmp(envp[i], "PATH=", 5) != 0 && strncmp(envp[i], "DYLD_", 5) != 0) {
				env[used++] = envp[i];
			}
		}
		status = sileo_spawn(pid, sileo_helper_path, actions, retry ? NULL : attr, retry ? args : argv, env);
		if (retry) {
			char line[256];
			int n = snprintf(line, sizeof(line), "hakios: Sileo: giveMeRoot spawn for %s returned %d (pid %d)\n",
			    path, status, status == 0 && pid != NULL ? *pid : -1);

			if (n > 0) {
				say(line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
			}
		}
	}
	free(env);
	free(args);
	return status;
}

/*
 * Every program the application starts, with its arguments. Sileo does everything to the system by
 * spawning its set-user-ID helper, which execs apt or dpkg; the arguments are the whole question
 * when apt's answer to Sileo differs from apt's answer on the command line.
 */
static int
watched_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	char line[1200];
	int n = snprintf(line, sizeof(line), "hakios: %s: (uid %d) spawns %s", who, (int)getuid(),
	    path != NULL ? path : "?");

	for (int i = 0; argv != NULL && argv[i] != NULL && n >= 0 && n < (int)sizeof(line) - 40; i++) {
		n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", argv[i]);
	}
	/*
	 * The size of what it is about to move, while the file is still there: apt refuses the
	 * package Sileo puts in its archives ("Unable to fetch some archives") and takes the very
	 * same package when apt itself fetched it, so the first thing to know is whether the file
	 * is whole.
	 */
	if (n >= 0 && n < (int)sizeof(line) - 40 && argv != NULL && argv[0] != NULL &&
	    strcmp(argv[0], "mv") == 0 && argv[1] != NULL) {
		struct stat st;

		if (stat(argv[1], &st) == 0) {
			n += snprintf(line + n, sizeof(line) - (size_t)n, " [%lld bytes]", (long long)st.st_size);
		} else {
			n += snprintf(line + n, sizeof(line) - (size_t)n, " [no such file]");
		}
	}
	if (n >= 0) {
		if (n >= (int)sizeof(line) - 1) {
			n = sizeof(line) - 2;
		}
		line[n++] = '\n';
		say(line, (size_t)n);
	}
	if (!watching_sileo || path == NULL) {
		n = posix_spawn(pid, path, actions, attr, argv, envp);
	} else if (strcmp(path, sileo_helper_path) == 0) {
		n = spawn_sileo_helper(pid, path, actions, attr, argv, envp, 0);
	} else {
		n = sileo_spawn(pid, path, actions, attr, argv, envp);
		if (n == EPERM) {
			n = spawn_sileo_helper(pid, path, actions, attr, argv, envp, 1);
		}
	}
	if (n != 0) {
		char said[300];
		int k = snprintf(said, sizeof(said), "hakios: %s: ... and that spawn failed: %s\n", who, strerror(n));

		say(said, (size_t)(k < (int)sizeof(said) ? k : (int)sizeof(said) - 1));
		if (watching_sileo && path != NULL) {
			n = report_apt_spawn_failure(pid, path, actions, argv, n);
		}
	}
	return n;
}

/*
 * A file the application moves or copies itself (NSFileManager, under Swift's FileManager), when it
 * fails: from where, to where, and what the error says. Sileo moves each download into place this
 * way, and says only "The operation couldn't be completed. No such file or directory".
 */
static const char *
text_of(id object)
{
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	const char *(*utf8)(id, SEL) = (const char *(*)(id, SEL))objc_msgSend;
	id text;

	if (object == NULL) {
		return "(nil)";
	}
	text = (class_respondsToSelector(object_getClass(object), sel_registerName("path")) ?
	    get(object, sel_registerName("path")) : get(object, sel_registerName("description")));
	return text != NULL ? utf8(text, sel_registerName("UTF8String")) : "?";
}

static signed char (*move_url)(id, SEL, id, id, id *), (*copy_url)(id, SEL, id, id, id *);
static signed char (*move_path)(id, SEL, id, id, id *), (*copy_path)(id, SEL, id, id, id *);

static signed char
file_said(const char *what, signed char ok, id from, id to, id error)
{
	if (!ok) {
		char line[1400];
		int n = snprintf(line, sizeof(line), "hakios: %s: %s %s -> %s failed: %s\n", who, what, text_of(from),
		    text_of(to), error != NULL ? text_of(error) : "(no error given)");

		say(line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
	}
	return ok;
}

static signed char
watched_move_url(id self, SEL cmd, id from, id to, id *error)
{
	id mine = NULL;
	signed char ok = move_url(self, cmd, from, to, error != NULL ? error : &mine);

	return file_said("moveItemAtURL", ok, from, to, error != NULL ? *error : mine);
}

static signed char
watched_copy_url(id self, SEL cmd, id from, id to, id *error)
{
	id mine = NULL;
	signed char ok = copy_url(self, cmd, from, to, error != NULL ? error : &mine);

	return file_said("copyItemAtURL", ok, from, to, error != NULL ? *error : mine);
}

static signed char
watched_move_path(id self, SEL cmd, id from, id to, id *error)
{
	id mine = NULL;
	signed char ok = move_path(self, cmd, from, to, error != NULL ? error : &mine);

	return file_said("moveItemAtPath", ok, from, to, error != NULL ? *error : mine);
}

static signed char
watched_copy_path(id self, SEL cmd, id from, id to, id *error)
{
	id mine = NULL;
	signed char ok = copy_path(self, cmd, from, to, error != NULL ? error : &mine);

	return file_said("copyItemAtPath", ok, from, to, error != NULL ? *error : mine);
}

__attribute__((used)) static struct {
	const void *ours, *theirs;
} app_interpose[] __attribute__((section("__DATA,__interpose"))) = {
	{ (const void *)watched_spawn, (const void *)posix_spawn },
	{ (const void *)watched_pipe, (const void *)pipe },
	{ (const void *)watched_adddup2, (const void *)posix_spawn_file_actions_adddup2 },
	{ (const void *)watched_read, (const void *)read },
	{ (const void *)watched_waitpid, (const void *)waitpid },
};

/* Put ours in the place of a method, keeping the one that was there. */
static void
watch(const char *name, const char *selector, IMP ours, void *theirs)
{
	Class class = objc_getClass(name);
	Method method = class != NULL ? class_getInstanceMethod(class, sel_registerName(selector)) : NULL;

	if (method != NULL && method_getImplementation(method) != ours) {
		*(IMP *)theirs = method_setImplementation(method, ours);
	}
}

__attribute__((constructor))
static void
hakios_app_init(void)
{
	static const int signals[] = { SIGTRAP, SIGABRT, SIGILL, SIGSEGV, SIGBUS, SIGSYS };
	struct sigaction action = { 0 };
	const char *name = getprogname();
	char line[200];
	size_t length = 0;
	int n;

	if (name == NULL) {
		return;
	}
	who = name;
	slide = (uintptr_t)_dyld_get_shared_cache_range(&length) - CACHE_BASE;
	/*
	 * An application's standard error goes nowhere here, and that is where the Swift runtime says
	 * what it is about to die of ("Fatal error: ..."), so it is pointed at the console.
	 */
	console = open("/dev/console", O_WRONLY | O_CLOEXEC);
	if (console >= 0) {
		dup2(console, 2);
	}
	action.sa_sigaction = killed;
	action.sa_flags = SA_SIGINFO | SA_NODEFER | SA_RESETHAND;
	sigemptyset(&action.sa_mask);
	for (unsigned i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], &action, NULL);
	}
	if (strcmp(name, "Sileo") == 0) {
		watching_sileo = 1;
		char path[1024];
		uint32_t size = sizeof(path);
		if (_NSGetExecutablePath(path, &size) == 0) {
			static const char prefix[] = "hakios: Sileo: executable ";
			say(prefix, sizeof(prefix) - 1);
			say(path, strlen(path));
			say("\n", 1);
		}
		dispatch_async(dispatch_get_main_queue(), ^{ keep_to_the_repositories(); });
	}
	watch("UIApplication", "beginBackgroundTaskWithExpirationHandler:", (IMP)watched_begin_task, &begin_task);
	/*
	 * NSURLSessionTask alone: its subclasses inherit the very same method, and watching it twice
	 * would leave ours as the "original" of itself -- a call that never returns.
	 */
	watch("NSURLSessionTask", "resume", (IMP)watched_resume_task, &resume_task);
	watch("NSFileManager", "moveItemAtURL:toURL:error:", (IMP)watched_move_url, &move_url);
	watch("NSFileManager", "copyItemAtURL:toURL:error:", (IMP)watched_copy_url, &copy_url);
	watch("NSFileManager", "moveItemAtPath:toPath:error:", (IMP)watched_move_path, &move_path);
	watch("NSFileManager", "copyItemAtPath:toPath:error:", (IMP)watched_copy_path, &copy_path);
	n = snprintf(line, sizeof(line), "hakios: %s: started as uid %d (effective %d), watching for what kills it\n",
	    name, (int)getuid(), (int)geteuid());
	say(line, (size_t)(n > 0 ? n : 0));
}
