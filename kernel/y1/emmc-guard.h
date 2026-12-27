/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Innioasis Y1: the eMMC write guard (docs/planning/Y1-DATA-PLAN.md, stage B2). Linux sees the Y1's eMMC as one
 * disk without partitions; Y2DATA is a loop over USRDATA, so the disk has to be writable. The guard checks every
 * request to the eMMC host before it reaches the card: writes only inside the user-area windows the device tree
 * lists (each write inside one of them), no write to the boot or RPMB partitions, no erase, write protect, lock or
 * CID/CSD programming, and EXT_CSD switches only to the volatile settings Linux uses at runtime. Reads are not
 * limited. Each image carries its own list (docs/planning/Y1-RECOVERY-PLAN.md): BOOTIMG's tree USRDATA, RECOVERY
 * and MISC; RECOVERY's tree USRDATA, BOOTIMG, ANDROID and MISC. After the Y2's storage-policy.h, without its MT6582
 * modes and tuning.
 */
#ifndef Y1_EMMC_GUARD_H
#define Y1_EMMC_GUARD_H

#define Y1_EMMC_WINDOWS 4				/* the most windows a list may hold */

/*
 * The chip layout. Stock (MediaTek's msdc_get_offset) addresses the eMMC in a logical space that puts boot0, boot1
 * and RPMB before the user area, so a partition's user-area sector = scatter / 512 - (boot0 + boot1 + RPMB). Linux
 * reaches every partition by offset (no partition table), and those offsets, the device tree's windows and the
 * images' own are all the first chip's: boot0, boot1 and RPMB 2 MiB each, so Linux sector = scatter / 512 - 12288.
 * A later batch (also named H4G1d, firmware 0x05 instead of 0x86, user area 0xe9000000) has 4 MiB each, 12 MiB, and the same scatter, so its user
 * area starts 6 MiB further into stock's space: on it the host takes 12288 sectors off every user-area read and
 * write on the wire (after the guard checked the request), so mmcblk0 is the same disk on both chips, the first
 * chip's 7569408 sectors. Linux's first 12288 sectors are boot1 and RPMB there, not user area: reads of them stay
 * where they are (a refused read would reset the card from the block layer's recovery; nothing is stored there),
 * and no window lies there. Only these two layouts are known; any other (or GP partitions) gets no shift and no
 * writes.
 */
#define Y1_EMMC_DISK_SECTORS 7569408U			/* the first chip's user area, 0xe7000000 bytes */
#define Y1_EMMC_FIRST_OFFSET 12288U			/* its boot0 + boot1 + RPMB: Linux's sector 0, 6 MiB */

/* User-area sectors between Linux's sector n and the card's (n - shift) for this EXT_CSD (BOOT_SIZE_MULT [226] and
 * RPMB_SIZE_MULT [168], in 128 KiB, SEC_COUNT [212..215], gp: any general purpose partition), or -1 when the layout
 * is not one of the known two or its user area cannot hold the disk. */
static inline int y1_emmc_layout_shift(unsigned boot_mult, unsigned rpmb_mult, unsigned sectors, int gp)
{
	unsigned shift;

	if (gp)
		return -1;
	if (boot_mult == 16 && rpmb_mult == 16)		/* 2 MiB each: the first chip */
		shift = 0;
	else if (boot_mult == 32 && rpmb_mult == 32)	/* 4 MiB each: the later batch */
		shift = 256U * (2U * boot_mult + rpmb_mult) - Y1_EMMC_FIRST_OFFSET;
	else
		return -1;
	if (sectors < Y1_EMMC_DISK_SECTORS)
		return -1;
	return (int)shift;
}

/* The argument on the wire: block reads and writes of the user area moved back by the shift, those below it (no
 * user area on that chip, reads only) left; nothing else (CMD23's count, CMD6, CMD13, ...) is an address. */
static inline unsigned y1_emmc_wire_arg(unsigned opcode, unsigned arg, unsigned partition, unsigned shift)
{
	if (partition)
		return arg;
	switch (opcode) {
	case 17: case 18: case 24: case 25:
		return arg >= shift ? arg - shift : arg;
	default:
		return arg;
	}
}

struct y1_emmc_request {
	unsigned opcode, arg;
	unsigned write, blocks, blksz;			/* data phase: write 1 = to the card */
	unsigned has_data;
	unsigned has_sbc, sbc_arg;			/* CMD23 before the data command */
	unsigned partition;				/* PARTITION_ACCESS now in effect (0 = user) */
	unsigned part_config;				/* the card's PARTITION_CONFIG (boot bits) */
	unsigned blockaddr;				/* sector addressing (high capacity) */
	unsigned window_count;				/* 0: no write anywhere */
	unsigned windows[Y1_EMMC_WINDOWS][2];		/* writable user-area windows: first sector, sectors */
};

