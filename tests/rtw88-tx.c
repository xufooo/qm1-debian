// SPDX-License-Identifier: GPL-2.0
// Exercise the actual SDIO preparation, completion and retry loop with mock I/O.
#include <stdbool.h>
#include <assert.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>

typedef unsigned char u8;
typedef unsigned short u16;
enum rtw_tx_queue_type { DATA, RTW_TX_QUEUE_MGMT, RTW_TX_QUEUE_HI0, RTK_MAX_TX_QUEUE_NUM };
struct ieee80211_tx_info { unsigned flags; struct { u8 status_driver_data[16]; } status; };
struct ieee80211_hw { int unused; };
struct sk_buff { u8 *data, *start; struct ieee80211_tx_info info; struct sk_buff *next; };
struct rtw_chip_info { int tx_pkt_desc_sz; };
struct rtw_sdio { bool running; struct sk_buff *tx_queue[3]; };
struct rtw_dev { struct rtw_sdio *priv; struct rtw_chip_info *chip; struct ieee80211_hw *hw; };
struct work_struct { int unused; };
struct rtw_sdio_work_data { struct work_struct work; struct rtw_dev *rtwdev; };
struct rtw_tx_pkt_info { u8 offset, sn, qsel; };
static int error, writes, drops, sent, retries, wakes, wrong, dirty;
static bool target = true;
#define RTW_SDIO_DATA_PTR_ALIGN 8
#define RTW_SDIO_TX_RETRY_DELAY 1
#define ALIGN(v,n) (((v)+(n)-1)&~((unsigned long)(n)-1))
#define IEEE80211_TX_CTL_REQ_TX_STATUS 1
#define IEEE80211_TX_CTL_NO_ACK 2
#define IEEE80211_TX_STAT_NOACK_TRANSMITTED 4
#define IEEE80211_TX_STAT_ACK 8
#define IEEE80211_SKB_CB(s) (&(s)->info)
#define BUILD_BUG_ON(x) _Static_assert(!(x),"size")
#define rtw_is_8723bs(d) ((void)(d), target)
#define skb_push(s,n) ((s)->data -= (n))
#define skb_pull(s,n) ((s)->data += (n))
#define rtw_sdio_get_tx_qsel(d,s,q) (q)
#define rtw_tx_fill_tx_desc(d,p,s) ((void)0)
#define rtw_tx_fill_txdesc_checksum(d,p,s) ((void)0)
#define rtw_tx_queue_mapping(s) DATA
#define skb_get_queue_mapping(s) 0
#define rtw_tx_bmc_use_hiq(d,s) false
#define rtw_tx_ac_to_hwq(m) DATA
#define rtw_sdio_8723bs_stop_tx_queue(d,q,m) ((void)(m))
#define rtw_sdio_8723bs_wake_tx_queue(d,q,m) ((void)(m),wakes++)
#define ieee80211_tx_info_clear_status(i) memset(&(i)->status,0,sizeof((i)->status))
#define ieee80211_free_txskb(h,s) ((void)(h),finish(s,true))
#define ieee80211_tx_status_irqsafe(h,s) ((void)(h),finish(s,false))
#define rtw_tx_report_enqueue(d,s,n) do {assert((n)==12); finish(s,false);} while (0)
#define rtw_sdio_write_port(d,s,q) (writes++, error)
#define container_of(ptr,type,field) ((type *)(ptr))
#define to_delayed_work(x) (x)
#define scoped_guard(type,p) if (true)
#define rtw_fw_feature_check(f,b) true
#define rtw_sdio_deep_ps_leave(d) ((void)0)
#define queue_delayed_work(wq,w,n) do { (void)rtwsdio; (void)(w); (void)(n); retries++; } while (0)
#define skb_queue_empty(q) (!*(q))
static void skb_queue_head(struct sk_buff **q, struct sk_buff *s)
{
	s->next = *q;
	*q = s;
}
static void skb_queue_tail(struct sk_buff **q, struct sk_buff *s)
{
	if (*q) q = &(*q)->next;
	assert(!*q);
	skb_queue_head(q,s);
}
static struct sk_buff *skb_dequeue(struct sk_buff **q)
{
	struct sk_buff *s = *q;
	if (s) *q = s->next;
	return s;
}
static void finish(struct sk_buff *s, bool drop)
{
	if (s->data != s->start) wrong++;
	if (drop) drops++; else sent++;
}
#include "tx-functions.h"

static struct rtw_sdio bus = {.running=true};
static struct rtw_chip_info chip = {40};
static struct rtw_dev dev = {&bus,&chip,NULL};
static struct rtw_sdio_work_data worker = {.rtwdev=&dev};
static void submit(struct sk_buff *s, u8 *start, int flags)
{
	struct rtw_tx_pkt_info pkt = {.offset=40, .sn=12};
	*s = (struct sk_buff){.data=start, .start=start, .info.flags=flags};
	memset(start-48,0xa5,48);
	assert(!rtw_sdio_tx_write(&dev,&pkt,s));
	assert(!((unsigned long)s->data % 8));
	assert(s->data + pkt.offset == start);
	for (u8 *p=s->data+40; p<start; p++) if (*p) dirty++;
}
int main(void)
{
	_Alignas(8) u8 a[128], b[128];
	struct sk_buff x, y;
	for (int i=0; i<8; i++) {
		for (int mode=0; mode<3; mode++) {
			submit(&x,a+48+i,mode);
			rtw_sdio_tx_handler(&worker.work);
		}
		submit(&x,a+48+i,0);
		rtw_sdio_purge_tx_queues(&dev);
	}
	assert(sent==24 && drops==8);
	for (int i=0; i<2; i++) {
		submit(&x,a+51,1);
		error=i ? -ENOMEM : -EBUSY;
		retries=writes=0;
		rtw_sdio_tx_handler(&worker.work);
		assert(writes==1 && retries==1 && bus.tx_queue[0]==&x);
		error=0;
		rtw_sdio_tx_handler(&worker.work);
		assert(!bus.tx_queue[0]);
	}
	submit(&x,a+51,1);
	submit(&y,b+54,0);
	error=-EIO;
	writes=drops=wakes=retries=0;
	rtw_sdio_tx_handler(&worker.work);
	printf("EIO attempts=%d, misplaced headers=%d, nonzero padding bytes=%d\n",writes,wrong,dirty);
#ifdef BASELINE
	assert(writes==1000 && wrong && dirty && bus.tx_queue[0]==&x);
#else
	assert(writes==1 && drops==1 && wakes==1 && retries==1 && bus.tx_queue[0]==&y);
	error=0;
	rtw_sdio_tx_handler(&worker.work);
	assert(!bus.tx_queue[0] && sent==27 && !wrong && !dirty);
#endif
}
