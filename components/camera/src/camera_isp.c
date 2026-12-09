#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "camera_isp.h"

#define WHITE           959             /* 1023 less the black level of 64 */
#define LUT_WHITE       3836            /* WHITE in the gamma table's steps */
#define TONE_BLACK      0.003
#define TONE_CONTRAST   0.35

void
isp_init(struct isp *isp)
{
	memset(isp, 0, sizeof(*isp));
	isp->wb[0] = isp->wb[1] = isp->wb[2] = 1;
	isp->digital = 1;
	isp->zoom = 1;
	isp->saturation = 1.2f;
	for (int i = 0; i < 3; i++) {
		isp->ccm[i][i] = 1;
	}
	for (int i = 0; i < 4096; i++) {
		double v = i >= LUT_WHITE ? 1 : (double)i / LUT_WHITE;

		v = v <= TONE_BLACK ? 0 : (v - TONE_BLACK) / (1 - TONE_BLACK);
		v = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - 0.055;
		v += TONE_CONTRAST * (v * v * (3 - 2 * v) - v);
		isp->gamma[i] = (uint8_t)(v * 255 + 0.5);
	}
}

/* where red and blue are in a cell (0 top left, 1 top right, 2 bottom left, 3 bottom right) */
static void
cell_places(uint32_t bayer, int *r, int *b)
{
	static const int red[4] = { 0, 1, 2, 3 }, blue[4] = { 3, 2, 1, 0 };

	*r = red[bayer & 3];
	*b = blue[bayer & 3];
}

/* the four values of the cell at cx of the pair of lines from `top' (above black) */
static inline void
cell(const uint8_t *top, size_t stride, uint32_t cx, int black, int v[4])
{
	const uint8_t *g0 = top + (size_t)(cx >> 1) * 5, *g1 = g0 + stride;
	unsigned o = (cx & 1) * 2;

	v[0] = (g0[o] << 2 | (g0[4] >> (o * 2) & 3)) - black;
	v[1] = (g0[o + 1] << 2 | (g0[4] >> (o * 2 + 2) & 3)) - black;
	v[2] = (g1[o] << 2 | (g1[4] >> (o * 2) & 3)) - black;
	v[3] = (g1[o + 1] << 2 | (g1[4] >> (o * 2 + 2) & 3)) - black;
}

static double
fine_steps(const struct hakios_camera_frame *f, const uint8_t *raw, int r, int b, uint32_t cx0, uint32_t cx1, uint32_t cy0,
    uint32_t cy1)
{
	enum { MAX_CELLS = 2048, BINS = 1024 };
	static __thread float above[MAX_CELLS];
	static __thread uint32_t spread[BINS];
	double steps = 0;
	uint64_t count = 0, cells = 0;
	int ga = -1, gb = -1;

	for (int i = 0; i < 4; i++) {
		if (i != r && i != b) {
			if (ga < 0) {
				ga = i;
			} else {
				gb = i;
			}
		}
	}
	if (cx1 > cx0 + MAX_CELLS) {
		cx1 = cx0 + MAX_CELLS;
	}
	if (cx1 <= cx0 + 1 || cy1 <= cy0 + 1 || ga < 0 || gb < 0) {
		return 0;
	}
	memset(spread, 0, sizeof(spread));
	for (uint32_t cy = cy0; cy < cy1; cy++) {
		const uint8_t *top = raw + (size_t)cy * 2 * f->stride;
		float left = 0;

		for (uint32_t cx = cx0; cx < cx1; cx++) {
			int v[4];

			cell(top, f->stride, cx, (int)f->black, v);
			float g = (v[ga] + v[gb]) * 0.5f;
			int d = v[ga] - v[gb];

			d += BINS / 2;
			spread[d < 0 ? 0 : d < BINS ? d : BINS - 1]++;
			cells++;
			if (cx > cx0) {
				steps += (g - left) * (g - left);
				count++;
			}
			if (cy > cy0) {
				steps += (g - above[cx - cx0]) * (g - above[cx - cx0]);
				count++;
			}
			above[cx - cx0] = g;
			left = g;
		}
	}
	uint64_t half = cells / 2, seen = 0;
	unsigned median = 0, spread_at = 0;

	while (median < BINS - 1 && seen + spread[median] <= half) {
		seen += spread[median++];
	}
	for (seen = spread[median]; seen <= half && spread_at < BINS; ) {
		spread_at++;
		seen += (median >= spread_at ? spread[median - spread_at] : 0) + (median + spread_at < BINS ? spread[median + spread_at] : 0);
	}
	double sigma = 1.4826 * spread_at;
	double signal = count ? steps / count - sigma * sigma / 2 : 0;

	return signal > 0 ? signal : 0;
}

float
isp_sharpness(const struct hakios_camera_frame *f, const uint8_t *raw, float x0, float y0, float x1, float y1, float *level)
{
	enum { BLOCK = 4, MAX_BLOCKS = 512 };
	uint32_t cells_w = f->width / 2, cells_h = f->height / 2;
	uint32_t cx0 = (uint32_t)(x0 * cells_w), cx1 = (uint32_t)(x1 * cells_w), cy0 = (uint32_t)(y0 * cells_h),
	    cy1 = (uint32_t)(y1 * cells_h);
	float above[MAX_BLOCKS], here[MAX_BLOCKS];
	double steps = 0, sum = 0;
	uint32_t blocks_w, rows = 0, n = 0;
	int r, b;

	cell_places(f->bayer, &r, &b);
	cx1 = cx1 > cells_w ? cells_w : cx1;
	cy1 = cy1 > cells_h ? cells_h : cy1;
	blocks_w = cx1 > cx0 ? (cx1 - cx0) / BLOCK : 0;
	blocks_w = blocks_w > MAX_BLOCKS ? MAX_BLOCKS : blocks_w;
	/*
	 * Green's mean over blocks of 4x4 cells, and the squares of the steps between neighbouring
	 * blocks: a cell's own noise is a quarter of itself in a block's mean, and the picture's edges are
	 * not -- in the dark, at 32x and more, the steps from cell to cell were the noise's alone and the
	 * focus went wherever it liked.
	 */
	for (uint32_t by = cy0; by + BLOCK <= cy1; by += BLOCK, rows++) {
		for (uint32_t bx = 0; bx < blocks_w; bx++) {
			int32_t g = 0;

			for (uint32_t cy = by; cy < by + BLOCK; cy++) {
				const uint8_t *top = raw + (size_t)cy * 2 * f->stride;

				for (uint32_t cx = cx0 + bx * BLOCK; cx < cx0 + bx * BLOCK + BLOCK; cx++) {
					int v[4];

					cell(top, f->stride, cx, (int)f->black, v);
					for (int i = 0; i < 4; i++) {
						g += i != r && i != b ? v[i] : 0;
					}
				}
			}
			here[bx] = g / (2.0f * BLOCK * BLOCK);
			sum += here[bx];
			n++;
			if (bx > 0) {
				steps += (here[bx] - here[bx - 1]) * (here[bx] - here[bx - 1]);
			}
			if (rows > 0) {
				steps += (here[bx] - above[bx]) * (here[bx] - above[bx]);
			}
		}
		memcpy(above, here, sizeof(float) * blocks_w);
	}
	double mean = n ? sum / n : 0;

	if (level != NULL) {
		*level = (float)mean;
	}
	if (mean <= 0) {
		return 0;
	}
	return (float)((steps / n + fine_steps(f, raw, r, b, cx0, cx1, cy0, cy1)) / (mean * mean));
}

static inline void lsc_at(const struct isp *isp, float u, float v, float g[3]);

