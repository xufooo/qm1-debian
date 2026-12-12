#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n "/^static int rtw_sdio_write_port_8723bs(/,/^}/p" "$1/sdio.c" >"$dir/credit.h"
sed -n "/^enum rtw_tx_queue_type {/,/^};/p" "$1/main.h" >"$dir/queues.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-credit.c" -o "$dir/test"
"$dir/test"
