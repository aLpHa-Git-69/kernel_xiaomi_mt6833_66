// SPDX-License-Identifier: GPL-2.0
/*
 * OnePlus / OxygenOS /proc/touchpanel nodes for camellia.
 *
 * Adapted from onyx_vendor_dlkm_modules (xiaomi/xiaomi_touch/xt_oplus.c):
 *  - Provides /proc/touchpanel/ nodes matching the IOplusTouch HAL contract.
 *  - Every node provides .proc_lseek = default_llseek.
 *  - Never creates /proc/touchpanel/framework_mode.
 *  - Writable nodes use 0666 mode.
 *  - Publishes gesture type and 6 x:y points to /proc/touchpanel/coordinate and
 *    reports KEY_F4 (Android KEYCODE_F4 = 134, checked by
 *    OplusScreenOffGestureManager.isScreenoffGestureKey()).
 *  - Also exposes /proc/devinfo/tp for OplusGestureUI.
 *
 * Lock order: br_lock -> xiaomi_touch_dev.mutex.
 */
#define pr_fmt(fmt) "camellia_xiaomi_touch: oplus: " fmt

#include <linux/fs.h>
#include <linux/input.h>
#include <linux/jiffies.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "xiaomi_touch.h"

/*
 * Keep normal FT8722 firmware alive during screen-off suspend to recognize
 * drawn gestures (V ^ < > O || M W and swipes) in-kernel. Set to 0 to fall
 * back to Xiaomi's double-tap-only FW_GESTURE binary.
 */
static bool drawn_gestures = true;
module_param(drawn_gestures, bool, 0644);
MODULE_PARM_DESC(drawn_gestures, "recognize drawn screen-off gestures in-kernel");

bool oplus_touch_drawn_enabled(void)
{
	return READ_ONCE(drawn_gestures);
}
EXPORT_SYMBOL_GPL(oplus_touch_drawn_enabled);

/* All OxygenOS drawn screen-off gestures (2..13) */
#define OPLUS_DRAW_MASK ( \
	BIT(OPLUS_GESTURE_UP_VEE) | \
	BIT(OPLUS_GESTURE_DOWN_VEE) | \
	BIT(OPLUS_GESTURE_LEFT_VEE) | \
	BIT(OPLUS_GESTURE_RIGHT_VEE) | \
	BIT(OPLUS_GESTURE_CIRCLE) | \
	BIT(OPLUS_GESTURE_DOUBLE_SWIP) | \
	BIT(OPLUS_GESTURE_LEFT_TO_RIGHT) | \
	BIT(OPLUS_GESTURE_RIGHT_TO_LEFT) | \
	BIT(OPLUS_GESTURE_UP_TO_DOWN) | \
	BIT(OPLUS_GESTURE_DOWN_TO_UP) | \
	BIT(OPLUS_GESTURE_M) | \
	BIT(OPLUS_GESTURE_W))

#define OPLUS_GESTURE_SUPPORT_MASK (BIT(OPLUS_GESTURE_DOUBLE_TAP) | OPLUS_DRAW_MASK)

/* --------------------------------------------------------------------- state -- */
enum br_id {
	N_DTAP, N_COORD, N_DIR, N_GRIP, N_RATE_WL, N_CHG, N_WCHG, N_DTAP_INDEP,
	N_GRIP_DEF, N_SMOOTH, N_SENSITIVE, N_GAME, N_GESTURES, N_DEBUG, N_PALM,
	N_PALM_SUPPORT, N_RATE, N_HIGH_FRAME, N_SCENE, N_GLOVE, N_RESET,
	N_POCKET, N_FP_PREVENT, N_CLICK, N_RECLINE,
	N_COUNT
};

