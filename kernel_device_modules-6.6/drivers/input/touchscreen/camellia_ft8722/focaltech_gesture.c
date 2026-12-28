/*
 *
 * FocalTech TouchScreen driver.
 *
 * Copyright (c) 2012-2020, Focaltech Ltd. All rights reserved.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

/*****************************************************************************
*
* File Name: focaltech_gestrue.c
*
* Author: Focaltech Driver Team
*
* Created: 2016-08-08
*
* Abstract:
*
* Reference:
*
*****************************************************************************/

/*****************************************************************************
* 1.Included header files
*****************************************************************************/
#include "focaltech_core.h"
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
#include "../camellia_xiaomi_touch/xiaomi_touch.h"
#endif

/******************************************************************************
* Private constant and macro definitions using #define
*****************************************************************************/
#define KEY_GESTURE_U						   KEY_U
#define KEY_GESTURE_UP						  KEY_UP
#define KEY_GESTURE_DOWN						KEY_DOWN
#define KEY_GESTURE_LEFT						KEY_LEFT
#define KEY_GESTURE_RIGHT					   KEY_RIGHT
#define KEY_GESTURE_O						   KEY_O
#define KEY_GESTURE_E						   KEY_E
#define KEY_GESTURE_M						   KEY_M
#define KEY_GESTURE_L						   KEY_L
#define KEY_GESTURE_W						   KEY_W
#define KEY_GESTURE_S						   KEY_S
#define KEY_GESTURE_V						   KEY_V
#define KEY_GESTURE_C						   KEY_C
#define KEY_GESTURE_Z						   KEY_Z

#define GESTURE_LEFT							0x20
#define GESTURE_RIGHT						   0x21
#define GESTURE_UP							  0x22
#define GESTURE_DOWN							0x23
#define GESTURE_DOUBLECLICK					 0x24
#define GESTURE_O							   0x30
#define GESTURE_W							   0x31
#define GESTURE_M							   0x32
#define GESTURE_E							   0x33
#define GESTURE_L							   0x44
#define GESTURE_S							   0x46
#define GESTURE_V							   0x54
#define GESTURE_Z							   0x41
#define GESTURE_C							   0x34
#define	WAKEUP_OFF	                           0x04
#define	WAKEUP_ON	                           0x05
bool	fts_gesture_flag;
EXPORT_SYMBOL_GPL(fts_gesture_flag);


/*****************************************************************************
* Private enumerations, structures and unions using typedef
*****************************************************************************/
/*
* gesture_id	- mean which gesture is recognised
* point_num	 - points number of this gesture
* coordinate_x  - All gesture point x coordinate
* coordinate_y  - All gesture point y coordinate
* mode		  - gesture enable/disable, need enable by host
*			   - 1:enable gesture function(default)  0:disable
* active		- gesture work flag,
*				 always set 1 when suspend, set 0 when resume
*/
struct fts_gesture_st {
	u8 gesture_id;
	u8 point_num;
	u16 coordinate_x[FTS_GESTURE_POINTS_MAX];
	u16 coordinate_y[FTS_GESTURE_POINTS_MAX];
};

/*****************************************************************************
* Static variables
*****************************************************************************/
static struct fts_gesture_st fts_gesture_data;

#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
#define FTS_REC_MAX		255
#define FTS_REC_STEP_SQ		(16 * 16)
#define FTS_DTAP_MAX_MS		500
#define FTS_STAP_DELAY_MS	300
#define FTS_DTAP_MAX_DIST_SQ	(200 * 200)
#define FTS_TAP_MAX_SIZE	160
#define FTS_TAP_MAX_MS		450

static struct {
	struct oplus_tp_point pt[FTS_REC_MAX][2];
	int n;
	int max_fingers;
	bool active;
	unsigned long start_j;
	unsigned long last_tap_j;
	struct oplus_tp_point last_tap_pt;
	struct oplus_tp_point pending_tap_pt;
	atomic_t single_tap_pending;
	bool single_tap_init;
	struct delayed_work single_tap_work;
	struct fts_ts_data *ts_data;
} fts_rec;

static void fts_cancel_single_tap(void)
{
	if (fts_rec.single_tap_init && atomic_xchg(&fts_rec.single_tap_pending, 0))
		cancel_delayed_work(&fts_rec.single_tap_work);
}

