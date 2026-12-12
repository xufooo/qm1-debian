// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
struct rtw_sdio {
	u32 *rx_pair;
	u32 rx_pair_matches, rx_pair_repeat;
	int rx_pair_failed, sdio_func;
};
struct chip { u32 rx_pkt_desc_sz, rxff_size; };
static const struct chip rtl = {24, 16384};
static struct rtw_sdio bus;
struct rtw_dev {
	int target, flags, legacy;
	const struct chip *chip;
	void *priv;
};
static u32 rtw_sdio_rx_pair, rtw_debug_mask;
static u32 paired_status, paired_size, pair_reads, enabled, warnings;
static int io_error;
#define READ_ONCE(x) (x)
#define RTW_DBG_RX_HEALTH (1U << 20)
#define U32_MAX UINT32_MAX
#define le32_to_cpu(x) (x)
#define rtw_sdio_to_bus_offset(d,a) (a)
#define dev_info(d,...) enabled++
#define dev_warn(d,...) warnings++
static int sdio_memcpy_fromio(int func, u32 *dst, u32 addr, u32 count)
{
	assert(func == 0 && addr == 0x18 && count == 8);
	pair_reads++;
	if (io_error)
		return -1;
	dst[0] = paired_status;
	dst[1] = paired_size;
	return 0;
}
#define rtw_is_8723bs(d) ((d)->target)
#define rtw_chip_wcpu_8051(d) ((d)->legacy)
#define test_bit(bit, flags) (flags)
#define REG_SDIO_RX0_REQ_LEN 0x1c
#define REG_SDIO_HISR 0x18
#define REG_SDIO_HISR_RX_REQUEST 1
#define SZ_64K 65536
static u32 raw, received, status;
static int narrow, wide, checks, calls;
static u32 read_reg(int addr)
{
	if (addr == REG_SDIO_HISR) {
		checks++;
		return status;
	}
	assert(addr == REG_SDIO_RX0_REQ_LEN);
	wide++;
	return raw;
}
#define rtw_read32(d, addr) read_reg(addr)
#define rtw_read16(d, addr) (narrow++, raw & 0xffff)
static int rtw_sdio_rxfifo_recv(struct rtw_dev *d, u32 len)
{
	received = len;
	calls++;
	return d->legacy && len > 16384;
}
#include "isr.h"
static void run(int target, int power, int legacy, u32 word, u32 expected)
{
	struct rtw_dev d = {target, power, legacy, &rtl, &bus};
	raw = word;
	received = narrow = wide = checks = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(received == expected);
	assert(narrow == (legacy && !(target && power)));
	assert(wide == !narrow);
	assert(calls == !!expected);
	assert(checks == (legacy && expected && expected <= 16384));
}
static void test_pair(void)
{
	struct rtw_dev d = {1, 1, 1, &rtl, &bus};
	u32 pair[2], next;

	bus.rx_pair = pair;
	status = 1;
	raw = 0xdead0040;
	paired_size = 0xbeef0040;
	paired_status = 1 | 0x20;
	/* Hardware, diagnostic and allocation gates. */
	for (int i = 0; i < 128; i++) {
		rtw_sdio_rx_pair = i & 3;
		d.target = !!(i & 4);
		d.flags = !!(i & 8);
		rtw_debug_mask = i & 16 ? RTW_DBG_RX_HEALTH : 0;
		bus.rx_pair = i & 32 ? pair : NULL;
		bus.rx_pair_failed = !!(i & 64);
		pair_reads = 0;
		assert(rtw_sdio_next_rx(&d, 64, &next) == status);
		assert(pair_reads == (i == 45 || i == 46));
		assert(next == (pair_reads ? 64U : 0U));
	}
	bus.rx_pair_failed = 0;
	bus.rx_pair_matches = 0;
	rtw_debug_mask = 0;
	rtw_sdio_rx_pair = 1;
	paired_status = 0; /* new request between observations */
	assert(rtw_sdio_next_rx(&d, 64, &next) == 1 && !next);
	assert(!bus.rx_pair_matches && !bus.rx_pair_failed);
	paired_status = 0x21;
	for (u32 i = 0; i < RTW_SDIO_PAIR_MIN + 8; i++) {
		checks = wide = 0;
		assert(rtw_sdio_next_rx(&d, 64, &next) == 1 && next == 64);
		assert(checks == 1 && wide == 1);
	}
	assert(enabled == 1 && bus.rx_pair_matches == RTW_SDIO_PAIR_MIN);
	rtw_sdio_rx_pair = 2;
	checks = wide = 0;
	for (u32 n = 0; n < 65536; n++) {
		paired_size = (n << 16) | 64;
		assert(rtw_sdio_next_rx(&d, 64, &next) == 0x21 && next == 64);
	}
	paired_status = 0;
	assert(!rtw_sdio_next_rx(&d, 64, &next) && !next);
	assert(!checks && wide == 1024);
	/* A transient zero must trigger a fresh split read. */
	paired_status = 1;
	paired_size = 0xabcd0000;
	checks = wide = 0;
	assert(rtw_sdio_next_rx(&d, 64, &next) == 1 && !next);
	assert(!bus.rx_pair_failed && checks == 1 && !wide);
	status = 0;
	assert(!rtw_sdio_next_rx(&d, 64, &next) && !next);
	assert(!bus.rx_pair_failed);
	status = 1;
	paired_size = raw = 6458;
	assert(rtw_sdio_next_rx(&d, 64, &next) == 1 && next == 6458);
	assert(wide == 1);
	raw = 1520;
	assert(rtw_sdio_next_rx(&d, 64, &next) == 1 && !next);
	assert(bus.rx_pair_failed);
	bus.rx_pair_failed = 0;
	bus.rx_pair_repeat = 1;
	/* The normal entry read and final budget check are not folded. */
	paired_status = 1;
	raw = paired_size = 16384;
	calls = checks = wide = pair_reads = 0;
	rtw_sdio_rx_isr(&d);
	assert(calls == 4 && checks == 1 && wide == 1 && pair_reads == 3);
	for (int fail = 0; fail < 7; fail++) {
		bus.rx_pair_matches = fail < 4 ? RTW_SDIO_PAIR_MIN : 0;
		bus.rx_pair_failed = 0;
		pair_reads = 0;
		io_error = fail == 0;
		paired_status = fail == 1 ? U32_MAX : 1;
		paired_size = fail == 2 ? 23 : fail == 3 ? 16385 : 16384;
		status = fail == 4 ? 0 : fail == 5 ? U32_MAX : 1;
		raw = fail == 6 ? 640 : 16384;
		assert(rtw_sdio_next_rx(&d, 64, &next) == status && !next);
		assert(bus.rx_pair_failed && pair_reads == 1);
		assert(rtw_sdio_next_rx(&d, 64, &next) == status && !next);
		assert(pair_reads == 1);
	}
	assert(warnings == 8);
	puts("RX pair: eligibility, live recheck, OQT isolation, IRQ gating and failover passed");
}
int main(void)
{
	for (u32 n = 0; n <= 65535; n++) {
		run(1, 1, 1, (n << 16) | 6458, 6458);
		run(1, 1, 1, 0xffff0000 | n, n);
	}
	run(1, 0, 1, 0xffff0040, 64);
	run(0, 1, 1, 0xffff0040, 64);
	run(0, 1, 0, 0x10040, 0x10040);
	struct rtw_dev d = {1, 1, 1, &rtl, &bus};
	status = 1;
	raw = 16384;
	checks = wide = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(checks == 4 && wide == 4 && calls == 4);
	test_pair();
	puts("RX length, OQT isolation, HISR and drain budget passed");
}
