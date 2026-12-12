#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
{
    sed -n '/^#define RTW8723B_EFUSE_PACKAGE_TYPE/p; /^#define RTW8723B_VARIANT_/p' "$1/rtw8723b.h"
    sed -n '/^static void rtw8723b_read_chip_variant(/,/^}/p' "$1/rtw8723b.c"
    echo 'static void configure(struct rtw_dev *rtwdev, u8 *phy_map) {'
    echo 'struct rtw_efuse *efuse = &rtwdev->efuse;'
    sed -n '/efuse->hw_cap.bw = BIT(/,/;/p; /rtw8723b_read_chip_variant(rtwdev, phy_map);/p' "$1/rtw8723b.c"
    echo '}'
} >"$dir/width.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-width.c" -o "$dir/test"
"$dir/test"
