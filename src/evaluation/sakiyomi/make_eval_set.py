#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Turns data/eval_conversations.txt into data/eval_set.tsv.

Each sentence is split into words with fugashi + unidic-lite (BSD) and the
words are grouped into "units" (a content word with the particles / endings
that follow it), which is what a person usually types and commits in one go.
Every word gets its reading (hiragana) and the romaji keys that type it.

Output, one line per sentence (tab separated):
  conversation-id  app  sentence  units
units: "|" between units, " " between words, a word is surface/reading/keys
(keys: "romaji:kana" groups joined by ",").

Run: python3 -I src/evaluation/sakiyomi/make_eval_set.py
(needs `pip install fugashi unidic-lite`; only the developer runs it, the
generated TSV is committed.)
"""

import os
import sys

import fugashi  # pylint: disable=import-error

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "data", "eval_conversations.txt")
OUT = os.path.join(HERE, "data", "eval_set.tsv")

PUNCT_KEYS = {"。": ".", "、": ",", "？": "?", "！": "!", "?": "?", "!": "!"}

ROMAJI = {
    "あ": "a", "い": "i", "う": "u", "え": "e", "お": "o",
    "か": "ka", "き": "ki", "く": "ku", "け": "ke", "こ": "ko",
    "さ": "sa", "し": "si", "す": "su", "せ": "se", "そ": "so",
    "た": "ta", "ち": "ti", "つ": "tu", "て": "te", "と": "to",
    "な": "na", "に": "ni", "ぬ": "nu", "ね": "ne", "の": "no",
    "は": "ha", "ひ": "hi", "ふ": "hu", "へ": "he", "ほ": "ho",
    "ま": "ma", "み": "mi", "む": "mu", "め": "me", "も": "mo",
    "や": "ya", "ゆ": "yu", "よ": "yo",
    "ら": "ra", "り": "ri", "る": "ru", "れ": "re", "ろ": "ro",
    "わ": "wa", "を": "wo", "ん": "nn",
    "が": "ga", "ぎ": "gi", "ぐ": "gu", "げ": "ge", "ご": "go",
    "ざ": "za", "じ": "zi", "ず": "zu", "ぜ": "ze", "ぞ": "zo",
    "だ": "da", "ぢ": "di", "づ": "du", "で": "de", "ど": "do",
    "ば": "ba", "び": "bi", "ぶ": "bu", "べ": "be", "ぼ": "bo",
    "ぱ": "pa", "ぴ": "pi", "ぷ": "pu", "ぺ": "pe", "ぽ": "po",
    "ゔ": "vu", "ー": "-",
    "ぁ": "xa", "ぃ": "xi", "ぅ": "xu", "ぇ": "xe", "ぉ": "xo",
    "ゃ": "xya", "ゅ": "xyu", "ょ": "xyo", "ゎ": "xwa", "っ": "xtu",
}
SMALL_Y = {"ゃ": "a", "ゅ": "u", "ょ": "o"}
Y_BASE = {
    "き": "ky", "ぎ": "gy", "し": "sy", "じ": "zy", "ち": "ty", "ぢ": "dy",
    "に": "ny", "ひ": "hy", "び": "by", "ぴ": "py", "み": "my", "り": "ry",
}
SMALL_V = {"ぁ": "a", "ぃ": "i", "ぇ": "e", "ぉ": "o"}
V_BASE = {"ふ": "f", "ゔ": "v", "て": "th", "で": "dh", "う": "w"}


def to_hiragana(text):
  return "".join(
      chr(ord(c) - 0x60) if "ァ" <= c <= "ヶ" else c for c in text)


def kana_units(reading):
  """Splits a hiragana string into typing units (きゃ is one unit)."""
  out = []
  i = 0
  while i < len(reading):
    c = reading[i]
    nxt = reading[i + 1] if i + 1 < len(reading) else ""
    if nxt in SMALL_Y and c in Y_BASE:
      out.append((c + nxt, Y_BASE[c] + SMALL_Y[nxt]))
      i += 2
    elif nxt in SMALL_V and c in V_BASE:
      out.append((c + nxt, V_BASE[c] + SMALL_V[nxt]))
      i += 2
    else:
      if c not in ROMAJI:
        raise ValueError("no romaji for %r in %r" % (c, reading))
      out.append((c, ROMAJI[c]))
      i += 1
  return out


def keys_for_words(words):
  """words: [(surface, reading)] -> key groups per word.

  A group is "romaji:kana" (っ looks ahead and becomes the doubled consonant);
  groups are joined with ",". The evaluation tool types the romaji key by key
  and knows the typed reading after every group.
  """
  flat = []  # (word index, kana, romaji)
  for wi, (surface, reading) in enumerate(words):
    if surface in PUNCT_KEYS:
      flat.append((wi, surface, PUNCT_KEYS[surface]))
      continue
    for kana, romaji in kana_units(reading):
      flat.append((wi, kana, romaji))
  groups = [[] for _ in words]
  for i, (wi, kana, romaji) in enumerate(flat):
    if kana == "っ" and i + 1 < len(flat):
      nxt = flat[i + 1][2]
      if nxt and nxt[0] in "bcdfghjkmpqrstvwxyz" and not nxt.startswith("n"):
        romaji = nxt[0]
    groups[wi].append("%s:%s" % (romaji, kana))
  return [",".join(g) for g in groups]


SURU = {"し", "する", "さ", "せ", "しろ", "すれ"}
READING_FIX = {"明日": "あした"}

CONTENT = {"名詞", "代名詞", "動詞", "形容詞", "形状詞", "副詞", "連体詞",
           "接続詞", "感動詞", "接頭辞"}


def split_units(tokens):
  """tokens: [(surface, reading, pos1, pos2)] -> list of units (token lists)."""
  units = []
  prev = None
  for tok in tokens:
    surface, _, pos1, pos2 = tok
    start = False
    if surface in PUNCT_KEYS or pos1 == "補助記号":
      start = True
    elif pos1 in CONTENT:
      start = True
      if prev is not None:
        if prev[2] == "接頭辞":
          start = False
        elif pos2 == "非自立可能" and pos1 in ("動詞", "形容詞") and (
            prev[2] in ("動詞", "助詞", "助動詞") or prev[0] == "て"):
          start = False
        elif pos1 == "名詞" and prev[3] == "数詞":
          start = False  # 二時, 十分
        elif pos1 == "名詞" and prev[2] == "名詞" and len(surface) == 1:
          start = False  # 金曜日, 会議室
        elif pos1 == "動詞" and surface in SURU and prev[2] == "名詞":
          start = False  # 共有します
    elif pos1 == "接尾辞":
      start = False
    if prev is not None and (prev[0] in PUNCT_KEYS or prev[2] == "補助記号"):
      start = True
    if start or not units:
      units.append([tok])
    else:
      units[-1].append(tok)
    prev = tok
  return units


def main():
  tagger = fugashi.Tagger()
  rows = []
  conv = -1
  app = ""
  with open(SRC, encoding="utf-8") as f:
    for line in f:
      line = line.strip()
      if not line or line.startswith("#"):
        continue
      if line.startswith("=="):
        conv += 1
        app = line[2:].strip()
        continue
      tokens = []
      for w in tagger(line):
        surface = w.surface
        pos1 = w.feature.pos1 or ""
        pos2 = w.feature.pos2 or ""
        kana = w.feature.kana if hasattr(w.feature, "kana") else None
        if surface in PUNCT_KEYS:
          reading = surface
        elif surface in READING_FIX:
          reading = READING_FIX[surface]
        elif kana and kana != "*":
          reading = to_hiragana(kana)
        else:
          reading = to_hiragana(surface)
        if surface == "日" and tokens and tokens[-1][0].endswith("曜"):
          reading = "び"  # 金曜日
        tokens.append((surface, reading, pos1, pos2))
      units = split_units(tokens)
      words = [(t[0], t[1]) for t in tokens]
      keys = keys_for_words(words)
      k = 0
      unit_strs = []
      for unit in units:
        parts = []
        for t in unit:
          parts.append("%s/%s/%s" % (t[0], t[1], keys[k]))
          k += 1
        unit_strs.append(" ".join(parts))
      rows.append("%d\t%s\t%s\t%s" % (conv, app, line, "|".join(unit_strs)))
  with open(OUT, "w", encoding="utf-8") as f:
    f.write("# generated by make_eval_set.py from eval_conversations.txt\n")
    for r in rows:
      f.write(r + "\n")
  print("%d sentences, %d conversations -> %s" % (len(rows), conv + 1, OUT),
        file=sys.stderr)


if __name__ == "__main__":
  main()
