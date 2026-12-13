#!/usr/bin/env bash
# The unmodified #43 builder invokes this hook in build_upstream_full.
# That call runs under "function || die"; returning 1 alone would NOT stop it.
assert_tx_probe_timeout() {
    local header=$1 value
    if ! value=$(LC_ALL=C awk '
        $1 == "#define" && $2 == "RTW_TX_PROBE_TIMEOUT_LONG" {
            n++
            if (NF != 3 || $3 !~ /^msecs_to_jiffies\([0-9]+\)$/) exit 1
            sub(/^msecs_to_jiffies\(/, "", $3)
            sub(/\)$/, "", $3)
            print $3
        }
        END { if (n != 1) exit 1 }
    ' "$header") || [[ $value != 2500 ]]; then
        echo "Invalid RTW_TX_PROBE_TIMEOUT_LONG in $header: expected one literal msecs_to_jiffies(2500)" >&2
        exit 1
    fi
    echo "PASS RTW_TX_PROBE_TIMEOUT_LONG=$value ms in $header"
}
# The existing build entry point is a separate bash process.
export -f assert_tx_probe_timeout
