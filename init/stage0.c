/*
 * /sbin/launchd of the big system image: the first program the kernel runs.
 *
 * The system image takes a minute and a half to upload, so the real init, its tests and the launchd
 * job list live in the small image that travels with the kernel (/dev/md1, an APFS container from
 * tools/apfs/mkapfs.py). This program mounts it on /hakios and hands over.
 */
#include "mini.h"

int
main(int argc, char **argv, char **envp)
{
	char *init_argv[] = { "/hakios/sbin/init", NULL };
	int fd = open("/dev/console", O_RDWR, 0);

	(void)argc, (void)argv;
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2) {
		close(fd);
	}

	if (mount("apfs", "/hakios", MNT_RDONLY, (void *)"/dev/md1") != 0) {
		printf("stage0: cannot mount /dev/md1 on /hakios: %s\n", strerror(errno));
	} else {
		execve(init_argv[0], init_argv, envp);
		printf("stage0: cannot run %s: %s\n", init_argv[0], strerror(errno));
	}
	reboot(0x08 );
	return 1;
}
