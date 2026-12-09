#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

compile_and_run() {
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -g -pthread "$@" \
        -I"$root/tests/shim" -I"$root" \
        "-DPS3_LOG_DIRECTORY=\"$tmp/logs\"" -DPS3_LOG_MAX_BYTES=16384 \
        "$root/log.c" "$root/tests/log_test.c" -Wl,--wrap=malloc -o "$tmp/log-test"
    "$tmp/log-test"
}

compile_and_run
compile_and_run -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie
