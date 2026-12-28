#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
failed=0
while IFS= read -r -d '' file; do
  rel="${file#"$ROOT"/}"
  case "$rel" in
    src/onn/onn.c|src/onn/onn-internal.h|src/ont/onx-u.c|src/ont/adafruit_feather_nrf52840_sense/o-moon/onx.c|src/ont/adafruit_feather_nrf52840_sense/i-remote/onx.c|src/tests/test-onn.c|src/tests/test-para-editor.c)
      ;;
    *)
      printf 'Forbidden onn_get_from_cache reference: %s\n' "$rel" >&2
      failed=1
      ;;
  esac
done < <(grep -RIlZ -E --include='*.c' --include='*.h' '(^|[^[:alnum:]_])onn_get_from_cache[[:space:]]*\(' "$ROOT/src" "$ROOT/include" || true)
if (( failed )); then
  exit 1
fi