/* Blocks from sector arg lie inside the window, in 512-byte sectors of the user area; overflow-safe. */
static inline int y1_emmc_inside(unsigned arg, unsigned blocks, unsigned start, unsigned sectors)
{
	if (!blocks || arg < start)
		return 0;
	return arg - start <= sectors && blocks <= sectors - (arg - start);
}

/* The write lies inside one window; a write across two adjacent windows is refused. */
static inline int y1_emmc_write_inside(const struct y1_emmc_request *r)
{
	unsigned i;

	for (i = 0; i < r->window_count && i < Y1_EMMC_WINDOWS; i++)
		if (y1_emmc_inside(r->arg, r->blocks, r->windows[i][0], r->windows[i][1]))
			return 1;
	return 0;
}

/* The device tree's list (start, sectors pairs): one to Y1_EMMC_WINDOWS windows, none empty, none past the 32-bit
 * sector range, no two overlapping. The host refuses every write when the list is not valid. */
static inline int y1_emmc_windows_valid(const unsigned *cells, unsigned count)
{
	unsigned i, j;

	if (!count || count % 2 || count > 2 * Y1_EMMC_WINDOWS)
		return 0;
	for (i = 0; i < count; i += 2) {
		if (!cells[i + 1] || cells[i + 1] - 1 > 0xffffffffU - cells[i])
			return 0;
		for (j = 0; j < i; j += 2)		/* by last sectors, which cannot wrap */
			if (cells[i] <= cells[j] + (cells[j + 1] - 1) && cells[j] <= cells[i] + (cells[i + 1] - 1))
				return 0;
	}
	return 1;
}

/* CMD6 (SWITCH) with access "write byte" to an EXT_CSD field Linux sets at runtime. */
static inline int y1_emmc_switch_allowed(const struct y1_emmc_request *r)
{
	unsigned index = (r->arg >> 16) & 0xff, value = (r->arg >> 8) & 0xff;

	if ((r->arg & 0xff0000ffU) != 0x03000001U && (r->arg & 0xff0000ffU) != 0x03000000U)
		return 0;
	switch (index) {
	case 32: return value == 1;			/* FLUSH_CACHE */
	case 33: return value <= 1;			/* CACHE_CTRL */
	case 34: return value >= 1 && value <= 3;	/* POWER_OFF_NOTIFICATION */
	case 161: return value <= 1;			/* HPI_MGMT */
	case 175: return value <= 1;			/* ERASE_GROUP_DEF */
	case 179: return (value & ~7U) == (r->part_config & ~7U);	/* access bits only */
	case 183: return value <= 2 || value == 5 || value == 6;	/* BUS_WIDTH */
	case 185: return value <= 2;			/* HS_TIMING: legacy, HS, HS200 */
	case 187: return 1;				/* POWER_CLASS (volatile) */
	default: return 0;				/* BOOT_WP, RST_n, BKOPS, PARTITION_SETTING, ... */
	}
}

static inline int y1_emmc_request_allowed(const struct y1_emmc_request *r)
{
	if (r->has_data && r->write) {
		if ((r->opcode != 24 && r->opcode != 25) || (r->opcode == 24 && r->blocks != 1))
			return 0;
		if (r->partition || !r->blockaddr || r->blksz != 512 || !y1_emmc_write_inside(r))
			return 0;
		/* CMD23: the block count, optionally reliable write (bit 31) and the data tag (bit 29). */
		return !r->has_sbc || (r->sbc_arg & ~0xa0000000U) == r->blocks;
	}
	if (r->has_data)				/* reads: data, EXT_CSD, tuning */
		return r->opcode == 17 || r->opcode == 18 || r->opcode == 8 || r->opcode == 21;
	switch (r->opcode) {
	case 0: return r->arg == 0;			/* not boot or pre-idle */
	case 1: case 2: case 3: case 5: case 7: case 9: case 10: case 12: case 13: case 23:
		return 1;				/* identification, select, sleep, stop, status, count */
	case 6: return y1_emmc_switch_allowed(r);
	case 16: return r->arg == 512;			/* SET_BLOCKLEN */
	default: return 0;				/* erase/trim, WP, lock, program CID/CSD, gen cmd */
	}
}

#endif