void
isp_measure(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, struct isp_stats *s)
{
	uint32_t cells_w = f->width / 2, cells_h = f->height / 2;
	double sum[3] = { 0, 0, 0 }, grey[2] = { 0, 0 }, neutral[2] = { 0, 0 };
	float gains[3] = { 1, 1, 1 };
	int r, b;

	memset(s, 0, sizeof(*s));
	cell_places(f->bayer, &r, &b);
	for (uint32_t cy = 0; cy < cells_h; cy += 4) {
		const uint8_t *top = raw + (size_t)cy * 2 * f->stride;
		float v_pos = cells_h > 1 ? (float)cy / (cells_h - 1) : 0;

		for (uint32_t cx = 0; cx < cells_w; cx += 4) {
			int v[4], g = 0, top_v = 0;

			cell(top, f->stride, cx, (int)f->black, v);
			for (int i = 0; i < 4; i++) {
				g += i != r && i != b ? v[i] : 0;
				top_v = v[i] > top_v ? v[i] : top_v;
			}
			g /= 2;
			sum[0] += v[r];
			sum[1] += g;
			sum[2] += v[b];
			/*
			 * The white balance leaves out a cell with a colour near white -- a lamp, a screen:
			 * green, the most sensitive, stops there first and the cell would count as magenta --
			 * and one near black, where noise cut off at the black level is all there is.
			 */
			const bool inner = cy >= cells_h / 8 && cy < cells_h - cells_h / 8 &&
			    cx >= cells_w / 8 && cx < cells_w - cells_w / 8;
			if (inner && top_v < WHITE * 9 / 10 && g >= 24) {
				float cr = (float)v[r], cg = (float)g, cb = (float)v[b];

				/*
				 * As the picture will have it: the lens shading raises the corners several times, and
				 * the light there counts for that much more than in the frame as it comes.
				 */
				if (isp != NULL && isp->lsc.on) {
					lsc_at(isp, cells_w > 1 ? (float)cx / (cells_w - 1) : 0, v_pos, gains);
					cr *= gains[0];
					cg *= gains[1];
					cb *= gains[2];
				}
				/*
				 * Each cell's colour, not its light: summed, a lamp or a screen in the picture -- tens of
				 * times brighter than the room it is in -- would have the white balance to itself, and
				 * the room would be left the colour of its light.
				 */
				grey[0] += cr / cg;
				grey[1] += cb / cg;
				s->grey_cells++;
				/*
				 * Grey, or within a third of it in red and blue, with the white balance as it is: what
				 * the white balance should make grey, without the coloured things around it (the
				 * colour matrix makes any mistake in it twice as plain).
				 */
				if (isp != NULL) {
					float wr = cr * isp->wb[0] / cg, wb = cb * isp->wb[2] / cg;

					if (wr > 0.75f && wr < 1.33f && wb > 0.75f && wb < 1.33f) {
						neutral[0] += cr / cg;
						neutral[1] += cb / cg;
						s->neutral_cells++;
					}
				}
			}
			s->hist[g < 0 ? 0 : g >> 4 > 63 ? 63 : g >> 4]++;
			s->cells++;
		}
	}
	for (int c = 0; c < 3; c++) {
		s->mean[c] = s->cells ? sum[c] / s->cells : 0;
	}
	for (int c = 0; c < 2; c++) {
		s->grey[c] = s->grey_cells ? grey[c] / s->grey_cells : 0;
		s->neutral[c] = s->neutral_cells ? neutral[c] / s->neutral_cells : 0;
	}
	for (int i = 63, above = 0; i >= 0; i--) {
		above += s->hist[i];
		if (above * 100 >= (int)s->cells) {
			s->bright = i * 16 + 8;
			break;
		}
	}
}

/*
 * Green's mean towards 17 % of white, unless that would put 1 % of the picture into white. The
 * exposure, longest first: the frame's lines at the shortest frame, then gain to 16x, then frames up
 * to max_frame_lines, then gain to the most; beyond that, digital gain (up to 4x).
 */
bool
isp_ae(struct isp *isp, const struct hakios_camera_frame *f, const struct isp_stats *s, struct hakios_camera_command *c)
{
	double now = (double)f->exposure_lines * f->gain / f->gain_unity * isp->digital, ratio, want;
	double target = 0.17 * WHITE, mean = s->mean[1] * isp->digital > 0.5 ? s->mean[1] * isp->digital : 0.5;
	double bright = s->bright * isp->digital;
	uint32_t fast = f->frame_lines_min - f->margin, longest = isp->max_frame_lines ? isp->max_frame_lines : 2 * f->frame_lines_min;
	uint32_t minimum = strcmp(f->chip, "OV8856") == 0 ? 6 : 4;
	uint32_t lines, gain, frame_lines = 0;

	if (f->frame_lines_max >= f->frame_lines_min && longest > f->frame_lines_max) {
		longest = f->frame_lines_max;
	}
	double digital = 1;

	if (isp->asked && (f->exposure_lines != isp->asked_lines || f->gain != isp->asked_gain)) {
		return false;                   /* (the last change not in the frames yet) */
	}
	/* (the measured levels are the sensor's: digital gain is applied to the picture only) */
	ratio = target / mean;
	if (bright * ratio > 0.9 * WHITE && bright > 0) {
		ratio = 0.9 * WHITE / bright > target / mean * 0.5 ? 0.9 * WHITE / bright : target / mean * 0.5;
	}
	if (isp->ae_fast) {
		ratio = ratio < 0.0625 ? 0.0625 : ratio > 16 ? 16 : ratio;
	} else {
		ratio = ratio < 0.25 ? 0.25 : ratio > 4 ? 4 : ratio;
	}
	if (ratio > 0.94 && ratio < 1.06) {
		return false;
	}
	want = now * pow(ratio, isp->ae_fast ? 0.9 : 0.7);
	if (want <= fast) {
		lines = want < minimum ? minimum : (uint32_t)want;
		gain = f->gain_unity;
	} else if (want <= (double)fast * 16) {
		lines = fast;
		gain = (uint32_t)(want / fast * f->gain_unity);
	} else {
		lines = (uint32_t)(want / 16);
		lines = lines > longest - f->margin ? longest - f->margin : lines < fast ? fast : lines;
		frame_lines = lines + f->margin;
		double g = want / lines;

		if (g > (double)f->gain_max / f->gain_unity) {
			digital = g / ((double)f->gain_max / f->gain_unity);
			digital = digital > 4 ? 4 : digital;
			g = (double)f->gain_max / f->gain_unity;
		}
		gain = (uint32_t)(g * f->gain_unity);
	}
	if (f->gain_max >= f->gain_unity && gain > f->gain_max) {
		digital *= (double)gain / f->gain_max;
		digital = digital > 4 ? 4 : digital;
		gain = f->gain_max;
	}
	isp->digital = (float)digital;
	isp->asked_lines = lines;
	isp->asked_gain = gain;
	isp->asked_frame_lines = frame_lines;
	isp->asked = true;
	memset(c, 0, sizeof(*c));
	c->command = HAKIOS_CAMERA_EXPOSURE;
	c->a = lines;
	c->b = gain;
	c->c = frame_lines;
	return true;
}

/*
 * The point of the reference lights' line nearest a light seen as red over green rg and blue over
 * green bg, on their logarithms: where along it (segment i and how far into it, 0 to 1).
 */
static void
on_reference_line(const struct isp_tuning *t, float rg, float bg, uint32_t *segment, float *along)
{
	float x = logf(rg), y = logf(bg), best = INFINITY;

	*segment = 0;
	*along = 0;
	for (uint32_t i = 0; i + 1 < t->refs; i++) {
		float x0 = logf(t->ref[i][0]), y0 = logf(t->ref[i][1]), dx = logf(t->ref[i + 1][0]) - x0,
		    dy = logf(t->ref[i + 1][1]) - y0, length = dx * dx + dy * dy;
		float u = length > 0 ? ((x - x0) * dx + (y - y0) * dy) / length : 0, d;

		u = u < 0 ? 0 : u > 1 ? 1 : u;
		d = (x0 + u * dx - x) * (x0 + u * dx - x) + (y0 + u * dy - y) * (y0 + u * dy - y);
		if (d < best) {
			best = d;
			*segment = i;
			*along = u;
		}
	}
}