static const struct {
	const char *name;
	umode_t mode;
	int id;
} br_nodes[N_COUNT] = {
	[N_DTAP]         = { "double_tap_enable",        0666, 1 },
	[N_COORD]        = { "coordinate",               0444, 2 },
	[N_DIR]          = { "oplus_tp_direction",       0666, 5 },
	[N_GRIP]         = { "kernel_grip_handle",       0666, 8 },
	[N_RATE_WL]      = { "report_rate_white_list",   0666, 9 },
	[N_CHG]          = { "charge_detect",            0666, 10 },
	[N_WCHG]         = { "wireless_charge_detect",   0666, 11 },
	[N_DTAP_INDEP]   = { "double_tap_enable_indep",  0666, 21 },
	[N_GRIP_DEF]     = { "kernel_grip_default_para", 0664, 23 },
	[N_SMOOTH]       = { "smooth_level",             0666, 24 },
	[N_SENSITIVE]    = { "sensitive_level",          0666, 25 },
	[N_GAME]         = { "game_switch_enable",       0666, 26 },
	[N_GESTURES]     = { "gesture_support",          0666, 39 },
	[N_DEBUG]        = { "debug_level",              0644, 160 },
	[N_PALM]         = { "palm_to_sleep",            0666, 167 },
	[N_PALM_SUPPORT] = { "palm_to_sleep_support",    0666, -1 },
	[N_RECLINE]      = { "reclining_mode",           0666, 171 },
	[N_RATE]         = { "report_rate",              0666, 182 },
	[N_HIGH_FRAME]   = { "high_frame_enable",        0666, 184 },
	[N_SCENE]        = { "touch_scene_para",         0666, 188 },
	[N_GLOVE]        = { "glove_mode_enable",        0666, 192 },
	[N_RESET]        = { "disable_touch_event",      0666, 193 },
	[N_POCKET]       = { "pocket_prevent_mode",      0666, 194 },
	[N_FP_PREVENT]   = { "fingerprint_prevent",      0666, 199 },
	[N_CLICK]        = { "click_sensitive_level",    0666, 243 },
};

static const char *const scene_keys[] = {
	"screen_lock_mode",
	"sensitive_level",
	"set_package_type",
	"pen_sensitive_level",
	"touch_leave_jitter",
};

#define BR_MAX 512
static DEFINE_MUTEX(br_lock);
static char br_last[N_COUNT][BR_MAX];

static struct {
	int gesture_cfg;          /* node 1: bit 0 = armed, 2 = prox covered, 0 = off */
	int dtap_indep;           /* node 21: per-gesture bitmask */
	bool oplus_armed;         /* true once userspace writes node 1 or 21 */
	bool indep_set;           /* true once userspace writes node 21 */
	bool dtap_wanted;
	int noise_level;
	int high_frame_value;
	bool game;
	bool extreme;
	bool prevent_window;      /* node 194 */
	bool prox_near;           /* node 199 */
	int applied_ic;
	int applied_game;
	int glove;
	long long glove_count;
	int debug_level;
	int palm_to_sleep;
	int scene[ARRAY_SIZE(scene_keys)];
} br = {
	.dtap_wanted = true,
	.applied_ic = -1,
	.applied_game = -1,
};

/* Lockless snapshot read from touch IRQ thread */
static DEFINE_SPINLOCK(gesture_state_lock);
static struct {
	bool oplus_armed;
	bool indep_set;
	bool master;
	bool blocked;
	bool dtap_wanted;
	u32 indep_bits;
} gs_snap = {
	.dtap_wanted = true,
};

static void sync_gesture_snapshot(void)
{
	unsigned long flags;

	spin_lock_irqsave(&gesture_state_lock, flags);
	gs_snap.oplus_armed = br.oplus_armed;
	gs_snap.indep_set = br.indep_set;
	gs_snap.master = !!(br.gesture_cfg & 1);
	gs_snap.blocked = br.prox_near || br.prevent_window;
	gs_snap.dtap_wanted = br.dtap_wanted;
	gs_snap.indep_bits = (u32)br.dtap_indep;
	spin_unlock_irqrestore(&gesture_state_lock, flags);
}

bool oplus_touch_want_singletap(void)
{
	unsigned long flags;
	bool want;

	spin_lock_irqsave(&gesture_state_lock, flags);
	want = gs_snap.oplus_armed && gs_snap.master && !gs_snap.blocked &&
	       gs_snap.indep_set &&
	       !!(gs_snap.indep_bits & BIT(OPLUS_GESTURE_SINGLE_TAP));
	spin_unlock_irqrestore(&gesture_state_lock, flags);
	return want;
}
EXPORT_SYMBOL_GPL(oplus_touch_want_singletap);

