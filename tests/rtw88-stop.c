// SPDX-License-Identifier: GPL-2.0
// Model deferred C2H and TX report arrivals at each stop boundary.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

struct rtw_coex { int unused; };
struct rtw_dev;
struct ops { void (*power_off)(struct rtw_dev *); };
struct chip { const struct ops *ops; };
struct rtw_dev {
	struct rtw_coex coex;
	const struct chip *chip;
	int c2h_work, update_beacon_work;
};

static bool target, locked, stopped, disabled, pending, timer;
static unsigned events, reports, mask, step;
static void arrival(void)
{
	assert(!stopped);
	if (mask & (1u << step)) {
		events++;
		if (!disabled)
			pending = true;
	}
	if (mask & (1u << (step+4))) {
		reports++;
		timer = true;
	}
	step++;
}

static void power_off(struct rtw_dev *d)
{
	(void)d;
	assert(locked);
	arrival();
	stopped = true;
}

static void cancel(int *work)
{
	assert(!locked);
	if (!*work)
		pending = false;
	else
		arrival();
}

#define rtw_is_8723bs(d) target
#define clear_bit(...) ((void)0)
#define mutex_unlock(m) do { assert(locked); locked = false; } while (0)
#define mutex_lock(m) do { arrival(); locked = true; } while (0)
#define cancel_work_sync(w) cancel(w)
#define cancel_delayed_work_sync(w) ((void)coex)
#define disable_work_sync(w) do { assert(!disabled); disabled = true; cancel(w); } while (0)
#define enable_work(w) do { assert(disabled && stopped && !events && !reports); disabled = false; } while (0)
#define skb_queue_purge(q) do { assert(disabled && stopped && locked); events = 0; } while (0)
#define timer_delete_sync(t) do { assert(stopped); timer = false; } while (0)
#define rtw_tx_report_purge(d) do { assert(!timer && stopped); reports = 0; } while (0)
#include "stop-function.h"

int main(void)
{
	const struct ops ops = {power_off};
	const struct chip chip = {&ops};
	struct rtw_dev dev = {.chip = &chip, .update_beacon_work = 1};
	unsigned stale = 0;
	for (mask = 0; mask < 256; mask++) {
		for (int n = 0; n < 2; n++) {
			target = n;
			locked = true;
			stopped = false;
			pending = timer = false;
			step = events = reports = 0;
			arrival();
			rtw_core_stop(&dev);
			assert(locked && stopped && !disabled && step == 4);
			bool left = pending || timer || events || reports;
			if (target)
				stale += left;
			else
				assert(left == (mask != 0));
		}
	}
#ifdef BASELINE
	assert(stale == 255);
#else
	assert(stale == 0);
#endif
	printf("8723BS stop schedules with stale state: %u/256\n", stale);
}