static void fts_single_tap_work_fn(struct work_struct *work)
{
	struct fts_ts_data *ts_data = fts_rec.ts_data;
	struct oplus_tp_point pt;

	if (!atomic_xchg(&fts_rec.single_tap_pending, 0))
		return;

	if (!ts_data || !ts_data->input_dev ||
	    !((ts_data->suspended && ts_data->gesture_raw_mode) ||
	      oplus_touch_want_singletap()))
		return;
	if (!oplus_touch_want_singletap())
		return;

	pt = fts_rec.pending_tap_pt;
	FTS_INFO("raw stroke: single tap (delayed) (%d,%d)", pt.x, pt.y);
	oplus_touch_report_gesture(ts_data->input_dev,
				   OPLUS_GESTURE_SINGLE_TAP,
				   &pt, 1, false);
}

static void fts_stroke_reset(bool clear_tap)
{
	fts_rec.n = 0;
	fts_rec.max_fingers = 0;
	fts_rec.active = false;
	if (clear_tap) {
		fts_rec.last_tap_j = 0;
		fts_cancel_single_tap();
	}
}

static bool fts_both_down(const struct oplus_tp_point *p)
{
	return p[1].x >= 0 && p[1].y >= 0;
}

static void fts_stroke_finish(struct fts_ts_data *ts_data)
{
	static struct oplus_tp_point a[FTS_REC_MAX];
	static struct oplus_tp_point b[FTS_REC_MAX];
	int n = fts_rec.n;
	int i, k = 0, two_cnt = 0;
	int x0, x1, y0, y1, size, type;
	bool two, cw = false, unused = false;
	unsigned long dur_ms;

	if (n <= 0) {
		fts_stroke_reset(false);
		return;
	}
	dur_ms = jiffies_to_msecs(jiffies - fts_rec.start_j);

	for (i = 0; i < n; i++)
		two_cnt += fts_both_down(fts_rec.pt[i]);
	two = (two_cnt * 2 > n) && (two_cnt >= 4);

	for (i = 0; i < n; i++) {
		if (two && !fts_both_down(fts_rec.pt[i]))
			continue;
		a[k] = fts_rec.pt[i][0];
		b[k] = fts_rec.pt[i][1];
		k++;
	}

	if (!two && k > 0) {
		x0 = x1 = a[0].x;
		y0 = y1 = a[0].y;
		for (i = 1; i < k; i++) {
			x0 = min_t(int, x0, a[i].x);
			x1 = max_t(int, x1, a[i].x);
			y0 = min_t(int, y0, a[i].y);
			y1 = max_t(int, y1, a[i].y);
		}
		size = max(x1 - x0, y1 - y0);

		/* Single-tap / double-tap detection on short single-finger taps */
		if (fts_rec.max_fingers == 1 && size < FTS_TAP_MAX_SIZE &&
		    dur_ms < FTS_TAP_MAX_MS) {
			unsigned long now = jiffies;
			int dx = a[0].x - fts_rec.last_tap_pt.x;
			int dy = a[0].y - fts_rec.last_tap_pt.y;
			bool want_st = oplus_touch_want_singletap();
			bool want_dt = oplus_touch_want_doubletap();

			if (want_dt && fts_rec.last_tap_j &&
			    time_before(now, fts_rec.last_tap_j + msecs_to_jiffies(FTS_DTAP_MAX_MS)) &&
			    (dx * dx + dy * dy) <= FTS_DTAP_MAX_DIST_SQ) {
				FTS_INFO("raw stroke: double tap (%d,%d)", a[0].x, a[0].y);
				fts_stroke_reset(true);
				oplus_touch_report_gesture(ts_data->input_dev,
							   OPLUS_GESTURE_DOUBLE_TAP,
							   a, 1, false);
				return;
			}

			if (want_st && !want_dt) {
				/* AOD mode (BIT(16) set, double-tap off): wake immediately */
				FTS_INFO("raw stroke: single tap (%d,%d)", a[0].x, a[0].y);
				fts_stroke_reset(true);
				oplus_touch_report_gesture(ts_data->input_dev,
							   OPLUS_GESTURE_SINGLE_TAP,
							   a, 1, false);
				return;
			}

			fts_rec.last_tap_j = now;
			fts_rec.last_tap_pt = a[0];
			if (want_st && fts_rec.single_tap_init && ts_data->ts_workqueue) {
				fts_rec.pending_tap_pt = a[0];
				atomic_set(&fts_rec.single_tap_pending, 1);
				mod_delayed_work(ts_data->ts_workqueue,
						 &fts_rec.single_tap_work,
						 msecs_to_jiffies(FTS_STAP_DELAY_MS));
			}
			fts_stroke_reset(false);
			return;
		}
	}

	/* Drawn gesture resets pending single-tap */
	fts_rec.last_tap_j = 0;
	fts_cancel_single_tap();

	type = (k >= 4) ? oplus_touch_shape(a, k, &cw) : OPLUS_GESTURE_NONE;
	if (two) {
		int tb = oplus_touch_shape(b, k, &unused);

		type = ((type == OPLUS_GESTURE_UP_TO_DOWN || type == OPLUS_GESTURE_DOWN_TO_UP) &&
			tb == type) ? OPLUS_GESTURE_DOUBLE_SWIP : OPLUS_GESTURE_NONE;
	}

	if (type != OPLUS_GESTURE_NONE) {
		FTS_INFO("raw stroke: n=%d k=%d dur=%lums two=%d (%d,%d)->(%d,%d) type=%d cw=%d",
			 n, k, dur_ms, two, a[0].x, a[0].y,
			 k > 0 ? a[k - 1].x : 0, k > 0 ? a[k - 1].y : 0, type, cw);
		fts_stroke_reset(false);
		oplus_touch_report_gesture(ts_data->input_dev, type, a, k, cw);
	} else {
		FTS_DEBUG("raw stroke: n=%d k=%d dur=%lums two=%d (%d,%d)->(%d,%d) type=0",
			  n, k, dur_ms, two, a[0].x, a[0].y,
			  k > 0 ? a[k - 1].x : 0, k > 0 ? a[k - 1].y : 0);
		fts_stroke_reset(false);
	}
}

