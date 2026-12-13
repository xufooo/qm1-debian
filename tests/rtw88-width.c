// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdio.h>
typedef unsigned char u8;
struct rtw_efuse { struct { unsigned bw; } hw_cap; };
struct rtw_dev { struct rtw_efuse efuse; int bus; };
enum { RTW_CHANNEL_WIDTH_20, RTW_CHANNEL_WIDTH_40 };
#define RTW_HCI_TYPE_SDIO 1
#define rtw_hci_type(d) ((d)->bus)
#define BIT(n) (1U << (n))
#define GENMASK(h,l) ((BIT((h)+1)-1) & ~(BIT(l)-1))
#define u8_get_bits(x,m) (((x)&(m)) >> __builtin_ctz(m))
#include "width.h"
int main(void)
{
	u8 map[512] = {0};
	for (int bus = 0; bus < 2; bus++)
		for (int v = 0; v < 256; v++) {
			struct rtw_dev dev = { .bus = bus };
			map[0x1fb] = v;
			configure(&dev, map);
			assert(dev.efuse.hw_cap.bw ==
			       ((bus && (v & 0x30) == 0x20) ? 1U : 3U));
		}
	puts("512 channel width cases passed");
}