bool oplus_touch_want_doubletap(void)
{
	unsigned long flags;
	bool want;

	spin_lock_irqsave(&gesture_state_lock, flags);
	want = !gs_snap.oplus_armed ||
	       (gs_snap.master && !gs_snap.blocked &&
		(!gs_snap.indep_set || gs_snap.dtap_wanted));
	spin_unlock_irqrestore(&gesture_state_lock, flags);
	return want;
}
EXPORT_SYMBOL_GPL(oplus_touch_want_doubletap);

/* --------------------------------------------------------- feature helpers -- */
static int orientation_for(int dir)
{
	return dir == 1 ? 1 : dir == 2 ? 3 : 0;
}

static int xiaomi_level(int cosa, bool inverted)
{
	if (cosa < 1 || cosa > 5)
		return 2;
	return inverted ? 4 - (cosa - 1) : cosa - 1;
}

static void apply_gestures(void)
{
	const bool master = !!(br.gesture_cfg & 1);
	const bool blocked = br.prox_near || br.prevent_window;
	const int bits = br.dtap_indep;
	bool want_ic;

	if (br.indep_set && !(bits & BIT(OPLUS_GESTURE_SINGLE_TAP)))
		br.dtap_wanted = !!(bits & BIT(OPLUS_GESTURE_DOUBLE_TAP));

	sync_gesture_snapshot();

	if (!br.indep_set)
		want_ic = master && !blocked;
	else
		want_ic = master && !blocked &&
			  (br.dtap_wanted ||
			   !!(bits & BIT(OPLUS_GESTURE_SINGLE_TAP)) ||
			   READ_ONCE(drawn_gestures) ||
			   !!(bits & OPLUS_DRAW_MASK));

	if (want_ic != br.applied_ic) {
		xiaomi_touch_set_gesture(want_ic ? 1 : 0);
		br.applied_ic = want_ic ? 1 : 0;
		pr_info("gestures: master=%d blocked=%d indep_set=%d indep=0x%x dtap=%d -> ic=%d\n",
			master, blocked, br.indep_set, bits, br.dtap_wanted, want_ic);
	}
}

static void apply_game(void)
{
	const int game = (br.game || br.extreme) ? 1 : 0;

	if (game == br.applied_game)
		return;
	xiaomi_touch_set_mode(Touch_Game_Mode, game);
	br.applied_game = game;
	pr_info("game mode -> %d\n", game);
}

static void parse_scene(const char *s)
{
	const char *p;
	int i, v;

	for (i = 0; i < ARRAY_SIZE(scene_keys); i++) {
		p = strstr(s, scene_keys[i]);
		if (p && sscanf(p + strlen(scene_keys[i]), ":%d", &v) == 1)
			br.scene[i] = v;
	}
}

static void br_store(enum br_id id, const char *s)
{
	int v = 0;
	const bool is_int = !kstrtoint(s, 10, &v);
	const char *p;

	switch (id) {
	case N_DTAP:
		/* 0..3 update gesture_cfg; 4 = no-op, 5/6 = hall open/close */
		if (is_int && v >= 0 && v <= 3) {
			br.gesture_cfg = v;
			br.oplus_armed = true;
			apply_gestures();
		}
		break;
	case N_DTAP_INDEP:
		if (!kstrtoint(s, 0, &v)) {
			br.dtap_indep = v;
			br.indep_set = true;
			br.oplus_armed = true;
			apply_gestures();
		}
		break;
	case N_DIR:
		if (is_int)
			xiaomi_touch_set_mode(Touch_Panel_Orientation, orientation_for(v));
		break;
	case N_HIGH_FRAME:
		if (is_int) {
			br.extreme = (v != 0);
			apply_game();
		}
		break;
	case N_GAME:
		p = strstr(s, "high_frame_rate");
		if (p) {
			if (sscanf(p + strlen("high_frame_rate"), "%d", &v) == 1) {
				br.high_frame_value = v;
				br.extreme = (v != 0);
				apply_game();
			}
			break;
		}
		if (!kstrtoint(s, 16, &v)) {
			br.noise_level = v;
			br.game = (v > 0);
			apply_game();
		}
		break;
	case N_RESET:
		br.extreme = false;
		br.game = false;
		apply_game();
		break;
	case N_SMOOTH:
		if (is_int)
			xiaomi_touch_set_mode(Touch_Tolerance, xiaomi_level(v, false));
		break;
	case N_SENSITIVE:
		if (is_int)
			xiaomi_touch_set_mode(Touch_UP_THRESHOLD, xiaomi_level(v, false));
		break;
	case N_POCKET:
		if (is_int) {
			br.prevent_window = (v != 0);
			apply_gestures();
		}
		break;
	case N_FP_PREVENT:
		if (is_int) {
			br.prox_near = (v != 0);
			apply_gestures();
		}
		break;
	case N_DEBUG:
		if (is_int && v >= 0)
			br.debug_level = v;
		break;
	case N_PALM:
		if (is_int) {
			br.palm_to_sleep = (v != 0);
			xiaomi_touch_set_palm(v != 0);
		}
		break;
	case N_GLOVE:
		if (is_int) {
			if (!br.glove && v)
				br.glove_count++;
			br.glove = !!v;
			xiaomi_touch_set_glove(br.glove);
		}
		break;
	case N_SCENE:
		parse_scene(s);
		break;
	default:
		break;
	}
}

