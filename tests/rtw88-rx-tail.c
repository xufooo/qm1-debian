// SPDX-License-Identifier: GPL-2.0
// Exercise the patched driver functions with synthetic SDIO buffers.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint32_t u32;
struct rtw_sdio {
	int rx_tail_saved, rx_tail_lost, rx_overflow_samples, rx_error_samples, rx_read_errors;
};
struct rtw_chip_info { u32 rx_pkt_desc_sz, rxff_size; };
struct rtw_dev { struct rtw_sdio *priv; const struct rtw_chip_info *chip; };
struct sk_buff { u8 *head, *data; };
struct ieee80211_rx_status { int dummy; };
struct rtw_rx_pkt_stat { u32 pkt_len, drv_info_sz, shift; };
static struct rtw_sdio stats;
static const struct rtw_chip_info chip = {24, 16384};
static struct rtw_dev dev = {&stats, &chip};
static u8 fifo[16384];
static unsigned calls, fail_mask, live, delivered, reads;
static bool target = true, debug;
static int ioerr;
static u32 value;
static char logbuf[256];

#define unlikely(x) (x)
#define ALIGN(n,a) (((n)+(a)-1)&~((a)-1))
#define RTW_SDIO_DATA_PTR_ALIGN 8
#define dev_warn_ratelimited(...) ((void)0)
#define rtw_is_8723bs(d) (target)
#define atomic_inc(p) (++*(p))
#define atomic_read(p) (*(p))
#define sdio_align_size(f,n) ((void)rtwsdio, ALIGN(n,512))
#define skb_copy_header(dst,src) ((void)0)
#define skb_reserve(s,n) ((s)->data += (n))
#define rtw_sdio_read_port(d,p,n) (memcpy(p, fifo, n), ioerr)
#define rtw_sdio_rx_valid(d,p,n,h) ((n) >= (h) && (p)[0] && (h)+(p)[0]*10u+(p)[1] <= (n))
#define rtw_rx_query_rx_desc(d,p,s,r) (*(s)=(struct rtw_rx_pkt_stat){(p)[0]*10u,(p)[1],0},0)

static struct sk_buff *dev_alloc_skb(size_t n)
{
	if ((1u << ++calls) & fail_mask)
		return NULL;
	struct sk_buff *s = malloc(sizeof(*s));
	s->data = s->head = malloc(n);
	live++;
	return s;
}

static void dev_kfree_skb_any(struct sk_buff *s)
{
	free(s->head);
	free(s);
	assert(live);
	live--;
}

static void consume(struct sk_buff *s, u32 offset, struct rtw_rx_pkt_stat *p)
{
	delivered++;
	for (u32 i = 0; i < p->pkt_len; ++i)
		assert(s->data[offset+i] == delivered);
	dev_kfree_skb_any(s);
}
#define rtw_sdio_rx_skb(d,s,o,p,r) ((void)(r),consume(s,o,p))

#define rtw_sdio_use_direct_io(d,a) ((a) == REG_SDIO_HISR)
#define rtw_sdio_to_io_address(d,a,b) ((a) + 42)
#define rtw_sdio_bus_claim_needed(s) ((void)(s), false)
#define sdio_claim_host(f) ((void)0)
#define sdio_release_host(f) ((void)0)
#define rtw_sdio_readl(d,a,e) (reads++, *(e)=ioerr, value)
#define rtw_sdio_indirect_read32 rtw_sdio_readl
#define rtw_warn(...) ((void)0)
#define RTW_DBG_RX_HEALTH 0x00100000u
#define READ_ONCE(x) (debug ? RTW_DBG_RX_HEALTH : 0u)
#define REG_SDIO_HISR 0x18
#define REG_SDIO_HISR_RXFOVW 32
#define REG_SDIO_HISR_RXERR 8
#define REG_HT_CRC32_CNT_11N 0xf90
#define U32_MAX UINT32_MAX
#define BIT_MASK_HT_CRC_OK 0xffffu
#define BIT_MASK_HT_CRC_ERR 0xffff0000u
#define u32_get_bits(v,m) (((v)&(m))/((m)&-(m)))
#define dev_info(d,...) snprintf(logbuf,sizeof(logbuf),__VA_ARGS__)

#include "rx-functions.h"

static void run(u32 len, unsigned faults, int rc, unsigned count,
		unsigned allocs, int saved, int lost)
{
	stats = (struct rtw_sdio){0};
	calls = delivered = 0;
	fail_mask = faults;
	assert(rtw_sdio_rxfifo_recv(&dev, len) == rc);
	assert(!live && delivered == count && calls == allocs);
	assert(stats.rx_tail_saved == saved && stats.rx_tail_lost == lost);
}

static u32 frame(u32 start, u8 units, u8 info, u8 id)
{
	start = ALIGN(start, 8);
	fifo[start] = units;
	fifo[start+1] = info;
	memset(fifo+start+24+info, id, units*10);
	return start+24+info+units*10;
}

int main(void)
{
	u32 a = frame(0, 140, 32, 1);
	u32 b = frame(a, 9, 0, 2);
	u32 c = frame(b, 6, 0, 3);
	run(a, 0, 0, 1, 1, 0, 0);
	run(c, 0, 0, 3, 3, 0, 0);
	run(c, 2, -ENOMEM, 0, 1, 0, 0);
	run(16385, 0, -EMSGSIZE, 0, 0, 0, 0);
	ioerr = -EIO;
	run(c, 0, -EIO, 0, 1, 0, 0);
	ioerr = 0;
	target = false;
	run(c, 4, 0, 1, 2, 0, 0);
	target = true;
#ifdef BASELINE
	(void)debug; (void)logbuf; (void)rtw_sdio_read32;
	run(c, 4, 0, 1, 2, 0, 0);
	puts("Confirmed baseline loss of two trailing entries");
#else
	run(c, 4, 0, 3, 4, 1, 0);
	run(c, 8, 0, 3, 4, 1, 0);
	run(c, 12, 0, 1, 3, 0, 1);
	run(c-1, 4, -EINVAL, 2, 4, 1, 0);
	a = frame(0, 4, 0, 1);
	run(frame(a, 4, 0, 2), 4, 0, 1, 2, 0, 1);
	run(frame(a, 8, 0, 2), 4, 0, 1, 2, 0, 1);
	value = 40;
	assert(rtw_sdio_read32(&dev, REG_SDIO_HISR) == 40);
	debug = true;
	rtw_sdio_read32(&dev, REG_SDIO_HISR);
	value = U32_MAX;
	rtw_sdio_read32(&dev, REG_SDIO_HISR);
	ioerr = -EIO;
	rtw_sdio_read32(&dev, REG_HT_CRC32_CNT_11N);
	assert(!*logbuf);
	ioerr = 0;
	value = (7u << 16) | 83;
	rtw_sdio_read32(&dev, REG_HT_CRC32_CNT_11N);
	assert(reads == 5);
	assert(!strcmp(logbuf, "rx_health ht_ok=83 ht_err=7 ovf_samples=1 err_samples=1 read_err=2 tail_saved=0 tail_lost=1\n"));
	puts("RX split and status tests passed");
#endif
}
