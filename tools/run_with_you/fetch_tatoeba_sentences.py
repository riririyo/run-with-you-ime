#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Downloads the Japanese sentences of Tatoeba (CC BY 2.0 FR) and filters them
for gen_continuation_data.py --extra.

  fetch_tatoeba_sentences.py OUT.txt

Source: https://downloads.tatoeba.org/exports/per_language/jpn/jpn_sentences_detailed.tsv.bz2
(sentences are CC BY 2.0 FR; attribution is in THIRD_PARTY_NOTICES.md). The
list itself is not stored in the repository, only the tables built from it.
Filter: no sentence with a first name (トム, メアリー, ...) or latin words of 4+
letters, at most 60 characters, no violent / sexual / insulting words (the
words would otherwise be offered as "next word" suggestions).
"""
import bz2
import hashlib
import re
import sys
import urllib.request

URL = ("https://downloads.tatoeba.org/exports/per_language/jpn/"
       "jpn_sentences_detailed.tsv.bz2")
NAMES = (r"トム|メアリー|ジョン|ボブ|ジム|ケン|ビル|ジェーン|メリー|マリア|アリス|"
         r"ナンシー|リサ|サリー|ジャック|ベン|テッド|マイク|ポール|ルーシー|ケイト|"
         r"リンダ|ティム|ボストン")
BAD = (r"殺|死ぬ|死ん|死体|自殺|セックス|ファック|馬鹿|バカ|クソ|くそ|うんこ|糞|"
       r"ちんこ|おっぱい|エッチ|強姦|レイプ|麻薬|くたばれ|ブス|デブ|変態|淫|乳|裸|"
       r"売春|娼婦|戦争|テロ|爆弾|銃|拷問|障害者|ホモ|オカマ|キチガイ|気違い|黒人|"
       r"ユダヤ|アラブ|イスラム|共産|ナチ|ヒトラー|麻薬|ドラッグ|大麻|酒に酔|酔っ払")
SKIP = re.compile(NAMES + "|" + BAD + r"|[A-Za-z]{4,}")


def main():
  out_path = sys.argv[1]
  with urllib.request.urlopen(URL, timeout=300) as r:
    raw = r.read()
  print("downloaded", len(raw), "bytes, sha256", hashlib.sha256(raw).hexdigest())
  text = bz2.decompress(raw).decode("utf-8")
  n = 0
  with open(out_path, "w", encoding="utf-8") as out:
    for line in text.split("\n"):
      cols = line.split("\t")
      if len(cols) < 3:
        continue
      s = cols[2].strip()
      if not s or len(s) > 60 or SKIP.search(s):
        continue
      out.write(s + "\n")
      n += 1
  print(n, "sentences ->", out_path)


if __name__ == "__main__":
  main()
