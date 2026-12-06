#!/bin/bash
# Runs the sakiyomi evaluation (every configuration, one process each) and
# writes a markdown report. Usage (from src/):
#   bazelisk build -c opt //evaluation/sakiyomi:sakiyomi_eval
#   evaluation/sakiyomi/run_eval.sh [report.md] [configs...]
# Default configurations: off cont all all_notopic all_ai.
# all_ai needs a llama-server with the small model: set SAKIYOMI_SMALL_LM_PORT;
# without it (or if the server does not answer) that configuration is skipped.
set -euo pipefail
cd "$(dirname "$0")/../.."
BIN=${SAKIYOMI_EVAL_BIN:-bazel-bin/evaluation/sakiyomi/sakiyomi_eval}
SET=evaluation/sakiyomi/data/eval_set.tsv
REPORT=${1:-sakiyomi_eval_report.md}
shift || true
CONFIGS=${*:-off cont all all_s5 all_notopic all_ai}
RAW=$(mktemp)
EXTRA=${SAKIYOMI_EVAL_EXTRA:-}
SKIPPED=""
KEEP=""
for c in $CONFIGS; do
  if [ "$c" = all_ai ]; then
    if [ -z "${SAKIYOMI_SMALL_LM_PORT:-}" ]; then
      SKIPPED="all_ai (no small model server)"
      continue
    fi
    EXTRA="$EXTRA --small_lm_port=$SAKIYOMI_SMALL_LM_PORT"
  fi
  KEEP="$KEEP $c"
done
CONFIGS=$KEEP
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
prof=$(mktemp -d)
"$BIN" --eval_set="$SET" --profile="$prof" --config=all --pass=words \
  --out="$RAW" $EXTRA >/dev/null
rm -rf "$prof"
# Conversion accuracy (Zenz off), plain Mozkey vs sakiyomi. The own set is in
# the repository; the AJIMEE-Bench set (CC BY-SA 3.0, not vendored) is used
# only when SAKIYOMI_AJIMEE_SET points to a TSV made by make_conv_set.py.
CONV_OWN=evaluation/sakiyomi/data/conv_set.tsv
CONV_GIB=evaluation/sakiyomi/data/conv_gibberish.tsv
CONV_COL=evaluation/sakiyomi/data/conv_colloquial.tsv
CONV_AI=evaluation/sakiyomi/data/conv_ai.tsv
for c in off all all_live1 all_live2 all_live3; do
  prof=$(mktemp -d)
  "$BIN" --pass=conv --config="$c" --conv_set="$CONV_OWN" --conv_name=own \
    --profile="$prof" --out="$RAW" $EXTRA >/dev/null
  rm -rf "$prof"
  prof=$(mktemp -d)
  "$BIN" --pass=conv --config="$c" --conv_set="$CONV_GIB" --conv_name=gibberish \
    --profile="$prof" --out="$RAW" $EXTRA >/dev/null
  rm -rf "$prof"
  prof=$(mktemp -d)
  "$BIN" --pass=conv --config="$c" --conv_set="$CONV_COL" --conv_name=colloquial \
    --profile="$prof" --out="$RAW" $EXTRA >/dev/null
  rm -rf "$prof"
  prof=$(mktemp -d)
  "$BIN" --pass=conv --config="$c" --conv_set="$CONV_AI" --conv_name=ai \
    --profile="$prof" --out="$RAW" $EXTRA >/dev/null
  rm -rf "$prof"
  if [ -n "${SAKIYOMI_AJIMEE_SET:-}" ] && [ -s "${SAKIYOMI_AJIMEE_SET}" ]; then
    prof=$(mktemp -d)
    "$BIN" --pass=conv --config="$c" --conv_set="$SAKIYOMI_AJIMEE_SET" \
      --conv_name=ajimee --profile="$prof" --out="$RAW" $EXTRA >/dev/null
    rm -rf "$prof"
  fi
done
# Personal learning: the odd-numbered conversations are measured (a) cold,
# (b) after the even-numbered ones were typed first (same people, other
# sentences: "after a few days"), (c) after the same ones were typed once
# (an upper bound: repeating yourself).
if [ "${SAKIYOMI_EVAL_LEARN:-1}" = 1 ]; then
  for c in off all; do
    for mode in "odd_cold none" "odd_after_even even" "odd_repeat same"; do
      set -- $mode
      for p in observe take; do
        prof=$(mktemp -d)
        "$BIN" --eval_set="$SET" --profile="$prof" --config="$c" --pass="$p" \
          --measure=odd --warmup="$2" --tag="$1" --out="$RAW" $EXTRA >/dev/null
        rm -rf "$prof"
      done
    done
  done
fi
prof=$(mktemp -d)
"$BIN" --eval_set="$SET" --profile="$prof" --config=all --pass=typo \
  --out="$RAW" $EXTRA >/dev/null
rm -rf "$prof"
prof=$(mktemp -d)
"$BIN" --eval_set="$SET" --profile="$prof" --config=all --pass=homo \
  --out="$RAW" $EXTRA >/dev/null
rm -rf "$prof"
# Dropped-particle sweep: the converter's noun -> verb transition discount
# (see SAKIYOMI.md), conversion sets only, configuration all.
SWEEP=$(mktemp)
CONV_TRAIN=evaluation/sakiyomi/data/conv_colloquial_train.tsv
for d in ${SAKIYOMI_NV_DELTAS:-800}; do
 for np in ${SAKIYOMI_NN_PENALTIES:-0 800 1600 2400 3200}; do
  for spec in "own:$CONV_OWN" "gibberish:$CONV_GIB" "colloquial_test:$CONV_COL" \
              "colloquial_train:$CONV_TRAIN" "ajimee:${SAKIYOMI_AJIMEE_SET:-}"; do
    name=${spec%%:*}; file=${spec#*:}
    [ -n "$file" ] && [ -s "$file" ] || continue
    prof=$(mktemp -d)
    "$BIN" --pass=conv --config=all --conv_set="$file" --conv_name="$name" \
      --nv_delta="$d" --nn_penalty="$np" --profile="$prof" $EXTRA 2>/dev/null \
      | grep "pass=conv " | sed "s/^SAKIYOMI_CONV /delta=$d-$np /" >> "$SWEEP"
    rm -rf "$prof"
  done
 done
done
python3 -I evaluation/sakiyomi/make_report.py "$RAW" > "$REPORT"
[ -n "$SKIPPED" ] && echo "Skipped: $SKIPPED" >> "$REPORT"
{
  echo
  echo "### Dropped-particle discount sweep (configuration all)"
  echo
  echo "| discount | set | n | exact % | CER % |"
  echo "|---|---|---|---|---|"
  sed -E 's/^delta=([0-9-]+) config=[^ ]* pass=conv set=([^ ]*) n=([0-9]+) exact=([0-9.]+) live_exact=[0-9.]* cer=([0-9.]+).*/| \1 | \2 | \3 | \4 | \5 |/' "$SWEEP"
} >> "$REPORT"
rm -f "$SWEEP"
cat "$REPORT"
rm -f "$RAW"
