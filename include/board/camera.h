#ifndef _SYS_HAKIOS_CAMERA_H_
#define _SYS_HAKIOS_CAMERA_H_

#include <stdint.h>
#include <sys/ioctl.h>

#define HAKIOS_CAMERA_DEVICE           "/dev/hakios-camera"
#define HAKIOS_CAMERA_MAGIC            "RWFRAME1"

struct hakios_camera_frame {
	char            magic[8];
	uint32_t        header_bytes;
	uint32_t        width, height;
	uint32_t        stride;
	uint32_t        format;
	uint32_t        bayer;
	uint32_t        black;
	uint64_t        sequence;
	uint64_t        time;
	uint32_t        exposure_lines;
	uint32_t        line_ns;
	uint32_t        gain;
	uint32_t        gain_unity;
	uint32_t        gain_max;
	uint32_t        frame_lines;
	uint32_t        frame_lines_min;
	uint32_t        frame_lines_max;
	uint32_t        margin;
	uint32_t        sensor;
	uint32_t        focus;

	char            chip[12];
	uint8_t         upside_down;
	uint8_t         darwin_back;
	uint8_t         darwin_front;
	uint8_t         unused;
	uint32_t        reserved;
};

#define HAKIOS_CAMERA_NO_FOCUS 0xffffffffu
#define HAKIOS_CAMERA_NONE     0xff
#define HAKIOS_CAMERA_PORT_BACK        (1u << 0)
#define HAKIOS_CAMERA_PORT_FRONT       (1u << 1)
#define HAKIOS_CAMERA_GET_PORTS        _IOR('C', 1, uint32_t)

enum {
	HAKIOS_CAMERA_EXPOSURE = 1,
	HAKIOS_CAMERA_KEEP = 2,

	HAKIOS_CAMERA_SENSOR = 3,

	HAKIOS_CAMERA_FOCUS = 4,
};

struct hakios_camera_command {
	uint32_t        command;
	uint32_t        bytes;
	uint32_t        a, b, c, d;
};

/* (the kernel and the Darwin side are built apart: what they exchange keeps its size, or both change together) */
_Static_assert(sizeof(struct hakios_camera_frame) == 120, "a frame's header is 120 bytes");
_Static_assert(sizeof(struct hakios_camera_command) == 24, "a command is 24 bytes");

#endif
