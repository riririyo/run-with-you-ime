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
    "all_live1": "all on + live confidence level 1 (careful)",
    "all_live2": "all on + live confidence level 2",
    "all_live3": "all on + live confidence level 3 (strong)",
}


def ms(us):
  try:
    return "%.2f" % (float(us) / 1000.0)
  except ValueError:
    return us


TAGS = {
    "odd_cold": "cold (nothing learned)",
    "odd_after_even": "after typing the other half first (a few days of use)",
    "odd_repeat": "after typing the same text once (repeating yourself)",
}


def main():
  rows = []
  chains = {}
  words = []
  typos = []
  homos = []
  fails = []
  last_chain_config = None
  with open(sys.argv[1], encoding="utf-8") as f:
    for line in f:
      line = line.rstrip("\n")
      if line.startswith("homo "):
        homos.append(line[5:])
        continue
      if line.startswith("typo "):
        typos.append(line[5:])
        continue
      if line.startswith("word "):
        words.append(line[5:])
      if line.startswith("fail\t"):
        fails.append(line.split("\t")[1:])
        continue
      if line.startswith("chain "):
        chains.setdefault(last_chain_config, []).append(line[6:])
        continue
      kv = dict(p.split("=", 1) for p in line.split() if "=" in p)
      rows.append(kv)
      if kv.get("pass") == "chain":
        last_chain_config = kv.get("config")
  obs = [r for r in rows if r.get("pass") == "observe" and "tag" not in r]
  take = [r for r in rows if r.get("pass") == "take" and "tag" not in r]
  chain = [r for r in rows if r.get("pass") == "chain"]
  convs = [r for r in rows if r.get("pass") == "conv"]
  convcats = [r for r in rows if r.get("pass") == "convcat"]
  learn = [r for r in rows if "tag" in r]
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
  hr = [r for r in rows if r.get("pass") == "homo"]
  if hr:
    r = hr[0]
    out.append("### Homophones after a related sentence (topic)\n")
    out.append("Space conversion of a homophone, first without and then with "
               "a related sentence in the 30-minute topic memory. Target "
               "first: %s of %s without topic, %s of %s with topic; "
               "controls (usual answer must stay): %s of %s.\n" % (
                   r.get("without_topic_hit"), r.get("cases"),
                   r.get("with_topic_hit"), r.get("cases"),
                   r.get("controls_ok"), r.get("controls")))
    for h in homos:
      out.append("- " + h)
    out.append("")
  tr = [r for r in rows if r.get("pass") == "typo"]
  if tr:
    r = tr[0]
    out.append("### Automatic typo correction\n")
    out.append("%s of %s typed slips of common phrases were fixed, %s fixed "
               "wrongly; %s false corrections in %s clean sentences of the "
               "eval set. Slips in the last two characters of a phrase are "
               "left alone on purpose (a phrase that is only half typed must "
               "not be touched).\n" % (r.get("fixed"), r.get("typos"),
                                         r.get("wrong"),
                                         r.get("false_corrections"),
                                         r.get("clean_sentences")))
    for t in typos:
      out.append("- " + t)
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
  if convs:
    out.append("### Kana to kanji accuracy (Zenz off, no learning)\n")
    out.append("Each case is typed in romaji and converted with Space "
               "(first candidate of every segment). exact = the whole "
               "sentence equals an accepted answer; CER = character error "
               "rate (edit distance / reference length, lower is better); "
               "live = exact match of the live conversion shown while "
               "typing. \"own\" = hand-written targeted set in the repository; "
               "\"ajimee\" = AJIMEE-Bench (CC BY-SA 3.0, fetched in CI only).\n")
    out.append("| set | configuration | cases | exact % | CER % | live exact % | "
               "Space median ms | p95 ms |")
    out.append("|---|---|---|---|---|---|---|---|")
    for r in convs:
      out.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (
          r.get("set"), NAMES.get(r["config"], r["config"]), r.get("n"),
          r.get("exact"), r.get("cer"), r.get("live_exact"),
          ms(r.get("convert_med_us")), ms(r.get("convert_p95_us"))))
    out.append("")
    cats = sorted({(r.get("set"), r.get("cat")) for r in convcats})
    if cats:
      out.append("Per category (exact % / CER %, configuration all):\n")
      out.append("| set | category | cases | exact % | CER % |")
      out.append("|---|---|---|---|---|")
      for st, cat in cats:
        for r in convcats:
          if r.get("set") == st and r.get("cat") == cat and r.get("config") == "all":
            out.append("| %s | %s | %s | %s | %s |" % (
                st, cat, r.get("n"), r.get("exact"), r.get("cer")))
      out.append("")
    shown = [f for f in fails if len(f) >= 6 and f[1] in ("all", "all_live2")]
    if shown:
      out.append("Failures (configuration all or all_live2, first column; expected -> got):\n")
      for st in sorted({f[0] for f in shown}):
        out.append("<details><summary>%s: %d failures</summary>\n" % (
            st, len([f for f in shown if f[0] == st])))
        out.append("```")
        for f in shown:
          if f[0] == st:
            out.append("%s\t%s\t%s\t%s -> %s" % (f[1], f[2], f[3], f[4], f[5]))
        out.append("```\n</details>\n")
  if learn:
    out.append("### With personal learning on\n")
    out.append("The odd-numbered conversations (30 of 60) are measured. "
               "\"cold\": a fresh profile. \"after the other half\": the "
               "even-numbered conversations were typed first (take policy, "
               "not counted): the same kinds of topics and applications, "
               "other sentences. \"repeating\": the measured conversations "
               "were typed once before (upper bound). conv ok = the live "
               "conversion of a unit was exactly right. The first conv column "
               "counts every unit typed in full (observe pass, same units in "
               "every row); the second only the units still typed by hand in "
               "the take pass (taken suggestions remove the easy ones, so it "
               "is biased).\n")
    out.append("| configuration | state | after commit top-1 / top-3 | "
               "2 kana | gray correct | KSR % | next-word picks | conv ok % (every unit typed in full) | conv ok % (units left after picks, take pass) |")
    out.append("|---|---|---|---|---|---|---|---|---|")
    for cfg in ("off", "all"):
      for tag in ("odd_cold", "odd_after_even", "odd_repeat"):
        o = [r for r in learn if r["config"] == cfg and r["tag"] == tag
             and r["pass"] == "observe"]
        t = [r for r in learn if r["config"] == cfg and r["tag"] == tag
             and r["pass"] == "take"]
        if not o or not t:
          continue
        o, t = o[0], t[0]
        out.append("| %s | %s | %s / %s | %s / %s | %s%% | %s | %s | %s | %s |" % (
            NAMES.get(cfg, cfg), TAGS[tag], o.get("zq_top1"), o.get("zq_top3"),
            o.get("p2_top1"), o.get("p2_top3"), o.get("gray_precision"),
            t.get("ksr"), t.get("picks_zq"), o.get("conv_live_ok"),
            t.get("conv_live_ok")))
    out.append("")
  print("\n".join(out))


if __name__ == "__main__":
  main()
