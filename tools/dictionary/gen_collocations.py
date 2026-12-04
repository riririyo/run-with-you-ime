#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Expands src/data/dictionary_oss/collocation_pairs.tsv into collocation.txt.

collocation.txt feeds the collocation rewriter (rewriter/collocation_rewriter.cc):
a line is "<left segment value><right content value>" ("猫を飼いたい"). The
rewriter looks at the candidates of two neighbouring segments and puts the pair
that is in the list first, so "いぬをかっている" gives 犬を飼っている and
"はしをつかう" can give 箸を使う. The converter sees verbs as stems, so each
verb / adjective is expanded into its stems and a few common endings.

Run from the repository root: python3 -I tools/dictionary/gen_collocations.py
The part of collocation.txt after the line SENTINEL is replaced.
"""
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PAIRS = os.path.join(ROOT, "src/data/dictionary_oss/collocation_pairs.tsv")
OUT = os.path.join(ROOT, "src/data/dictionary_oss/collocation.txt")
SENTINEL = "# sakiyomi generated below (tools/dictionary/gen_collocations.py)"

GODAN = {
    "う": ("わ", "い", "う", "え", "お", "っ"),
    "く": ("か", "き", "く", "け", "こ", "い"),
    "ぐ": ("が", "ぎ", "ぐ", "げ", "ご", "い"),
    "す": ("さ", "し", "す", "せ", "そ", "し"),
    "つ": ("た", "ち", "つ", "て", "と", "っ"),
    "ぬ": ("な", "に", "ぬ", "ね", "の", "ん"),
    "ぶ": ("ば", "び", "ぶ", "べ", "ぼ", "ん"),
    "む": ("ま", "み", "む", "め", "も", "ん"),
    "る": ("ら", "り", "る", "れ", "ろ", "っ"),
}
SPECIAL = {
    "する": ["し", "する", "すれ", "さ", "せ", "して", "した", "しない", "しよう"],
    "ある": ["あっ", "ある", "あれ", "あり", "あら", "あって", "あった"],
    "いい": ["いい", "よく", "よかっ", "よければ"],
    "来る": ["来", "来る", "来れ", "来い", "来て", "来た", "来ない", "き", "くる"],
    "行く": ["行っ", "行く", "行け", "行き", "行か", "行こ", "行って", "行った"],
    "やる": ["やっ", "やる", "やれ", "やり", "やら", "やろ", "やって", "やった"],
    "ひく": ["ひい", "ひく", "ひけ", "ひき", "ひか", "ひこ", "ひいて", "ひいた"],
    "つく": ["つい", "つく", "つけ", "つき", "つか", "つこ", "ついて", "ついた"],
    "なる": ["なっ", "なる", "なれ", "なり", "なら", "なろ", "なって", "なった"],
}


def forms(word, kind):
  if word in SPECIAL:
    return SPECIAL[word]
  if kind == "n":
    return [word]
  if kind == "v1":
    stem = word[:-1]
    return [stem, word, stem + "れ", stem + "よ", stem + "て", stem + "た",
            stem + "たい", stem + "ない", stem + "られ"]
  if kind == "v5":
    stem, end = word[:-1], word[-1]
    if end not in GODAN:
      raise ValueError(word)
    a, i, u, e, o, onbin = GODAN[end]
    te = {"っ": ("って", "った"), "い": ("いて", "いた"), "し": ("して", "した"),
          "ん": ("んで", "んだ")}[onbin]
    if end == "ぐ":
      te = ("いで", "いだ")
    return [stem + a, stem + i, stem + u, stem + e, stem + o, stem + onbin,
            stem + te[0], stem + te[1], stem + i + "たい", stem + a + "ない",
            stem + i + "ます" if False else stem + i]
  if kind == "adj":
    stem = word[:-1]
    return [word, stem + "く", stem + "かっ", stem + "けれ", stem + "くて",
            stem + "さ", stem + "そう"]
  raise ValueError(kind)


def main():
  with open(OUT, encoding="utf-8") as f:
    lines = f.read().split("\n")
  if SENTINEL in lines:
    lines = lines[:lines.index(SENTINEL)]
  while lines and not lines[-1]:
    lines.pop()
  gen = []
  seen = set(lines)
  with open(PAIRS, encoding="utf-8") as f:
    for raw in f:
      raw = raw.rstrip("\n")
      if not raw or raw.startswith("#"):
        continue
      left, word, kind = raw.split("\t")
      for form in forms(word, kind):
        entry = left + form
        if entry not in seen:
          seen.add(entry)
          gen.append(entry)
  with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(lines + [SENTINEL] + gen) + "\n")
  print("%d generated collocation entries" % len(gen), file=sys.stderr)


if __name__ == "__main__":
  main()
