/* Shared integer geometry for the CPU presenter and panel-normalized touch input. */
#ifndef HAKIOS_DISPLAY_FIT_H
#define HAKIOS_DISPLAY_FIT_H
#include <stdint.h>

struct hakios_display_fit {
	uint32_t width, height, panel_width, panel_height;
	uint32_t numerator, denominator, x, y, right, bottom;
};

static inline struct hakios_display_fit
hakios_display_fit_make(uint32_t w, uint32_t h, uint32_t pw, uint32_t ph)
{
	struct hakios_display_fit t = { w, h, pw, ph, 0, 1, 0, 0, pw, ph };
	uint64_t a = (uint64_t) pw * h, b = (uint64_t) ph * w;
	uint64_t difference = a > b ? a - b : b - a;

	/* Within 1% of the panel aspect: preserve the original independent ratios exactly. */
	if (!w || !h || !pw || !ph || difference <= b / 100) {
		return t;
	}
	t.numerator = a < b ? pw : ph;
	t.denominator = a < b ? w : h;
	t.right = (uint32_t) ((uint64_t) w * t.numerator / t.denominator);
	t.bottom = (uint32_t) ((uint64_t) h * t.numerator / t.denominator);
	t.x = (pw - t.right) / 2;
	t.y = (ph - t.bottom) / 2;
	t.right += t.x;
	t.bottom += t.y;
	return t;
}

static inline int32_t
hakios_display_fit_axis(const struct hakios_display_fit *t, int64_t position, int vertical)
{
	if (!t->numerator) {
		return (int32_t) (position * (vertical ? t->panel_height : t->panel_width) /
		       (vertical ? t->height : t->width));
	}
	return (int32_t) (position * t->numerator / t->denominator) + (int32_t) (vertical ? t->y : t->x);
}

/* Inverse of the same rational scale. Bars clamp: crossing a bar never loses a finger's UP. */
static inline uint32_t
hakios_display_fit_touch(const struct hakios_display_fit *t, uint32_t value, int vertical)
{
	int64_t at;
	uint64_t span;

	value = value > 65535 ? 65535 : value;
	if (!t->numerator) {
		return value;
	}
	at = (int64_t) value * (vertical ? t->panel_height : t->panel_width) -
	    (int64_t) (vertical ? t->y : t->x) * 65535;
	if (at <= 0) {
		return 0;
	}
	span = (uint64_t) t->numerator * (vertical ? t->height : t->width);
	at = at * t->denominator / span;
	return at > 65535 ? 65535 : (uint32_t) at;
}
#endif
