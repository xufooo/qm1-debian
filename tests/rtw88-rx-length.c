// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
static bool rtw_sdio_rx_len_cmd52;
#define READ_ONCE(x) (x)
typedef uint32_t u32;
struct rtw_dev { int target, flags, legacy; };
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
	struct rtw_dev d = {target, power, legacy};
	raw = word;
	received = narrow = wide = checks = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(received == expected);
	assert(narrow == (legacy && !(target && power && !rtw_sdio_rx_len_cmd52)));
	assert(wide == !narrow);
	assert(calls == !!expected);
	assert(checks == (legacy && expected && expected <= 16384));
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
	struct rtw_dev d = {1, 1, 1};
	status = 1;
	raw = 16384;
	checks = wide = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(checks == 4 && wide == 4 && calls == 4);
	rtw_sdio_rx_len_cmd52 = true;
	checks = wide = narrow = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(checks == 4 && narrow == 4 && !wide && calls == 4);
	status = 0;
	for (u32 n = 0; n <= 65535; n++)
		run(1, 1, 1, 0xffff0000 | n, n);
	run(1, 0, 1, 0xffff0040, 64);
	run(0, 1, 1, 0xffff0040, 64);
	run(0, 1, 0, 0x10040, 0x10040);
	puts("RX length, OQT isolation, HISR and drain budget passed");
}
