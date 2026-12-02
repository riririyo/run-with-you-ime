#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Run with you: show (and reset) what the IME learned about you.

  python3 -I show_learned.py                 show everything, readable
  python3 -I show_learned.py --dir DIR       use another profile folder
  python3 -I show_learned.py --reset learned     delete continuation_learned.tsv
  python3 -I show_learned.py --reset suppress    delete continuation_suppress.tsv
  python3 -I show_learned.py --reset all         delete both

Only the files in the Mozc user profile folder are read
(Windows: %USERPROFILE%\\AppData\\LocalLow\\Mozc, Linux: ~/.mozc, macOS:
~/Library/Application Support/Mozc). Nothing is sent anywhere. The IME notices
a deleted file within a minute and starts from zero.

  continuation_learned.tsv   what you chose / ignored, number of commits
  continuation_suppress.tsv  words you removed with "delete candidate"
  app_tone_user.tsv          your own tone rows and "off" rows (apps with no
                             continuation candidates)
  continuation_personal.tsv  your personal table (levelup.py), counted only
"""
import argparse
import os
import sys

HIDE_WEIGHT = -2  # same as ContinuationUser::kHideWeight
FADE_COMMITS = 1000  # same as ContinuationUser::kCategoryFadeCommits


def default_dir():
    home = os.path.expanduser("~")
    if os.name == "nt":
        base = os.environ.get("USERPROFILE", home)
        return os.path.join(base, "AppData", "LocalLow", "Mozc")
    if sys.platform == "darwin":
        return os.path.join(home, "Library", "Application Support", "Mozc")
    return os.path.join(home, ".mozc")


def read_lines(path):
    try:
        with open(path, encoding="utf-8") as f:
            return [ln.rstrip("\r\n") for ln in f]
    except OSError:
        return None


def show_learned(path):
    lines = read_lines(path)
    print("== 学習した内容 (continuation_learned.tsv) ==")
    if lines is None:
        print("  ファイルはありません（まだ何も学習していません）")
        return
    commits = 0
    rows = []
    for ln in lines:
        if not ln or ln.startswith("#"):
            continue
        f = ln.split("\t")
        if len(f) == 3 and f[0] == "meta" and f[1] == "commits":
            commits = int(f[2] or 0)
        elif len(f) == 6 and f[0] == "learn":
            rows.append((f[1], f[2], int(f[3]), int(f[4]), int(f[5])))
    factor = max(0.0, 1.0 - commits / FADE_COMMITS)
    print("  確定した回数: %d  （最初のカテゴリーの効き目: %d%%）"
          % (commits, round(factor * 100)))
    chosen = sorted((r for r in rows if r[2] > 0), key=lambda r: -r[2])
    hidden = [r for r in rows if r[2] <= HIDE_WEIGHT]
    lowered = [r for r in rows if HIDE_WEIGHT < r[2] < 0]
    print("  選んだ候補（重み+）: %d 件" % len(chosen))
    for ctx, word, w, ig, ch in chosen[:50]:
        print("    %s → %s   重み %+d  選んだ %d 回" % (ctx or "（話題から）", word, w, ch))
    print("  無視され続けて下がった候補: %d 件" % len(lowered))
    for ctx, word, w, ig, ch in lowered[:50]:
        print("    %s → %s   重み %+d  連続で無視 %d 回" % (ctx or "（話題から）", word, w, ig))
    print("  もう出さない候補（重み %d 以下）: %d 件" % (HIDE_WEIGHT, len(hidden)))
    for ctx, word, w, ig, ch in hidden[:50]:
        print("    %s → %s   重み %+d" % (ctx or "（話題から）", word, w))


def show_suppress(path):
    lines = read_lines(path)
    print("== 出さないと決めた言葉 (continuation_suppress.tsv) ==")
    if lines is None:
        print("  ファイルはありません")
        return
    words = [ln for ln in lines if ln and not ln.startswith("#")]
    print("  %d 語" % len(words))
    for w in words[:100]:
        print("    %s" % w)
    print("  （消したい行を削除すると、その言葉がまた出ます）")


def show_apps(path):
    lines = read_lines(path)
    print("== アプリごとの設定 (app_tone_user.tsv) ==")
    if lines is None:
        print("  ファイルはありません")
        return
    off = []
    other = 0
    for ln in lines:
        if not ln or ln.startswith("#"):
            continue
        f = ln.split("\t")
        if f[0] == "off" and len(f) == 2:
            off.append(f[1])
        else:
            other += 1
    print("  続き予測を出さないアプリ: %s" % (", ".join(off) if off else "なし"))
    print("  口調などの行: %d 行" % other)


def show_personal(path):
    lines = read_lines(path)
    print("== 個人表 (continuation_personal.tsv) ==")
    if lines is None:
        print("  ファイルはありません")
        return
    n = sum(1 for ln in lines if ln and not ln.startswith("#"))
    print("  %d 行（levelup.py で作ったもの。語は一般の語より優先されます）" % n)


def reset(directory, what):
    names = []
    if what in ("learned", "all"):
        names.append("continuation_learned.tsv")
    if what in ("suppress", "all"):
        names.append("continuation_suppress.tsv")
    for name in names:
        path = os.path.join(directory, name)
        if os.path.exists(path):
            os.remove(path)
            print("消しました: %s" % path)
        else:
            print("もともとありません: %s" % path)
    print("IME は1分ほどで気づいて、ゼロから始めます。")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", default=default_dir(), help="Mozc user profile folder")
    ap.add_argument("--reset", choices=["learned", "suppress", "all"],
                    help="delete the learned / suppress file")
    args = ap.parse_args()
    if args.reset:
        reset(args.dir, args.reset)
        return 0
    print("フォルダ: %s\n" % args.dir)
    show_learned(os.path.join(args.dir, "continuation_learned.tsv"))
    print()
    show_suppress(os.path.join(args.dir, "continuation_suppress.tsv"))
    print()
    show_apps(os.path.join(args.dir, "app_tone_user.tsv"))
    print()
    show_personal(os.path.join(args.dir, "continuation_personal.tsv"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
