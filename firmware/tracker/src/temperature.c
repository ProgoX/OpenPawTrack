/* SPDX-License-Identifier: Apache-2.0 */
/* Die temperature of the nRF52840 (protocol.md §5.5). */
#include <zephyr/drivers/sensor.h>
#include "app.h"

static const struct device *const temp = DEVICE_DT_GET(DT_NODELABEL(temp));

bool temperature_c(float *c)
{
	struct sensor_value v;

	if (!device_is_ready(temp) || sensor_sample_fetch(temp) ||
	    sensor_channel_get(temp, SENSOR_CHAN_DIE_TEMP, &v)) {
		return false;
	}
	*c = (float)v.val1 + (float)v.val2 / 1000000.0f;
	return true;
}