void fts_gesture_process_points(struct fts_ts_data *ts_data)
{
	struct ts_event *events = ts_data->events;
	struct oplus_tp_point cur[2] = { { -1, -1 }, { -1, -1 } };
	int i, active = 0;

	bool in_raw_suspend = ts_data->suspended && ts_data->gesture_raw_mode;
	bool in_aod = oplus_touch_want_singletap();

	if (!in_raw_suspend && !in_aod)
		return;

	for (i = 0; i < ts_data->touch_point; i++) {
		if (!EVENT_DOWN(events[i].flag))
			continue;
		if (events[i].x > 2000 || events[i].y > 3000)
			continue;
		if (active < 2) {
			cur[active].x = (s16)events[i].x;
			cur[active].y = (s16)events[i].y;
		}
		active++;
	}

	if (active == 0) {
		if (fts_rec.active)
			fts_stroke_finish(ts_data);
		return;
	}

	if (!fts_rec.active) {
		fts_rec.active = true;
		fts_rec.n = 0;
		fts_rec.max_fingers = active;
		fts_rec.start_j = jiffies;
	} else if (active > fts_rec.max_fingers) {
		fts_rec.max_fingers = active;
	}

	if (fts_rec.n == 0) {
		fts_rec.pt[0][0] = cur[0];
		fts_rec.pt[0][1] = cur[1];
		fts_rec.n = 1;
	} else if (fts_rec.n < FTS_REC_MAX) {
		struct oplus_tp_point *prev = fts_rec.pt[fts_rec.n - 1];
		int dx = cur[0].x - prev[0].x;
		int dy = cur[0].y - prev[0].y;
		bool second_changed = (fts_both_down(cur) != fts_both_down(prev));

		if (second_changed || (dx * dx + dy * dy) >= FTS_REC_STEP_SQ) {
			fts_rec.pt[fts_rec.n][0] = cur[0];
			fts_rec.pt[fts_rec.n][1] = cur[1];
			fts_rec.n++;
		}
	}
}
#else
static inline void fts_stroke_reset(bool clear_tap) {}
void fts_gesture_process_points(struct fts_ts_data *ts_data) {}
#endif

/*****************************************************************************
* Global variable or extern global variabls/functions
*****************************************************************************/

/*****************************************************************************
* Static function prototypes
*****************************************************************************/
static ssize_t fts_gesture_show(
	struct device *dev, struct device_attribute *attr, char *buf)
{
	int count = 0;
	u8 val = 0;
	struct fts_ts_data *ts_data = fts_data;

