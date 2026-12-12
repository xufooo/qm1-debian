#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n '/^enum rtw_tx_queue_type {/,/^};/p' "$1/main.h" >"$dir/ports.h"
sed -n '/^#define REG_SDIO_CMD_ADDR_TXFF_/p' "$1/sdio.h" >>"$dir/ports.h"
sed -n '/^static u32 rtw_sdio_get_tx_addr(/,/^}/p; /^static atomic_t \*rtw_sdio_8723bs_free_txpg(/,/^}/p' "$1/sdio.c" >>"$dir/ports.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-ports.c" -o "$dir/test"
"$dir/test"
