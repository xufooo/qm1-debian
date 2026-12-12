// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
typedef unsigned u32;
#include "queues.h"
struct rtw_sdio {
	int tx_oqt_free, tx_credit_lock, running, irq_lock;
	struct worker { int work; } *tx_handler_data;
};
struct rtw_dev { struct rtw_sdio *priv; struct chip { unsigned page_size; } *chip; };
struct sk_buff { unsigned len; };
static int checks, sleeps, oqt, sends, debits, initial, again, buserr, oqterr;
#define round_up(x,n) (((x)+(n)-1)&~((n)-1))
#define DIV_ROUND_UP(x,n) (((x)+(n)-1)/(n))
static unsigned rtw_sdio_credit_wait_us, expected_delay;
static int held, rtw_sdio_retry_before_tick, pending, kick, third;
#define scoped_guard(type,p) if ((void)(p), held)
#define delayed_work_pending(p) ((void)(p), sleeps == 2 ? kick : pending)
#define READ_ONCE(x) (x)
#define guard(type) (void)
#define mutex_unlock(p) do { (void)(p); assert(held); held = 0; } while (0)
#define mutex_lock(p) do { (void)(p); assert(!held); held = 1; } while (0)
#define rtw_sdio_check_free_txpg(d,q,n) (assert(held), (void)(n), checks++ == 0 ? initial : checks == 2 ? again : third)
#define usleep_range(a,b) do { \
	assert(!held && !oqt && !debits && !sends); \
	assert((a) == (sleeps ? 800 : expected_delay) && (b) == (a) + 200); \
	sleeps++; \
} while (0)
#define rtw_sdio_8723bs_wait_tx_oqt(d) (oqt++,oqterr)
#define rtw_sdio_write_to_port(d,s,q,a,n) ((void)(a),(void)(n),sends++,buserr)
#define atomic_inc(p) (++*(p))
#define rtw_sdio_8723bs_consume_txpg(d,q,p) do { assert((p)==13); debits++; } while (0)
#include "credit.h"
int main(void)
{
	struct chip chip = {128};
	struct worker work = {0};
	struct rtw_sdio bus = {.tx_handler_data = &work};
	struct rtw_dev d = {&bus,&chip};
	struct sk_buff skb = {1542};
	int err[] = {0, -EBUSY, -EIO, -ENOMEM};
	unsigned waits[] = {0, 199, 200, 500, 800, 1200, 1201, ~0U};
	for (int flags=0;flags<16;flags++)
	for (int r=0;r<4;r++)
	for (int w=0;w<8;w++)
	for (int q=0;q<8;q++)
	for (int i=0;i<4;i++)
	for (int j=0;j<4;j++)
	for (int k=0;k<4;k++)
	for (int l=0;l<4;l++) {
		held = 1;
		rtw_sdio_retry_before_tick = flags & 1;
		pending = flags & 2;
		kick = flags & 4;
		bus.running = flags & 8;
		third = err[r];
		rtw_sdio_credit_wait_us = waits[w];
		expected_delay = w >= 2 && w <= 5 ? waits[w] : 200;
		checks=sleeps=oqt=sends=debits=bus.tx_oqt_free=0;
		initial=err[i]; again=err[j]; oqterr=err[k]; buserr=err[l];
		int retry=q<4 && initial==-EBUSY;
		int page=retry ? again : initial;
		int extra = retry && again == -EBUSY &&
			    q == RTW_TX_QUEUE_BE && expected_delay == 200 &&
			    rtw_sdio_retry_before_tick && !pending;
		int read_again = extra && bus.running && !kick;
		if (read_again)
			page = third;
		int result=page ? page : oqterr ? oqterr : buserr;
		assert(rtw_sdio_write_port_8723bs(&d,&skb,q,0,2048)==result);
		assert(held && checks==1+retry+read_again && sleeps==retry+extra && oqt==!page);
		assert(sends==(!page && !oqterr) && debits==!result);
		assert(bus.tx_oqt_free==(sends && buserr));
	}
	puts("1048576 TX credit, kick, stop, unlocked sleep and error cases passed");
}