	mutex_lock(&ts_data->input_dev->mutex);
	fts_read_reg(FTS_REG_GESTURE_EN, &val);
	count = snprintf(buf, PAGE_SIZE, "Gesture Mode:%s\n",
					 ts_data->gesture_mode ? "On" : "Off");
	count += snprintf(buf + count, PAGE_SIZE, "Reg(0xD0)=%d\n", val);
	mutex_unlock(&ts_data->input_dev->mutex);

	return count;
}

static ssize_t fts_gesture_store(
	struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	struct fts_ts_data *ts_data = fts_data;

	mutex_lock(&ts_data->input_dev->mutex);
	if (FTS_SYSFS_ECHO_ON(buf)) {
		FTS_DEBUG("enable gesture");
		ts_data->gesture_mode = ENABLE;
		fts_gesture_flag = true;
	} else if (FTS_SYSFS_ECHO_OFF(buf)) {
		FTS_DEBUG("disable gesture");
		ts_data->gesture_mode = DISABLE;
		fts_gesture_flag = false;
	}
	mutex_unlock(&ts_data->input_dev->mutex);

	return count;
}

static ssize_t fts_gesture_buf_show(
	struct device *dev, struct device_attribute *attr, char *buf)
{
	int count = 0;
	int i = 0;
	struct input_dev *input_dev = fts_data->input_dev;
	struct fts_gesture_st *gesture = &fts_gesture_data;

	mutex_lock(&input_dev->mutex);
	count = snprintf(buf, PAGE_SIZE, "Gesture ID:%d\n", gesture->gesture_id);
	count += snprintf(buf + count, PAGE_SIZE, "Gesture PointNum:%d\n",
					  gesture->point_num);
	count += snprintf(buf + count, PAGE_SIZE, "Gesture Points Buffer:\n");

	/* save point data,max:6 */
	for (i = 0; i < FTS_GESTURE_POINTS_MAX; i++) {
		count += snprintf(buf + count, PAGE_SIZE, "%3d(%4d,%4d) ", i,
						  gesture->coordinate_x[i], gesture->coordinate_y[i]);
		if ((i + 1) % 4 == 0)
			count += snprintf(buf + count, PAGE_SIZE, "\n");
	}
	count += snprintf(buf + count, PAGE_SIZE, "\n");
	mutex_unlock(&input_dev->mutex);

	return count;
}

static ssize_t fts_gesture_buf_store(
	struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	return -EPERM;
}


/* sysfs gesture node
 *   read example: cat  fts_gesture_mode	   ---read gesture mode
 *   write example:echo 1 > fts_gesture_mode   --- write gesture mode to 1
 *
 */
static DEVICE_ATTR(fts_gesture_mode, S_IRUGO | S_IWUSR, fts_gesture_show,
				   fts_gesture_store);
/*
 *   read example: cat fts_gesture_buf		--- read gesture buf
 */
static DEVICE_ATTR(fts_gesture_buf, S_IRUGO | S_IWUSR,
				   fts_gesture_buf_show, fts_gesture_buf_store);

static struct attribute *fts_gesture_mode_attrs[] = {
	&dev_attr_fts_gesture_mode.attr,
	&dev_attr_fts_gesture_buf.attr,
	NULL,
};

static struct attribute_group fts_gesture_group = {
	.attrs = fts_gesture_mode_attrs,
};

static int fts_create_gesture_sysfs(struct device *dev)
{
	int ret = 0;

	ret = sysfs_create_group(&dev->kobj, &fts_gesture_group);
	if (ret) {
		FTS_ERROR("gesture sys node create fail");
		sysfs_remove_group(&dev->kobj, &fts_gesture_group);
		return ret;
	}

	return 0;
}

