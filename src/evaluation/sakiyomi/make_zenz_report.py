#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Markdown report for run_zenz_eval.sh (Zenz on vs off)."""

import sys
from collections import defaultdict

LABEL = {
    "all": "Zenz off (default settings)",
    "zenz": "Zenz on (180 ms timeout)",
    "zenz_notopic": "Zenz on, no topic hint",
    "off_zenz": "Zenz on, sakiyomi helpers off",
}


def parse(path):
  rows = []
  try:
    lines = open(path, encoding="utf-8").read().splitlines()
  except OSError:
    return rows
  for line in lines:
    f = dict(p.split("=", 1) for p in line.split(" ") if "=" in p)
    if "config" in f:
      rows.append(f)
  return rows


def main():
  rows = parse(sys.argv[1])
  out = ["### Zenz on / off (conversion sets, no learning)\n"]
  out.append("live = the text shown after the last key (what Enter commits; "
             "with Zenz this includes the correction). exact = Space "
             "conversion (Mozc's own list). CER = character error rate.\n")
  out.append("| set | configuration | cases | live exact % | live CER n/a | "
             "Space exact % | Space CER % |")
  out.append("|---|---|---|---|---|---|---|")
  convs = [r for r in rows if r.get("pass") == "conv"]
  for r in convs:
    out.append("| %s | %s | %s | %s | | %s | %s |" % (
        r["set"], LABEL.get(r["config"], r["config"]), r["n"],
        r["live_exact"], r["exact"], r["cer"]))
  out.append("")
  out.append("Zenz request statistics (llama-server on a 2-CPU GitHub runner):\n")
  out.append("| set | configuration | requests | ok | timeouts | errors | "
             "median ms | p95 ms |")
  out.append("|---|---|---|---|---|---|---|---|")
  for r in rows:
    if r.get("pass") == "zenzstat":
      out.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (
          r["set"], LABEL.get(r["config"], r["config"]), r["requests"],
          r["ok"], r["timeouts"], r["errors"], r["lat_med_ms"],
          r["lat_p95_ms"]))
  out.append("")
  out.append("What happened to the correction at the last key (cases per "
             "reason; `applied` = Zenz changed the text):\n")
  reasons = defaultdict(lambda: defaultdict(int))
  for r in rows:
    if r.get("pass") == "zenzreason" and r["config"] == "zenz":
      reasons[r["set"]][r["reason"]] += int(r["n"])
  out.append("| set | reasons |")
  out.append("|---|---|")
  for s, d in reasons.items():
    out.append("| %s | %s |" % (s, ", ".join(
        "%s=%d" % kv for kv in sorted(d.items(), key=lambda x: -x[1]))))
  out.append("")
  try:
    flines = [l.split("\t") for l in open(sys.argv[1], encoding="utf-8")
              if l.startswith("fail\t")]
  except OSError:
    flines = []
  shown = [f for f in flines if len(f) >= 8 and f[1] == "reported"]
  if shown:
    out.append("The reported sentences (expected / Space result / live):\n")
    out.append("| config | expected | Space | live | Zenz outcome |")
    out.append("|---|---|---|---|---|")
    for f in shown:
      out.append("| %s | %s | %s | %s | %s |" % (
          f[2], f[5], f[6], f[7].strip(), f[8].strip() if len(f) > 8 else ""))
    out.append("")
  sweep = []
  for arg in sys.argv[2:]:
    tmo, path = arg.split("=", 1)
    sweep.append((tmo, parse(path)))
  if sweep:
    out.append("Timeout sweep (Zenz on, live exact % / requests that timed out):\n")
    sets = []
    for r in sweep[0][1]:
      if r.get("pass") == "conv" and r["set"] not in sets:
        sets.append(r["set"])
    out.append("| timeout ms | " + " | ".join(sets) + " | median ms | p95 ms |")
    out.append("|---|" + "---|" * (len(sets) + 2))
    for tmo, srows in sweep:
      live = {r["set"]: r["live_exact"] for r in srows if r.get("pass") == "conv"}
      stat = {r["set"]: r for r in srows if r.get("pass") == "zenzstat"}
      cells = []
      lat = []
      for s in sets:
        z = stat.get(s, {})
        cells.append("%s / %s" % (live.get(s, ""), z.get("timeouts", "")))
        if z:
          lat.append((float(z["lat_med_ms"]), float(z["lat_p95_ms"])))
      med = sorted(x[0] for x in lat)[len(lat) // 2] if lat else ""
      p95 = max(x[1] for x in lat) if lat else ""
      out.append("| %s | %s | %s | %s |" % (tmo, " | ".join(cells), med, p95))
  print("\n".join(out))


if __name__ == "__main__":
  main()