/* ------------------------------------------- gesture -> /proc/touchpanel/coord -- */
#define TAP_FRESH msecs_to_jiffies(2000)
#define TAP_WAIT  msecs_to_jiffies(80)

static DEFINE_SPINLOCK(tap_lock);
static DECLARE_WAIT_QUEUE_HEAD(tap_wq);
static unsigned long tap_time;
static int tap_gesture;
static bool tap_seen;
static bool tap_cw;
static struct oplus_tp_point tap_pt[6];

static void tap_publish(int gesture, const struct oplus_tp_point *p, int n, bool cw)
{
	static const struct oplus_tp_point centre = { 540, 1200 };
	unsigned long flags;
	int i;

	if (!p || n <= 0) {
		p = &centre;
		n = 1;
	}

	spin_lock_irqsave(&tap_lock, flags);
	for (i = 0; i < ARRAY_SIZE(tap_pt); i++)
		tap_pt[i] = p[(n - 1) * i / 5];
	tap_gesture = gesture;
	tap_cw = cw;
	tap_time = jiffies;
	tap_seen = true;
	spin_unlock_irqrestore(&tap_lock, flags);
	wake_up_all(&tap_wq);
}

/*
 * Publish a detected screen-off gesture to OxygenOS and emit KEY_F4 (134).
 *
 * Returns:
 *   1 - handled (reported to OxygenOS or intentionally suppressed by state)
 *   0 - OxygenOS userspace has not armed /proc/touchpanel/; caller may fall back
 */
int oplus_touch_report_gesture(struct input_dev *dev, int oplus_gesture,
			       const struct oplus_tp_point *pts, int n, bool cw)
{
	unsigned long flags;
	bool armed, indep_set, master, blocked, dtap_wanted, allowed;
	u32 bits;

	if (!dev || oplus_gesture <= 0)
		return 0;

	spin_lock_irqsave(&gesture_state_lock, flags);
	armed = gs_snap.oplus_armed;
	indep_set = gs_snap.indep_set;
	master = gs_snap.master;
	blocked = gs_snap.blocked;
	dtap_wanted = gs_snap.dtap_wanted;
	bits = gs_snap.indep_bits;
	spin_unlock_irqrestore(&gesture_state_lock, flags);

	if (!armed)
		return 0;

	if (!master || blocked) {
		pr_info("suppress gesture %d (master=%d blocked=%d)\n",
			oplus_gesture, master, blocked);
		return 1;
	}

	if (!indep_set) {
		allowed = (oplus_gesture == OPLUS_GESTURE_DOUBLE_TAP) ||
			  !!(OPLUS_DRAW_MASK & BIT(oplus_gesture));
	} else if (oplus_gesture == OPLUS_GESTURE_DOUBLE_TAP) {
		allowed = dtap_wanted;
	} else if (oplus_gesture == OPLUS_GESTURE_SINGLE_TAP) {
		allowed = !!(bits & BIT(OPLUS_GESTURE_SINGLE_TAP));
	} else {
		/*
		 * OxygenOS 16 OplusGestureUI only writes BIT(DOUBLE_TAP) (or BIT(16)
		 * on AOD) to node 21 and filters drawn gestures in userspace against
		 * blackactionDatebase.db, so allow drawn gestures whenever master is on.
		 */
		allowed = !!(OPLUS_DRAW_MASK & BIT(oplus_gesture));
	}

	if (!allowed) {
		pr_info("suppress gesture %d (disabled in indep=0x%x)\n",
			oplus_gesture, bits);
		return 1;
	}

	tap_publish(oplus_gesture, pts, n, cw);
	pr_info("report gesture %d via KEY_F4\n", oplus_gesture);
	input_report_key(dev, KEY_F4, 1);
	input_sync(dev);
	input_report_key(dev, KEY_F4, 0);
	input_sync(dev);
	return 1;
}
EXPORT_SYMBOL_GPL(oplus_touch_report_gesture);

