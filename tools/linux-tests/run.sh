#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${TMPDIR:-/tmp}/onx-linux-tests"
mkdir -p "$OUT"
CFLAGS=(-std=gnu11 -O0 -g -Wall -Wextra -Werror \
  -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare \
  -Wno-discarded-qualifiers -Wno-pointer-sign -Wno-misleading-indentation)
if [[ "${SANITIZE:-0}" == "1" ]]; then
  CFLAGS+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi
if grep -rnE 'onn-test\.h|onn_test_get_object' "$ROOT/src" "$ROOT/include" \
     --include='*.[ch]' --exclude-dir=tests --exclude=onn-test.h --exclude=onn.c; then
  echo "test-only ONN access used outside src/tests" >&2
  exit 1
fi
cc "${CFLAGS[@]}" \
  -I"$(dirname "$0")/include" -I"$ROOT/include" -I"$ROOT/src/onp" \
  -I"$(dirname "$0")/support" -I"$ROOT/src/ont" -I"$ROOT/src/ont/g2d-disp-lcd" \
  -I"$ROOT/src/ont/magic3/u-watch" -I"$ROOT/src/onl/display-st7789" \
  -I"$ROOT/src/onl/nrf52/magic3" \
  -Donp_init=onp_test_init -Donp_loop=onp_test_loop \
  -Donp_send_observe=onp_test_send_observe \
  -Donp_send_object=onp_test_send_object \
  -c "$ROOT/src/onp/onp.c" -o "$OUT/onp-test.o"
cc "${CFLAGS[@]}" \
  -I"$(dirname "$0")/include" -I"$ROOT/include" -I"$ROOT/src/onp" \
  -I"$(dirname "$0")/support" -I"$ROOT/src/ont" -I"$ROOT/src/ont/g2d-disp-lcd" \
  -I"$ROOT/src/ont/magic3/u-watch" -I"$ROOT/src/onl/display-st7789" \
  -I"$ROOT/src/onl/nrf52/magic3" \
  "$ROOT/src/lib/lib.c" \
  "$ROOT/src/lib/list.c" \
  "$ROOT/src/lib/properties.c" \
  "$ROOT/src/lib/value.c" \
  "$ROOT/src/lib/database.c" \
  "$ROOT/src/lib/chunkbuf.c" \
  "$ROOT/src/lib/tests.c" \
  "$ROOT/src/tests/test-list.c" \
  "$ROOT/src/tests/test-properties.c" \
  "$ROOT/src/tests/test-value.c" \
  "$ROOT/src/tests/test-database.c" \
  "$ROOT/src/tests/database-storage-test.c" \
  "$ROOT/src/tests/test-chunkbuf.c" \
  "$ROOT/src/onn/onn.c" \
  "$ROOT/src/onn/onn-obs.c" \
  "$ROOT/src/onn/onn-txn.c" \
  "$ROOT/src/onp/logic-evaluators.c" \
  "$ROOT/src/onr/rules.c" \
  "$ROOT/src/tests/test-onn.c" \
  "$ROOT/src/tests/test-onp.c" \
  "$ROOT/src/tests/test-helpers.c" \
  "$ROOT/src/ont/para-evaluators.c" \
  "$ROOT/src/ont/para-merge.c" \
  "$ROOT/src/ont/user/user-2d-change.c" \
  "$ROOT/src/ont/user/user-2d-para-edit.c" \
  "$ROOT/src/ont/user/responses.c" \
  "$ROOT/src/tests/test-rules.c" \
  "$ROOT/src/tests/test-para-editor.c" \
  "$ROOT/src/tests/test-ui-state.c" \
  "$(dirname "$0")/support/host-platform.c" \
  "$(dirname "$0")/support/host-onp.c" \
  "$(dirname "$0")/support/main.c" \
  "$OUT/onp-test.o" \
  -lm -o "$OUT/onx-tests"
exec "$OUT/onx-tests"
