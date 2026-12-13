#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n '/^static int rtw_sdio_rxfifo_recv(/,/^}/p; /^static u32 rtw_sdio_read32(/,/^}/p' "$1/sdio.c" > "$dir/rx-functions.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-rx-tail.c" -o "$dir/test"
"$dir/test"