static void fts_gesture_report(struct input_dev *input_dev, int gesture_id)
{
	int gesture;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	int oplus_type = OPLUS_GESTURE_NONE;
	struct oplus_tp_point pts[FTS_GESTURE_POINTS_MAX];
	int n = 0, i;
#endif

	FTS_DEBUG("gesture_id:0x%x", gesture_id);
	switch (gesture_id) {
	case GESTURE_LEFT:
		gesture = KEY_GESTURE_LEFT;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_RIGHT_TO_LEFT;
#endif
		break;
	case GESTURE_RIGHT:
		gesture = KEY_GESTURE_RIGHT;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_LEFT_TO_RIGHT;
#endif
		break;
	case GESTURE_UP:
		gesture = KEY_GESTURE_UP;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_DOWN_TO_UP;
#endif
		break;
	case GESTURE_DOWN:
		gesture = KEY_GESTURE_DOWN;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_UP_TO_DOWN;
#endif
		break;
	case GESTURE_DOUBLECLICK:
		gesture = KEY_WAKEUP;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_DOUBLE_TAP;
#endif
		break;
	case GESTURE_O:
		gesture = KEY_GESTURE_O;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_CIRCLE;
#endif
		break;
	case GESTURE_W:
		gesture = KEY_GESTURE_W;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_W;
#endif
		break;
	case GESTURE_M:
		gesture = KEY_GESTURE_M;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_M;
#endif
		break;
	case GESTURE_E:
		gesture = KEY_GESTURE_E;
		break;
	case GESTURE_L:
		gesture = KEY_GESTURE_L;
		break;
	case GESTURE_S:
		gesture = KEY_GESTURE_S;
		break;
	case GESTURE_V:
		gesture = KEY_GESTURE_V;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
		oplus_type = OPLUS_GESTURE_UP_VEE;
#endif
		break;
	case GESTURE_Z:
		gesture = KEY_GESTURE_Z;
		break;
	case  GESTURE_C:
		gesture = KEY_GESTURE_C;
		break;
	default:
		gesture = -1;
		break;
	}
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	if (oplus_type != OPLUS_GESTURE_NONE) {
		int pnum = min_t(int, fts_gesture_data.point_num, FTS_GESTURE_POINTS_MAX);

		for (i = 0; i < pnum; i++) {
			pts[n].x = (s16)fts_gesture_data.coordinate_x[i];
			pts[n].y = (s16)fts_gesture_data.coordinate_y[i];
			n++;
		}
		if (oplus_touch_report_gesture(input_dev, oplus_type, pts, n, false))
			return;
	}
#endif
	/* report event key */
	if (gesture != -1) {
		FTS_DEBUG("Gesture Code=%d", gesture);
		input_report_key(input_dev, gesture, 1);
		input_sync(input_dev);
		input_report_key(input_dev, gesture, 0);
		input_sync(input_dev);
	}
}

/*****************************************************************************
* Name: fts_gesture_readdata
* Brief: Read information about gesture: enable flag/gesture points..., if ges-
*		ture enable, save gesture points' information, and report to OS.
*		It will be called this function every intrrupt when FTS_GESTURE_EN = 1
*
*		gesture data length: 1(enable) + 1(reserve) + 2(header) + 6 * 4
* Input: ts_data - global struct data
*		data	- gesture data buffer if non-flash, else NULL
* Output:
* Return: 0 - read gesture data successfully, the report data is gesture data
*		 1 - tp not in suspend/gesture not enable in TP FW
*		 -Exx - error
*****************************************************************************/
int fts_gesture_readdata(struct fts_ts_data *ts_data, u8 *data)
{
	int ret = 0;
	int i = 0;
	int index = 0;
	u8 buf[FTS_GESTURE_DATA_LEN] = { 0 };
	struct input_dev *input_dev = ts_data->input_dev;
	struct fts_gesture_st *gesture = &fts_gesture_data;

	if (!ts_data->suspended || !ts_data->gesture_suspended) {
		return 1;
	}

	if (!data) {
		FTS_ERROR("gesture data buffer is null");
		ret = -EINVAL;
		return ret;
	}

	memcpy(buf, data, FTS_GESTURE_DATA_LEN);
	if (buf[0] != ENABLE) {
		FTS_DEBUG("gesture not enable in fw, don't process gesture");
		return 1;
	}


	/* init variable before read gesture point */
	memset(gesture->coordinate_x, 0, FTS_GESTURE_POINTS_MAX * sizeof(u16));
	memset(gesture->coordinate_y, 0, FTS_GESTURE_POINTS_MAX * sizeof(u16));
	gesture->gesture_id = buf[2];
	gesture->point_num = buf[3];
	FTS_DEBUG("gesture_id=%d, point_num=%d",
			  gesture->gesture_id, gesture->point_num);

	/* save point data,max:6 */
	for (i = 0; i < FTS_GESTURE_POINTS_MAX; i++) {
		index = 4 * i + 4;
		gesture->coordinate_x[i] = (u16)(((buf[0 + index] & 0x0F) << 8)
										 + buf[1 + index]);
		gesture->coordinate_y[i] = (u16)(((buf[2 + index] & 0x0F) << 8)
										 + buf[3 + index]);
	}

	/* report gesture to OS */
	fts_gesture_report(input_dev, gesture->gesture_id);
	return 0;
}

