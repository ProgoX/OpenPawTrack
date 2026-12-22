/* SPDX-License-Identifier: Apache-2.0 */
/* Battery voltage through the RAK4631 divider on AIN3. */
#include <zephyr/drivers/adc.h>
#include <zephyr/logging/log.h>
#include "app.h"

LOG_MODULE_REGISTER(battery, LOG_LEVEL_INF);

/* RAK4631: VBAT -> 1M / 1.5M divider -> AIN3, i.e. 2.5 / 1.5 = 1.667. RAK's example code
 * uses 1.73, which read 3.5 % high against a Fluke 87V on our board (4.106 V measured,
 * 4.25 V reported); 1.671 is the measured factor. */
#define DIVIDER_X1000 1671

static const struct adc_dt_spec ch = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);

int battery_init(void)
{
	if (!adc_is_ready_dt(&ch)) {
		return -ENODEV;
	}
	return adc_channel_setup_dt(&ch);
}

int battery_mv(void)
{
	int16_t raw;
	struct adc_sequence seq = {.buffer = &raw, .buffer_size = sizeof(raw)};

	if (adc_sequence_init_dt(&ch, &seq) || adc_read_dt(&ch, &seq)) {
		return 0;
	}
	int32_t mv = raw;

	if (adc_raw_to_millivolts_dt(&ch, &mv)) {
		return 0;
	}
	return mv * DIVIDER_X1000 / 1000;
}
