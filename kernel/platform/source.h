/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef Y2_SOURCE_H
#define Y2_SOURCE_H
#include <linux/types.h>
/* USB owns the PHY and serializes classification against gadget lifecycle.
 * A successful begin holds that ownership until end, including on IO error. */
int y2_usb_bc11_begin(void);
int y2_usb_bc11_end(bool data_source);
void y2_usb_source_invalidate(void);
int y2_usb_charge_allocation(void);
/* True once the USB controller has seen a host bus reset (OTG B_PERIPHERAL) for
 * the present source. A wall charger or power bank never resets the bus, so only
 * the innioasis,usb-budget-source path (Y1, which runs no BC1.1) consults this,
 * to tell a PC port from a dumb charger. Cleared by y2_usb_source_invalidate(). */
bool y2_usb_host_reset_seen(void);
#endif
