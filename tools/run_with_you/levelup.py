#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Run with you "level up": make a personal table from your own AI chat history.

Everything happens on your PC. Nothing is uploaded, and the output must never
be committed to a repository (the script refuses to write inside a git
working tree).

  python3 -I levelup.py conversations.json [--out DIR] [--user-dictionary]

Input : the Claude data export (conversations.json). Only the messages that you
        wrote are read, and only the ones that look hand-typed (voice-input
        looking messages, pasted text, code and URLs are dropped).
Output: DIR/continuation_personal.tsv
          rows "assoc|flow <TAB> key <TAB> word <TAB> score" (see
          src/prediction/continuation_data.h). Copy it into the Mozc user
          profile folder (on Windows: %USERPROFILE%\\AppData\\LocalLow\\Mozc)
          and the IME picks it up within a minute.
        DIR/user_dictionary.txt   (with --user-dictionary; needs the optional
          packages fugashi + unidic-lite to get readings) in the format of the
          Mozc dictionary tool's "import" ("reading <TAB> word <TAB> 名詞").
        DIR/summary.txt
"""
import argparse
import collections
import json
import math
import os
import re
import sys

# ---- hand-typed detection (ported from the v3 prototype) -------------------
FILL = re.compile(r'(^|[、。 ])(あの|えっと|えーと|えー|うーん|まあ|なんか|その|ほら|で、|あと、|じゃあ、|なんていうか|ぶっちゃけ|やっぱ)[、 ]?')
LATIN_SP = re.compile(r'[A-Za-z0-9] [ぁ-んァ-ヶ一-龥]|[ぁ-んァ-ヶ一-龥] [A-Za-z]')
TYPED_MARK = re.compile(r'　|\n|[ｗ笑]$|w$|！？|\?\?|…|。。|[\U0001F300-\U0001FAFF]|[０-９]')
FILLERS = ['あの', 'えっと', 'えーと', 'まあ', 'なんか', 'その', 'ちょっと', 'ぶっちゃけ']


def features(m):
    f = {}
    f['len'] = len(m)
    f['comma'] = m.count('、')
    f['period'] = m.count('。')
    f['filler'] = sum(len(re.findall(x + '[、 ]', m)) for x in FILLERS) + len(re.findall('(あの|その|まあ)、', m))
    f['polite'] = len(re.findall('(ですね|ですか|ますか|ですよ|ですけど|ください|ますね)', m))
    f['zspace'] = m.count('　')
    f['hira_run'] = max([len(x) for x in re.findall('[ぁ-んー]+', m)] or [0])
    f['kanji'] = len(re.findall('[一-龥]', m))
    f['emoji'] = len(re.findall('[\U0001F300-\U0001FAFF]', m))
    f['repeat'] = 1 if re.search(r'(.{3,8})[、,].{0,6}\1', m) else 0
    return f


def voice_score(m):
    """> 0 means it looks like voice input."""
    f = features(m)
    v = 0.0
    v += min(f['filler'], 4) * 1.0
    v += min(f['comma'], 4) * 0.5
    v += 1.0 if f['len'] >= 45 else 0
    v += 0.8 if f['period'] >= 1 and f['len'] >= 12 else 0
    v += min(f['polite'], 2) * 0.6
    v += f['repeat'] * 1.0
    t = 0.0
    t += f['zspace'] * 1.5
    t += 1.5 if f['hira_run'] >= 8 and f['kanji'] <= 2 else 0
    t += f['emoji'] * 1.0
    t += 1.0 if f['len'] <= 15 else 0
    t += 0.5 if f['period'] == 0 and f['comma'] == 0 else 0
    if f['period'] == 0 and f['filler'] == 0:
        v -= 1.0
    v += min(len(LATIN_SP.findall(m)), 2) * 1.5
    t += 2.0 if re.search(r'。。|\.\.\.|…', m) else 0
    t += f['zspace'] * 0.5
    t += 0.8 if re.search(r'[ｗw]$|笑$|！？|\?\?|ー$', m) else 0
    if re.search(r'[０-９]', m) or re.search(r'[ぁ-ん一-龥],', m) or '\n' in m:
        t += 1.5
    if f['zspace'] >= 1 and f['filler'] < 2:
        t += 3.0
    if len(m) <= 10 and m.endswith('。'):
        v += 2.0
    return v - t, f


def is_paste(t):
    return (t.count('\n') >= 4 or len(t) > 400
            or bool(re.match(r'^\s*(https?://\S+\s*)+$', t))
            or bool(re.search(r'[{};<>]{3,}|^\s*(def |import |const |function )', t, re.M)))


def hard_voice_reason(t, f):
    typed_mark = bool(TYPED_MARK.search(t))
    if FILL.findall(t) and not typed_mark:
        return 'filler'
    if LATIN_SP.search(t):
        return 'latin-space'
    if f['period'] >= 1 and f['comma'] >= 2 and len(t) >= 25 and not typed_mark:
        return 'long-with-punctuation'
    if len(t) >= 45 and f['comma'] == 0 and f['period'] == 0 and not typed_mark:
        return 'long-without-punctuation'
    if f['polite'] >= 2 and f['comma'] >= 1 and not typed_mark:
        return 'polite-with-comma'
    if len(t) >= 70 and not typed_mark:
        return 'over-70-chars'
    return None


def human_messages(path):
    data = json.load(open(path, encoding='utf-8'))
    for conv in data:
        for m in conv.get('chat_messages', []):
            if m.get('sender') != 'human':
                continue
            t = ''.join(p.get('text', '') for p in (m.get('content') or [])
                        if p.get('type') == 'text').strip() or (m.get('text') or '').strip()
            if t:
                yield t


def typed_texts(path, stat):
    for raw in human_messages(path):
        stat['messages'] += 1
        if is_paste(raw):
            stat['dropped_paste'] += 1
            continue
        t = re.sub(r'https?://\S+', '', raw).strip()
        if not t or not re.search(r'[ぁ-んァ-ヶ一-龥]', t):
            stat['dropped_not_japanese'] += 1
            continue
        score, f = voice_score(t)
        if score > -0.5:
            stat['dropped_voice'] += 1
            continue
        if hard_voice_reason(t, f):
            stat['dropped_voice'] += 1
            continue
        stat['typed'] += 1
        yield t


# ---- words (same rules as TopicMemory::ExtractWords in the IME) ------------
RUN = re.compile(r'[一-鿿㐀-䶿々〇]{2,16}|[ァ-ヺー]{2,16}(?:・[ァ-ヺー]{2,16})*|[A-Za-z][A-Za-z0-9]{2,15}')
GAP = re.compile(r'^[ぁ-ん、。 　]{0,4}$')


def words_with_gaps(text):
    out = []
    last_end = None
    for m in RUN.finditer(text):
        w = m.group(0)
        if re.match(r'^[A-Za-z]', w):
            w = w.lower()
        adjacent = last_end is not None and GAP.match(text[last_end:m.start()]) is not None
        out.append((w, adjacent))
        last_end = m.end()
    return out


def build(texts, min_count):
    assoc = collections.Counter()
    flow = collections.Counter()
    seen = collections.Counter()
    for t in texts:
        ws = words_with_gaps(t)
        uniq = list(dict.fromkeys(w for w, _ in ws))
        for w in uniq:
            seen[w] += 1
        for i, a in enumerate(uniq):
            for b in uniq[i + 1:i + 8]:
                assoc[(a, b)] += 1
                assoc[(b, a)] += 1
        for (w1, _), (w2, adj) in zip(ws, ws[1:]):
            if adj and w1 != w2:
                flow[(w1, w2)] += 1
    rows = []
    for kind, table in (('assoc', assoc), ('flow', flow)):
        per_key = collections.defaultdict(list)
        for (a, b), c in table.items():
            if c >= min_count:
                per_key[a].append((b, c))
        for a, lst in per_key.items():
            lst.sort(key=lambda x: -x[1])
            for b, c in lst[:8]:
                score = min(99, int(round(25 * math.log(1 + c))))
                rows.append((kind, a, b, score))
    rows.sort()
    return rows, seen


def write_user_dictionary(path, seen, min_count):
    try:
        import fugashi  # noqa
        tagger = fugashi.Tagger()
    except Exception as e:  # optional dependency
        print('skip user dictionary (fugashi / unidic-lite not available):', e)
        return 0
    k2h = str.maketrans({chr(c): chr(c - 0x60) for c in range(0x30A1, 0x30F7)})
    n = 0
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        for w, c in seen.most_common():
            if c < min_count or not re.search(r'[一-鿿ァ-ヺ]', w):
                continue
            kana = ''.join((x.feature.kana if x.feature.kana and x.feature.kana != '*' else x.surface)
                           for x in tagger(w)).translate(k2h)
            if not re.fullmatch(r'[ぁ-ゖー]+', kana) or kana == w:
                continue
            f.write('%s\t%s\t名詞\t\n' % (kana, w))
            n += 1
    return n


def inside_git_repo(path):
    p = os.path.abspath(path)
    while True:
        if os.path.exists(os.path.join(p, '.git')):
            return True
        parent = os.path.dirname(p)
        if parent == p:
            return False
        p = parent


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('conversations')
    ap.add_argument('--out', default=os.path.join(os.path.expanduser('~'), 'run_with_you_levelup'))
    ap.add_argument('--min-count', type=int, default=2, help='a pair must appear this many times')
    ap.add_argument('--user-dictionary', action='store_true')
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    if inside_git_repo(args.out):
        sys.exit('refusing to write personal data inside a git working tree: ' + args.out)

    stat = collections.Counter()
    texts = list(typed_texts(args.conversations, stat))
    rows, seen = build(texts, args.min_count)
    out_tsv = os.path.join(args.out, 'continuation_personal.tsv')
    with open(out_tsv, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# Run with you personal table. Do not share or commit this file.\n')
        for r in rows:
            f.write('%s\t%s\t%s\t%d\n' % r)
    n_dict = 0
    if args.user_dictionary:
        n_dict = write_user_dictionary(os.path.join(args.out, 'user_dictionary.txt'), seen, args.min_count)
    summary = ['%s: %d' % kv for kv in sorted(stat.items())]
    summary += ['rows: %d' % len(rows), 'user dictionary words: %d' % n_dict]
    open(os.path.join(args.out, 'summary.txt'), 'w', encoding='utf-8').write('\n'.join(summary) + '\n')
    print('\n'.join(summary))
    print('wrote', out_tsv)


if __name__ == '__main__':
    main()