void fts_gesture_recovery(struct fts_ts_data *ts_data)
{
	if (ts_data->gesture_suspended && ts_data->suspended && !ts_data->gesture_raw_mode) {
		FTS_DEBUG("gesture recovery...");
		fts_write_reg(0xD1, 0xFF);
		fts_write_reg(0xD2, 0xFF);
		fts_write_reg(0xD5, 0xFF);
		fts_write_reg(0xD6, 0xFF);
		fts_write_reg(0xD7, 0xFF);
		fts_write_reg(0xD8, 0xFF);
		fts_write_reg(FTS_REG_GESTURE_EN, ENABLE);
	}
}

int fts_gesture_suspend(struct fts_ts_data *ts_data)
{
	int ret = 0;
	int i = 0;
	u8 state = 0xFF;

	FTS_FUNC_ENTER();
	fts_stroke_reset(true);
	if (enable_irq_wake(ts_data->irq)) {
		FTS_DEBUG("enable_irq_wake(irq:%d) fail", ts_data->irq);
	}

#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	/*
	 * camellia's FW_GESTURE (0x66) only emits double tap (0x24). When drawn
	 * gestures are enabled, keep the normal FW (0xAA) running so we receive
	 * raw coordinates and recognize V ^ < > O || M W + double tap in-kernel.
	 */
	if (oplus_touch_drawn_enabled()) {
		ts_data->gesture_raw_mode = true;
		FTS_INFO("Enter raw gesture(suspend) with normal FW");
		FTS_FUNC_EXIT();
		return 0;
	}
#endif
	ts_data->gesture_raw_mode = false;

	ret = fts_enter_gesture_fw();
	if (ret < 0) {
		FTS_ERROR("download gesture firmware fail");
		return ret;
	}

	for (i = 0; i < 5; i++) {
		fts_write_reg(0xD1, 0xFF);
		fts_write_reg(0xD2, 0xFF);
		fts_write_reg(0xD5, 0xFF);
		fts_write_reg(0xD6, 0xFF);
		fts_write_reg(0xD7, 0xFF);
		fts_write_reg(0xD8, 0xFF);
		fts_write_reg(FTS_REG_GESTURE_EN, ENABLE);
		msleep(1);
		fts_read_reg(FTS_REG_GESTURE_EN, &state);
		if (state == ENABLE)
			break;
	}

	if (i >= 5)
		FTS_ERROR("make IC enter into gesture(suspend) fail,state:%x", state);
	else
		FTS_INFO("Enter into gesture(suspend) successfully");

	FTS_FUNC_EXIT();
	return 0;
}

int fts_gesture_resume(struct fts_ts_data *ts_data)
{
	int i = 0;
	u8 state = 0xFF;

	FTS_FUNC_ENTER();
	fts_stroke_reset(true);
	if (disable_irq_wake(ts_data->irq)) {
		FTS_DEBUG("disable_irq_wake(irq:%d) fail", ts_data->irq);
	}

	if (ts_data->gesture_raw_mode) {
		ts_data->gesture_raw_mode = false;
		FTS_INFO("resume from raw gesture successfully");
		FTS_FUNC_EXIT();
		return 0;
	}

	for (i = 0; i < 5; i++) {
		fts_write_reg(FTS_REG_GESTURE_EN, DISABLE);
		msleep(1);
		fts_read_reg(FTS_REG_GESTURE_EN, &state);
		if (state == DISABLE)
			break;
	}

	if (i >= 5)
		FTS_ERROR("make IC exit gesture(resume) fail,state:%x", state);
	else
		FTS_INFO("resume from gesture successfully");

	FTS_FUNC_EXIT();
	return 0;
}
int fts_gesture_set_mode(int enable)
{
	struct fts_ts_data *ts_data = fts_data;
	bool want = !!enable;

	if (!ts_data || !ts_data->input_dev)
		return -ENODEV;

	mutex_lock(&ts_data->input_dev->mutex);
	if (ts_data->gesture_mode == want) {
		mutex_unlock(&ts_data->input_dev->mutex);
		return 0;
	}
	ts_data->gesture_mode = want ? ENABLE : DISABLE;
	fts_gesture_flag = want;
	mutex_unlock(&ts_data->input_dev->mutex);
	FTS_INFO("gesture_mode set to %d", ts_data->gesture_mode);
	return 0;
}
EXPORT_SYMBOL_GPL(fts_gesture_set_mode);

