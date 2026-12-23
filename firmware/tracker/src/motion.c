/* SPDX-License-Identifier: Apache-2.0 */
/*
 * RAK1904 (LIS3DH) in sensor slot C: motion interrupt on WB_IO3.
 *
 * The registers are written directly instead of using the Zephyr driver,
 * because the sensor may lose its supply (3V3_S) with the GNSS module and must
 * then be set up again at runtime.
 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include "app.h"
#include "activity.h"

LOG_MODULE_REGISTER(motion, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)
#define ADDR      0x18

#define REG_CTRL0     0x1E
#define REG_WHO_AM_I  0x0F
#define REG_CTRL1     0x20
#define REG_REFERENCE 0x26
#define REG_INT1_SRC  0x31
#define WHO_AM_I      0x33
#define CTRL1_10HZ_LP 0x2F   /* 10 Hz, low-power mode, X Y Z on */
/*
 * The RAK1904 ties SDO/SA0 to GND (address 0x18). The internal pull-up on that
 * pin is on after power-up (about 20 kOhm), so about 160 uA flow through it all
 * the time. SDO_PU_DISC (bit 7) cuts it; the other bits must stay 0x10.
 */
#define CTRL0_PU_OFF  0x90

#define SETTLE_MS 3000       /* ignore the sensor's own start-up transient */

static const struct device *const i2c = DEVICE_DT_GET(DT_PHANDLE(USER_NODE, motion_i2c));
static const struct gpio_dt_spec irq = GPIO_DT_SPEC_GET(USER_NODE, motion_int_gpios);

static struct gpio_callback irq_cb;
static struct k_spinlock lock;
static struct activity act;
static bool active;           /* sensor is set up and watching */
static enum motion_supply supply = MOTION_NONE;

static int reg_write(uint8_t reg, uint8_t val)
{
	return i2c_reg_write_byte(i2c, ADDR, reg, val);
}

static int configure(void)
{
	static const uint8_t setup[][2] = {
		{REG_CTRL0, CTRL0_PU_OFF},
		{REG_CTRL1, CTRL1_10HZ_LP},
		{0x21, 0x01},   /* CTRL2: high-pass filter for INT1, removes gravity */
		{0x22, 0x40},   /* CTRL3: INT1 pin shows the motion detector */
		{0x23, 0x80},   /* CTRL4: block data update, +-2 g */
		{0x24, 0x00},   /* CTRL5: not latched */
		{0x25, 0x00},   /* CTRL6: INT1 active high */
		{0x32, 0x05},   /* INT1_THS: 5 x 16 mg = 80 mg */
		{0x33, 0x00},   /* INT1_DURATION: a single sample is enough */
		{0x30, 0x2A},   /* INT1_CFG: X, Y or Z above the threshold */
	};
	uint8_t v;

	for (size_t i = 0; i < ARRAY_SIZE(setup); i++) {
		int err = reg_write(setup[i][0], setup[i][1]);

		if (err) {
			return err;
		}
	}
	return i2c_reg_read_byte(i2c, ADDR, REG_REFERENCE, &v); /* resets the filter */
}

/* The interrupt stays off for the rest of a 5-s window: one wake-up per window. */
static void arm_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	if (active) {
		gpio_pin_interrupt_configure_dt(&irq, GPIO_INT_LEVEL_ACTIVE);
	}
}
static K_WORK_DELAYABLE_DEFINE(arm_work, arm_fn);

static void motion_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	if (!active) {
		return;
	}
	K_SPINLOCK(&lock) {
		act_motion(&act, k_uptime_get());
	}
	k_work_schedule(&arm_work, K_MSEC(ACT_WINDOW_MS));
	app_on_motion();
}
static K_WORK_DEFINE(motion_work, motion_fn);

static void irq_fn(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	gpio_pin_interrupt_configure_dt(&irq, GPIO_INT_DISABLE);
	k_work_submit(&motion_work);
}

void motion_pause(void)
{
	active = false;
	gpio_pin_interrupt_configure_dt(&irq, GPIO_INT_DISABLE);
	(void)k_work_cancel_delayable(&arm_work);
}

void motion_resume(void)
{
	if (supply == MOTION_NONE) {
		return;
	}
	k_msleep(20); /* LIS3DH boot time is 5 ms */
	int err = configure();

	if (err) {
		LOG_ERR("LIS3DH setup failed: %d", err);
		return;
	}
	active = true;
	k_work_schedule(&arm_work, K_MSEC(SETTLE_MS));
}

/*
 * Find out whether the sensor keeps running when 3V3_S is off: write a
 * register, cut the rail and look whether the value is still there.
 */
int motion_init(void)
{
	uint8_t v = 0;

	act_init(&act, k_uptime_get());
	if (!device_is_ready(i2c) || !gpio_is_ready_dt(&irq)) {
		LOG_ERR("I2C or interrupt pin not ready");
		return -ENODEV;
	}
	gpio_pin_configure_dt(&irq, GPIO_INPUT);
	gpio_init_callback(&irq_cb, irq_fn, BIT(irq.pin));
	gpio_add_callback(irq.port, &irq_cb);

	gnss_rail(true);
	k_msleep(50);
	int err = i2c_reg_read_byte(i2c, ADDR, REG_WHO_AM_I, &v);

	if (!err && v == WHO_AM_I) {
		err = reg_write(REG_CTRL0, CTRL0_PU_OFF);
		if (!err) {
			err = reg_write(REG_CTRL1, CTRL1_10HZ_LP);
		}
	} else if (!err) {
		err = -ENODEV;
	}
	gnss_rail(false);
	if (err) {
		LOG_WRN("no LIS3DH found (%d): every cycle uses GPS", err);
		return 0;
	}
	k_msleep(500);
	v = 0;
	err = i2c_reg_read_byte(i2c, ADDR, REG_CTRL1, &v);
	supply = !err && v == CTRL1_10HZ_LP ? MOTION_ALWAYS_ON : MOTION_ON_3V3_S;
	LOG_INF("LIS3DH found, supply: %s", supply == MOTION_ALWAYS_ON ? "always on" : "3V3_S");
	if (supply == MOTION_ALWAYS_ON) {
		motion_resume();
	}
	return 0;
}

int motion_read_reg(uint8_t reg, uint8_t *val)
{
	return i2c_reg_read_byte(i2c, ADDR, reg, val);
}

enum motion_supply motion_supply(void)
{
	return supply;
}

bool motion_active(void)
{
	return active;
}

bool motion_is_moving(uint32_t threshold_s)
{
	bool m = true;

	if (!active) {
		return true; /* nothing is watching: assume motion and use GPS */
	}
	K_SPINLOCK(&lock) {
		m = act_is_moving(&act, k_uptime_get(), threshold_s);
	}
	return m;
}

uint16_t motion_activity(void)
{
	uint16_t c = 0;

	K_SPINLOCK(&lock) {
		c = act.counter;
	}
	return c;
}

uint16_t motion_rest_min(void)
{
	uint16_t m = 0;

	K_SPINLOCK(&lock) {
		m = act_rest_min(&act, k_uptime_get());
	}
	return m;
}
