#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Fails when the training text (src/data/continuation/corpus, plus an optional
--extra sentence list) shares a sentence, or a long part of one, with the
evaluation text (eval_conversations.txt, conv_cases.txt).

  check_corpus_overlap.py [--extra FILE] [--ngram 12]

A sentence is compared without punctuation. "Long part" = any run of N (default
14) characters of an evaluation sentence that also occurs in a training line.
"""
import glob
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EVAL_DIR = os.path.join(ROOT, "src/evaluation/sakiyomi/data")
CORPUS_DIR = os.path.join(ROOT, "src/data/continuation/corpus")
PUNCT = re.compile(r"[\s、。，．！？!?,.「」『』（）()・…〜~ー\-]")


def norm(s):
  return PUNCT.sub("", s)


def eval_sentences():
  out = []
  with open(os.path.join(EVAL_DIR, "eval_conversations.txt"), encoding="utf-8") as f:
    for line in f:
      line = line.strip()
      if line and not line.startswith(("#", "==")):
        out.append(line)
  with open(os.path.join(EVAL_DIR, "conv_cases.txt"), encoding="utf-8") as f:
    for line in f:
      line = line.strip()
      if not line or line.startswith(("#", "@")):
        continue
      out.extend(p for p in line.split(";")[1:] if p)
  return out


def train_lines(extra):
  for path in sorted(glob.glob(os.path.join(CORPUS_DIR, "*.txt"))):
    with open(path, encoding="utf-8") as f:
      for line in f:
        line = line.strip()
        if line and not line.startswith("#"):
          yield os.path.basename(path), line
  if extra:
    with open(extra, encoding="utf-8") as f:
      for line in f:
        line = line.strip()
        if line:
          yield "extra", line


def main():
  args = sys.argv[1:]
  extra = None
  clean_out = None
  n = 14
  while args:
    if args[0] == "--extra":
      extra = args[1]
    elif args[0] == "--clean-extra":
      clean_out = args[1]
    elif args[0] == "--ngram":
      n = int(args[1])
    args = args[2:]
  ev = [(s, norm(s)) for s in eval_sentences()]
  grams = {}
  for s, ns in ev:
    for i in range(0, max(1, len(ns) - n + 1)):
      g = ns[i:i + n]
      if len(g) == n:
        grams.setdefault(g, s)
  full = {ns for _, ns in ev}
  bad = 0
  total = 0
  clean = open(clean_out, "w", encoding="utf-8") if clean_out else None
  for src, line in train_lines(extra):
    total += 1
    nl = norm(line)
    hit = nl in full
    why = "same sentence"
    if not hit:
      for i in range(0, len(nl) - n + 1):
        g = nl[i:i + n]
        if g in grams:
          hit = True
          why = "shares %d characters with: %s" % (n, grams[g])
          break
    if hit:
      bad += 1
      if src != "extra":
        print("%s: %s\n   %s" % (src, line, why))
    elif clean is not None and src == "extra":
      clean.write(line + "\n")
  print("%d training lines, %d evaluation sentences, %d overlaps" %
        (total, len(ev), bad))
  if clean_out:
    # --clean-extra: the extra list is written without the overlapping lines
    # (only the hand-written corpus must be free of overlaps).
    sys.exit(0)
  sys.exit(1 if bad else 0)


if __name__ == "__main__":
  main()
