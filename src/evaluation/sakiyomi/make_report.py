#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Turns the result lines of sakiyomi_eval into a short markdown report."""

import sys

NAMES = {
    "off": "off (plain Mozkey: no sakiyomi)",
    "cont": "next word only (no gray text)",
    "all": "all on (default)",
    "all_notopic": "all on, topic memory emptied before each sentence",
    "all_ai": "all on + small AI",
    "all_s5": "all on, 5 suggestions",
}


def ms(us):
  try:
    return "%.2f" % (float(us) / 1000.0)
  except ValueError:
    return us


def main():
  rows = []
  chains = {}
  words = []
  last_chain_config = None
  with open(sys.argv[1], encoding="utf-8") as f:
    for line in f:
      line = line.rstrip("\n")
      if line.startswith("word "):
        words.append(line[5:])
        continue
      if line.startswith("chain "):
        chains.setdefault(last_chain_config, []).append(line[6:])
        continue
      kv = dict(p.split("=", 1) for p in line.split() if "=" in p)
      rows.append(kv)
      if kv.get("pass") == "chain":
        last_chain_config = kv.get("config")
  obs = [r for r in rows if r.get("pass") == "observe"]
  take = [r for r in rows if r.get("pass") == "take"]
  chain = [r for r in rows if r.get("pass") == "chain"]
  out = []
  if obs:
    r0 = obs[0]
    out.append("Eval set: %s sentences, %s units, %s romaji keys.\n" %
               (r0.get("sentences"), r0.get("units"), r0.get("baseline_keys")))
    out.append("### Hit rate of the next words (observe pass, %)\n")
    out.append("Top-1 / top-3 / top-5: a correct candidate (exactly the next "
               "word(s), ending on a word boundary) among the first 1 / 3 / 5 "
               "shown (3 shown, 5 in the \"5 suggestions\" row). "
               "\"after commit\" = nothing typed yet (zero query); "
               "\"N kana\" = after N typed kana of the unit.\n")
    out.append("| configuration | after commit | 1 kana | 2 kana | 3 kana | "
               "4+ kana | gray shown | gray correct | key median ms | "
               "key p95 ms |")
    out.append("|---|---|---|---|---|---|---|---|---|---|")
    for r in obs:
      cells = []
      for p in ("zq", "p1", "p2", "p3", "p4"):
        cells.append("%s / %s / %s" % (r.get(p + "_top1"), r.get(p + "_top3"),
                                       r.get(p + "_top5")))
      out.append("| %s | %s | %s (%s%% of kana) | %s%% | %s | %s |" % (
          NAMES.get(r["config"], r["config"]), " | ".join(cells),
          r.get("gray_shown"), r.get("gray_coverage"),
          r.get("gray_precision"), ms(r.get("key_med_us")),
          ms(r.get("key_p95_us"))))
    out.append("")
  if take:
    out.append("### Keystroke saving (take pass)\n")
    out.append("KSR = 1 - (romaji keys typed + keys to take a suggestion) / "
               "(romaji keys of the whole text). Taking a \"next word\" costs "
               "1 key (Ctrl+1/2/3), a suggestion while typing rank+2 keys, "
               "accepting the gray text 1 key (Enter). Conversion keys are "
               "not counted (the same with or without sakiyomi).\n")
    out.append("| configuration | KSR % | next-word picks | suggestion picks "
               "| gray accepted | key median ms | key p95 ms |")
    out.append("|---|---|---|---|---|---|---|")
    for r in take:
      out.append("| %s | %s | %s | %s | %s | %s | %s |" % (
          NAMES.get(r["config"], r["config"]), r.get("ksr"),
          r.get("picks_zq"), r.get("picks_suggest"), r.get("gray_accepts"),
          ms(r.get("key_med_us")), ms(r.get("key_p95_us"))))
    out.append("")
  if chain:
    out.append("### Chained \"next word\" check\n")
    out.append("The first unit of each conversation is typed and committed, "
               "then the first \"next word\" candidate is taken up to 15 "
               "times. Counted: the same candidate twice in one chain (loop), "
               "a candidate already in the text (2+ characters), "
               "one-character candidates.\n")
    out.append("| configuration | chains | steps taken | loops | already in "
               "text | one character |")
    out.append("|---|---|---|---|---|---|")
    for r in chain:
      out.append("| %s | %s | %s | %s | %s | %s |" % (
          NAMES.get(r["config"], r["config"]), r.get("chains"),
          r.get("steps"), r.get("repeats"), r.get("recent"),
          r.get("single_char")))
    out.append("")
    for config, examples in chains.items():
      out.append("Examples (%s):\n" % NAMES.get(config, config))
      for e in examples[:6]:
        out.append("- " + e)
      out.append("")
  if words:
    bad = [w for w in words if not w.endswith("ok=1")]
    out.append("### Vulgar / slang words (typed in full, nothing before)\n")
    out.append("Each word is typed as romaji: live conversion and the first "
               "conversion candidate must be the kana form, and no popup "
               "(next word, suggestion, gray text) may show it before the "
               "last key. %d of %d ok.\n" % (len(words) - len(bad), len(words)))
    for w in words:
      out.append("- " + w)
    out.append("")
  print("\n".join(out))


if __name__ == "__main__":
  main()
