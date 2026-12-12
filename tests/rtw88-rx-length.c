// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <errno.h>
#include "queues.h"
typedef uint32_t u32;
struct rtw_sdio { bool tx_host_waiting; void *sdio_func; };
static struct rtw_sdio bus;
struct rtw_dev { int target, flags, legacy; struct rtw_sdio *priv; };
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define SZ_16K 16384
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
	struct rtw_dev d = {target, power, legacy, &bus};
	raw = word;
	received = narrow = wide = checks = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(received == expected);
	assert(narrow == (legacy && !(target && power)));
	assert(wide == !narrow);
	assert(calls == !!expected);
	assert(checks == (legacy && expected && expected <= 16384));
}
/* Exercise RX while a real write helper is blocked on the mock host. */
struct sk_buff { void *data; };
#define IS_ALIGNED(p, n) true
#define rtw_warn(d, ...) ((void)(d))
static bool need_claim, expect_wait;
static int claim_count, release_count, write_result;
static struct rtw_dev *test_dev;
static void sdio_claim_host(void *unused)
{
	(void)unused;
	claim_count++;
	assert(bus.tx_host_waiting == expect_wait);
	rtw_sdio_rx_isr(test_dev);
}
static void sdio_release_host(void *unused)
{
	(void)unused;
	assert(!bus.tx_host_waiting);
	release_count++;
}
static int mock_write(u32 address, void *data, size_t length)
{
	(void)address; (void)data; (void)length;
	assert(!bus.tx_host_waiting);
	return write_result;
}
#define sdio_memcpy_toio(f, a, d, l) mock_write(a, d, l)
#define rtw_sdio_bus_claim_needed(d) (need_claim)
#include "port.h"
static void contend(int target, int queue, int claim, int error, u32 size)
{
	struct rtw_dev d = {target, 1, 1, &bus};
	struct sk_buff skb = {0};
	test_dev = &d;
	need_claim = claim;
	expect_wait = target && claim && queue <= RTW_TX_QUEUE_VO;
	write_result = error;
	claim_count = release_count = wide = calls = checks = 0;
	status = 1;
	raw = size;
	assert(rtw_sdio_write_to_port(&d, &skb, queue, 0, 100) == error);
	assert(!bus.tx_host_waiting);
	assert(claim_count == claim && release_count == claim);
	u32 budget = expect_wait ? SZ_16K : SZ_64K;
	assert(calls == (int)(claim ? (budget + size - 1) / size : 0));
	assert(checks == calls);
	/* A later IRQ without a waiter must get the normal drain budget. */
	calls = checks = 0;
	rtw_sdio_rx_isr(&d);
	assert(calls == (int)((SZ_64K + size - 1) / size) && checks == calls);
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
	struct rtw_dev d = {1, 1, 1, &bus};
	status = 1;
	raw = 16384;
	checks = wide = calls = 0;
	rtw_sdio_rx_isr(&d);
	assert(checks == 4 && wide == 4 && calls == 4);
	for (int target = 0; target < 2; target++)
		for (int q = 0; q < RTK_MAX_TX_QUEUE_NUM; q++)
			for (int claim = 0; claim < 2; claim++)
				for (int fail = 0; fail < 2; fail++)
					for (u32 n = 128; n <= SZ_16K; n += 128)
						contend(target, q, claim, fail ? -EIO : 0, n);
	puts("RX length, OQT isolation, HISR and contended drain budget passed");
}