float
isp_cct(const struct isp *isp)
{
	const struct isp_tuning *t = isp->tuning;
	uint32_t i;
	float u;

	if (t == NULL || t->refs < 2 || isp->wb[0] <= 0 || isp->wb[2] <= 0) {
		return 0;
	}
	on_reference_line(t, 1 / isp->wb[0], 1 / isp->wb[2], &i, &u);
	return t->ref[i][2] + u * (t->ref[i + 1][2] - t->ref[i][2]);
}

void
isp_awb(struct isp *isp, const struct isp_stats *s)
{
	/*
	 * The nearly grey cells, when there are enough of them (1 in 32); else every cell neither near
	 * white nor near black, when there are enough of those (1 in 16); else every cell's light.
	 */
	float r, b;

	if (s->neutral_cells * 32 >= s->cells && s->neutral[0] > 0.01 && s->neutral[1] > 0.01) {
		r = (float)(1 / s->neutral[0]);
		b = (float)(1 / s->neutral[1]);
	} else if (s->grey_cells * 16 >= s->cells && s->grey[0] > 0.01 && s->grey[1] > 0.01) {
		r = (float)(1 / s->grey[0]);
		b = (float)(1 / s->grey[1]);
	} else if (s->mean[0] >= 2 && s->mean[1] >= 2 && s->mean[2] >= 2) {
		r = (float)(s->mean[1] / s->mean[0]);
		b = (float)(s->mean[1] / s->mean[2]);
	} else {
		return;
	}

	/*
	 * Onto the line of the reference lights: a scene's own colours pull grey world off it -- a pink
	 * screen, a green wall -- and off it is what shows as green or magenta, while along it is a
	 * warmer or colder white. (The wide camera under a warm white LED: grey world of the room with a
	 * screen in it 15 % short in both red and blue, the light measured on a white sheet; kept to the
	 * line, 2 % off.)
	 */
	if (isp->tuning != NULL && isp->tuning->refs >= 2) {
		const struct isp_tuning *t = isp->tuning;
		uint32_t i;
		float u;

		on_reference_line(t, 1 / r, 1 / b, &i, &u);
		r = 1 / expf(logf(t->ref[i][0]) + u * (logf(t->ref[i + 1][0]) - logf(t->ref[i][0])));
		b = 1 / expf(logf(t->ref[i][1]) + u * (logf(t->ref[i + 1][1]) - logf(t->ref[i][1])));
	}
	r = r < 0.5f ? 0.5f : r > 4 ? 4 : r;
	b = b < 0.5f ? 0.5f : b > 4 ? 4 : b;
	if (isp->wb[0] == 1.0f && isp->wb[2] == 1.0f) {
		isp->wb[0] = r;
		isp->wb[2] = b;
	} else {
		isp->wb[0] = isp->wb[0] * 0.9f + r * 0.1f;
		isp->wb[2] = isp->wb[2] * 0.9f + b * 0.1f;
	}
}

/* the part of the sensor's cells the picture shows: its middle, in the picture's proportions, 1/zoom of it each way */
void
isp_crop(const struct isp *isp, const struct hakios_camera_frame *f, uint32_t width, uint32_t height, uint32_t *x0, uint32_t *y0,
    uint32_t *cw, uint32_t *ch)
{
	uint32_t w = f->width / 2, h = f->height / 2;
	float zoom = isp->zoom < 1 ? 1 : isp->zoom;

	if ((uint64_t)width * h > (uint64_t)height * w) {
		*cw = w;
		*ch = (uint32_t)((uint64_t)w * height / width);
	} else {
		*ch = h;
		*cw = (uint32_t)((uint64_t)h * width / height);
	}
	*cw = (uint32_t)(*cw / zoom) < 2 ? 2 : (uint32_t)(*cw / zoom);
	*ch = (uint32_t)(*ch / zoom) < 2 ? 2 : (uint32_t)(*ch / zoom);
	*x0 = (w - *cw) / 2;
	*y0 = (h - *ch) / 2;
}

void
isp_set_ccm(struct isp *isp, const float m[9])
{
	for (int i = 0; i < 9; i++) {
		isp->ccm[i / 3][i % 3] = m[i];
	}
}

/*
 * The colour matrix with the white balance's and AE's gains folded in, in the gamma table's steps
 * (per 10-bit step above black): out[c] = sum over j of m[c][j] * value[j] (each value lens-shaded).
 */
struct pipe {
	float           m[3][3];
	bool            identity;
};

static void
pipe_init(const struct isp *isp, struct pipe *p)
{
	static const float luma[3] = { 0.2126f, 0.7152f, 0.0722f };
	float s = isp->saturation > 0 ? isp->saturation : 1, m[3][3];

	for (int c = 0; c < 3; c++) {
		for (int j = 0; j < 3; j++) {
			m[c][j] = 0;
			for (int k = 0; k < 3; k++) {
				m[c][j] += ((1 - s) * luma[k] + (c == k ? s : 0)) * isp->ccm[k][j];
			}
		}
	}
	p->identity = true;
	for (int c = 0; c < 3; c++) {
		for (int j = 0; j < 3; j++) {
			p->m[c][j] = m[c][j] * isp->wb[j] * isp->digital * (LUT_WHITE / (float)WHITE);
			p->identity = p->identity && (c == j ? m[c][j] == 1 : m[c][j] == 0);
		}
	}
}

static inline uint8_t
curve(const struct isp *isp, float v)
{
	int i = (int)(v + 0.5f);

	return isp->gamma[i < 0 ? 0 : i > 4095 ? 4095 : i];
}

static inline void
pixel(const struct isp *isp, const struct pipe *p, float r, float g, float b, uint8_t *rgb)
{
	if (p->identity) {
		rgb[0] = curve(isp, r * p->m[0][0]);
		rgb[1] = curve(isp, g * p->m[1][1]);
		rgb[2] = curve(isp, b * p->m[2][2]);
		return;
	}
	rgb[0] = curve(isp, p->m[0][0] * r + p->m[0][1] * g + p->m[0][2] * b);
	rgb[1] = curve(isp, p->m[1][0] * r + p->m[1][1] * g + p->m[1][2] * b);
	rgb[2] = curve(isp, p->m[2][0] * r + p->m[2][1] * g + p->m[2][2] * b);
}

/* the lens shading's gains at (u, v), 0 to 1 across the sensor */
static inline void
lsc_at(const struct isp *isp, float u, float v, float g[3])
{
	float gx = u * (LSC_W - 1), gy = v * (LSC_H - 1);
	int x = (int)gx, y = (int)gy;

	x = x < 0 ? 0 : x > LSC_W - 2 ? LSC_W - 2 : x;
	y = y < 0 ? 0 : y > LSC_H - 2 ? LSC_H - 2 : y;
	float fx = gx - x, fy = gy - y;

	for (int c = 0; c < 3; c++) {
		const float (*t)[LSC_W] = isp->lsc.gain[c];

		g[c] = (t[y][x] * (1 - fx) + t[y][x + 1] * fx) * (1 - fy) + (t[y + 1][x] * (1 - fx) + t[y + 1][x + 1] * fx) * fy;
	}
}

