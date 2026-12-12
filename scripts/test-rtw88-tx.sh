#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n '/^struct rtw_sdio_tx_data {/,/^};/p' "$1/sdio.h" > "$dir/tx-functions.h"
for fn in get_tx_data drop_tx_skb purge_tx_queues tx_skb_prepare tx_write indicate_tx_status process_tx_queue 8723bs_reschedule_tx tx_handler; do
    sed -n "/^static .*rtw_sdio_${fn}(/,/^}/p" "$1/sdio.c" >> "$dir/tx-functions.h"
done
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-tx.c" -o "$dir/test"
"$dir/test"
