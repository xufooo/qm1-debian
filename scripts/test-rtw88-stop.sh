#!/bin/bash
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
sed -n '/^void rtw_core_stop(/,/^}/p' "$1/main.c" > "$dir/stop-function.h"
shift
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" -I"$dir" "$(dirname "$0")/../tests/rtw88-stop.c" -o "$dir/test"
"$dir/test"