/* one line of the picture as 8-bit R, G, B */
static void
render_line(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint32_t width, uint32_t height,
    uint32_t row, uint8_t *rgb, bool interpolate)
{
	uint32_t x0, y0, cw, ch, cells_w = f->width / 2, cells_h = f->height / 2;
	int r, b;
	struct pipe p;

	isp_crop(isp, f, width, height, &x0, &y0, &cw, &ch);
	cell_places(f->bayer, &r, &b);
	pipe_init(isp, &p);
	if (isp->turned) {
		row = height - 1 - row;         /* (and each line from its end, below) */
	}
	if (interpolate && cw < width && ch < height) {
		/*
		 * Magnified (the zoom): each pixel between the four cells around it. The nearest cell blown up
		 * to a square of pixels showed every cell's own colour, its noise and the colours a 2x2 cell
		 * gets wrong at an edge, as coloured dots.
		 */
		float fy = y0 + (row + 0.5f) * ch / height - 0.5f, ty, v_at;
		uint32_t cy0 = fy < 0 ? 0 : (uint32_t)fy, cy1;

		cy0 = cy0 > cells_h - 1 ? cells_h - 1 : cy0;
		cy1 = cy0 + 1 > cells_h - 1 ? cells_h - 1 : cy0 + 1;
		ty = fy < (float)cy0 ? 0 : fy - cy0;
		v_at = cells_h > 1 ? (float)cy0 / (cells_h - 1) : 0;
		const uint8_t *t0 = raw + (size_t)cy0 * 2 * f->stride, *t1 = raw + (size_t)cy1 * 2 * f->stride;
		float gains[3] = { 1, 1, 1 };

		for (uint32_t x = 0; x < width; x++) {
			float fx = x0 + (x + 0.5f) * cw / width - 0.5f, tx, c[3] = { 0, 0, 0 };
			uint32_t cx0 = fx < 0 ? 0 : (uint32_t)fx, cx1;

			cx0 = cx0 > cells_w - 1 ? cells_w - 1 : cx0;
			cx1 = cx0 + 1 > cells_w - 1 ? cells_w - 1 : cx0 + 1;
			tx = fx < (float)cx0 ? 0 : fx - cx0;
			for (int k = 0; k < 4; k++) {
				int v[4];
				float w = (k & 1 ? tx : 1 - tx) * (k & 2 ? ty : 1 - ty);

				cell(k & 2 ? t1 : t0, f->stride, k & 1 ? cx1 : cx0, (int)f->black, v);
				c[0] += w * v[r];
				c[2] += w * v[b];
				for (int j = 0; j < 4; j++) {
					c[1] += j != r && j != b ? w * v[j] * 0.5f : 0;
				}
			}
			if (isp->lsc.on) {
				lsc_at(isp, cells_w > 1 ? (float)cx0 / (cells_w - 1) : 0, v_at, gains);
			}
			pixel(isp, &p, c[0] * gains[0], c[1] * gains[1], c[2] * gains[2], rgb + 3 * (isp->turned ? width - 1 - x : x));
		}
		return;
	}
	uint32_t cy = y0 + (uint32_t)(((uint64_t)row * ch + (interpolate ? 0 : ch / 2)) / height);
	const uint8_t *top = raw + (size_t)cy * 2 * f->stride;
	uint64_t step = ((uint64_t)cw << 16) / width, at = (uint64_t)x0 << 16;
	at += interpolate ? 0 : step / 2;
	float v_pos = cells_h > 1 ? (float)cy / (cells_h - 1) : 0, gains[3] = { 1, 1, 1 };

	for (uint32_t x = 0; x < width; x++, at += step) {
		uint32_t cx = (uint32_t)(at >> 16);
		int v[4], g = 0;

		cell(top, f->stride, cx, (int)f->black, v);
		for (int j = 0; j < 4; j++) {
			g += j != r && j != b ? v[j] : 0;
		}
		if (isp->lsc.on) {
			lsc_at(isp, cells_w > 1 ? (float)cx / (cells_w - 1) : 0, v_pos, gains);
		}
		pixel(isp, &p, v[r] * gains[0], g * 0.5f * gains[1], v[b] * gains[2], rgb + 3 * (isp->turned ? width - 1 - x : x));
	}
}

/*
 * Two lines of 8-bit R, G, B as NV12 (BT.601's matrix, which CoreVideo's 420f and 420v and
 * components/camera/tools/camraw.py take): each pixel's Y (y1 NULL: the second line has none, the picture's last of an
 * odd height), each 2x2's Cb and Cr from the sum of its four. The coefficients in 1/65536ths, video
 * range's scaled to its 219 steps of luma (16 to 235) and 224 of chroma (16 to 240); every value
 * rounded to the nearest step, so that the primaries come back within one step of 0 and 255 (red's and
 * blue's cannot be exact: no 8-bit Y, Cb, Cr is both).
 */
static void
nv12_pair(const uint8_t *rgb0, const uint8_t *rgb1, uint32_t width, uint8_t *y0, uint8_t *y1, uint8_t *uv, bool video_range)
{
	static const int32_t full[9] = { 19595, 38470, 7471, -11058, -21710, 32768, 32768, -27439, -5329 };
	static const int32_t video[9] = { 16829, 33039, 6416, -9714, -19070, 28784, 28784, -24103, -4681 };
	const int32_t *k = video_range ? video : full;
	int32_t oy = (video_range ? 16 << 16 : 0) + (1 << 15);

	for (int l = 0; l < 2; l++) {
		const uint8_t *p = l ? rgb1 : rgb0;
		uint8_t *out = l ? y1 : y0;

		for (uint32_t x = 0; out != NULL && x < width; x++, p += 3) {
			out[x] = (uint8_t)((k[0] * p[0] + k[1] * p[1] + k[2] * p[2] + oy) >> 16);
		}
	}
	for (uint32_t x = 0; x < width; x += 2) {
		uint32_t x1 = x + 1 < width ? x + 1 : x;
		int32_t R = rgb0[3 * x] + rgb0[3 * x1] + rgb1[3 * x] + rgb1[3 * x1];
		int32_t G = rgb0[3 * x + 1] + rgb0[3 * x1 + 1] + rgb1[3 * x + 1] + rgb1[3 * x1 + 1];
		int32_t B = rgb0[3 * x + 2] + rgb0[3 * x1 + 2] + rgb1[3 * x + 2] + rgb1[3 * x1 + 2];
		/*
		 * (the sums are four pixels': 18 bits off, with 128 added and just under half a step to round;
		 * a tie goes down, so that chroma's -127.5, a full colour's, comes out 0 as its +127.5 does 255)
		 */
		int32_t cb = (k[3] * R + k[4] * G + k[5] * B + (128 << 18) + (1 << 17) - 1) >> 18;
		int32_t cr = (k[6] * R + k[7] * G + k[8] * B + (128 << 18) + (1 << 17) - 1) >> 18;

		uv[x] = (uint8_t)(cb < 0 ? 0 : cb > 255 ? 255 : cb);
		uv[x + 1] = (uint8_t)(cr < 0 ? 0 : cr > 255 ? 255 : cr);
	}
}

void
isp_render_nv12(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint8_t *y, size_t y_stride,
    uint8_t *uv, size_t uv_stride, uint32_t width, uint32_t height, uint32_t first_row, uint32_t end_row, bool video_range)
{
	uint8_t line[2][3 * 8192];

	if (width > 8192) {
		return;
	}
	for (uint32_t row = first_row & ~1u; row < end_row && row < height; row += 2) {
		bool second = row + 1 < height;

		render_line(isp, f, raw, width, height, row, line[0], true);
		render_line(isp, f, raw, width, height, second ? row + 1 : row, line[1], true);
		nv12_pair(line[0], line[1], width, y + (size_t)row * y_stride, second ? y + (size_t)(row + 1) * y_stride : NULL,
		    uv + (size_t)(row / 2) * uv_stride, video_range);
	}
}

#define PREVIEW_MAX_WIDTH 4096

struct preview_rows {
	uint8_t y[2][PREVIEW_MAX_WIDTH / 2], uv[PREVIEW_MAX_WIDTH / 2];
};