int fts_gesture_switch(struct input_dev *dev, unsigned int type, unsigned int code, int value)
{
	struct fts_ts_data *ts_data = fts_data;
	FTS_FUNC_ENTER();
	if (type == EV_SYN && code == SYN_CONFIG) {
		if (value == WAKEUP_OFF) {
			ts_data->gesture_mode = DISABLE;
			fts_gesture_flag = false;
			FTS_INFO("gesture disabled:%d", fts_gesture_flag);
		} else if (value == WAKEUP_ON) {
			ts_data->gesture_mode = ENABLE;
			fts_gesture_flag = true;
			FTS_INFO("fts_gesture_flag:%d", fts_gesture_flag);
		}
	}
	FTS_FUNC_EXIT();
	return 0;
}

int fts_gesture_init(struct fts_ts_data *ts_data)
{
	struct input_dev *input_dev = ts_data->input_dev;

	FTS_FUNC_ENTER();
	input_set_capability(input_dev, EV_KEY, KEY_POWER);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_U);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_UP);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_DOWN);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_LEFT);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_RIGHT);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_O);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_E);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_M);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_L);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_W);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_S);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_V);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_Z);
	input_set_capability(input_dev, EV_KEY, KEY_GESTURE_C);
	input_set_capability(input_dev, EV_KEY, KEY_WAKEUP);
	input_set_capability(input_dev, EV_KEY, KEY_F4);

	__set_bit(KEY_GESTURE_RIGHT, input_dev->keybit);
	__set_bit(KEY_GESTURE_LEFT, input_dev->keybit);
	__set_bit(KEY_GESTURE_UP, input_dev->keybit);
	__set_bit(KEY_GESTURE_DOWN, input_dev->keybit);
	__set_bit(KEY_GESTURE_U, input_dev->keybit);
	__set_bit(KEY_GESTURE_O, input_dev->keybit);
	__set_bit(KEY_GESTURE_E, input_dev->keybit);
	__set_bit(KEY_GESTURE_M, input_dev->keybit);
	__set_bit(KEY_GESTURE_W, input_dev->keybit);
	__set_bit(KEY_GESTURE_L, input_dev->keybit);
	__set_bit(KEY_GESTURE_S, input_dev->keybit);
	__set_bit(KEY_GESTURE_V, input_dev->keybit);
	__set_bit(KEY_GESTURE_C, input_dev->keybit);
	__set_bit(KEY_GESTURE_Z, input_dev->keybit);
	__set_bit(KEY_WAKEUP, input_dev->keybit);

	fts_create_gesture_sysfs(ts_data->dev);
	input_dev->event = fts_gesture_switch;

	memset(&fts_gesture_data, 0, sizeof(struct fts_gesture_st));
	ts_data->gesture_mode = DISABLE;
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	fts_rec.ts_data = ts_data;
	INIT_DELAYED_WORK(&fts_rec.single_tap_work, fts_single_tap_work_fn);
	fts_rec.single_tap_init = true;
	atomic_set(&fts_rec.single_tap_pending, 0);
#endif

	FTS_FUNC_EXIT();
	return 0;
}

int fts_gesture_exit(struct fts_ts_data *ts_data)
{
	FTS_FUNC_ENTER();
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	if (fts_rec.single_tap_init) {
		atomic_set(&fts_rec.single_tap_pending, 0);
		cancel_delayed_work_sync(&fts_rec.single_tap_work);
		fts_rec.single_tap_init = false;
	}
	fts_rec.ts_data = NULL;
#endif
	sysfs_remove_group(&ts_data->dev->kobj, &fts_gesture_group);
	FTS_FUNC_EXIT();
	return 0;
}
