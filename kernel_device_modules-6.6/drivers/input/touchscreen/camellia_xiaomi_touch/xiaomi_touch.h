#ifndef __XIAOMI__TOUCH_H
#define __XIAOMI__TOUCH_H
#include <linux/device.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/wait.h>
#include <linux/types.h>
#include <linux/ioctl.h>
#include <linux/miscdevice.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/input.h>


/*CUR,DEFAULT,MIN,MAX*/
#define VALUE_TYPE_SIZE 6
#define VALUE_GRIP_SIZE 9
#define MAX_BUF_SIZE 256
enum MODE_CMD {
	SET_CUR_VALUE = 0,
	GET_CUR_VALUE,
	GET_DEF_VALUE,
	GET_MIN_VALUE,
	GET_MAX_VALUE,
	GET_MODE_VALUE,
	RESET_MODE,
	SET_LONG_VALUE,
};

enum MODE_TYPE {
	Touch_Game_Mode        = 0,
	Touch_Active_MODE      = 1,
	Touch_UP_THRESHOLD     = 2,
	Touch_Tolerance        = 3,
	Touch_Wgh_Min          = 4,
	Touch_Wgh_Max          = 5,
	Touch_Wgh_Step         = 6,
	Touch_Edge_Filter      = 7,
	Touch_Panel_Orientation = 8,
	Touch_Report_Rate      = 9,
	Touch_Fod_Enable       = 10,
	Touch_Aod_Enable       = 11,
	Touch_Resist_RF        = 12,
	Touch_Idle_Time        = 13,
	Touch_Doubletap_Mode   = 14,
	Touch_Grip_Mode        = 15,
	Touch_Mode_NUM         = 16,
};

/* OxygenOS/ColorOS screen-off gesture IDs (matches OplusScreenOffGestureManager) */
enum oplus_gesture_id {
	OPLUS_GESTURE_NONE          = 0,
	OPLUS_GESTURE_DOUBLE_TAP    = 1,
	OPLUS_GESTURE_UP_VEE        = 2,  /* V */
	OPLUS_GESTURE_DOWN_VEE      = 3,  /* ^ */
	OPLUS_GESTURE_LEFT_VEE      = 4,  /* > */
	OPLUS_GESTURE_RIGHT_VEE     = 5,  /* < */
	OPLUS_GESTURE_CIRCLE        = 6,  /* O */
	OPLUS_GESTURE_DOUBLE_SWIP   = 7,  /* || */
	OPLUS_GESTURE_LEFT_TO_RIGHT = 8,
	OPLUS_GESTURE_RIGHT_TO_LEFT = 9,
	OPLUS_GESTURE_UP_TO_DOWN    = 10,
	OPLUS_GESTURE_DOWN_TO_UP    = 11,
	OPLUS_GESTURE_M             = 12,
	OPLUS_GESTURE_W             = 13,
	OPLUS_GESTURE_SINGLE_TAP    = 16,
};

struct oplus_tp_point {
	s16 x, y;
};

struct xiaomi_touch_interface {
	int touch_mode[Touch_Mode_NUM][VALUE_TYPE_SIZE];
	int (*setModeValue)(int Mode, int value);
	int (*setModeLongValue)(int Mode, int value_len, int *value);
	int (*getModeValue)(int Mode, int value_type);
	int (*getModeAll)(int Mode, int *modevalue);
	int (*resetMode)(int Mode);
	int (*getModeCurValue)(int Mode);
	int (*p_sensor_read)(void);
	int (*p_sensor_write)(int on);
	int (*palm_sensor_read)(void);
	int (*palm_sensor_write)(int on);
	int (*gesture_set)(int on);
	int (*glove_set)(int on);
	u8 (*panel_vendor_read)(void);
	u8 (*panel_color_read)(void);
	u8 (*panel_display_read)(void);
	char (*touch_vendor_read)(void);
	int long_mode_len;
	int long_mode_value[MAX_BUF_SIZE];
};

struct xiaomi_touch {
	struct miscdevice 	misc_dev;
	struct device *dev;
	struct class *class;
	struct attribute_group attrs;
	struct mutex  mutex;
	struct mutex  palm_mutex;
	struct mutex  psensor_mutex;
	wait_queue_head_t 	wait_queue;
};

struct xiaomi_touch_pdata{
	struct xiaomi_touch *device;
	struct xiaomi_touch_interface *touch_data;
	int palm_value;
	bool palm_changed;
	int psensor_value;
	bool psensor_changed;
	const char *name;
};

struct xiaomi_touch *xiaomi_touch_dev_get(int minor);

extern struct class *get_xiaomi_touch_class(void);

extern struct device *get_xiaomi_touch_dev(void);

extern int update_palm_sensor_value(int value);

extern int update_p_sensor_value(int value);

int xiaomitouch_register_modedata(struct xiaomi_touch_interface *data);
void xiaomitouch_unregister_modedata(struct xiaomi_touch_interface *data);

/* Internal helpers used by oplus_touch.c */
int xiaomi_touch_set_mode(int mode, int value);
int xiaomi_touch_set_gesture(int enable);
int xiaomi_touch_set_glove(int enable);
int xiaomi_touch_set_palm(int enable);

/* OnePlus/OxygenOS /proc/touchpanel interface (oplus_touch.c & oplus_shape.c) */
int oplus_touch_init(void);
void oplus_touch_exit(void);
bool oplus_touch_drawn_enabled(void);
bool oplus_touch_want_singletap(void);
bool oplus_touch_want_doubletap(void);
int oplus_touch_shape(const struct oplus_tp_point *p, int n, bool *cw);
int oplus_touch_report_gesture(struct input_dev *dev, int oplus_gesture,
			       const struct oplus_tp_point *pts, int n, bool cw);
void oplus_touch_set_tp_info(const char *version, const char *vendor);

#endif
