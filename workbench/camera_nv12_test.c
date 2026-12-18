#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../components/camera/src/camera_isp.h"

enum { WIDTH = 1920, HEIGHT = 1080, Y_STRIDE = 1984, UV_STRIDE = 2048, SCANLINES = 1088, PIECES = 8, GUARD = 0xcd };

static void
check_plane(const uint8_t *plane, const uint8_t *reference, size_t stride, size_t height, size_t scanlines)
{
	for (size_t y = 0; y < scanlines; y++) {
		size_t active = y < height ? WIDTH : 0;

		if (active != 0) {
			assert(memcmp(plane, reference, active) == 0);
			reference += WIDTH;
		}
		for (size_t x = active; x < stride; x++) {
			assert(plane[x] == GUARD);
		}
		plane += stride;
	}
}

int
main(void)
{
	const struct hakios_camera_frame frame = { .width = 2104, .height = 1560, .stride = 2640, .black = 64 };
	uint8_t *raw = malloc((size_t)frame.stride * frame.height);
	uint8_t *reference_y = calloc(WIDTH, HEIGHT), *reference_uv = calloc(WIDTH, HEIGHT / 2);
	uint8_t *y = malloc(Y_STRIDE * SCANLINES), *uv = malloc(UV_STRIDE * (SCANLINES / 2));
	struct isp isp;

	assert(raw && reference_y && reference_uv && y && uv);
	for (size_t row = 0; row < frame.height; row++) {
		for (size_t x = 0; x < frame.stride; x++) {
			raw[row * frame.stride + x] = 32 + (x * 3 + row * 7) % 140;
		}
	}
	isp_init(&isp);
	memset(y, GUARD, Y_STRIDE * SCANLINES);
	memset(uv, GUARD, UV_STRIDE * (SCANLINES / 2));
	assert(isp_preview_nv12_supported(WIDTH, HEIGHT));
	isp_render_preview_nv12(&isp, &frame, raw, reference_y, WIDTH, reference_uv, WIDTH, WIDTH, HEIGHT, 0, HEIGHT, true);
	assert(memcmp(reference_y, reference_y + WIDTH, WIDTH) != 0);
	for (size_t piece = 0; piece < PIECES; piece++) {
		uint32_t start = isp_render_boundary(HEIGHT, 4, piece, PIECES);
		uint32_t end = isp_render_boundary(HEIGHT, 4, piece + 1, PIECES);

		assert(start < end && start % 4 == 0 && end % 4 == 0);
		isp_render_preview_nv12(&isp, &frame, raw, y, Y_STRIDE, uv, UV_STRIDE, WIDTH, HEIGHT, start, end, true);
	}
	check_plane(y, reference_y, Y_STRIDE, HEIGHT, SCANLINES);
	check_plane(uv, reference_uv, UV_STRIDE, HEIGHT / 2, SCANLINES / 2);
	free(uv);
	free(y);
	free(reference_uv);
	free(reference_y);
	free(raw);
	puts("camera_nv12_test: ok");
	return 0;
}