static bool tap_fresh(int *gesture)
{
	unsigned long flags;
	bool fresh;

	spin_lock_irqsave(&tap_lock, flags);
	fresh = tap_seen && time_before(jiffies, tap_time + TAP_FRESH);
	*gesture = tap_gesture;
	spin_unlock_irqrestore(&tap_lock, flags);
	return fresh;
}

/* OnePlus format: type, six x:y points, clockwise, panel id. Empty if stale. */
static int coordinate_show(char *buf, size_t len)
{
	struct oplus_tp_point p[6];
	unsigned long flags;
	bool cw;
	int g = 0;

	if (!tap_fresh(&g))
		wait_event_interruptible_timeout(tap_wq, tap_fresh(&g), TAP_WAIT);
	if (!tap_fresh(&g))
		return 0;
	spin_lock_irqsave(&tap_lock, flags);
	memcpy(p, tap_pt, sizeof(p));
	g = tap_gesture;
	cw = tap_cw;
	spin_unlock_irqrestore(&tap_lock, flags);
	return scnprintf(buf, len, "%u,%d:%d,%d:%d,%d:%d,%d:%d,%d:%d,%d:%d,%u,%u\n", g,
			 p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y,
			 p[3].x, p[3].y, p[4].x, p[4].y, p[5].x, p[5].y,
			 cw, 0);
}

/* ----------------------------------------------------------------- proc glue -- */
static size_t br_show(enum br_id id, char *buf)
{
	size_t n = 0;
	int i;

	switch (id) {
	case N_GAME:
		return scnprintf(buf, BR_MAX, "%d, high_frame_support:%d, high_frame_value:%d\n",
				 br.noise_level, 1, br.high_frame_value);
	case N_DTAP:
		return scnprintf(buf, BR_MAX, "%d\n", br.gesture_cfg);
	case N_DTAP_INDEP:
		return scnprintf(buf, BR_MAX, "%x\n", br.dtap_indep);
	case N_GESTURES:
		return scnprintf(buf, BR_MAX, "%lu,\n", OPLUS_GESTURE_SUPPORT_MASK);
	case N_DEBUG:
		return scnprintf(buf, BR_MAX, "%d", br.debug_level);
	case N_PALM:
		return scnprintf(buf, BR_MAX, "%d", br.palm_to_sleep);
	case N_PALM_SUPPORT:
		return scnprintf(buf, BR_MAX, "1\n");
	case N_GLOVE:
		return scnprintf(buf, BR_MAX, "%d:%lld\n", br.glove, br.glove_count);
	case N_SCENE:
		for (i = 0; i < ARRAY_SIZE(scene_keys); i++)
			n += scnprintf(buf + n, BR_MAX - n, "%s:%d\n", scene_keys[i], br.scene[i]);
		return n;
	case N_GRIP_DEF:
		return 0;
	default:
		return scnprintf(buf, BR_MAX, "%s\n", br_last[id][0] ? br_last[id] : "0");
	}
}

