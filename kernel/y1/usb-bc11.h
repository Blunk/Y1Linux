/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef Y1_USB_BC11_H
#define Y1_USB_BC11_H
/*
 * Innioasis Y1: D+/D- lent to the MT6323's BC1.1 comparators (docs/planning/Y1-CHARGE-MODE-PLAN.md, C2b).
 * The MUSB glue (patches-y1 0047) keeps the PHY powered, takes the gadget's pull-up off the bus and has
 * the T-PHY (0015) close stock's switch, USBPHYACR6 bit 23. A successful begin must be followed by end,
 * from the same thread; -EAGAIN from either means the pass does not count and may be repeated.
 */
int y1_musb_bc11_begin(void);
int y1_musb_bc11_end(void);

/* phy_set_mode_ext() submodes of PHY_MODE_USB_DEVICE on the T-PHY. */
#define Y1_PHY_BC11_OFF 0xbc10
#define Y1_PHY_BC11_ON 0xbc11
#endif
