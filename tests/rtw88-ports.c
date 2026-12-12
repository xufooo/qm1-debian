// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
typedef unsigned u32;
typedef unsigned char u8;
typedef int atomic_t;
struct rtw_sdio { atomic_t free_pg_low, free_pg_normal, free_pg_high; };
struct rtw_dev { struct rtw_sdio *priv; int target; };
#define rtw_warn(d,...) ((void)(d))
#define rtw_is_8723bs(d) ((d)->target)
#define FIELD_PREP(mask,value) ((value) << 13)
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define fallthrough __attribute__((fallthrough))
#include "ports.h"
int main(void)
{
	struct rtw_sdio bus = {6,5,4};
	struct rtw_dev d = {&bus,0};
	unsigned ports[] = {6,6,5,5,4,7,4,4};
	assert(RTK_MAX_TX_QUEUE_NUM == sizeof(ports)/sizeof(*ports));
	for (int target=0;target<2;target++) {
		d.target=target;
#ifndef BASELINE
		if (target) {
			ports[RTW_TX_QUEUE_VO]=4;
			ports[RTW_TX_QUEUE_MGMT]=4;
		}
#endif
		for (unsigned q=0;q<RTK_MAX_TX_QUEUE_NUM;q++) {
			for (unsigned n=1;n<=8192;n++)
				assert(rtw_sdio_get_tx_addr(&d,n,q)==ports[q]*8192+(n+3)/4);
			if (target)
				assert((unsigned)*rtw_sdio_8723bs_free_txpg(&d,q)==
				       (q==RTW_TX_QUEUE_MGMT ? 4 : ports[q]));
		}
	}
	printf("8723BS VO port %u, credit pool %d\n",ports[RTW_TX_QUEUE_VO],
	       *rtw_sdio_8723bs_free_txpg(&d,RTW_TX_QUEUE_VO));
}