static void
preview_pair(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint32_t width, uint32_t height,
    uint32_t row, struct preview_rows *out, bool video_range)
{
	uint8_t rgb[2][3 * (PREVIEW_MAX_WIDTH / 2)];
	bool interpolate = isp->zoom > 1.25f;

	render_line(isp, f, raw, width, height, row, rgb[0], interpolate);
	render_line(isp, f, raw, width, height, row + 1, rgb[1], interpolate);
	nv12_pair(rgb[0], rgb[1], width, out->y[0], out->y[1], out->uv, video_range);
}

static void
preview_scale_row(const uint8_t *a, const uint8_t *b, uint8_t *out, uint32_t bytes, uint32_t channels)
{
	uint32_t previous[2];

	for (uint32_t c = 0; c < channels; c++) {
		previous[c] = 3u * a[c] + b[c];
		out[c] = (previous[c] + 2u) >> 2;
	}
	for (uint32_t x = channels; x < bytes; x += channels) {
		for (uint32_t c = 0; c < channels; c++) {
			uint32_t current = 3u * a[x + c] + b[x + c];

			out[2 * x - channels + c] = (3u * previous[c] + current + 8u) >> 4;
			out[2 * x + c] = (previous[c] + 3u * current + 8u) >> 4;
			previous[c] = current;
		}
	}
	for (uint32_t c = 0; c < channels; c++) {
		out[2 * bytes - channels + c] = (previous[c] + 2u) >> 2;
	}
}

bool
isp_preview_nv12_supported(uint32_t width, uint32_t height)
{
	return width >= 4 && width <= PREVIEW_MAX_WIDTH && height >= 4 && ((width | height) & 3) == 0;
}

void
isp_render_preview_nv12(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint8_t *y, size_t y_stride,
    uint8_t *uv, size_t uv_stride, uint32_t width, uint32_t height, uint32_t first_row, uint32_t end_row, bool video_range)
{
	struct preview_rows rows[3];
	struct preview_rows *current = &rows[0], *previous = current, *next = &rows[1];
	uint32_t half_width = width / 2, half_height = height / 2;

	if (first_row >= end_row) {
		return;
	}
	preview_pair(isp, f, raw, half_width, half_height, first_row / 2, current, video_range);
	if (first_row > 0) {
		previous = &rows[2];
		preview_pair(isp, f, raw, half_width, half_height, first_row / 2 - 2, previous, video_range);
	}
	for (uint32_t row = first_row; row < end_row; row += 4) {
		if (row + 4 < height) {
			preview_pair(isp, f, raw, half_width, half_height, row / 2 + 2, next, video_range);
		} else {
			next = current;
		}
		uint8_t *y_out = y + (size_t)row * y_stride;
		uint8_t *uv_out = uv + (size_t)(row / 2) * uv_stride;

		preview_scale_row(current->y[0], previous->y[row != 0], y_out, half_width, 1);
		preview_scale_row(current->y[0], current->y[1], y_out + y_stride, half_width, 1);
		preview_scale_row(current->y[1], current->y[0], y_out + 2 * y_stride, half_width, 1);
		preview_scale_row(current->y[1], next->y[row + 4 == height], y_out + 3 * y_stride, half_width, 1);
		preview_scale_row(current->uv, previous->uv, uv_out, half_width, 2);
		preview_scale_row(current->uv, next->uv, uv_out + uv_stride, half_width, 2);

		struct preview_rows *spare = previous == current ? &rows[2] : previous;

		previous = current;
		current = next;
		next = spare;
	}
}

void
isp_render_bgra(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint8_t *out, size_t stride,
    uint32_t width, uint32_t height, uint32_t first_row, uint32_t end_row)
{
	uint8_t line[3 * 8192];

	if (width > 8192) {
		return;
	}
	for (uint32_t row = first_row; row < end_row && row < height; row++) {
		uint8_t *o = out + (size_t)row * stride;

		render_line(isp, f, raw, width, height, row, line, true);
		for (uint32_t x = 0; x < width; x++) {
			o[4 * x] = line[3 * x + 2];
			o[4 * x + 1] = line[3 * x + 1];
			o[4 * x + 2] = line[3 * x];
			o[4 * x + 3] = 255;
		}
	}
}

/* ---- every pixel: bilinear demosaic -------------------------------------------------------------------- */

/* the colour of each site of a 2x2 cell (0 R, 1 G, 2 B), position y * 2 + x */
static void
cfa(uint32_t bayer, int colour[4])
{
	int r, b;

	cell_places(bayer, &r, &b);
	for (int i = 0; i < 4; i++) {
		colour[i] = i == r ? 0 : i == b ? 2 : 1;
	}
}

/* line y of the frame as values above black (y clamped into the frame) */
static void
unpack_line(const struct hakios_camera_frame *f, const uint8_t *raw, int y, int *out)
{
	y = y < 0 ? 0 : y >= (int)f->height ? (int)f->height - 1 : y;
	const uint8_t *line = raw + (size_t)y * f->stride;

	for (uint32_t x = 0; x + 3 < f->width + 3 && x < f->width; x += 4) {
		const uint8_t *g = line + (x >> 2) * 5;

		for (int i = 0; i < 4 && x + i < f->width; i++) {
			out[x + i] = (g[i] << 2 | (g[4] >> (i * 2) & 3)) - (int)f->black;
		}
	}
}

/* one line (y) at full size as 8-bit R, G, B, from the lines y - 2 to y + 2 (l[0..4]) */
static void
full_line(const struct isp *isp, const struct hakios_camera_frame *f, const int *const l[5], uint32_t y, const int colour[4],
    const struct pipe *p, uint8_t *rgb)
{
	int w = (int)f->width;
	float inv_wm1 = w > 1 ? 1.0f / (w - 1) : 0.0f;
	float lsc_row[3][LSC_W];
	bool lsc_on = isp->lsc.on;

	if (lsc_on) {
		float v_pos = f->height > 1 ? (float)y / (f->height - 1) : 0.0f;
		float gy = v_pos * (LSC_H - 1);
		int ly = (int)gy;

		ly = ly < 0 ? 0 : ly > LSC_H - 2 ? LSC_H - 2 : ly;
		float fy = gy - ly;
		for (int c = 0; c < 3; c++) {
			const float *r0 = isp->lsc.gain[c][ly];
			const float *r1 = isp->lsc.gain[c][ly + 1];

			for (int k = 0; k < LSC_W; k++) {
				lsc_row[c][k] = r0[k] + (r1[k] - r0[k]) * fy;
			}
		}
	}

	const float lsc_step = inv_wm1 * (LSC_W - 1);
	for (int x = 0; x < w; x++) {
		float g0 = 1.0f, g1 = 1.0f, g2 = 1.0f;

		if (lsc_on) {
			float gx = (float)x * lsc_step;
			int lx = (int)gx;

			lx = lx < 0 ? 0 : lx > LSC_W - 2 ? LSC_W - 2 : lx;
			float fx = gx - lx;
			g0 = lsc_row[0][lx] + (lsc_row[0][lx + 1] - lsc_row[0][lx]) * fx;
			g1 = lsc_row[1][lx] + (lsc_row[1][lx + 1] - lsc_row[1][lx]) * fx;
			g2 = lsc_row[2][lx] + (lsc_row[2][lx + 1] - lsc_row[2][lx]) * fx;
		}
		if (x > 1 && x + 2 < w && y > 1 && y + 2 < f->height) {
			const int *u2 = l[0], *u1 = l[1], *c0 = l[2], *d1 = l[3], *d2 = l[4];
			int site = ((y & 1) << 1) | (x & 1);
			int current = colour[site];
			int centre = c0[x];
			int axis2 = u2[x] + d2[x] + c0[x - 2] + c0[x + 2];
			float raw[3];

			raw[current] = (float)centre;
			if (current == 1) {
				int diagonal = u1[x - 1] + u1[x + 1] + d1[x - 1] + d1[x + 1];
				int across = 10 * centre - 2 * diagonal;

				raw[colour[site ^ 1]] = (across + 8 * (c0[x - 1] + c0[x + 1]) - 2 * (c0[x - 2] + c0[x + 2]) + u2[x] + d2[x]) *
				    (1.0f / 16);
				raw[colour[site ^ 2]] = (across + 8 * (u1[x] + d1[x]) - 2 * (u2[x] + d2[x]) + c0[x - 2] + c0[x + 2]) *
				    (1.0f / 16);
			} else {
				int diagonal = u1[x - 1] + u1[x + 1] + d1[x - 1] + d1[x + 1];

				raw[1] = (4 * centre + 2 * (u1[x] + d1[x] + c0[x - 1] + c0[x + 1]) - axis2) * (1.0f / 8);
				raw[2 - current] = (12 * centre + 4 * diagonal - 3 * axis2) * (1.0f / 16);
			}
			pixel(isp, p, raw[0] * g0, raw[1] * g1, raw[2] * g2, rgb + 3 * x);
			continue;
		}
		float sum[3] = { 0, 0, 0 };
		int n[3] = { 0, 0, 0 };

		/* each colour: its own value where the site has it, else the mean of its sites in the 3x3 around */
		for (int dy = -1; dy <= 1; dy++) {
			const int *line = l[dy + 2];
			int yy = (int)y + dy;

			yy = yy < 0 ? 0 : yy >= (int)f->height ? (int)f->height - 1 : yy;
			for (int dx = -1; dx <= 1; dx++) {
				int xx = x + dx < 0 ? 0 : x + dx >= w ? w - 1 : x + dx;
				int c = colour[(yy & 1) * 2 + (xx & 1)];

				if (dx == 0 && dy == 0) {
					sum[c] = (float)line[xx] * 64;          /* (its own value wins over the neighbours') */
					n[c] = 64;
				} else if (n[c] < 64) {
					sum[c] += (float)line[xx];
					n[c]++;
				}
			}
		}
		pixel(isp, p, sum[0] / (n[0] ? n[0] : 1) * g0, sum[1] / (n[1] ? n[1] : 1) * g1,
		    sum[2] / (n[2] ? n[2] : 1) * g2, rgb + 3 * x);
	}
}

