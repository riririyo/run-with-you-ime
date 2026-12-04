#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Offline approximation of the "next word after a commit" list.

A quick way to compare continuation tables without a CI round. It follows
prediction/continuation_decoder.cc (anchor = last kanji / katakana / latin run
after stripping particles, assoc score / 40 + 0.6 * flow score / 80, topic
words of the text so far * 0.3, threshold 0.5, three results) and the harness
rule of evaluation/sakiyomi (the candidate must equal the next token or the
next tokens joined). Tone words and personal data are NOT simulated, so the
numbers are only for comparing data sets with each other.

Usage: sim_continuation.py FLOW.inc ASSOC.inc eval_set.tsv [--first N]
"""
import re
import sys

INC = re.compile(r'^\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\},$')
PARTICLES = ["について", "に関して", "によって", "として", "から", "まで", "より",
             "での", "への", "との", "には", "では", "とは", "でも", "にも", "の",
             "は", "が", "を", "に", "で", "と", "も", "へ", "や", "、", "。", "，",
             "．", "！", "？", "!", "?", ",", ".", " ", "　", "\t", "\n", "\r"]
BAD_SHORT = {"について", "に関して", "によって", "において", "として", "による",
             "から", "まで", "より", "ので", "のに", "けど", "でも", "には",
             "では", "とは", "への", "での"}


def load(path):
  table = {}
  with open(path, encoding="utf-8") as f:
    for line in f:
      m = INC.match(line.rstrip("\n"))
      if not m:
        continue
      key = m.group(1)
      parts = m.group(2).replace("\\t", "\t").split("\t")
      table[key] = [(parts[i], int(parts[i + 1]))
                    for i in range(0, len(parts) - 1, 2)]
  return table


def script(c):
  cp = ord(c)
  if (0x4E00 <= cp <= 0x9FFF or 0x3400 <= cp <= 0x4DBF or cp in (0x3005, 0x3007)
      or 0x20000 <= cp <= 0x2A6DF):
    return "k"
  if 0x30A1 <= cp <= 0x30FA or cp == 0x30FC or 0xFF66 <= cp <= 0xFF9D:
    return "t"
  if (c.isascii() and c.isalnum()) or 0xFF21 <= cp <= 0xFF3A or 0xFF41 <= cp <= 0xFF5A:
    return "l"
  return "o"


def extract_words(text):
  words = []
  cur, buf = "o", ""
  def flush():
    if cur != "o" and buf:
      n = len(buf)
      mn = {"k": 2, "t": 2, "l": 3}[cur]
      if mn <= n <= 16:
        words.append(buf.lower() if cur == "l" else buf)
  for c in text:
    s = script(c)
    if s == "o" and cur == "t" and c == "・":
      continue
    if s != cur:
      flush()
      cur, buf = s, ""
    if s != "o":
      buf += c
  flush()
  return words


def strip_particles(text):
  s = text
  changed = True
  while changed and s:
    changed = False
    for p in PARTICLES:
      if len(s) > len(p) and s.endswith(p):
        s = s[:-len(p)]
        changed = True
        break
  return s


def find_anchor(text, assoc, flow):
  words = extract_words(text)
  if not words:
    return ""
  last = words[-1]
  cands = []
  if text.endswith(last):
    if len(words) >= 2 and text.endswith(words[-2] + last):
      cands.append(words[-2] + last)
    cands.append(last)
  for c in cands:
    if c in assoc or c in flow:
      return c
  return ""


def too_short(w):
  if len(w) <= 1:
    return True
  if len(w) == 2 and not any(script(c) == "k" for c in w):
    return True
  return w in BAD_SHORT


def suggest(history, memory, assoc, flow):
  tail = history[-40:]
  recent = history[-300:]
  anchor = find_anchor(strip_particles(tail), assoc, flow)
  scores = {}
  if anchor:
    for w, s in assoc.get(anchor, []):
      scores[w] = scores.get(w, 0) + s / 40.0
    for w, s in flow.get(anchor, []):
      scores[w] = scores.get(w, 0) + 0.6 * s / 80.0
  topics = list(memory[:6])
  ctx = []
  for w in reversed(extract_words(history[-120:])):
    if w not in ctx:
      ctx.append(w)
    if len(ctx) >= 6:
      break
  for w in ctx:
    for i, (tw, wt) in enumerate(topics):
      if tw == w:
        topics[i] = (tw, max(wt, 1.0))
        break
    else:
      topics.append((w, 1.0))
  for t, wt in topics:
    if t == anchor:
      continue
    for w, s in assoc.get(t, []):
      scores[w] = scores.get(w, 0) + 0.3 * wt * s / 40.0
  out = []
  for w, sc in scores.items():
    if w == anchor or w in recent or (anchor and anchor in w and False):
      continue
    if anchor and w in anchor:
      continue
    if too_short(w):
      continue
    if sc < (0.5 if anchor else 0.35):
      continue
    out.append((w, sc))
  out.sort(key=lambda x: (-x[1], x[0]))
  return out[:3 if anchor else 2]


def main():
  flow = load(sys.argv[1])
  assoc = load(sys.argv[2])
  first = None
  if "--first" in sys.argv:
    first = int(sys.argv[sys.argv.index("--first") + 1])
  convs = {}
  with open(sys.argv[3], encoding="utf-8") as f:
    for line in f:
      if line.startswith("#") or not line.strip():
        continue
      c = line.rstrip("\n").split("\t")
      if len(c) != 4:
        continue
      convs.setdefault(int(c[0]), []).append(c[3])
  n = top1 = top3 = anchored = shown = 0
  for cid in sorted(convs):
    if first and cid >= first:
      break
    field = ""
    seen = {}
    order = 0
    for sent in convs[cid]:
      units = [[tuple(w.split("/")[:2]) for w in u.split(" ")] for u in sent.split("|")]
      toks = [t for u in units for t in u]
      for ui, unit in enumerate(units):
        pos = sum(len(u) for u in units[:ui])
        # memory: words committed so far in this conversation
        mem = sorted(seen.items(), key=lambda kv: (-min(1.0, kv[1][0]), -kv[1][1]))
        memory = [(w, min(1.0, 0.9999 + 0.0001 * (1 if v[0] >= 2 else 0)))
                  for w, v in mem]
        memory.sort(key=lambda x: (-x[1], x[0]))
        cands = suggest(field, memory, assoc, flow) if field else []
        n += 1
        if cands:
          shown += 1
        target_prefix = []
        acc = ""
        ok_rank = -1
        for j in range(pos, len(toks)):
          acc += toks[j][0]
          target_prefix.append(acc)
        for r, (w, _) in enumerate(cands):
          if w in target_prefix:
            ok_rank = r
            break
        if ok_rank == 0:
          top1 += 1
        if 0 <= ok_rank < 3:
          top3 += 1
        text = "".join(t[0] for t in unit)
        field += text
        for w in extract_words(text):
          order += 1
          cnt = seen.get(w, (0, 0))[0] + 1
          seen[w] = (cnt, order)
    # new conversation: memory cleared
  print("units %d shown %d (%.1f%%) top1 %.1f%% top3 %.1f%%" %
        (n, shown, 100.0 * shown / n, 100.0 * top1 / n, 100.0 * top3 / n))


if __name__ == "__main__":
  main()
