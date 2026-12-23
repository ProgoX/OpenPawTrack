/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Sleep current test: after 'opt steps', every rest report switches to the
 * next variant, so one variant runs in each 10-minute window between reports:
 *   window 1: no command listening
 *   window 2: no command listening, UART0 suspended
 *   window 3: everything back to normal
 */
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/poweroff.h>
#include "app.h"

LOG_MODULE_REGISTER(current_test, LOG_LEVEL_INF);

static int step = -1;   /* -1: no test */

static void uart0(bool on)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(uart0), okay)
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(uart0));
	int err = pm_device_action_run(dev, on ? PM_DEVICE_ACTION_RESUME : PM_DEVICE_ACTION_SUSPEND);

	LOG_INF("UART0 %s: %d", on ? "resumed" : "suspended", err);
#else
	ARG_UNUSED(on);
	LOG_INF("UART0 is not enabled");
#endif
}

static void off_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	LOG_INF("System OFF now");
	gnss_rail(false);
	radio_test_no_listen(true);  /* the radio goes to sleep */
	uart0(false);
	k_msleep(100);
	sys_poweroff();
}
static K_WORK_DELAYABLE_DEFINE(off_work, off_fn);

void ct_poweroff(uint32_t delay_s)
{
	k_work_schedule(&off_work, K_SECONDS(delay_s));
	LOG_INF("System OFF in %u s; wake up with the reset button", delay_s);
}

void ct_start(void)
{
	step = 0;
	LOG_INF("current test armed: the next rest reports switch the variants");
}

int ct_step(void)
{
	return step;
}

void ct_after_rest(void)
{
	if (step < 0) {
		return;
	}
	step++;
	switch (step) {
	case 1:
		radio_test_no_listen(true);
		break;
	case 2:
		uart0(false);
		break;
	default:
		uart0(true);
		radio_test_no_listen(false);
		step = -1;
		break;
	}
	LOG_INF("current test: window %d", step);
}
