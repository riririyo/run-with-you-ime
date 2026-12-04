#!/bin/bash
# Runs the sakiyomi evaluation (every configuration, one process each) and
# writes a markdown report. Usage (from src/):
#   bazelisk build -c opt //evaluation/sakiyomi:sakiyomi_eval
#   evaluation/sakiyomi/run_eval.sh [report.md] [configs...]
# Default configurations: off cont all all_notopic.
set -euo pipefail
cd "$(dirname "$0")/../.."
BIN=${SAKIYOMI_EVAL_BIN:-bazel-bin/evaluation/sakiyomi/sakiyomi_eval}
SET=evaluation/sakiyomi/data/eval_set.tsv
REPORT=${1:-sakiyomi_eval_report.md}
shift || true
CONFIGS=${*:-off cont all all_notopic}
RAW=$(mktemp)
EXTRA=${SAKIYOMI_EVAL_EXTRA:-}
for c in $CONFIGS; do
  for p in observe take; do
    prof=$(mktemp -d)
    "$BIN" --eval_set="$SET" --profile="$prof" --config="$c" --pass="$p" \
      --out="$RAW" $EXTRA >/dev/null
    rm -rf "$prof"
  done
done
for c in $CONFIGS; do
  [ "$c" = off ] && continue
  prof=$(mktemp -d)
  "$BIN" --eval_set="$SET" --profile="$prof" --config="$c" --pass=chain \
    --out="$RAW" $EXTRA >/dev/null
  rm -rf "$prof"
done
python3 -I evaluation/sakiyomi/make_report.py "$RAW" > "$REPORT"
cat "$REPORT"
rm -f "$RAW"