void
isp_render_full_nv12(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint8_t *y, size_t y_stride,
    uint8_t *uv, size_t uv_stride, uint32_t first_row, uint32_t end_row, bool video_range)
{
	uint32_t width = f->width;
	int colour[4];
	struct pipe p;
	int *scratch = malloc((6 * sizeof(int) + 6) * (size_t)width);
	int *lines[6];
	uint8_t *rgb[2];

	if (scratch == NULL) {
		return;
	}
	for (int i = 0; i < 6; i++) {
		lines[i] = scratch + (size_t)i * width;
	}
	rgb[0] = (uint8_t *)(scratch + 6 * (size_t)width);
	rgb[1] = rgb[0] + 3 * (size_t)width;
	cfa(f->bayer, colour);
	pipe_init(isp, &p);
	for (uint32_t row = first_row & ~1u; row < end_row && row < f->height; row += 2) {
		for (int i = 0; i < 6; i++) {
			unpack_line(f, raw, (int)row - 2 + i, lines[i]);
		}
		const int *const above[5] = { lines[0], lines[1], lines[2], lines[3], lines[4] };
		const int *const below[5] = { lines[1], lines[2], lines[3], lines[4], lines[5] };

		bool second = row + 1 < f->height;

		full_line(isp, f, above, row, colour, &p, rgb[0]);
		full_line(isp, f, below, second ? row + 1 : row, colour, &p, rgb[1]);
		nv12_pair(rgb[0], rgb[1], width, y + (size_t)row * y_stride, second ? y + (size_t)(row + 1) * y_stride : NULL,
		    uv + (size_t)(row / 2) * uv_stride, video_range);
	}
	free(scratch);
}

static void
demosaic_row_cached(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint32_t row,
    const int colour[4], const struct pipe *p, int *lines[5], int32_t line_y[5], uint8_t *rgb)
{
	const int *ptrs[5];
	int want[5];

	for (int i = 0; i < 5; i++) {
		int yy = (int)row - 2 + i;

		want[i] = yy < 0 ? 0 : yy >= (int)f->height ? (int)f->height - 1 : yy;
	}
	for (int i = 0; i < 5; i++) {
		int hit = -1;

		for (int j = 0; j < 5; j++) {
			if (line_y[j] == want[i]) {
				hit = j;
				break;
			}
		}
		if (hit < 0) {
			for (int j = 0; j < 5 && hit < 0; j++) {
				bool wanted = false;

				for (int k = 0; k < 5; k++) {
					wanted = wanted || line_y[j] == want[k];
				}
				hit = wanted ? -1 : j;
			}
			if (hit < 0) {
				hit = i;
			}
			unpack_line(f, raw, want[i], lines[hit]);
			line_y[hit] = want[i];
		}
		ptrs[i] = lines[hit];
	}
	full_line(isp, f, ptrs, row, colour, p, rgb);
}

void
isp_render_still_nv12(const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, uint8_t *y, size_t y_stride,
    uint8_t *uv, size_t uv_stride, uint32_t width, uint32_t height, uint32_t first_row, uint32_t end_row, bool video_range)
{
	uint32_t x0, y0, cw, ch, fw = f->width;
	int colour[4];
	struct pipe p;
	size_t raw_words = 5 * (size_t)fw, scale_words = 2 * (size_t)width;
	size_t words = raw_words + scale_words;
	int *scratch = malloc(words * sizeof(int) + sizeof(uint16_t) * width + 6 * ((size_t)fw + width));
	int *lines[5];
	int32_t cached[2] = { -1, -1 };
	int32_t line_y[5] = { -3, -3, -3, -3, -3 };

	if (scratch == NULL) {
		return;
	}
	for (int i = 0; i < 5; i++) {
		lines[i] = scratch + (size_t)i * fw;
	}
	uint32_t *sx0_tab = (uint32_t *)(scratch + raw_words);
	uint32_t *sx1_tab = sx0_tab + width;
	uint16_t *tx_tab = (uint16_t *)(scratch + words);
	uint8_t *rows[2], *out[2];

	rows[0] = (uint8_t *)(tx_tab + width);
	rows[1] = rows[0] + 3 * (size_t)fw;
	out[0] = rows[1] + 3 * (size_t)fw;
	out[1] = out[0] + 3 * (size_t)width;
	isp_crop(isp, f, width, height, &x0, &y0, &cw, &ch);
	cfa(f->bayer, colour);
	pipe_init(isp, &p);
	float sx_step = 2.0f * cw / width, sy_step = 2.0f * ch / height;
	for (uint32_t x = 0; x < width; x++) {
		float sx = 2.0f * x0 + (x + 0.5f) * sx_step - 0.5f;
		uint32_t sx0 = sx < 0 ? 0 : (uint32_t)sx;

		sx0 = sx0 > fw - 1 ? fw - 1 : sx0;
		uint32_t sx1 = sx0 + 1 > fw - 1 ? fw - 1 : sx0 + 1;
		float tx = sx < (float)sx0 ? 0.0f : sx - (float)sx0;

		sx0_tab[x] = 3u * sx0;
		sx1_tab[x] = 3u * sx1;
		tx_tab[x] = (uint16_t)(tx * 256.0f + 0.5f);
	}

	for (uint32_t row = first_row & ~1u; row < end_row && row < height; row += 2) {
		for (int k = 0; k < 2; k++) {
			uint32_t r = row + k < height ? row + k : row, at = isp->turned ? height - 1 - r : r;
			float sy = 2.0f * y0 + (at + 0.5f) * sy_step - 0.5f, ty;
			uint32_t sy0 = sy < 0 ? 0 : (uint32_t)sy, sy1, slot[2];

			sy0 = sy0 > f->height - 1 ? f->height - 1 : sy0;
			sy1 = sy0 + 1 > f->height - 1 ? f->height - 1 : sy0 + 1;
			ty = sy < (float)sy0 ? 0 : sy - sy0;
			int32_t ty_q8 = (int32_t)(ty * 256.0f + 0.5f);
			/* the two lines of the sensor it is between, demosaiced (kept from the line before where they are the same) */
			for (int n = 0; n < 2; n++) {
				uint32_t want = n ? sy1 : sy0;

				if (cached[0] == (int32_t)want || cached[1] == (int32_t)want) {
					slot[n] = cached[0] == (int32_t)want ? 0 : 1;
					continue;
				}
				/* (into the slot the other line does not need: sy0's for sy1, and sy1's kept for sy0) */
				slot[n] = n == 1 ? slot[0] ^ 1 : cached[0] == (int32_t)sy1 ? 1 : 0;
				demosaic_row_cached(isp, f, raw, want, colour, &p, lines, line_y, rows[slot[n]]);
				cached[slot[n]] = (int32_t)want;
			}
			const uint8_t *a = rows[slot[0]], *b = rows[slot[1]];
			uint8_t *o = out[k];

			for (uint32_t x = 0; x < width; x++) {
				uint32_t o0 = sx0_tab[x], o1 = sx1_tab[x];
				int32_t tx = tx_tab[x];
				uint8_t *px = o + 3 * (isp->turned ? width - 1 - x : x);

				for (int c = 0; c < 3; c++) {
					int32_t a0 = a[o0 + c], a1 = a[o1 + c];
					int32_t b0 = b[o0 + c], b1 = b[o1 + c];
					int32_t top = (a0 << 8) + tx * (a1 - a0);
					int32_t bottom = (b0 << 8) + tx * (b1 - b0);

					px[c] = (uint8_t)(((top << 8) + ty_q8 * (bottom - top) + (1 << 15)) >> 16);
				}
			}
		}
		bool second = row + 1 < height;

		nv12_pair(out[0], out[1], width, y + (size_t)row * y_stride, second ? y + (size_t)(row + 1) * y_stride : NULL,
		    uv + (size_t)(row / 2) * uv_stride, video_range);
	}
	free(scratch);
}

