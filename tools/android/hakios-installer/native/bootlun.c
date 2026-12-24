#include <stdint.h>

#define AT_FDCWD (-100L)
#define O_RDWR 2L
#define UFS_IOCTL_QUERY 0x5388UL
#define UPIU_QUERY_OPCODE_READ_ATTR 3u
#define UPIU_QUERY_OPCODE_WRITE_ATTR 4u
#define QUERY_ATTR_IDN_BOOT_LU_EN 0u

struct ufs_ioctl_query_data {
	uint32_t opcode;
	uint8_t idn;
	uint8_t pad;
	uint16_t buf_size;
	uint8_t buffer[32];
};

static long
sys_call4(long nr, long a0, long a1, long a2, long a3)
{
	register long x8 __asm__("x8") = nr;
	register long x0 __asm__("x0") = a0;
	register long x1 __asm__("x1") = a1;
	register long x2 __asm__("x2") = a2;
	register long x3 __asm__("x3") = a3;

	__asm__ volatile("svc #0"
	    : "+r"(x0)
	    : "r"(x8), "r"(x1), "r"(x2), "r"(x3)
	    : "memory");
	return x0;
}

static void __attribute__((noreturn))
sys_exit(int code)
{
	sys_call4(94L, (long)code, 0, 0, 0);
	for (;;) {
	}
}

static long
query(long fd, uint32_t opcode, uint8_t *value)
{
	struct ufs_ioctl_query_data req;
	long rc;

	for (unsigned i = 0; i < sizeof(req); i++) {
		((volatile uint8_t *)&req)[i] = 0;
	}
	req.opcode = opcode;
	req.idn = QUERY_ATTR_IDN_BOOT_LU_EN;
	req.buf_size = (uint16_t)sizeof(req.buffer);
	req.buffer[0] = *value;
	rc = sys_call4(29L, fd, (long)UFS_IOCTL_QUERY, (long)&req, 0);
	*value = req.buffer[0];
	return rc;
}

void __attribute__((used))
bootlun_main(long argc, char **argv)
{
	const char *sg_path;
	const char *lun_arg;
	uint8_t lun, now = 0;
	long fd;
	long rc;

	if (argc == 2) {
		fd = sys_call4(56L, AT_FDCWD, (long)argv[1], O_RDWR, 0);
		if (fd < 0) {
			sys_exit(20);
		}
		rc = query(fd, UPIU_QUERY_OPCODE_READ_ATTR, &now);
		sys_exit(rc < 0 ? 30 : 10 + (now & 3));
	}
	if (argc != 3) {
		sys_exit(1);
	}
	sg_path = argv[1];
	lun_arg = argv[2];
	if (lun_arg[0] != '1' && lun_arg[0] != '2') {
		sys_exit(1);
	}
	if (lun_arg[1] != '\0') {
		sys_exit(1);
	}
	lun = (uint8_t)(lun_arg[0] - '0');

	fd = sys_call4(56L, AT_FDCWD, (long)sg_path, O_RDWR, 0);
	if (fd < 0) {
		sys_exit(2);
	}
	now = lun;
	rc = query(fd, UPIU_QUERY_OPCODE_WRITE_ATTR, &now);
	if (rc < 0) {
		sys_exit(3);
	}
	now = 0;
	rc = query(fd, UPIU_QUERY_OPCODE_READ_ATTR, &now);
	sys_call4(57L, fd, 0, 0, 0);
	sys_exit(rc < 0 ? 4 : now == lun ? 0 : 5);
}

__asm__(
    ".global _start\n"
    "_start:\n"
    "  ldr x0, [sp]\n"
    "  add x1, sp, #8\n"
    "  bl bootlun_main\n"
);
