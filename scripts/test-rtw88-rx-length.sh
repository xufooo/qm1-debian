#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n "/^static void rtw_sdio_rx_isr(/,/^}/p" "$1/sdio.c" >"$dir/isr.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-rx-length.c" -o "$dir/test"
"$dir/test"