static ssize_t br_read(struct file *file, char __user *ubuf, size_t count, loff_t *ppos)
{
	const enum br_id id = (uintptr_t)file->private_data;
	char *buf;
	size_t n;
	ssize_t ret;

	buf = kzalloc(BR_MAX, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;
	if (id == N_COORD) {
		n = coordinate_show(buf, BR_MAX);
	} else {
		mutex_lock(&br_lock);
		n = br_show(id, buf);
		mutex_unlock(&br_lock);
	}
	ret = simple_read_from_buffer(ubuf, count, ppos, buf, n);
	kfree(buf);
	return ret;
}

static ssize_t br_write(struct file *file, const char __user *ubuf, size_t count, loff_t *ppos)
{
	const enum br_id id = (uintptr_t)file->private_data;
	char buf[BR_MAX], *s;
	size_t n = min(count, sizeof(buf) - 1);

	if (copy_from_user(buf, ubuf, n))
		return -EFAULT;
	buf[n] = '\0';
	s = strim(buf);

	mutex_lock(&br_lock);
	if (strcmp(br_last[id], s))
		pr_info("node %d %s <- \"%s\"\n", br_nodes[id].id, br_nodes[id].name, s);
	strscpy(br_last[id], s, sizeof(br_last[id]));
	br_store(id, s);
	mutex_unlock(&br_lock);
	return count;
}

static int br_open(struct inode *inode, struct file *file)
{
	file->private_data = pde_data(inode);
	return 0;
}

static const struct proc_ops br_fops = {
	.proc_open  = br_open,
	.proc_read  = br_read,
	.proc_write = br_write,
	.proc_lseek = default_llseek,
};

/* ----------------------------------------------------------- /proc/devinfo/tp -- */
static DEFINE_MUTEX(tp_info_lock);
static char tp_version[32] = "unknown";
static char tp_vendor[32] = "unknown";
static struct proc_dir_entry *devinfo_dir;
static struct proc_dir_entry *devinfo_tp_entry;

void oplus_touch_set_tp_info(const char *version, const char *vendor)
{
	mutex_lock(&tp_info_lock);
	if (version && version[0])
		strscpy(tp_version, version, sizeof(tp_version));
	if (vendor && vendor[0])
		strscpy(tp_vendor, vendor, sizeof(tp_vendor));
	mutex_unlock(&tp_info_lock);
	pr_info("devinfo/tp -> version=%s vendor=%s\n", tp_version, tp_vendor);
}
EXPORT_SYMBOL_GPL(oplus_touch_set_tp_info);

static int devinfo_tp_show(struct seq_file *m, void *v)
{
	mutex_lock(&tp_info_lock);
	seq_printf(m, "Device version:\t\t%s\nDevice manufacture:\t\t%s\n",
		   tp_version, tp_vendor);
	mutex_unlock(&tp_info_lock);
	return 0;
}

static int devinfo_tp_open(struct inode *inode, struct file *file)
{
	return single_open(file, devinfo_tp_show, NULL);
}

static const struct proc_ops devinfo_tp_fops = {
	.proc_open    = devinfo_tp_open,
	.proc_read    = seq_read,
	.proc_lseek   = seq_lseek,
	.proc_release = single_release,
};

static struct proc_dir_entry *tp_dir;

int oplus_touch_init(void)
{
	int i;

	if (tp_dir)
		return 0;

	tp_dir = proc_mkdir("touchpanel", NULL);
	if (!tp_dir) {
		pr_err("failed to create /proc/touchpanel\n");
		return -ENOMEM;
	}
	for (i = 0; i < N_COUNT; i++) {
		if (!proc_create_data(br_nodes[i].name, br_nodes[i].mode,
				      tp_dir, &br_fops, (void *)(uintptr_t)i)) {
			pr_err("failed to create /proc/touchpanel/%s\n", br_nodes[i].name);
			remove_proc_subtree("touchpanel", NULL);
			tp_dir = NULL;
			return -ENOMEM;
		}
	}

	devinfo_dir = proc_mkdir("devinfo", NULL);
	if (devinfo_dir)
		devinfo_tp_entry = proc_create("tp", 0444, devinfo_dir, &devinfo_tp_fops);

	pr_info("created %d /proc/touchpanel nodes (support mask=0x%lx)\n",
		N_COUNT, OPLUS_GESTURE_SUPPORT_MASK);
	return 0;
}

void oplus_touch_exit(void)
{
	if (devinfo_tp_entry) {
		proc_remove(devinfo_tp_entry);
		devinfo_tp_entry = NULL;
	}
	if (devinfo_dir) {
		proc_remove(devinfo_dir);
		devinfo_dir = NULL;
	}
	if (tp_dir) {
		remove_proc_subtree("touchpanel", NULL);
		tp_dir = NULL;
	}
}
