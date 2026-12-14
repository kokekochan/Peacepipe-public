#!/usr/bin/env bash
# Load the actual Omarchy quick panel, including the preset-slot delegates
# that previously used a non-existent Button signal.
set -euo pipefail
root=${PEACEPIPE_SOURCE_DIR:-$(cd "$(dirname "$0")/../.." && pwd)}
if ! command -v omarchy >/dev/null; then
  echo "SKIP: omarchy is not installed"
  exit 77
fi
omarchy plugin validate "$root/quick"
report=$(omarchy agent look plugin "$root/quick" --set previewOpen=true)
grep -q 'screenshot:' <<<"$report"
