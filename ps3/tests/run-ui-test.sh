#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT HUP INT TERM

python3 "$root/tools/generate-ui.py" --table "$tmp/ui_messages.h"
"${HOST_CC:-cc}" -std=c11 -Wall -Wextra -Werror -g "$@" -I"$root" -I"$tmp" \
    "$root/ui_font.c" "$root/ui_locale.c" "$root/tests/ui_test.c" -o "$tmp/ui-test"
"$tmp/ui-test"