void
isp_finish_nv12(const struct isp *isp, uint8_t *y, size_t y_stride, uint8_t *uv, size_t uv_stride, uint32_t width,
    uint32_t height, uint32_t first, uint32_t end, uint8_t *scratch, bool video_range)
{
	int amount = (int)(isp->sharpen * 256 + 0.5f), coring = (int)(isp->coring * 16 + 0.5f), quiet = (int)(isp->denoise * 256 + 0.5f);
	int smooth = (int)(isp->chroma_smooth * 256 + 0.5f), low = video_range ? 16 : 0, high = video_range ? 235 : 255;
	uint32_t cw = (width + 1) / 2, ch = (height + 1) / 2;

	if (width < 3 || height < 3) {
		return;
	}
	size_t row_bytes = 2 * (size_t)cw;
	uint8_t *previous = scratch + 4 * row_bytes, *current = previous + row_bytes;
	const uint8_t *above = first > 0 ? scratch : current;

	for (uint32_t row = first; (amount > 0 || quiet > 0) && row < end; row++) {
		uint8_t *o = y + (size_t)row * y_stride;
		const uint8_t *a = row > first ? previous : above;
		const uint8_t *m = current;
		const uint8_t *b = row + 1 < end ? o + y_stride : end < height ? scratch + row_bytes : current;

		memcpy(current, o, width);

		for (uint32_t x = 0; x < width; x++) {
			uint32_t l = x > 0 ? x - 1 : x, r = x + 1 < width ? x + 1 : x;
			int blur = a[l] + 2 * a[x] + a[r] + 2 * (m[l] + m[r]) + 4 * m[x] + b[l] + 2 * b[x] + b[r];
			int d = 16 * m[x] - blur, v;

			if (d <= coring && d >= -coring) {
				v = m[x] - ((d * quiet + (1 << 11)) >> 12);
			} else {
				d = d > 0 ? d - coring : d + coring;
				d = d > 256 ? 256 : d < -256 ? -256 : d;
				v = m[x] + ((d * amount + (1 << 11)) >> 12);
			}
			o[x] = (uint8_t)(v < low ? low : v > high ? high : v);
		}
		uint8_t *next = previous;
		previous = current;
		current = next;
	}
	first /= 2;
	end = (end + 1) / 2;
	above = first > 0 ? scratch + 2 * row_bytes : current;
	for (uint32_t row = first; smooth > 0 && row < end; row++) {
		uint8_t *o = uv + (size_t)row * uv_stride;
		const uint8_t *a = row > first ? previous : above;
		const uint8_t *m = current;
		const uint8_t *b = row + 1 < end ? o + uv_stride : end < ch ? scratch + 3 * row_bytes : current;

		memcpy(current, o, row_bytes);

		for (uint32_t x = 0; x < cw; x++) {
			uint32_t l = 2 * (x > 0 ? x - 1 : x), c = 2 * x, r = 2 * (x + 1 < cw ? x + 1 : x);

			for (int k = 0; k < 2; k++) {
				int box = a[l + k] + 2 * a[c + k] + a[r + k] + 2 * (m[l + k] + m[r + k]) + 4 * m[c + k] + b[l + k] + 2 * b[c + k] +
				    b[r + k];
				int v = m[c + k] + (((box - 16 * m[c + k]) * smooth + (1 << 11)) >> 12);

				o[c + k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
			}
		}
		uint8_t *next = previous;
		previous = current;
		current = next;
	}
}

/* ---- lens shading from a flat field --------------------------------------------------------------------- */

bool
isp_lsc_from_flat(struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw, float *min_ratio)
{
	uint32_t cells_w = f->width / 2, cells_h = f->height / 2, half_w = cells_w / (LSC_W - 1) / 2, half_h = cells_h / (LSC_H - 1) / 2;
	float level[3][LSC_H][LSC_W], top[3] = { 0, 0, 0 };
	uint32_t clipped = 0, seen = 0;
	int r, b;

	cell_places(f->bayer, &r, &b);
	for (int gy = 0; gy < LSC_H; gy++) {
		for (int gx = 0; gx < LSC_W; gx++) {
			int cx0 = (int)((uint64_t)gx * (cells_w - 1) / (LSC_W - 1)) - (int)half_w;
			int cy0 = (int)((uint64_t)gy * (cells_h - 1) / (LSC_H - 1)) - (int)half_h;
			double sum[3] = { 0, 0, 0 };
			uint32_t n = 0;

			for (int cy = cy0; cy <= cy0 + 2 * (int)half_h; cy += 2) {
				for (int cx = cx0; cx <= cx0 + 2 * (int)half_w; cx += 2) {
					int v[4];

					if (cx < 0 || cy < 0 || cx >= (int)cells_w || cy >= (int)cells_h) {
						continue;
					}
					cell(raw + (size_t)cy * 2 * f->stride, f->stride, (uint32_t)cx, (int)f->black, v);
					sum[0] += v[r];
					sum[2] += v[b];
					for (int j = 0; j < 4; j++) {
						sum[1] += j != r && j != b ? v[j] / 2.0 : 0;
						clipped += v[j] > WHITE - 30;
					}
					seen += 4;
					n++;
				}
			}
			for (int c = 0; c < 3; c++) {
				level[c][gy][gx] = n ? (float)(sum[c] / n) : 0;
				top[c] = level[c][gy][gx] > top[c] ? level[c][gy][gx] : top[c];
			}
		}
	}
	/* bright enough to tell shading from noise, and not clipped anywhere that counts */
	if (top[1] < 100 || clipped * 1000 > seen) {
		return false;
	}
	float darkest = 1;

	for (int c = 0; c < 3; c++) {
		for (int gy = 0; gy < LSC_H; gy++) {
			for (int gx = 0; gx < LSC_W; gx++) {
				float l = level[c][gy][gx] > 1 ? level[c][gy][gx] : 1;

				isp->lsc.gain[c][gy][gx] = top[c] / l;
				if (c == 1 && l / top[c] < darkest) {
					darkest = l / top[c];
				}
			}
		}
	}
	isp->lsc.on = true;
	if (min_ratio != NULL) {
		*min_ratio = darkest;
	}
	return true;
}

/* one module's part of a tuning file (components/camera/tools/camtuning.py): its ranges, and where each range's values are */
static bool
tune_set(const uint8_t **p, const uint8_t *end, struct isp_tune_set *set, size_t floats)
{
	uint32_t n;

	if (end - *p < 4) {
		return false;
	}
	memcpy(&n, *p, 4);
	*p += 4;
	if (n == 0 || n > TUNE_LIGHTS) {
		return false;
	}
	set->lights = n;
	for (uint32_t i = 0; i < n; i++) {
		if (end - *p < 12) {
			return false;
		}
		memcpy(&set->light[i].lux_from, *p, 4);
		memcpy(&set->light[i].lux_to, *p + 4, 4);
		memcpy(&set->light[i].ccts, *p + 8, 4);
		*p += 12;
		if (set->light[i].ccts == 0 || set->light[i].ccts > TUNE_CCTS) {
			return false;
		}
		for (uint32_t j = 0; j < set->light[i].ccts; j++) {
			if ((size_t)(end - *p) < (2 + floats) * 4) {
				return false;
			}
			memcpy(&set->light[i].cct_from[j], *p, 4);
			memcpy(&set->light[i].cct_to[j], *p + 4, 4);
			set->light[i].v[j] = (const float *)(const void *)(*p + 8);     /* (every field is 4 bytes) */
			*p += (2 + floats) * 4;
		}
	}
	return true;
}

void
isp_release_tuning(struct isp *isp)
{
	if (isp->tuning != NULL) {
		free(isp->tuning->file);
		free(isp->tuning);
		isp->tuning = NULL;
	}
}

bool
isp_load_tuning(struct isp *isp, const char *path)
{
	struct isp_tuning *t = calloc(1, sizeof(*t));
	int fd = open(path, O_RDONLY);
	struct stat st;
	const uint8_t *p, *end;
	bool good = false;

	isp_release_tuning(isp);
	if (t != NULL && fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 8 && st.st_size < (16 << 20) &&
	    (t->file = malloc((size_t)st.st_size)) != NULL && read(fd, t->file, (size_t)st.st_size) == st.st_size) {
		p = t->file;
		end = p + st.st_size;
		good = memcmp(p, "RWCISP02", 8) == 0;
		p += 8;
		good = good && tune_set(&p, end, &t->ccm, 9) && tune_set(&p, end, &t->lsc, 4 * LSC_W * LSC_H) && end - p >= 4;
		if (good) {
			memcpy(&t->refs, p, 4);
			p += 4;
			good = t->refs <= 16 && (size_t)(end - p) >= t->refs * 12;
		}
		if (good) {
			memcpy(t->ref, p, t->refs * 12);
		}
	}
	if (fd >= 0) {
		close(fd);
	}
	if (!good) {
		if (t != NULL) {
			free(t->file);
		}
		free(t);
		return false;
	}
	isp->tuning = t;
	/* CamX starts both Nabu sensors' AWB around D50. Seed it from this sensor's own reference. */
	for (uint32_t i = 0; i < t->refs; i++) {
		float rg = t->ref[i][0], bg = t->ref[i][1];

		if (t->ref[i][2] == 5000 && rg >= 0.25f && rg <= 2.0f && bg >= 0.25f && bg <= 2.0f) {
			isp->wb[0] = 1 / rg;
			isp->wb[2] = 1 / bg;
			break;
		}
	}
	return true;
}

/*
 * Where x falls among ascending ranges [from[i], to[i]]: in one (a = b), or between two (a, b and how
 * far from a's end to b's start, 0 to 1); before the first, the first; after the last, the last.
 */
static void
pick(const float *from, const float *to, uint32_t n, float x, uint32_t *a, uint32_t *b, float *t)
{
	*a = *b = n - 1;
	*t = 0;
	for (uint32_t i = 0; i < n; i++) {
		if (x <= to[i]) {
			*a = *b = i;
			if (i > 0 && x < from[i]) {
				*a = i - 1;
				*t = (x - to[i - 1]) / (from[i] - to[i - 1]);
			}
			return;
		}
	}
}

/* a module's values for this light and temperature: those of the ranges they fall in, or between */
static void
tune_blend(const struct isp_tune_set *set, float lux_index, float cct, size_t floats, float *out)
{
	float from[TUNE_LIGHTS], to[TUNE_LIGHTS], tl;
	uint32_t la, lb;

	for (uint32_t i = 0; i < set->lights; i++) {
		from[i] = set->light[i].lux_from;
		to[i] = set->light[i].lux_to;
	}
	pick(from, to, set->lights, lux_index, &la, &lb, &tl);
	memset(out, 0, floats * sizeof(float));
	for (int k = 0; k < 2; k++) {
		uint32_t l = k ? lb : la, ca, cb;
		float w = k ? tl : 1 - tl, tc;

		if (w == 0) {
			continue;
		}
		pick(set->light[l].cct_from, set->light[l].cct_to, set->light[l].ccts, cct, &ca, &cb, &tc);
		for (size_t i = 0; i < floats; i++) {
			out[i] += w * ((1 - tc) * set->light[l].v[ca][i] + tc * set->light[l].v[cb][i]);
		}
	}
}

void
isp_tune(struct isp *isp, float lux_index, float cct)
{
	const struct isp_tuning *t = isp->tuning;
	float m[9], g[4 * LSC_H * LSC_W];
	const int grid = LSC_H * LSC_W;
	float dark = (lux_index - 250) / 170;

	dark = dark < 0 ? 0 : dark > 1 ? 1 : dark;
	isp->saturation = t != NULL ? 1.0f : (1.2f - 0.15f * dark);
	isp->sharpen = 1.2f - 0.6f * dark;
	isp->coring = 2 + 6 * dark;
	isp->denoise = 0.3f + 0.6f * dark;
	isp->chroma_smooth = 0.3f + 0.7f * dark;
	if (t == NULL) {
		return;
	}
	tune_blend(&t->ccm, lux_index, cct, 9, m);
	isp_set_ccm(isp, m);
	float lsc_lux = lux_index;

	for (uint32_t i = 1; i < t->lsc.lights; i++) {
		const float *v = t->lsc.light[i].v[0];
		float most = 0;

		for (int k = 0; k < 4 * grid; k++) {
			most = v[k] > most ? v[k] : most;
		}
		if (most < 1.05f) {
			lsc_lux = lsc_lux > t->lsc.light[i - 1].lux_to ? t->lsc.light[i - 1].lux_to : lsc_lux;
			break;
		}
	}
	tune_blend(&t->lsc, lsc_lux, cct, 4 * (size_t)grid, g);
	for (int gy = 0; gy < LSC_H; gy++) {
		for (int gx = 0; gx < LSC_W; gx++) {
			int at = gy * LSC_W + gx;

			isp->lsc.gain[0][gy][gx] = g[at];
			isp->lsc.gain[1][gy][gx] = (g[grid + at] + g[2 * grid + at]) / 2;
			isp->lsc.gain[2][gy][gx] = g[3 * grid + at];
		}
	}
	isp->lsc.on = true;
}
