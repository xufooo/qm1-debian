// SPDX-License-Identifier: GPL-2.0
/* The PM null may be consumed on successful submission, before flush. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef _Atomic int atomic_t;
#define atomic_read atomic_load
#define atomic_set atomic_store
static int atomic_cmpxchg(atomic_t *p, int old, int new)
{
	atomic_compare_exchange_strong(p, &old, new);
	return old;
}

enum { RTW_FLAG_RUNNING, RTW_FLAG_SCANNING };
enum {
	IEEE80211_TX_CTL_REQ_TX_STATUS = 1,
	IEEE80211_TX_INTFL_OFFCHAN_TX_OK = 4,
	IEEE80211_FCTL_PM = 4096,
	NL80211_IFTYPE_STATION = 1,
};
struct ieee80211_hdr { uint16_t frame_control; };
struct ieee80211_vif { int type; void *drv_priv; };
struct ieee80211_tx_info { struct { struct ieee80211_vif *vif; } control; int flags; };
struct sk_buff { struct ieee80211_tx_info info; void *data; };
struct rtw_dev {
	struct { atomic_t pm_state; } scan_info;
	int mutex;
	unsigned flags[1];
	bool target;
};
struct ieee80211_hw { struct rtw_dev *priv; };
struct ieee80211_tx_control { void *sta; };
struct rtw_tx_pkt_info { int q; };
struct rtw_vif { int q; };

static int error, sleeps, kicks, stop_at_write, locked;

#define BIT(n) (1U << (n))
#define READ_ONCE(x) (x)
#define test_bit(b, x) ((*(x) & BIT(b)) != 0)
#define cpu_to_le16(x) (x)
#define ieee80211_is_any_nullfunc(f) (((f) & 252) == 72 || ((f) & 252) == 200)
#define IEEE80211_SKB_CB(skb) (&(skb)->info)
#define rtw_is_8723bs(d) ((d)->target)
#define mutex_lock(m) do { assert(!locked); locked = 1; } while (0)
#define mutex_unlock(m) do { assert(locked); locked = 0; } while (0)
#define rtw_core_scan_start(d, v, m, h) do { (void)(v); (void)(m); *(d)->flags |= BIT(RTW_FLAG_SCANNING); } while (0)
#define rtw_core_scan_complete(d, v, h) do { (void)(v); *(d)->flags &= ~BIT(RTW_FLAG_SCANNING); } while (0)
#define rtw_tx_pkt_info_update(d, p, s, b) do { (void)(p); (void)(s); } while (0)
#define rtw_err(...) ((void)0)
#define rtw_hci_tx_kick_off(d) kicks++
#define rtw_leave_lps_deep(d) ((void)0)
#define rtw_hci_flush_queues(d, q, b) ((void)(q), (void)vif)
#define rtw_mac_flush_queues(d, q, b) ((void)0)
#define usleep_range(a, b) do { assert(!locked && (a) == 4000 && (b) == 5000); sleeps++; } while (0)
#define ieee80211_free_txskb(hw, s) free(s)

static int rtw_hci_tx_write(struct rtw_dev *d, struct rtw_tx_pkt_info *i, struct sk_buff *s)
{
	(void)i;
	if (stop_at_write)
		atomic_set(&d->scan_info.pm_state, 0);
	if (!error)
		free(s);
	return error;
}

#include "scan-pm.h"

int main(void)
{
	int enabled = 0;

	assert(rtw_scan_pm_guard && RTW_SCAN_PM_OFF == 0);
	for (unsigned v = 0; v < BIT(16); v++) {
		struct rtw_dev d = { .flags = {1}, .target = !!(v & BIT(0)) };
		struct ieee80211_hw hw = { &d };
		struct ieee80211_vif vif = { !!(v & BIT(1)), NULL };
		struct ieee80211_vif txv = { !!(v & BIT(2)), NULL };
		struct ieee80211_tx_control ctl = { NULL };
		struct ieee80211_hdr h = { (v & BIT(3) ? IEEE80211_FCTL_PM : 0) |
			(v & BIT(4) ? (v & BIT(5) ? 72 : 200) : 136) };
		bool drop = v & BIT(9);
		int count = 1 + !!(v & BIT(10));

		rtw_scan_pm_guard = !!(v & BIT(6));
		error = !!(v & BIT(7));
		stop_at_write = !!(v & BIT(8));
		rtw_ops_sw_scan_start(&hw, &vif, NULL);
		sleeps = kicks = 0;
		for (int j = 0; j < count; j++) {
			struct sk_buff *s = calloc(1, sizeof(*s));
			assert(s);
			s->data = &h;
			s->info.control.vif = (v & BIT(11)) ? NULL : &txv;
			s->info.flags = (v & BIT(12) ? IEEE80211_TX_CTL_REQ_TX_STATUS : 0) |
				(v & BIT(13) ? IEEE80211_TX_INTFL_OFFCHAN_TX_OK : 0);
			rtw_tx(&d, &ctl, s);
		}
		assert(kicks == (error ? 0 : count));
		if (v & BIT(14))
			rtw_ops_sw_scan_complete(&hw, &vif);
		if (v & BIT(15))
			*d.flags &= ~BIT(RTW_FLAG_RUNNING);
		rtw_ops_flush(&hw, NULL, 15, drop);
		rtw_ops_flush(&hw, NULL, 15, false);

		/* Only subtype and the number of enqueues may vary. */
		bool expect = (v & ~(BIT(5) | BIT(10))) == 0x305f;
		assert(sleeps == expect);
		enabled += expect;
		rtw_ops_sw_scan_complete(&hw, &vif);
		assert(!atomic_read(&d.scan_info.pm_state) && !locked);
	}
	assert(enabled == 4);
	puts("8723BS scan: all 65536 PM-null and flush cases passed");
}
