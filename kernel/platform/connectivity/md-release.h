/* SPDX-License-Identifier: GPL-2.0-only */
/* Derived from Copyright (C) 2011-2014 MediaTek Inc., mtk_ccci_helper.c
 * internal_md_power_down(): how the vendor turns off a modem that is never booted.
 * MD1 asks the SPM for the 26 MHz source by itself (R13_MD_SRCCLKENI). Only cutting its power
 * leaves the request LK's MD1 raised, and system sleep then keeps the crystal running (F87:
 * 48 mA asleep on a player without radio firmware). Its own power controllers take it back.
 * MD1 has power and has never run while this runs. */
#ifndef Y2_MD_RELEASE_H
#define Y2_MD_RELEASE_H
#include "../spm-policy.h"
#define Y2_MD_TOPSM		0x20030000U
#define Y2_MD_TOPSM_2G		0x23010000U
#define Y2_MD_TDD		0x24000000U
#define Y2_MD_TDD_HALTED	1U
#define Y2_TOPSM_TMR_PWR0	0x018U
#define Y2_TOPSM_TMR_PWR1	0x01cU
#define Y2_TOPSM_PWR_CON	0x800U
#define Y2_TOPSM_PLL_MASK	0x830U
#define Y2_TOPSM_REQ_MASK	0x8b0U
#define Y2_TOPSM_2G_DOMAINS	5U

/* The five 2G/HSPA power domains off, then their timers. */
static inline void y2_md_release_2g(const struct y2_spm_io *io)
{
	const unsigned con = Y2_MD_TOPSM_2G + Y2_TOPSM_PWR_CON;
	unsigned i;
	for (i = 0; i < Y2_TOPSM_2G_DOMAINS; i++) y2_spm_update(io, con + 4*i, 0x44, 0x44);
	for (i = 0; i < Y2_TOPSM_2G_DOMAINS; i++) {
		y2_spm_update(io, con + 4*i, 0x80, 0);
		io->write(io->context, con + 4*i, 0x200);
	}
	io->write(io->context, Y2_MD_TOPSM + Y2_TOPSM_REQ_MASK, ~0U);
	io->write(io->context, Y2_MD_TOPSM_2G + Y2_TOPSM_TMR_PWR0, 0);
	io->write(io->context, Y2_MD_TOPSM_2G + Y2_TOPSM_TMR_PWR1, 0);
	for (i = 0; i < Y2_TOPSM_2G_DOMAINS; i++) y2_spm_update(io, con + 4*i, 0x44, 0);
}
/* The vendor waits for the TDD halt without end; here a missing answer is returned after
 * y2_spm_poll()'s 10 ms and the rest still runs, as every later write is independent of it. */
static inline int y2_md_release(const struct y2_spm_io *io)
{
	const unsigned md = Y2_MD_TOPSM, g2 = Y2_MD_TOPSM_2G;
	int ret;
	y2_md_release_2g(io);
	io->write(io->context, Y2_MD_TDD, 1); /* 16 bits wide: the caller's IO knows */
	ret = y2_spm_poll(io, Y2_MD_TDD, Y2_MD_TDD_HALTED, Y2_MD_TDD_HALTED);
	/* The analog front end's PLL requests. */
	y2_spm_update(io, md + Y2_TOPSM_PWR_CON, 0x90, 0x90);
	y2_spm_update(io, md + Y2_TOPSM_PLL_MASK, 0xffff0000, 0xffff0000);
	y2_spm_update(io, md + Y2_TOPSM_PLL_MASK + 4, 0xff, 0xff);
	y2_spm_update(io, g2 + Y2_TOPSM_PLL_MASK, ~0U, ~0U);
	y2_spm_update(io, g2 + Y2_TOPSM_PLL_MASK + 4, 0xf, 0xf);
	/* The modem's processor, and every request still unmasked. */
	io->write(io->context, md + Y2_TOPSM_REQ_MASK, ~0U);
	io->write(io->context, md + Y2_TOPSM_TMR_PWR0, 0);
	io->write(io->context, md + Y2_TOPSM_PWR_CON, 0x0005229a);
	io->write(io->context, md + Y2_TOPSM_PLL_MASK, ~0U);
	io->write(io->context, md + Y2_TOPSM_PLL_MASK + 4, ~0U);
	io->write(io->context, g2 + Y2_TOPSM_REQ_MASK, ~0U);
	io->write(io->context, g2 + Y2_TOPSM_PLL_MASK, ~0U);
	io->write(io->context, g2 + Y2_TOPSM_PLL_MASK + 4, ~0U);
	return ret;
}
#endif
