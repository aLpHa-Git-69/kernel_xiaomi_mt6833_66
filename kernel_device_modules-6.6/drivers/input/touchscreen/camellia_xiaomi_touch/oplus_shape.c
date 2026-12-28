// SPDX-License-Identifier: GPL-2.0
/*
 * Drawn screen-off gesture recognizer (V ^ < > O M W and straight swipes).
 * Adapted from onyx_vendor_dlkm_modules/xiaomi/xiaomi_touch/xt_shape.c.
 */
#include <linux/kernel.h>
#include <linux/math.h>
#include <linux/minmax.h>

#include "xiaomi_touch.h"

#define OPLUS_SHAPE_MIN	220	/* px: smaller strokes are taps/noise, not letters */

static int pt_dist(struct oplus_tp_point a, struct oplus_tp_point b)
{
	int dx = a.x - b.x;
	int dy = a.y - b.y;

	return int_sqrt(dx * dx + dy * dy);
}

static int pt_axis(const struct oplus_tp_point *p, bool y)
{
	return y ? p->y : p->x;
}

/* How often the stroke turns back by at least @t on one axis; *first = sign of first leg. */
static int pt_turns(const struct oplus_tp_point *p, int n, bool y, int t, int *first)
{
	int lo = pt_axis(p, y), hi = lo, dir = 0, count = 0, i;

	*first = 0;
	for (i = 1; i < n; i++) {
		int v = pt_axis(p + i, y);

		lo = min(lo, v);
		hi = max(hi, v);
		if (dir <= 0 && v - lo >= t) {
			count += dir < 0;
			dir = 1;
			hi = v;
		} else if (dir >= 0 && hi - v >= t) {
			count += dir > 0;
			dir = -1;
			lo = v;
		}
		if (!*first)
			*first = dir;
	}
	return count;
}

/* A V-like stroke needs two real arms: the short one at least 2/5 of the long one. */
static bool two_arms(int start, int end, int tip, int extent)
{
	return min(abs(start - tip), abs(end - tip)) * 5 >= extent * 2;
}

/* One finger's stroke -> OPLUS_GESTURE_* or OPLUS_GESTURE_NONE. *cw set only for CIRCLE. */
int oplus_touch_shape(const struct oplus_tp_point *p, int n, bool *cw)
{
	int x0, x1, y0, y1;
	int len = 0, w, h, size, gap, tx, ty, fx, fy, i, end, laps = 0;
	s64 area2 = 0, loop = 0;

	if (cw)
		*cw = false;
	if (!p || n < 4)
		return OPLUS_GESTURE_NONE;

	x0 = x1 = p[0].x;
	y0 = y1 = p[0].y;
	end = n - 1;
	for (i = 0; i < n; i++) {
		x0 = min_t(int, x0, p[i].x);
		x1 = max_t(int, x1, p[i].x);
		y0 = min_t(int, y0, p[i].y);
		y1 = max_t(int, y1, p[i].y);
		if (i)
			len += pt_dist(p[i - 1], p[i]);
		/* people overshoot an O: close it where the second half passes nearest the start */
		if (i >= n / 2 && pt_dist(p[0], p[i]) < pt_dist(p[0], p[end]))
			end = i;
	}
	w = x1 - x0;
	h = y1 - y0;
	size = max(w, h);
	if (size < OPLUS_SHAPE_MIN)
		return OPLUS_GESTURE_NONE;

	/*
	 * O: nearly closed, not a sliver, and 4*pi*area/outline^2 > 0.55 (circle 1.0, square 0.79).
	 */
	for (i = 0; i <= end; i++) {
		struct oplus_tp_point a = p[i];
		struct oplus_tp_point b = p[i < end ? i + 1 : 0];

		area2 += (s64)a.x * b.y - (s64)b.x * a.y;
		loop += pt_dist(a, b);
		if (a.x * 2 > x0 + x1 && (a.y * 2 < y0 + y1) != (b.y * 2 < y0 + y1))
			laps += a.y < b.y ? 1 : -1;
	}
	if (pt_dist(p[0], p[end]) * 5 < size * 2 && min(w, h) * 2 > size &&
	    abs(area2) * max(1, abs(laps)) * 6283 > loop * loop * 550) {
		if (cw)
			*cw = (area2 > 0);
		return OPLUS_GESTURE_CIRCLE;
	}

	tx = pt_turns(p, n, false, size / 5, &fx);
	ty = pt_turns(p, n, true, size / 5, &fy);
	if (!tx && !ty) {
		gap = pt_dist(p[0], p[n - 1]);
		if (len * 4 > gap * 5)
			return OPLUS_GESTURE_NONE;
		if (h > w * 2)
			return fy > 0 ? OPLUS_GESTURE_UP_TO_DOWN : OPLUS_GESTURE_DOWN_TO_UP;
		if (w > h * 2)
			return fx > 0 ? OPLUS_GESTURE_LEFT_TO_RIGHT : OPLUS_GESTURE_RIGHT_TO_LEFT;
		return OPLUS_GESTURE_NONE;
	}
	if (!tx && fx) {
		if (ty == 1 && two_arms(p[0].y, p[n - 1].y, fy > 0 ? y1 : y0, h))
			return fy > 0 ? OPLUS_GESTURE_UP_VEE : OPLUS_GESTURE_DOWN_VEE;
		if (ty == 3)
			return fy > 0 ? OPLUS_GESTURE_W : OPLUS_GESTURE_M;
		/* handwriting begins an M with a downstroke, then goes back up over it */
		if (ty == 4 && fy > 0) {
			for (i = 0, gap = y0; i < n && (fx > 0 ? p[i].x - x0 : x1 - p[i].x) * 5 <= w; i++)
				gap = max_t(int, gap, p[i].y);
			if (i < n && (gap - p[i].y) * 2 >= h)
				return OPLUS_GESTURE_M;
		}
	}
	if (!ty && fy && tx == 1 && two_arms(p[0].x, p[n - 1].x, fx > 0 ? x1 : x0, w))
		return fx > 0 ? OPLUS_GESTURE_LEFT_VEE : OPLUS_GESTURE_RIGHT_VEE;
	return OPLUS_GESTURE_NONE;
}
EXPORT_SYMBOL_GPL(oplus_touch_shape);
