#!/bin/bash
# Conversion accuracy with Zenz on / off (see SAKIYOMI.md, "Zenz health").
# Needs a llama-server with zenz-v3.2-small on 127.0.0.1:$SAKIYOMI_ZENZ_PORT
# (the CI workflow sakiyomi-zenz-eval.yaml starts it). Usage (from src/):
#   evaluation/sakiyomi/run_zenz_eval.sh report.md
set -uo pipefail
cd "$(dirname "$0")/../.."
BIN=${SAKIYOMI_EVAL_BIN:-bazel-bin/evaluation/sakiyomi/sakiyomi_eval}
REPORT=${1:-sakiyomi_zenz_report.md}
PORT=${SAKIYOMI_ZENZ_PORT:?set SAKIYOMI_ZENZ_PORT}
D=evaluation/sakiyomi/data
RAW=$(mktemp)
FAILS=$(mktemp)
SETS="own:$D/conv_set.tsv gibberish:$D/conv_gibberish.tsv colloquial_test:$D/conv_colloquial.tsv colloquial_train:$D/conv_colloquial_train.tsv reported:$D/conv_zenz_reported.tsv names:$D/conv_names.tsv ai:$D/conv_ai.tsv"
if [ -n "${SAKIYOMI_AJIMEE_SET:-}" ] && [ -s "${SAKIYOMI_AJIMEE_SET}" ]; then
  SETS="$SETS ajimee:${SAKIYOMI_AJIMEE_SET}"
fi
# Zenz off ("all"), Zenz on ("zenz"), Zenz on without the topic hint, plain
# Mozkey settings + Zenz ("off_zenz"; the converter tuning stays, see report).
for c in ${SAKIYOMI_ZENZ_CONFIGS:-all zenz zenz_notopic off_zenz}; do
  for spec in $SETS; do
    name=${spec%%:*}; file=${spec#*:}
    prof=$(mktemp -d)
    "$BIN" --pass=conv --config="$c" --conv_set="$file" --conv_name="$name" \
      --zenz_port="$PORT" --zenz_api_key="${SAKIYOMI_ZENZ_KEY:-}" --zenz_timeout_ms="${SAKIYOMI_ZENZ_TIMEOUT:-180}" \
      --profile="$prof" --out="$RAW" 2>/dev/null >/dev/null
    rm -rf "$prof"
  done
done
# Timeout sweep (configuration zenz): what a longer wait gains.
SWEEP_FILES=""
for tmo in ${SAKIYOMI_ZENZ_SWEEP:-180 300 500 800 1000}; do
  for spec in $SETS; do
    name=${spec%%:*}; file=${spec#*:}
    prof=$(mktemp -d)
    "$BIN" --pass=conv --config=zenz --conv_set="$file" --conv_name="$name" \
      --zenz_port="$PORT" --zenz_api_key="${SAKIYOMI_ZENZ_KEY:-}" --zenz_timeout_ms="$tmo" \
      --profile="$prof" --out="$RAW.t$tmo" 2>/dev/null >/dev/null
    rm -rf "$prof"
  done
  SWEEP_FILES="$SWEEP_FILES $tmo=$RAW.t$tmo"
done
python3 -I evaluation/sakiyomi/make_zenz_report.py "$RAW" $SWEEP_FILES > "$REPORT"
cat "$REPORT"
