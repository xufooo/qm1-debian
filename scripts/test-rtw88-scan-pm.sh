#!/bin/bash
# Exercise the actual PM-null enqueue and flush callbacks, not a copy.
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
{
    sed -n '/^enum rtw_scan_pm_state {/,/^};/p' "$1/main.h"
    sed -n '/^static bool rtw_scan_pm_guard[ ;]/p' "$1/mac80211.c"
    sed -n '/^static void rtw_ops_sw_scan_start(/,/^}/p; /^static void rtw_ops_sw_scan_complete(/,/^}/p; /^static void rtw_ops_flush(/,/^}/p' "$1/mac80211.c"
    sed -n '/^static bool rtw_tx_is_scan_pm(/,/^}/p; /^void rtw_tx(/,/^}/p' "$1/tx.c"
} > "$dir/scan-pm.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-scan-pm.c" -o "$dir/test"
"$dir/test"
