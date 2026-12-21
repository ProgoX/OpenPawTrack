/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Run the USB device only while a cable is plugged in.
 * An enabled USB device keeps the 32 MHz crystal running, even without a cable.
 * The board code enables USB at boot; here it is switched off again on battery.
 */
#include <hal/nrf_power.h>
#include <zephyr/logging/log.h>
#include <zephyr/usb/usbd.h>
#include "app.h"

LOG_MODULE_REGISTER(usb_power, LOG_LEVEL_INF);

static bool vbus_present(void)
{
	return nrf_power_usbregstatus_vbusdet_get(NRF_POWER);
}

static void usb_set(struct usbd_context *const ctx, bool on)
{
	int err = on ? usbd_enable(ctx) : usbd_disable(ctx);

	if (err && err != -EALREADY) {
		LOG_ERR("USB %s failed: %d", on ? "enable" : "disable", err);
	}
}

static void usb_msg_cb(struct usbd_context *const ctx, const struct usbd_msg *const msg)
{
	if (msg->type == USBD_MSG_VBUS_READY) {
		usb_set(ctx, true);
	} else if (msg->type == USBD_MSG_VBUS_REMOVED) {
		usb_set(ctx, false);
	}
}

int usb_power_init(void)
{
	STRUCT_SECTION_FOREACH(usbd_context, ctx) {
		int err = usbd_msg_register_cb(ctx, usb_msg_cb);

		if (err) {
			LOG_ERR("USB callback: %d", err); /* USB stays on, the console keeps working */
			return err;
		}
		if (!vbus_present()) {
			usb_set(ctx, false);
		}
	}
	return 0;
}
